/**
 * @file PostProcessPipeline.cpp
 * @brief 后处理管线 — ACES ToneMapping + Dual Kawase Bloom + TAA Resolve
 *
 * 管线流程：
 *   HDR Scene Color
 *       │
 *       ├── [Bloom Extract] 阈值提取 → Half Res
 *       │     └── [Kawase Down × N]  1/2 → 1/4 → 1/8 → 1/16
 *       │     └── [Kawase Up × N]    1/16 → 1/8 → 1/4 → 1/2
 *       │     └── [Bloom Composite]  Bloom + Scene Color
 *       │
 *       ├── [TAA Resolve]  当前帧 + 历史帧 (Neighborhood Clamping)
 *       │
 *       └── [ToneMapping]  ACES Filmic → Gamma → SDR Output
 */

#include "Engine/Rendering/PostProcessPipeline.h"
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/RHI/PSOCache.h"
#include "Engine/Core/Log.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
    Engine::Logger s_Log("PostProcess");

    // Inline GLSL moved to assets/shaders/post_*.{vert,frag} and
    // embedded via graphics_embed.manifest (9.246, G5); the
    // GL46 registry compiles these pairs by SID name.
} // anonymous namespace

namespace Engine {
namespace Rendering {

    // ════════════════════════════════════════════════════════
    // 着色器编译辅助（SID 对 → 程序句柄，经 PSOCache 与设备注册表）
    // ════════════════════════════════════════════════════════
    // 每个效果以独立 pixelShader SID 注册；GL46 设备按 (vs,ps) 对
    // 从嵌入源懒编译（9.246）。未登记者 program=0，绘制跳过。

    static std::shared_ptr<RHI::IRHIPipelineState> CreateFullscreenPSO(
        RHI::IRHIDevice& device,
        StringID effectPixelShader)
    {
        // 构建全屏四边形 PSO 描述。每个效果用独立 pixelShader SID，
        // 使 PSOCache 按效果区分条目（此前全部共用 "post_effect"
        // 导致七槽拿到同一 PSO）。GL46 设备注册表按 SID 对编译
        // 嵌入的 post_*.{vert,frag}（9.246）。
        RHI::GraphicsPSODesc desc = RHI::GraphicsPSODesc::DefaultUI();
        desc.vertexShader = SID("post_fullscreen_vs");
        desc.pixelShader  = effectPixelShader;
        desc.blend.enable = false;
        desc.depthStencil.depthTest  = false;
        desc.depthStencil.depthWrite = false;
        desc.rasterizer.cullMode = RHI::CullMode::None;

        auto& cache = RHI::PSOCache::Get();
        auto pso = cache.GetOrCreate(device, desc);

        if (!pso) {
            s_Log.Warn("PSO not found in cache");
        }

        return pso;
    }

    // ════════════════════════════════════════════════════════
    // Initialize — 初始化所有后处理 PSO
    // ════════════════════════════════════════════════════════

    bool PostProcessPipeline::Initialize(RHI::IRHIDevice& device) {
        if (m_Initialized) return true;

        // 七个效果的 PSO 均经 PSOCache 按 desc 创建；GL46 设备在
        // CreateGraphicsPSO 时按 (post_fullscreen_vs, post_*) 对从
        // 嵌入源编译程序（见 GL46Device 注册表）。

        // Slot by enum value (the previous positional assignment put
        // Bloom Extract into the Bloom_Downsample slot and shifted
        // everything after it; ColorGrading has no shader and stays
        // null — GetPSO(ColorGrading) then honestly returns nullptr).
        const auto slot = [](PostProcessEffect e) {
            return static_cast<uint8>(e);
        };
        m_PSOs[slot(PostProcessEffect::Bloom_Downsample)] =
            CreateFullscreenPSO(device, SID("post_bloom_down"));
        m_PSOs[slot(PostProcessEffect::Bloom_Upsample)] =
            CreateFullscreenPSO(device, SID("post_bloom_up"));
        m_PSOs[slot(PostProcessEffect::Bloom_Composite)] =
            CreateFullscreenPSO(device, SID("post_bloom_composite"));
        m_PSOs[slot(PostProcessEffect::ToneMapping)] =
            CreateFullscreenPSO(device, SID("post_tonemap_aces"));
        m_PSOs[slot(PostProcessEffect::FXAA)] =
            CreateFullscreenPSO(device, SID("post_fxaa"));
        m_PSOs[slot(PostProcessEffect::DepthOfField)] =
            CreateFullscreenPSO(device, SID("post_dof_coc"));
        // Bloom Extract has no enum slot: ExecuteBloom receives its
        // PSO from the caller, who can create it via the device
        // registry (SID pair post_fullscreen_vs/post_bloom_extract)
        // — the pipeline keeps no copy.
        // TAA resolve has its own shader since 9.278 (previously the
        // caller was told to pass the ToneMapping PSO as a placeholder).
        m_PSOs[slot(PostProcessEffect::TAA)] =
            CreateFullscreenPSO(device, SID("post_taa"));

        // 参数 UBO 动态环（64KiB 足够每帧数百次 48B 参数上传）
        if (!m_Allocator.Initialize(device, 64u * 1024u)) {
            s_Log.Error("Failed to initialize post-process UBO allocator");
            return false;
        }

        m_Initialized = true;
        s_Log.Info("PostProcessPipeline initialized with {} PSOs",
                   static_cast<int>(PostProcessEffect::COUNT));
        return true;
    }

    // ════════════════════════════════════════════════════════
    // Shutdown
    // ════════════════════════════════════════════════════════

    void PostProcessPipeline::Shutdown() {
        for (auto& pso : m_PSOs) {
            pso = nullptr;
        }
        m_Initialized = false;
    }

    // ════════════════════════════════════════════════════════
    // UploadParams — 上传后处理 UBO
    // ════════════════════════════════════════════════════════

    void PostProcessPipeline::UploadParams(RHI::IRHICommandList& cmd,
                                            const PostProcessUBO& params) {
        if (!m_Initialized) {
            s_Log.Warn("PostProcessPipeline::UploadParams before Initialize; skipped");
            return;
        }
        const UBOAllocation alloc = m_Allocator.Allocate(sizeof(params));
        if (!alloc.valid) {
            s_Log.Error("PostProcessPipeline: params UBO allocation failed");
            return;
        }
        if (alloc.cpuPtr) {
            std::memcpy(alloc.cpuPtr, &params, sizeof(params));
        }
        if (RHI::IRHIBuffer* buffer = m_Allocator.GetBuffer()) {
            cmd.SetConstantBuffer(0, 0, buffer, alloc.gpuOffset, sizeof(params));
        } else {
            s_Log.Error("PostProcessPipeline: UBO buffer unavailable");
        }
        m_Allocator.EndFrame(m_FrameIndex++);
    }

    // ════════════════════════════════════════════════════════
    // 高级渲染 API — 供 RenderGraph Pass 直接调用
    // ════════════════════════════════════════════════════════

    // ── Bloom 物理意义 ──
    // 大部分人对 "bloom" 的直觉是：亮光向周围渗透
    // 但这在物理上是镜头内部散射（Lens Flare 的前置）
    // 算法上: extract bright → downsample (模糊) → upsample + add

    void ExecuteBloom(RHI::IRHICommandList& cmd,
                      RHI::IRHIPipelineState* extractPSO,
                      RHI::IRHIPipelineState* downPSO,
                      RHI::IRHIPipelineState* upPSO,
                      RHI::IRHIPipelineState* compositePSO,
                      uint32 mipCount,
                      float intensity) {
        // intensity 经 PostProcessPipeline::UploadParams 的 UBO
        // (bloomIntensity 字段) 抵达着色器；本自由函数仅负责阶段序列。
        (void)intensity;
        const auto stage = [&cmd](RHI::IRHIPipelineState* pso) {
            if (!pso) return;
            cmd.SetPipelineState(pso);
            cmd.Draw(3, 0);
        };
        stage(extractPSO);
        for (uint32 i = 0; i < mipCount; ++i) stage(downPSO);
        for (uint32 i = 0; i < mipCount; ++i) stage(upPSO);
        stage(compositePSO);
    }

    // ── ToneMapping: ACES ──

    void ExecuteToneMapping(RHI::IRHICommandList& cmd,
                             RHI::IRHIPipelineState* tonemapPSO,
                             float exposure, float gamma) {
        // exposure/gamma 同样经 UploadParams 的 UBO 抵达着色器。
        (void)exposure;
        (void)gamma;
        if (!tonemapPSO) return;
        cmd.SetPipelineState(tonemapPSO);
        cmd.Draw(3, 0);
    }

    // ── TAA Resolve ──

    void ExecuteTAAResolve(RHI::IRHICommandList& cmd,
                            RHI::IRHIPipelineState* taaPSO,
                            float blendFactor) {
        if (!taaPSO) return;
        // History weight; the shader clamps it and the history itself
        // to the current frame's neighbourhood.
        cmd.SetGraphicsFloat("u_BlendFactor",
                             std::min(1.0f, std::max(0.0f, blendFactor)));
        cmd.SetPipelineState(taaPSO);
        cmd.Draw(3, 0);
    }

    // ── Halton 序列（CPU 端抖动生成） ──

    float HaltonSequence(uint32 index, uint32 base) {
        float result = 0.0f;
        float invBase = 1.0f / (float)base;
        float fraction = invBase;
        while (index > 0) {
            result += (float)(index % base) * fraction;
            index /= base;
            fraction *= invBase;
        }
        return result;
    }

    // ── 抖动矩阵（用于相机投影矩阵） ──

    void GetJitterOffset(uint32 frameIndex, uint32 width, uint32 height,
                          float& outJitterX, float& outJitterY) {
        // Halton(2, 3) 序列抖动
        float jx = HaltonSequence(frameIndex + 1, 2) * 2.0f - 1.0f;
        float jy = HaltonSequence(frameIndex + 1, 3) * 2.0f - 1.0f;
        outJitterX = jx / (float)width;
        outJitterY = jy / (float)height;
    }

} // namespace Rendering
} // namespace Engine