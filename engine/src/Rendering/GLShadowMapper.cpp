#include "Engine/Rendering/GLShadowMapper.h"

#include <glad/gl.h>

namespace Engine {
namespace Rendering {

bool GLShadowMapper::Initialize(RHI::IRHIDevice& /*device*/,
                                const ShadowMapperConfig& config) {
    // Direct-GL path: the IRHIDevice is not used; resources come from the
    // shared GladGLContext supplied at construction.
    return InitializeGL(config);
}

bool GLShadowMapper::InitializeGL(const ShadowMapperConfig& config) {
    Shutdown();
    m_Config = config;
    m_LightDir = config.lightDir;
    m_LightPos = config.lightPos;
    m_Math.SetShadowMapSize(config.shadowMapSize);
    m_Math.SetCascadeCount(config.numCascades);
    m_Math.SetSplitLambda(config.cascadeSplitLambda);
    m_Math.SetBias(config.shadowBias);
    m_Math.SetLight(m_LightDir, m_LightPos);

    const uint32_t size = config.shadowMapSize;
    m_GL.GenTextures(1, &m_DepthTex);
    m_GL.BindTexture(GL_TEXTURE_2D, m_DepthTex);
    m_GL.TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                    GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_GL.BindTexture(GL_TEXTURE_2D, 0);

    m_GL.GenFramebuffers(1, &m_Fbo);
    m_GL.BindFramebuffer(GL_FRAMEBUFFER, m_Fbo);
    m_GL.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                              GL_TEXTURE_2D, m_DepthTex, 0);
    m_GL.DrawBuffer(GL_NONE);
    m_GL.ReadBuffer(GL_NONE);
    const bool complete =
        m_GL.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    m_GL.BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!complete) {
        Shutdown();
        return false;
    }
    return true;
}

void GLShadowMapper::Shutdown() {
    if (m_Fbo != 0) {
        m_GL.DeleteFramebuffers(1, &m_Fbo);
        m_Fbo = 0;
    }
    if (m_DepthTex != 0) {
        m_GL.DeleteTextures(1, &m_DepthTex);
        m_DepthTex = 0;
    }
}

void GLShadowMapper::UpdateForFrame(const Mat4& view, const Mat4& proj,
                                    const Vec3& cameraPos, float nearPlane,
                                    float farPlane) {
    m_View = view;
    m_Proj = proj;
    m_Near = nearPlane;
    m_Far = farPlane;
    m_HaveCamera = true;
    m_Math.SetCamera(view, proj, nearPlane, farPlane);
    m_Math.SetLight(m_LightDir, m_LightPos);
    m_Math.CalculateCascades(cameraPos);
}

void GLShadowMapper::Prepare(const Mat4& /*viewProj*/,
                             const Vec3& cameraPos, const Scene* /*scene*/) {
    if (!m_HaveCamera) return;
    UpdateForFrame(m_View, m_Proj, cameraPos, m_Near, m_Far);
}

} // namespace Rendering
} // namespace Engine
