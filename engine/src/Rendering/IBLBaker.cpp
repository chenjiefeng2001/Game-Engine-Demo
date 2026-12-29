#include "Engine/Rendering/IBLBaker.h"
#include "Engine/Core/IRenderContext.h"

// GLFW must not pull in legacy GL headers: glad/gl.h refuses a second API
// include. OpenGLGraphicsFactory.h supplies the GladGLContext used below.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/RenderResources/Texture.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "stb_image.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

Engine::Logger s_Log("IBLBaker");

constexpr GLenum kCubeFaces[6] = {
    GL_TEXTURE_CUBE_MAP_POSITIVE_X, GL_TEXTURE_CUBE_MAP_NEGATIVE_X,
    GL_TEXTURE_CUBE_MAP_POSITIVE_Y, GL_TEXTURE_CUBE_MAP_NEGATIVE_Y,
    GL_TEXTURE_CUBE_MAP_POSITIVE_Z, GL_TEXTURE_CUBE_MAP_NEGATIVE_Z,
};

bool HasGLEntryPoints(const GladGLContext& gl) {
    return gl.GenTextures && gl.TexImage2D && gl.GenFramebuffers &&
           gl.FramebufferTexture2D && gl.CheckFramebufferStatus &&
           gl.GenVertexArrays && gl.DrawArrays && gl.BindTextureUnit;
}

GLuint CreateCubeMap(GladGLContext& gl, uint32_t baseSize,
                     uint32_t mipLevels) {
    GLuint id = 0;
    gl.GenTextures(1, &id);
    if (id == 0) return 0;
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_CUBE_MAP, id);
    for (uint32_t mip = 0; mip < mipLevels; ++mip) {
        const uint32_t size = std::max<uint32_t>(1, baseSize >> mip);
        for (GLenum face : kCubeFaces) {
            gl.TexImage2D(face, static_cast<GLint>(mip), GL_RGB16F,
                          static_cast<GLsizei>(size),
                          static_cast<GLsizei>(size), 0, GL_RGB, GL_FLOAT,
                          nullptr);
        }
    }
    gl.TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER,
                     mipLevels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    if (mipLevels > 1)
        gl.TexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL,
                         static_cast<GLint>(mipLevels - 1));
    gl.BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    return id;
}

GLuint CreateLutTexture(GladGLContext& gl, uint32_t size) {
    GLuint id = 0;
    gl.GenTextures(1, &id);
    if (id == 0) return 0;
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D, id);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, static_cast<GLsizei>(size),
                  static_cast<GLsizei>(size), 0, GL_RG, GL_FLOAT, nullptr);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.BindTexture(GL_TEXTURE_2D, 0);
    return id;
}

void BindFace(GladGLContext& gl, GLuint framebuffer, GLuint cube,
              int face, int mip, uint32_t size) {
    gl.BindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            kCubeFaces[face], cube, mip);
    GLenum drawBuffer = GL_COLOR_ATTACHMENT0;
    gl.DrawBuffers(1, &drawBuffer);
    gl.Viewport(0, 0, static_cast<GLsizei>(size),
                static_cast<GLsizei>(size));
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT);
}

struct SavedGLState {
    GLint framebuffer = 0;
    GLint viewport[4] = {0, 0, 0, 0};
    GLboolean depthTest = GL_FALSE;
    GLboolean cullFace = GL_FALSE;
    GLboolean blend = GL_FALSE;
    GLboolean scissor = GL_FALSE;
    GLint packAlignment = 4;
    GLint unpackAlignment = 4;

    void Capture(GladGLContext& gl) {
        gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
        gl.GetIntegerv(GL_VIEWPORT, viewport);
        depthTest = gl.IsEnabled(GL_DEPTH_TEST);
        cullFace = gl.IsEnabled(GL_CULL_FACE);
        blend = gl.IsEnabled(GL_BLEND);
        scissor = gl.IsEnabled(GL_SCISSOR_TEST);
        gl.GetIntegerv(GL_PACK_ALIGNMENT, &packAlignment);
        gl.GetIntegerv(GL_UNPACK_ALIGNMENT, &unpackAlignment);
        gl.Disable(GL_DEPTH_TEST);
        gl.Disable(GL_CULL_FACE);
        gl.Disable(GL_BLEND);
        gl.Disable(GL_SCISSOR_TEST);
        gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
        gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    }

    void Restore(GladGLContext& gl) const {
        gl.BindFramebuffer(GL_FRAMEBUFFER,
                           static_cast<GLuint>(framebuffer));
        gl.Viewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        gl.PixelStorei(GL_PACK_ALIGNMENT, packAlignment);
        gl.PixelStorei(GL_UNPACK_ALIGNMENT, unpackAlignment);
        if (depthTest) gl.Enable(GL_DEPTH_TEST); else gl.Disable(GL_DEPTH_TEST);
        if (cullFace) gl.Enable(GL_CULL_FACE); else gl.Disable(GL_CULL_FACE);
        if (blend) gl.Enable(GL_BLEND); else gl.Disable(GL_BLEND);
        if (scissor) gl.Enable(GL_SCISSOR_TEST); else gl.Disable(GL_SCISSOR_TEST);
    }
};

} // namespace

namespace Engine {
namespace Rendering {

namespace {

/// Owning wrapper around a baked GL texture (cube map or 2D LUT). It exposes
/// the generic Texture::Bind(slot) contract to the renderer without leaking
/// the raw GL id into MeshRenderer.
class IBLTexture final : public Texture {
public:
    IBLTexture(const std::string& path, GladGLContext& gl, GLuint id,
               uint32_t width, uint32_t height)
        : Texture(path), m_GL(gl), m_Id(id), m_Width(width), m_Height(height) {
        SetState(ResourceState::Loaded);
    }

    ~IBLTexture() override {
        if (m_Id != 0 && glfwGetCurrentContext()) {
            m_GL.DeleteTextures(1, &m_Id);
        }
    }

    void Bind(uint32_t slot = 0) const override {
        m_GL.BindTextureUnit(slot, m_Id);
    }
    uint32_t GetWidth() const override { return m_Width; }
    uint32_t GetHeight() const override { return m_Height; }
    GLuint NativeHandle() const { return m_Id; }

private:
    GladGLContext& m_GL;
    GLuint m_Id = 0;
    uint32_t m_Width = 0;
    uint32_t m_Height = 0;
};

} // namespace

IBLBaker::IBLBaker() = default;

IBLBaker::~IBLBaker() {
    ReleaseGlObjects();
}

bool IBLBaker::Initialize(IGraphicsFactory& factory,
                          const std::string& hdrPath,
                          const IBLBakerConfig& config) {
    ReleaseGlObjects();
    m_Result = {};
    m_Factory = &factory;
    m_Config = config;

    auto* glFactory = dynamic_cast<OpenGLGraphicsFactory*>(&factory);
    if (glFactory == nullptr) {
        s_Log.Error("IBLBaker: only the OpenGL backend can bake IBL");
        return false;
    }
    if (!glfwGetCurrentContext()) {
        s_Log.Error("IBLBaker: no current OpenGL context");
        return false;
    }
    GladGLContext& gl = glFactory->GetGLContext();
    if (!HasGLEntryPoints(gl)) {
        s_Log.Error("IBLBaker: GL entry points are not loaded");
        return false;
    }
    m_GL = &gl;

    if (!EnsureShaders()) {
        ReleaseGlObjects();
        return false;
    }

    gl.GenFramebuffers(1, &m_Framebuffer);
    gl.GenVertexArrays(1, &m_QuadVao);
    if (m_Framebuffer == 0 || m_QuadVao == 0) {
        s_Log.Error("IBLBaker: failed to create bake framebuffer/VAO");
        ReleaseGlObjects();
        return false;
    }

    stbi_set_flip_vertically_on_load(true);
    int width = 0;
    int height = 0;
    int components = 0;
    float* pixels = stbi_loadf(hdrPath.c_str(), &width, &height, &components, 3);
    if (pixels == nullptr || width <= 0 || height <= 0) {
        s_Log.Error("IBLBaker: failed to load HDR '{}' ({})", hdrPath,
                    stbi_failure_reason());
        if (pixels) stbi_image_free(pixels);
        ReleaseGlObjects();
        return false;
    }

    const uint32_t equirectWidth = static_cast<uint32_t>(width);
    const uint32_t equirectHeight = static_cast<uint32_t>(height);
    gl.GenTextures(1, &m_EquirectTexture);
    if (m_EquirectTexture == 0) {
        stbi_image_free(pixels);
        ReleaseGlObjects();
        return false;
    }
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D, m_EquirectTexture);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGB16F,
                  static_cast<GLsizei>(equirectWidth),
                  static_cast<GLsizei>(equirectHeight), 0, GL_RGB, GL_FLOAT,
                  pixels);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.BindTexture(GL_TEXTURE_2D, 0);
    stbi_image_free(pixels);

    // Match the cubemap texel budget to the equirect source instead of
    // upscaling: an equirect is 4 faces wide, so face size is width / 4.
    m_EnvSize = std::clamp<uint32_t>(equirectWidth / 4, 16, 2048);
    m_EnvMipLevels = 1;
    while ((m_EnvSize >> m_EnvMipLevels) > 0) ++m_EnvMipLevels;

    if (!CreateEnvironmentCube()) {
        ReleaseGlObjects();
        return false;
    }

    s_Log.Info("IBLBaker: ready ({}x{} HDR -> {}px cubemap)",
               equirectWidth, equirectHeight, m_EnvSize);
    return true;
}

bool IBLBaker::EnsureShaders() {
    if (!m_Factory) return false;
    auto load = [&](const char* fragment, std::shared_ptr<Shader>& out) {
        out = m_Factory->CreateShader("assets/shaders/ibl_fullscreen.vert",
                                      fragment);
        if (!out || out->IsFailed() || !out->IsLoaded()) {
            s_Log.Error("IBLBaker: shader '{}' failed to build", fragment);
            out.reset();
            return false;
        }
        return true;
    };
    return load("assets/shaders/ibl_equirect_to_cube.frag", m_EquirectShader) &&
           load("assets/shaders/ibl_irradiance.frag", m_IrradianceShader) &&
           load("assets/shaders/ibl_prefilter.frag", m_PrefilterShader) &&
           load("assets/shaders/ibl_brdf_lut.frag", m_BRDFShader);
}

bool IBLBaker::CreateEnvironmentCube() {
    if (!m_GL) return false;
    GladGLContext& gl = *m_GL;
    m_EnvironmentCube = CreateCubeMap(gl, m_EnvSize, 1);
    if (m_EnvironmentCube == 0) return false;

    SavedGLState saved;
    saved.Capture(gl);
    gl.BindVertexArray(m_QuadVao);

    m_EquirectShader->Bind();
    m_EquirectShader->SetInt("u_Equirect", 0);
    gl.BindTextureUnit(0, m_EquirectTexture);

    gl.BindFramebuffer(GL_FRAMEBUFFER, m_Framebuffer);
    for (int face = 0; face < 6; ++face) {
        BindFace(gl, m_Framebuffer, m_EnvironmentCube, face, 0, m_EnvSize);
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) !=
            GL_FRAMEBUFFER_COMPLETE) {
            s_Log.Error("IBLBaker: environment FBO incomplete on face {}",
                        face);
            m_EquirectShader->Unbind();
            saved.Restore(gl);
            return false;
        }
        m_EquirectShader->SetInt("u_Face", face);
        if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) {
            m_EquirectShader->Unbind();
            saved.Restore(gl);
            return false;
        }
        gl.DrawArrays(GL_TRIANGLES, 0, 3);
    }
    m_EquirectShader->Unbind();

    gl.BindTextureUnit(0, 0);
    gl.BindTexture(GL_TEXTURE_CUBE_MAP, m_EnvironmentCube);
    gl.GenerateMipmap(GL_TEXTURE_CUBE_MAP);
    gl.BindTexture(GL_TEXTURE_CUBE_MAP, 0);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.BindVertexArray(0);

    const GLenum error = gl.GetError();
    saved.Restore(gl);
    if (error != GL_NO_ERROR) {
        s_Log.Error("IBLBaker: GL error {:#x} while converting HDR", error);
        return false;
    }
    return true;
}

bool IBLBaker::ComputeIrradianceMap() {
    if (!IsInitialized() || !m_IrradianceShader) return false;
    GladGLContext& gl = *m_GL;

    const uint32_t size = std::max<uint32_t>(1, m_Config.irradianceMapSize);
    GLuint cube = CreateCubeMap(gl, size, 1);
    if (cube == 0) return false;

    SavedGLState saved;
    saved.Capture(gl);
    gl.BindVertexArray(m_QuadVao);

    m_IrradianceShader->Bind();
    m_IrradianceShader->SetInt("u_EnvironmentMap", 0);
    m_IrradianceShader->SetInt("u_SampleCount",
                               static_cast<int>(std::max<uint32_t>(
                                   1, m_Config.sampleCount)));
    gl.BindTextureUnit(0, m_EnvironmentCube);

    bool ok = true;
    for (int face = 0; face < 6; ++face) {
        BindFace(gl, m_Framebuffer, cube, face, 0, size);
        if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) !=
            GL_FRAMEBUFFER_COMPLETE) {
            ok = false;
            break;
        }
        m_IrradianceShader->SetInt("u_Face", face);
        if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) {
            ok = false;
            break;
        }
        gl.DrawArrays(GL_TRIANGLES, 0, 3);
    }
    m_IrradianceShader->Unbind();
    gl.BindTextureUnit(0, 0);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.BindVertexArray(0);
    saved.Restore(gl);

    if (!ok) {
        gl.DeleteTextures(1, &cube);
        return false;
    }
    m_Result.irradianceMap = std::make_shared<IBLTexture>(
        "<ibl>/irradiance", gl, cube, size, size);
    s_Log.Info("IBLBaker: irradiance {}x{} baked", size, size);
    return true;
}

bool IBLBaker::ComputePrefilteredMap() {
    if (!IsInitialized() || !m_PrefilterShader) return false;
    GladGLContext& gl = *m_GL;

    const uint32_t size = std::max<uint32_t>(1, m_Config.prefilteredMapSize);
    uint32_t mips = std::max<uint32_t>(1, m_Config.prefilterMipLevels);
    while (mips > 1 && (size >> (mips - 1)) == 0) --mips;

    GLuint cube = CreateCubeMap(gl, size, mips);
    if (cube == 0) return false;

    SavedGLState saved;
    saved.Capture(gl);
    gl.BindVertexArray(m_QuadVao);

    m_PrefilterShader->Bind();
    m_PrefilterShader->SetInt("u_EnvironmentMap", 0);
    m_PrefilterShader->SetInt("u_SampleCount",
                              static_cast<int>(std::max<uint32_t>(
                                  1, m_Config.sampleCount)));
    m_PrefilterShader->SetFloat("u_EnvSize",
                                static_cast<float>(m_EnvSize));
    // The source cubemap is sampled with textureLod, so the mip chain must be
    // available and filtered.
    gl.BindTextureUnit(0, m_EnvironmentCube);

    bool ok = true;
    for (uint32_t mip = 0; mip < mips && ok; ++mip) {
        const uint32_t mipSize = std::max<uint32_t>(1, size >> mip);
        const float roughness =
            mips > 1 ? static_cast<float>(mip) / static_cast<float>(mips - 1)
                     : 0.0f;
        m_PrefilterShader->SetFloat("u_Roughness", roughness);
        for (int face = 0; face < 6; ++face) {
            BindFace(gl, m_Framebuffer, cube, face, static_cast<int>(mip),
                     mipSize);
            if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) !=
                GL_FRAMEBUFFER_COMPLETE) {
                ok = false;
                break;
            }
            m_PrefilterShader->SetInt("u_Face", face);
            if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) {
                ok = false;
                break;
            }
            gl.DrawArrays(GL_TRIANGLES, 0, 3);
        }
    }
    m_PrefilterShader->Unbind();
    gl.BindTextureUnit(0, 0);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.BindVertexArray(0);
    saved.Restore(gl);

    if (!ok) {
        gl.DeleteTextures(1, &cube);
        return false;
    }
    m_Result.prefilteredMap = std::make_shared<IBLTexture>(
        "<ibl>/prefilter", gl, cube, size, size);
    s_Log.Info("IBLBaker: prefilter {}x{} ({} mips) baked", size, size, mips);
    return true;
}

bool IBLBaker::ComputeBRDFLUT() {
    if (!m_GL || !m_BRDFShader) return false;
    GladGLContext& gl = *m_GL;

    const uint32_t size = std::max<uint32_t>(1, m_Config.brdfLUTSize);
    GLuint lut = CreateLutTexture(gl, size);
    if (lut == 0) return false;

    SavedGLState saved;
    saved.Capture(gl);
    gl.BindVertexArray(m_QuadVao);

    m_BRDFShader->Bind();
    m_BRDFShader->SetInt("u_SampleCount",
                         static_cast<int>(std::max<uint32_t>(
                             1, m_Config.sampleCount)));
    gl.BindFramebuffer(GL_FRAMEBUFFER, m_Framebuffer);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_TEXTURE_2D, lut, 0);
    GLenum drawBuffer = GL_COLOR_ATTACHMENT0;
    gl.DrawBuffers(1, &drawBuffer);
    gl.Viewport(0, 0, static_cast<GLsizei>(size), static_cast<GLsizei>(size));
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT);
    bool complete =
        gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (complete) {
        if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) {
            complete = false;
        } else {
            gl.DrawArrays(GL_TRIANGLES, 0, 3);
        }
    }
    m_BRDFShader->Unbind();
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gl.BindVertexArray(0);
    saved.Restore(gl);

    if (!complete) {
        gl.DeleteTextures(1, &lut);
        return false;
    }
    m_Result.brdfLUT = std::make_shared<IBLTexture>(
        "<ibl>/brdf", gl, lut, size, size);
    s_Log.Info("IBLBaker: BRDF LUT {}x{} baked", size, size);
    return true;
}

bool IBLBaker::ComputeAll() {
    m_Result.irradianceMap.reset();
    m_Result.prefilteredMap.reset();
    m_Result.brdfLUT.reset();
    if (!IsInitialized()) return false;
    if (!ComputeIrradianceMap()) return false;
    if (!ComputePrefilteredMap()) return false;
    if (!ComputeBRDFLUT()) return false;
    m_Result.sourcePath = "<ibl>";
    return m_Result.IsValid();
}

bool IBLBaker::ReadIrradianceAverageForTesting(float& outR, float& outG,
                                               float& outB) const {
    outR = outG = outB = 0.0f;
    if (m_GL == nullptr || !m_Result.IsValid()) return false;
    const auto* tex =
        dynamic_cast<const IBLTexture*>(m_Result.irradianceMap.get());
    if (tex == nullptr) return false;
    if (!glfwGetCurrentContext()) return false;

    GladGLContext& gl = *m_GL;
    const uint32_t size = std::max<uint32_t>(1, m_Config.irradianceMapSize);
    std::vector<float> pixels(static_cast<size_t>(size) * size * 3, 0.0f);
    GLint previous = 0;
    gl.GetIntegerv(GL_TEXTURE_BINDING_CUBE_MAP, &previous);
    gl.BindTexture(GL_TEXTURE_CUBE_MAP, tex->NativeHandle());
    gl.GetTexImage(GL_TEXTURE_CUBE_MAP_POSITIVE_X, 0, GL_RGB, GL_FLOAT,
                   pixels.data());
    gl.BindTexture(GL_TEXTURE_CUBE_MAP, static_cast<GLuint>(previous));
    const GLenum error = gl.GetError();
    if (error != GL_NO_ERROR) return false;

    double sum[3] = {0.0, 0.0, 0.0};
    const size_t texels = static_cast<size_t>(size) * size;
    for (size_t i = 0; i < texels; ++i) {
        sum[0] += pixels[i * 3 + 0];
        sum[1] += pixels[i * 3 + 1];
        sum[2] += pixels[i * 3 + 2];
    }
    outR = static_cast<float>(sum[0] / static_cast<double>(texels));
    outG = static_cast<float>(sum[1] / static_cast<double>(texels));
    outB = static_cast<float>(sum[2] / static_cast<double>(texels));
    return true;
}

bool IBLBaker::Reset() {
    m_Result = {};
    ReleaseGlObjects();
    return true;
}

void IBLBaker::ReleaseGlObjects() {
    m_EquirectShader.reset();
    m_IrradianceShader.reset();
    m_PrefilterShader.reset();
    m_BRDFShader.reset();

    if (m_GL == nullptr || !glfwGetCurrentContext()) {
        m_Framebuffer = 0;
        m_QuadVao = 0;
        m_EquirectTexture = 0;
        m_EnvironmentCube = 0;
        m_GL = nullptr;
        return;
    }
    GladGLContext& gl = *m_GL;
    if (m_EquirectTexture) gl.DeleteTextures(1, &m_EquirectTexture);
    if (m_EnvironmentCube) gl.DeleteTextures(1, &m_EnvironmentCube);
    if (m_Framebuffer) gl.DeleteFramebuffers(1, &m_Framebuffer);
    if (m_QuadVao) gl.DeleteVertexArrays(1, &m_QuadVao);
    m_Framebuffer = 0;
    m_QuadVao = 0;
    m_EquirectTexture = 0;
    m_EnvironmentCube = 0;
    m_EnvSize = 0;
    m_EnvMipLevels = 0;
    m_GL = nullptr;
}

} // namespace Rendering
} // namespace Engine
