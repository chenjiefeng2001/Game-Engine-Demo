#include "Engine/Rendering/GPUParticleSystem.h"
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/Log.h"
#include <algorithm>
#include <cmath>

namespace Engine {

namespace {
constexpr uint32_t kParticleWorkgroupSize = 64u;
constexpr uint32_t kParticleQuadIndexCount = 6u;
} // namespace

GPUParticleSystem::GPUParticleSystem() = default;
GPUParticleSystem::~GPUParticleSystem() { Shutdown(); }

float GPUParticleSystem::Rnd01() {
    return static_cast<float>(m_Rng() >> 8) * (1.0f / 16777216.0f);
}

bool GPUParticleSystem::Initialize(const GPUParticleConfig& config) {
    (void)config;
    Log::Warn("[GPU Particle] Initialize(config) without an RHI device is "
              "unsupported; call Initialize(device, config)");
    return false;
}

bool GPUParticleSystem::Initialize(RHI::IRHIDevice& device,
                                   const GPUParticleConfig& config) {
    Shutdown();
    if (config.maxParticles == 0) {
        Log::Error("[GPU Particle] maxParticles must be > 0");
        return false;
    }
    m_Device = &device;
    m_Config = config;

    // 1) Particle storage: persistent mapped RHI buffer. The compute pass
    //    writes it through binding 0 and the billboard vertex shader reads
    //    the same buffer through binding 0.
    RHI::RHIBufferDesc particleDesc;
    particleDesc.size = sizeof(GPUParticle) *
                        static_cast<uint64_t>(m_Config.maxParticles);
    particleDesc.stride = sizeof(GPUParticle);
    particleDesc.memoryUsage = RHI::MemoryUsage::CPU_To_GPU;
    m_ParticleBuffer = device.CreateBuffer(particleDesc);
    if (!m_ParticleBuffer) {
        Log::Error("[GPU Particle] failed to create particle buffer");
        Shutdown();
        return false;
    }
    if (!m_ParticleBuffer->GetMappedPtr()) {
        Log::Error("[GPU Particle] particle buffer is not CPU-mappable");
        Shutdown();
        return false;
    }

    // 2) Compute PSO: registered embedded GLSL compute source resolved by
    //    the backend's shader table (computeShader hash).
    RHI::ComputePSODesc computeDesc;
    computeDesc.computeShader = StringID::Runtime("gpu_particles_update");
    computeDesc.bindings.push_back(
        RHI::DescriptorBindingDesc{0, 0, RHI::DescriptorKind::StorageBuffer, 1});
    computeDesc.bindings.push_back(
        RHI::DescriptorBindingDesc{0, 1, RHI::DescriptorKind::CombinedImageSampler, 1});
    m_ComputePSO = device.CreateComputePSO(computeDesc);
    if (!m_ComputePSO) {
        Log::Error("[GPU Particle] failed to create compute PSO");
        Shutdown();
        return false;
    }

    // 3) Graphics PSO: instanced billboard quad; fragment samples only the
    //    particle SSBO (binding 0) and uniforms, no vertex layout conflicts.
    RHI::GraphicsPSODesc graphicsDesc = RHI::GraphicsPSODesc::DefaultTransparent();
    graphicsDesc.vertexShader = StringID::Runtime("gl46_particle_vs");
    graphicsDesc.pixelShader = StringID::Runtime("gl46_particle_ps");
    graphicsDesc.rasterizer.cullMode = RHI::CullMode::None;
    graphicsDesc.topology = RHI::PrimitiveTopology::TriangleList;
    graphicsDesc.vertexInput.buffers.push_back(
        RHI::VertexBufferBinding{0, 16u, RHI::VertexInputRate::Vertex});
    graphicsDesc.vertexInput.attributes.push_back(
        RHI::VertexInputAttribute{0, 0, RHI::Format::RG32_Float, 0});
    graphicsDesc.vertexInput.attributes.push_back(
        RHI::VertexInputAttribute{1, 0, RHI::Format::RG32_Float, 8});
    m_RenderPSO = device.CreateGraphicsPSO(graphicsDesc);
    if (!m_RenderPSO) {
        Log::Error("[GPU Particle] failed to create render PSO");
        Shutdown();
        return false;
    }

    // 4) Billboard quad VBO/IBO (interleaved pos2 + uv2).
    const float quadVerts[] = {
        -0.5f, -0.5f, 0.0f, 0.0f,
         0.5f, -0.5f, 1.0f, 0.0f,
         0.5f,  0.5f, 1.0f, 1.0f,
        -0.5f,  0.5f, 0.0f, 1.0f,
    };
    const uint32_t quadIndices[] = {0, 1, 2, 0, 2, 3};
    RHI::RHIBufferDesc vboDesc;
    vboDesc.size = sizeof(quadVerts);
    vboDesc.stride = 16u;
    vboDesc.memoryUsage = RHI::MemoryUsage::CPU_To_GPU;
    vboDesc.initialData = quadVerts;
    m_QuadVertexBuffer = device.CreateBuffer(vboDesc);
    RHI::RHIBufferDesc iboDesc;
    iboDesc.size = sizeof(quadIndices);
    iboDesc.stride = sizeof(uint32_t);
    iboDesc.memoryUsage = RHI::MemoryUsage::CPU_To_GPU;
    iboDesc.initialData = quadIndices;
    m_QuadIndexBuffer = device.CreateBuffer(iboDesc);
    if (!m_QuadVertexBuffer || !m_QuadIndexBuffer) {
        Log::Error("[GPU Particle] failed to create billboard geometry");
        Shutdown();
        return false;
    }

    m_CommandList = device.CreateCommandList(RHI::CommandListType::Direct);
    if (!m_CommandList) {
        Log::Error("[GPU Particle] failed to create command list");
        Shutdown();
        return false;
    }

    m_ElapsedTime = 0.0f;
    m_SpawnAccumulator = 0.0f;
    m_ActiveCount = 0;
    m_Initialized = true;
    Log::Info("[GPU Particle] Initialized via RHI ({} particles)",
              m_Config.maxParticles);
    return true;
}

void GPUParticleSystem::Shutdown() {
    ClearDepthCollision();
    m_CommandList.reset();
    m_RenderPSO.reset();
    m_ComputePSO.reset();
    m_QuadIndexBuffer.reset();
    m_QuadVertexBuffer.reset();
    m_ParticleBuffer.reset();
    m_Device = nullptr;
    m_Initialized = false;
    m_ActiveCount = 0;
    m_SpawnAccumulator = 0.0f;
    m_ElapsedTime = 0.0f;
}

GPUParticle* GPUParticleSystem::GetParticleData() {
    if (!m_ParticleBuffer) return nullptr;
    return static_cast<GPUParticle*>(m_ParticleBuffer->GetMappedPtr());
}

const GPUParticle* GPUParticleSystem::GetParticleData() const {
    if (!m_ParticleBuffer) return nullptr;
    return static_cast<const GPUParticle*>(m_ParticleBuffer->GetMappedPtr());
}

void GPUParticleSystem::Spawn(uint32_t count) {
    if (!m_Initialized || !m_ParticleBuffer) return;
    GPUParticle* data = GetParticleData();
    if (!data) return;

    uint32_t emitted = 0;
    uint32_t alive = 0;
    for (uint32_t i = 0; i < m_Config.maxParticles; ++i) {
        if (data[i].alive != 0) {
            ++alive;
            continue;
        }
        if (emitted >= count) continue;

        const float theta = Rnd01() * 6.2831853f;
        const float phi = Rnd01() * 1.5707963f;
        const float speed = 3.0f + Rnd01() * 3.0f;

        data[i].position[0] =
            (Rnd01() - 0.5f) * m_Config.spawnArea.x;
        data[i].position[1] = Rnd01() * m_Config.spawnArea.y;
        data[i].position[2] =
            (Rnd01() - 0.5f) * m_Config.spawnArea.z;
        data[i].position[3] = 0.0f;

        data[i].velocity[0] =
            std::sin(theta) * std::cos(phi) * speed + m_Config.initialVelocity.x;
        data[i].velocity[1] =
            std::sin(phi) * speed + m_Config.initialVelocity.y;
        data[i].velocity[2] =
            std::cos(theta) * std::cos(phi) * speed + m_Config.initialVelocity.z;
        data[i].velocity[3] = 0.0f;

        data[i].color[0] = 1.0f;
        data[i].color[1] = 0.5f + Rnd01() * 0.5f;
        data[i].color[2] = 0.2f;
        data[i].color[3] = 1.0f;
        data[i].size = m_Config.particleSize;
        data[i].lifetime = m_Config.lifetime;
        data[i].age = 0.0f;
        data[i].alive = 1u;
        ++emitted;
        ++alive;
    }
    m_ActiveCount = alive;
}

void GPUParticleSystem::Update(float32 dt) {
    if (!m_Initialized || !m_ComputePSO || !m_CommandList ||
        !m_ParticleBuffer)
        return;

    m_ElapsedTime += dt;
    m_SpawnAccumulator += m_Config.spawnRate * dt;
    if (m_SpawnAccumulator >= 1.0f) {
        const uint32_t n = static_cast<uint32_t>(m_SpawnAccumulator);
        m_SpawnAccumulator -= static_cast<float>(n);
        if (n > 0) Spawn(n);
    }

    m_CommandList->Begin();
    m_CommandList->SetPipelineState(m_ComputePSO.get());
    m_CommandList->SetUnorderedAccess(0, m_ParticleBuffer.get());
    m_CommandList->SetComputeFloat("u_DeltaTime", dt);
    m_CommandList->SetComputeFloat("u_Gravity", m_Config.gravity.y);
    m_CommandList->SetComputeFloat("u_Bounce", m_Config.bounce);
    m_CommandList->SetComputeInt(
        "u_MaxParticles", static_cast<int32_t>(m_Config.maxParticles));
    const bool collide = m_DepthCollisionEnabled && m_DepthTexture != nullptr;
    m_CommandList->SetComputeInt("u_DepthCollisionEnabled", collide ? 1 : 0);
    if (collide) {
        m_CommandList->SetShaderResource(0, 1, m_DepthTexture);
        m_CommandList->SetComputeMat4("u_ViewProj", m_DepthViewProj.Data());
        m_CommandList->SetComputeFloat("u_DepthBias", m_DepthBias);
    }
    const uint32_t groups =
        (m_Config.maxParticles + kParticleWorkgroupSize - 1u) /
        kParticleWorkgroupSize;
    m_CommandList->Dispatch(groups, 1, 1);
    m_CommandList->End();
    m_CommandList->Submit();
}

void GPUParticleSystem::SetDepthCollision(RHI::IRHITexture* depthTexture,
                                           const Mat4& viewProj,
                                           bool enabled, float bias) {
    m_DepthTexture = depthTexture;
    m_DepthViewProj = viewProj;
    m_DepthCollisionEnabled = enabled && depthTexture != nullptr;
    if (std::isfinite(bias) && bias >= 0.0f) m_DepthBias = bias;
}

void GPUParticleSystem::ClearDepthCollision() {
    m_DepthTexture = nullptr;
    m_DepthViewProj = Mat4{};
    m_DepthCollisionEnabled = false;
}

void GPUParticleSystem::Render(const Mat4& viewProj) {
    if (!m_Initialized || !m_RenderPSO || !m_CommandList ||
        !m_ParticleBuffer || !m_QuadVertexBuffer || !m_QuadIndexBuffer ||
        m_ActiveCount == 0)
        return;

    m_CommandList->Begin();
    m_CommandList->SetPipelineState(m_RenderPSO.get());
    m_CommandList->SetVertexBuffer(0, m_QuadVertexBuffer.get(), 16u, 0);
    m_CommandList->SetIndexBuffer(m_QuadIndexBuffer.get(), 0);
    // RHI graphics storage binding: the GL46 backend binds the buffer at the
    // declared binding slot (0) for the particle vertex shader.
    m_CommandList->SetGraphicsStorageBuffer(0, m_ParticleBuffer.get());
    m_CommandList->SetGraphicsMat4("u_ViewProj", viewProj.Data());
    m_CommandList->DrawIndexedInstanced(kParticleQuadIndexCount,
                                        m_ActiveCount, 0, 0, 0);
    m_CommandList->End();
    m_CommandList->Submit();
}

} // namespace Engine
