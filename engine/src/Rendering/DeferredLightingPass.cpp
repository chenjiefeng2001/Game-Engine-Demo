/**
 * @file DeferredLightingPass.cpp
 * @brief 延迟渲染光照 Pass 实现 — PSO 创建 + 全屏 Quad 绘制
 */

#include "Engine/Rendering/DeferredLightingPass.h"
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/RHI/PSOCache.h"
#include "Engine/Core/Log.h"

#include <algorithm>
#include <cstring>

namespace {
    Engine::Logger s_Log("DeferredLight");
}

namespace Engine {
namespace Rendering {

    // ════════════════════════════════════════════════════════
    // Initialize — 编译延迟渲染 PSO
    // ════════════════════════════════════════════════════════

    bool DeferredLightingPass::Initialize(RHI::IRHIDevice& device) {
        if (m_Initialized) return true;

        // 构建延迟渲染全屏四边形 PSO
        RHI::GraphicsPSODesc desc = RHI::GraphicsPSODesc::DefaultUI();
        desc.vertexShader = SID("deferred_lighting_vs");
        desc.pixelShader  = SID("deferred_lighting_ps");
        desc.blend.enable = false;          // 不混合，直接覆盖
        desc.depthStencil.depthTest  = false;  // GBuffer 已完成深度测试
        desc.depthStencil.depthWrite = false;
        desc.rasterizer.cullMode = RHI::CullMode::None;

        auto& cache = RHI::PSOCache::Get();
        m_DeferredLightingPSO = cache.GetOrCreate(device, desc);

        if (!m_DeferredLightingPSO) {
            s_Log.Error("Failed to create deferred lighting PSO");
            return false;
        }

        // 动态 UBO 环（1MiB：光源 64B/盏 + CSM 336B，余量充足；溢出时
        // Execute 跳过绑定并报错，不静默画错光照）。
        if (!m_Allocator.Initialize(device, 1u * 1024u * 1024u)) {
            s_Log.Error("Failed to initialize deferred lighting UBO allocator");
            return false;
        }

        m_Initialized = true;
        s_Log.Info("DeferredLightingPass initialized");
        return true;
    }

    // ════════════════════════════════════════════════════════
    // Execute — 执行延迟光照
    // ════════════════════════════════════════════════════════

    void DeferredLightingPass::Execute(RHI::IRHICommandList& cmd,
                                        const GPULight* lights,
                                        uint32 lightCount,
                                        const CSMUBOData* csmData)
    {
        if (!m_Initialized || !m_DeferredLightingPSO) {
            s_Log.Error("DeferredLightingPass not initialized");
            return;
        }

        cmd.SetPipelineState(m_DeferredLightingPSO.get());
        cmd.SetPrimitiveTopology(RHI::PrimitiveTopology::TriangleList);

        // 绑定光源数据 UBO（set 0 / binding 0）：载荷布局须匹配
        // assets/shaders/deferred_light.frag 的 LightsUBO：
        //   GPULight lights[256]; int lightCount; vec3 _pad;  (std140)
        // 即固定 256*64+16 = 16400 字节，lightCount 在偏移 16384 处，
        // 超过 256 的光源钳制并计数进 lightCount=256（着色器上限）。
        // 有持久映射时直接写入（与 MaterialInstance::Apply 同一路径）；
        // 无映射的后端（GL staging 未落地）只绑定不写入——该限制沿用
        // DynamicUBOAllocator 既有语义，在此不另行发明上传路径。
        if (lights && lightCount > 0) {
            constexpr uint64 kMaxLights = 256;
            constexpr uint64 kLightsBlockSize = kMaxLights * sizeof(GPULight) + 16;
            const uint64 clamped = std::min<uint64>(lightCount, kMaxLights);
            if (clamped != lightCount) {
                s_Log.Warn("DeferredLightingPass: {} lights exceed shader max {}; "
                           "clamping", lightCount, kMaxLights);
            }
            const UBOAllocation alloc = m_Allocator.Allocate(kLightsBlockSize);
            if (alloc.valid) {
                if (alloc.cpuPtr) {
                    std::memset(alloc.cpuPtr, 0, static_cast<size_t>(kLightsBlockSize));
                    std::memcpy(alloc.cpuPtr, lights,
                                static_cast<size_t>(clamped * sizeof(GPULight)));
                    const int32 written = static_cast<int32>(clamped);
                    std::memcpy(static_cast<uint8_t*>(alloc.cpuPtr) +
                                    kMaxLights * sizeof(GPULight),
                                &written, sizeof(written));
                }
                if (RHI::IRHIBuffer* buffer = m_Allocator.GetBuffer()) {
                    cmd.SetConstantBuffer(0, 0, buffer, alloc.gpuOffset, kLightsBlockSize);
                } else {
                    s_Log.Error("DeferredLightingPass: UBO buffer unavailable for lights");
                }
            } else {
                s_Log.Error("DeferredLightingPass: light UBO allocation failed "
                            "({} lights)", lightCount);
            }
        }

        // 绑定级联阴影数据（set 0 / binding 1）
        if (csmData) {
            const UBOAllocation alloc = m_Allocator.Allocate(sizeof(CSMUBOData));
            if (alloc.valid) {
                if (alloc.cpuPtr) {
                    std::memcpy(alloc.cpuPtr, csmData, sizeof(CSMUBOData));
                }
                if (RHI::IRHIBuffer* buffer = m_Allocator.GetBuffer()) {
                    cmd.SetConstantBuffer(0, 1, buffer, alloc.gpuOffset,
                                          sizeof(CSMUBOData));
                } else {
                    s_Log.Error("DeferredLightingPass: UBO buffer unavailable for CSM");
                }
            } else {
                s_Log.Error("DeferredLightingPass: CSM UBO allocation failed");
            }
        }

        // 绑定 GBuffer 纹理（假设已由 RenderGraph 的 barrier 管理状态）
        // 着色器期望：
        //   set=1, binding=0: GBuffer_AlbedoAO  (RGB10A2)
        //   set=1, binding=1: GBuffer_NormalRgh (RGB10A2)
        //   set=1, binding=2: GBuffer_Emissive  (RGBA8)
        //   set=1, binding=3: GBuffer_Depth     (D32)
        //   set=1, binding=4: ShadowMap         (D32 array)

        // 绘制全屏四边形（3 个顶点，三角形列表）
        cmd.Draw(3, 0);

        // 帧尾回绕动态 UBO 环（EndFrame 假定 GPU 已消费完本帧数据，
        // 与分配器既有契约一致）。
        m_Allocator.EndFrame(m_FrameIndex++);
    }

} // namespace Rendering
} // namespace Engine