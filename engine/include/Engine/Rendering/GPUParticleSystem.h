#pragma once

/**
 * @file GPUParticleSystem.h
 * @brief GPU 粒子系统 — RHI Compute Shader + 实例化公告板渲染（9.319）
 *
 * 设计要点：
 *   - 所有 GPU 操作经过 IRHIDevice / IRHICommandList（不再直接调用 GL）
 *   - 粒子数据驻留在一个持久映射 SSBO（RHI Buffer）中
 *   - 计算管线：IRHICommandList::Dispatch + SetUnorderedAccess
 *   - 渲染管线：RHI 图形 PSO + DrawIndexedInstanced（公告板四边形）
 *   - CPU 负责发射与调度，GPU 负责物理积分、生命周期与渲染
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include <cstdint>
#include <memory>
#include <random>

namespace Engine {

namespace RHI {
class IRHIDevice;
class IRHIBuffer;
class IRHIPipelineState;
class IRHICommandList;
class IRHITexture;
}

// ═══════════════════════════════════════════════════════════
// GPU 粒子配置
// ═══════════════════════════════════════════════════════════
struct GPUParticleConfig {
    uint32_t maxParticles  = 65536;    // 最大粒子数
    float    spawnRate     = 1000.0f;  // 每秒生成数
    float    lifetime      = 3.0f;     // 粒子存活时间（秒）
    Vec3     gravity       = {0, -9.81f, 0};
    float    bounce        = 0.3f;     // 反弹系数
    Vec3     spawnArea     = {5, 5, 5};// 生成区域大小
    Vec3     initialVelocity = {0, 5, 0}; // 初始速度
    float    particleSize  = 0.1f;     // 粒子大小
};

// ═══════════════════════════════════════════════════════════
// GPU 粒子 CPU/GPU 共享布局（64 字节，std430 兼容）
// ═══════════════════════════════════════════════════════════
#pragma pack(push, 4)
struct GPUParticle {
    float position[4];  // xyz + pad
    float velocity[4];  // xyz + pad
    float color[4];     // rgba
    float size;
    float lifetime;
    float age;
    uint32_t alive;     // 1=活跃, 0=死亡
};
#pragma pack(pop)
static_assert(sizeof(GPUParticle) == 64, "GPUParticle must be 64 bytes");

// ═══════════════════════════════════════════════════════════
// GPU 粒子系统管理器（RHI 后端无关）
// ═══════════════════════════════════════════════════════════
class GPUParticleSystem {
public:
    GPUParticleSystem();
    ~GPUParticleSystem();

    GPUParticleSystem(const GPUParticleSystem&) = delete;
    GPUParticleSystem& operator=(const GPUParticleSystem&) = delete;

    // ── 初始化/关闭 ──
    bool Initialize(RHI::IRHIDevice& device, const GPUParticleConfig& config);
    /// 旧的隐式 GL 路径已移除；无设备时如实返回 false（不伪造成功）。
    bool Initialize(const GPUParticleConfig& config);
    void Shutdown();

    // ── 每帧更新（CPU 端逻辑 + RHI compute dispatch） ──
    void Update(float32 dt);

    /** 生成一批新粒子 */
    void Spawn(uint32_t count);

    /** 获取当前活跃粒子数（CPU 估计值） */
    uint32_t GetActiveCount() const { return m_ActiveCount; }

    /** 获取最大粒子数 */
    uint32_t GetMaxParticles() const { return m_Config.maxParticles; }

    /** 渲染所有活跃粒子（RHI 图形管线 + 实例化） */
    void Render(const Mat4& viewProj);

    /** 9.331: 可选场景深度碰撞。depthTexture 为非拥有指针（调用方保证
     *  存活），按 viewProj 投影采样深度纹理（R 通道为归一化设备深度
     *  ndc.z*0.5+0.5）；粒子位于表面之后时向表面移动一半并垂直反弹。
     *  enabled=false 或 texture=nullptr 时保持纯解析更新。 */
    void SetDepthCollision(RHI::IRHITexture* depthTexture,
                           const Mat4& viewProj, bool enabled = true,
                           float bias = 0.001f);
    void ClearDepthCollision();
    bool IsDepthCollisionEnabled() const { return m_DepthCollisionEnabled; }

    /** 是否已初始化 */
    bool IsValid() const { return m_Initialized; }

    /** 映射的粒子数据指针（CPU_To_GPU 持久映射；测试/工具用） */
    GPUParticle* GetParticleData();
    const GPUParticle* GetParticleData() const;
    RHI::IRHIBuffer* GetParticleBuffer() const { return m_ParticleBuffer.get(); }

    // ── 配置 ──
    const GPUParticleConfig& GetConfig() const { return m_Config; }
    void SetSpawnRate(float rate) { m_Config.spawnRate = rate; }

private:
    float Rnd01();

    bool m_Initialized = false;
    RHI::IRHIDevice* m_Device = nullptr;
    GPUParticleConfig m_Config;

    // RHI 资源
    std::shared_ptr<RHI::IRHIBuffer> m_ParticleBuffer;
    std::shared_ptr<RHI::IRHIPipelineState> m_ComputePSO;
    std::shared_ptr<RHI::IRHIPipelineState> m_RenderPSO;
    std::shared_ptr<RHI::IRHIBuffer> m_QuadVertexBuffer;
    std::shared_ptr<RHI::IRHIBuffer> m_QuadIndexBuffer;
    std::unique_ptr<RHI::IRHICommandList> m_CommandList;
    RHI::IRHITexture* m_DepthTexture = nullptr;
    Mat4 m_DepthViewProj{};
    bool m_DepthCollisionEnabled = false;
    float m_DepthBias = 0.001f;

    // CPU 端管理
    uint32_t m_ActiveCount = 0;
    float   m_SpawnAccumulator = 0.0f;
    float   m_ElapsedTime = 0.0f;
    std::mt19937 m_Rng{1337u};
};

} // namespace Engine
