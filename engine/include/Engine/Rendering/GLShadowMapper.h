#pragma once

#include "Engine/Rendering/CSMShadowMapper.h"
#include "Engine/Rendering/ShadowMapper.h"

#include <cstdint>

struct GladGLContext;

namespace Engine {
namespace Rendering {

/// Direct-GL ShadowMapper: CSM math (CSMShadowMapper) plus a GL depth
/// texture + FBO created through the shared GladGLContext. The interface's
/// IRHIDevice parameter is unused (the production editor path is GL via
/// IGraphicsFactory); InitializeGL is the entry point Application calls.
class GLShadowMapper final : public ShadowMapper {
public:
    explicit GLShadowMapper(GladGLContext& gl) : m_GL(gl) {}
    ~GLShadowMapper() override { Shutdown(); }

    GLShadowMapper(const GLShadowMapper&) = delete;
    GLShadowMapper& operator=(const GLShadowMapper&) = delete;

    bool Initialize(RHI::IRHIDevice& device,
                    const ShadowMapperConfig& config) override;
    bool InitializeGL(const ShadowMapperConfig& config);
    void Shutdown() override;
    bool IsValid() const override { return m_Fbo != 0 && m_DepthTex != 0; }

    void Prepare(const Mat4& viewProj, const Vec3& cameraPos,
                 const Scene* scene) override;
    void RegisterPasses(RenderGraph& graph) override {}

    const CSMUBOData& GetCSMData() const override {
        return m_Math.GetCSMData();
    }
    RHI::IRHITexture* GetShadowTexture() const override { return nullptr; }
    uint32_t GetGLTextureName() const override { return m_DepthTex; }
    uint32_t GetCascadeCount() const override { return m_CascadeLayers; }
    bool BindCascadeLayer(uint32_t cascadeIndex) override;
    const ShadowMapperConfig& GetConfig() const override { return m_Config; }

    void SetLightPosition(const Vec3& pos) override {
        m_LightPos = pos;
        m_Math.SetLight(m_LightDir, m_LightPos);
    }
    void SetLightDirection(const Vec3& dir) override {
        m_LightDir = dir;
        m_Math.SetLight(m_LightDir, m_LightPos);
    }
    void SetLightDistance(float dist) override { m_Config.lightDistance = dist; }
    void SetBias(float bias) override {
        m_Config.shadowBias = bias;
        m_Math.SetBias(bias);
    }

    /// Per-frame cascade fit from explicit camera matrices (the interface
    /// Prepare() only receives viewProj, which cannot recover the splits).
    void UpdateForFrame(const Mat4& view, const Mat4& proj,
                        const Vec3& cameraPos, float nearPlane, float farPlane);

    uint32_t GetFbo() const { return m_Fbo; }
    uint32_t GetMapSize() const { return m_Config.shadowMapSize; }

private:
    GladGLContext& m_GL;
    CSMShadowMapper m_Math;
    ShadowMapperConfig m_Config;
    Vec3 m_LightDir = {0.577f, -0.577f, 0.577f};
    Vec3 m_LightPos = {20.0f, 30.0f, 20.0f};
    Mat4 m_View;
    Mat4 m_Proj;
    float m_Near = 0.1f;
    float m_Far = 100.0f;
    bool m_HaveCamera = false;
    uint32_t m_Fbo = 0;
    uint32_t m_DepthTex = 0;
    uint32_t m_CascadeLayers = 1;
};

} // namespace Rendering
} // namespace Engine
