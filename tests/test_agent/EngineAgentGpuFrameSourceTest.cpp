// GPU multi-target FBO -> AgentFrameSource readback adapter proof (AI-6.4).
//
// Uses a real hidden OpenGL 4.6 context, a real MRT FBO (RGBA8 color +
// R32I entity id + depth renderbuffer) drawn with a real fragment shader
// writing both color attachments and gl_FragDepth, then verifies the adapter
// readback, row flip, reverse-Z/standard/raw depth handling, ROI/downsample
// observation, production OpenGLFramebuffer binding, and fail-closed paths.

#include <gtest/gtest.h>

#include <glad/gl.h>

#include "Engine/OpenGL/OpenGLFramebuffer.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "Engine/Platform/GlfwLifetime.h"
#include "engine_agent/AgentGpuFboSource.h"

#include <cstdint>
#include <memory>

namespace {

using engine_agent::AgentFrameChannel;
using engine_agent::AgentFrameChannelView;
using engine_agent::AgentFrameObservation;
using engine_agent::AgentFrameObserver;
using engine_agent::AgentGpuDepthMode;
using engine_agent::AgentGpuFboBinding;
using engine_agent::AgentGpuFboFrameSource;
using engine_agent::FindAgentFrameChannel;
using engine_agent::ReadAgentFrameColorPixel;
using engine_agent::ReadAgentFrameDepthPixel;
using engine_agent::ReadAgentFrameObjectIdPixel;

struct GpuContextGuard {
    std::unique_ptr<Engine::OpenGLGraphicsFactory> factory;
    bool available = false;

    GpuContextGuard() {
        if (!Engine::RegisterGlfwOwnerThread()) return;
        factory = std::make_unique<Engine::OpenGLGraphicsFactory>(true);
        if (!factory->InitializePersistentHiddenContext(64, 64)) return;
        if (!factory->MakePersistentContextCurrent()) return;
        available = true;
    }

    ~GpuContextGuard() {
        if (factory) {
            factory->UncurrentPersistentContext();
            factory.reset();
        }
    }

    GladGLContext& gl() { return factory->GetGLContext(); }
};

GLuint CompileStage(GladGLContext& gl, GLenum type, const char* source) {
    GLuint shader = gl.CreateShader(type);
    if (shader == 0) return 0;
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    GLint compiled = 0;
    gl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

void ExpectPixel(const AgentFrameObservation& observation, uint32_t x,
                 uint32_t y, const uint8_t expectedColor[4],
                 uint32_t expectedId, float expectedDepth) {
    const AgentFrameChannelView* colorView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::ColorRgba8, &colorView));
    uint8_t rgba[4] = {};
    ASSERT_TRUE(ReadAgentFrameColorPixel(*colorView, x, y, rgba));
    EXPECT_EQ(rgba[0], expectedColor[0]);
    EXPECT_EQ(rgba[1], expectedColor[1]);
    EXPECT_EQ(rgba[2], expectedColor[2]);
    EXPECT_EQ(rgba[3], expectedColor[3]);

    const AgentFrameChannelView* idView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::ObjectId, &idView));
    uint32_t objectId = 0;
    ASSERT_TRUE(ReadAgentFrameObjectIdPixel(*idView, x, y, objectId));
    EXPECT_EQ(objectId, expectedId);

    const AgentFrameChannelView* depthView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        observation, AgentFrameChannel::LinearDepth, &depthView));
    float depth = 0.0f;
    ASSERT_TRUE(ReadAgentFrameDepthPixel(*depthView, x, y, depth));
    EXPECT_NEAR(depth, expectedDepth, 1e-4f);
}

TEST(EngineAgentGpuFboSource,
     ReadsRealMrtFboWithRowFlipLinearDepthAndFailClosed) {
    GpuContextGuard gpu;
    if (!gpu.available) {
        GTEST_SKIP() << "OpenGL hidden context unavailable; GPU test skipped";
    }
    GladGLContext& gl = gpu.gl();

    constexpr uint32_t W = 8;
    constexpr uint32_t H = 6;
    GLuint fbo = 0;
    GLuint colorTex = 0;
    GLuint idTex = 0;
    GLuint depthRb = 0;
    gl.GenTextures(1, &colorTex);
    gl.BindTexture(GL_TEXTURE_2D, colorTex);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, nullptr);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.GenTextures(1, &idTex);
    gl.BindTexture(GL_TEXTURE_2D, idTex);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_R32I, W, H, 0, GL_RED_INTEGER, GL_INT,
                  nullptr);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_TEXTURE_2D, colorTex, 0);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1,
                            GL_TEXTURE_2D, idTex, 0);
    gl.GenRenderbuffers(1, &depthRb);
    gl.BindRenderbuffer(GL_RENDERBUFFER, depthRb);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, W, H);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                               GL_RENDERBUFFER, depthRb);
    const GLenum drawBuffers[2] = {GL_COLOR_ATTACHMENT0,
                                   GL_COLOR_ATTACHMENT1};
    gl.DrawBuffers(2, drawBuffers);
    ASSERT_EQ(gl.CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));

    const char* vertexSource =
        "#version 330 core\n"
        "layout(location = 0) in vec2 aPos;\n"
        "void main() { gl_Position = vec4(aPos, 0.0, 1.0); }\n";
    const char* fragmentSource =
        "#version 330 core\n"
        "layout(location = 0) out vec4 oColor;\n"
        "layout(location = 1) out int oId;\n"
        "uniform vec4 uColor;\n"
        "uniform int uId;\n"
        "void main() {\n"
        "    oColor = uColor;\n"
        "    oId = uId;\n"
        "    gl_FragDepth = 0.25;\n"
        "}\n";
    GLuint vertexShader =
        CompileStage(gl, GL_VERTEX_SHADER, vertexSource);
    ASSERT_NE(vertexShader, 0u);
    GLuint fragmentShader =
        CompileStage(gl, GL_FRAGMENT_SHADER, fragmentSource);
    ASSERT_NE(fragmentShader, 0u);
    GLuint program = gl.CreateProgram();
    gl.AttachShader(program, vertexShader);
    gl.AttachShader(program, fragmentShader);
    gl.LinkProgram(program);
    GLint linked = 0;
    gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
    ASSERT_NE(linked, 0);
    GLint colorLoc = gl.GetUniformLocation(program, "uColor");
    GLint idLoc = gl.GetUniformLocation(program, "uId");
    ASSERT_NE(colorLoc, -1);
    ASSERT_NE(idLoc, -1);

    // Bottom-left GL quadrant (4x3 pixels); canonical top-left frame rows
    // 3..5, columns 0..3 after the adapter's row flip.
    const float quad[] = {
        -1.0f, -1.0f, 0.0f, -1.0f, 0.0f, 0.0f,
        -1.0f, -1.0f, 0.0f, 0.0f,  -1.0f, 0.0f};
    GLuint vao = 0;
    GLuint vbo = 0;
    gl.GenVertexArrays(1, &vao);
    gl.BindVertexArray(vao);
    gl.GenBuffers(1, &vbo);
    gl.BindBuffer(GL_ARRAY_BUFFER, vbo);
    gl.BufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    gl.Viewport(0, 0, W, H);
    gl.Disable(GL_BLEND);
    gl.Disable(GL_CULL_FACE);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_ALWAYS);
    gl.DepthMask(GL_TRUE);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.ClearDepth(0.0f);  // reverse-Z far
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    GLint clearId = -1;
    gl.ClearBufferiv(GL_COLOR, 1, &clearId);
    gl.UseProgram(program);
    gl.Uniform4f(colorLoc, 0.0f, 1.0f, 0.0f, 1.0f);
    gl.Uniform1i(idLoc, 11);
    gl.DrawArrays(GL_TRIANGLES, 0, 6);
    gl.Finish();
    ASSERT_EQ(gl.GetError(), static_cast<GLenum>(GL_NO_ERROR));

    AgentGpuFboBinding binding;
    binding.framebuffer = fbo;
    binding.width = W;
    binding.height = H;
    binding.colorAttachment = 0;
    binding.objectIdAttachment = 1;
    binding.hasColor = true;
    binding.hasObjectId = true;
    binding.hasDepth = true;
    binding.depthMode = AgentGpuDepthMode::LinearPerspectiveReverseZ;
    binding.nearPlane = 1.0f;
    binding.farPlane = 3.0f;

    const uint8_t black[4] = {0, 0, 0, 255};
    const uint8_t green[4] = {0, 255, 0, 255};

    AgentGpuFboFrameSource source;
    ASSERT_TRUE(source.Capture(gl, binding, 7u));
    EXPECT_EQ(source.Source().frameId, 7u);
    EXPECT_EQ(source.Source().width, W);
    EXPECT_EQ(source.Source().height, H);
    EXPECT_NE(source.Source().color.data, nullptr);
    EXPECT_NE(source.Source().depth.data, nullptr);
    EXPECT_NE(source.Source().objectId.data, nullptr);
    EXPECT_EQ(gl.GetError(), static_cast<GLenum>(GL_NO_ERROR));

    AgentFrameObserver observer;
    AgentFrameObservation full{};
    ASSERT_TRUE(source.Observe(gl, binding, observer, 7u,
                               engine_agent::kAgentGpuFboSupportedChannels,
                               0u, 0u, 0u, 0u, 1u, &full));
    EXPECT_EQ(full.frameId, 7u);
    EXPECT_EQ(full.fullWidth, W);
    EXPECT_EQ(full.fullHeight, H);
    EXPECT_TRUE(full.complete);
    // Canonical top-left is GL's bottom-left flipped to the last row.
    ExpectPixel(full, 0u, 0u, black, 0xFFFFFFFFu, 3.0f);
    ExpectPixel(full, W - 1u, 0u, black, 0xFFFFFFFFu, 3.0f);
    ExpectPixel(full, 0u, H - 1u, green, 11u, 2.0f);  // depth 0.25 -> 2.0
    ExpectPixel(full, 3u, H - 1u, green, 11u, 2.0f);
    ExpectPixel(full, 4u, H - 1u, black, 0xFFFFFFFFu, 3.0f);
    ExpectPixel(full, 7u, 3u, black, 0xFFFFFFFFu, 3.0f);

    // Same-frame ROI observation stays zero-copy over captured surfaces.
    AgentFrameObservation roi{};
    ASSERT_TRUE(source.Observe(gl, binding, observer, 7u,
                               engine_agent::kAgentGpuFboSupportedChannels,
                               0u, 3u, 4u, 3u, 1u, &roi));
    EXPECT_EQ(roi.roiX, 0u);
    EXPECT_EQ(roi.roiY, 3u);
    EXPECT_EQ(roi.roiWidth, 4u);
    EXPECT_EQ(roi.roiHeight, 3u);
    ExpectPixel(roi, 0u, 0u, green, 11u, 2.0f);
    ExpectPixel(roi, 3u, 2u, green, 11u, 2.0f);

    AgentFrameObservation downsampled{};
    ASSERT_TRUE(source.Observe(gl, binding, observer, 7u,
                               engine_agent::kAgentGpuFboSupportedChannels,
                               0u, 3u, 4u, 3u, 2u, &downsampled));
    const AgentFrameChannelView* colorView = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        downsampled, AgentFrameChannel::ColorRgba8, &colorView));
    EXPECT_EQ(colorView->width, 2u);
    EXPECT_EQ(colorView->height, 2u);
    ExpectPixel(downsampled, 0u, 0u, green, 11u, 2.0f);
    ExpectPixel(downsampled, 1u, 1u, green, 11u, 2.0f);

    // Raw window depth and standard (non-reverse) linearization.
    AgentGpuFboBinding rawBinding = binding;
    rawBinding.depthMode = AgentGpuDepthMode::RawWindow;
    AgentGpuFboFrameSource rawSource;
    AgentFrameObserver rawObserver;
    AgentFrameObservation rawObs{};
    ASSERT_TRUE(rawSource.Observe(
        gl, rawBinding, rawObserver, 1u,
        static_cast<uint32_t>(AgentFrameChannel::LinearDepth), 0u, 0u, 0u,
        0u, 1u, &rawObs));
    const AgentFrameChannelView* rawDepth = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        rawObs, AgentFrameChannel::LinearDepth, &rawDepth));
    float rawValue = 0.0f;
    ASSERT_TRUE(ReadAgentFrameDepthPixel(*rawDepth, 0u, 0u, rawValue));
    EXPECT_NEAR(rawValue, 0.0f, 1e-5f);
    ASSERT_TRUE(ReadAgentFrameDepthPixel(*rawDepth, 0u, H - 1u, rawValue));
    EXPECT_NEAR(rawValue, 0.25f, 1e-5f);

    AgentGpuFboBinding standardBinding = binding;
    standardBinding.depthMode = AgentGpuDepthMode::LinearPerspectiveStandard;
    AgentGpuFboFrameSource standardSource;
    AgentFrameObserver standardObserver;
    AgentFrameObservation standardObs{};
    ASSERT_TRUE(standardSource.Observe(
        gl, standardBinding, standardObserver, 1u,
        static_cast<uint32_t>(AgentFrameChannel::LinearDepth), 0u, 0u, 0u,
        0u, 1u, &standardObs));
    const AgentFrameChannelView* standardDepth = nullptr;
    ASSERT_TRUE(FindAgentFrameChannel(
        standardObs, AgentFrameChannel::LinearDepth, &standardDepth));
    float standardValue = 0.0f;
    ASSERT_TRUE(ReadAgentFrameDepthPixel(*standardDepth, 0u, 0u,
                                         standardValue));
    EXPECT_NEAR(standardValue, 1.0f, 1e-4f);
    ASSERT_TRUE(ReadAgentFrameDepthPixel(*standardDepth, 0u, H - 1u,
                                         standardValue));
    EXPECT_NEAR(standardValue, 1.2f, 1e-4f);

    // Fail-closed: invalid bindings/masks/ids never replace prior source.
    AgentGpuFboBinding invalid = binding;
    invalid.framebuffer = 0;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    EXPECT_EQ(source.Source().frameId, 7u);
    invalid = binding;
    invalid.width = 0;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    invalid = binding;
    invalid.height = engine_agent::kAgentFrameMaxDimension + 1u;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    invalid = binding;
    invalid.colorAttachment = 16;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    invalid = binding;
    invalid.objectIdAttachment = 16;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    invalid = binding;
    invalid.nearPlane = 0.0f;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    invalid = binding;
    invalid.farPlane = invalid.nearPlane;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    invalid = binding;
    invalid.hasDepth = false;
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    invalid = binding;
    invalid.colorAttachment = 5;  // no attachment at slot 5
    EXPECT_FALSE(source.Capture(gl, invalid, 99u));
    EXPECT_FALSE(source.Capture(gl, binding, 99u,
                                engine_agent::kAgentFrameChannelAll));
    EXPECT_FALSE(source.Capture(gl, binding, 99u, 0u));
    EXPECT_FALSE(source.Capture(gl, binding, 0u));
    EXPECT_EQ(source.Source().frameId, 7u);
    EXPECT_EQ(gl.GetError(), static_cast<GLenum>(GL_NO_ERROR));

    // Subset capture: color only leaves depth/id absent.
    AgentGpuFboFrameSource colorOnly;
    ASSERT_TRUE(colorOnly.Capture(
        gl, binding, 8u,
        static_cast<uint32_t>(AgentFrameChannel::ColorRgba8)));
    EXPECT_NE(colorOnly.Source().color.data, nullptr);
    EXPECT_EQ(colorOnly.Source().depth.data, nullptr);
    EXPECT_EQ(colorOnly.Source().objectId.data, nullptr);

    // Observer stale-frame rejection leaves the output untouched; null out
    // fails before touching the source.
    AgentFrameObservation stale{};
    stale.frameId = 777u;
    EXPECT_FALSE(source.Observe(gl, binding, observer, 6u,
                                engine_agent::kAgentGpuFboSupportedChannels,
                                0u, 0u, 0u, 0u, 1u, &stale));
    EXPECT_EQ(stale.frameId, 777u);
    EXPECT_FALSE(source.Observe(gl, binding, observer, 8u,
                                engine_agent::kAgentGpuFboSupportedChannels,
                                0u, 0u, 0u, 0u, 1u, nullptr));

    // No current GL context fails closed rather than calling null pointers.
    ASSERT_TRUE(gpu.factory->UncurrentPersistentContext());
    AgentGpuFboFrameSource unbound;
    EXPECT_FALSE(unbound.Capture(gl, binding, 1u));
    EXPECT_EQ(unbound.Source().frameId, 0u);
    ASSERT_TRUE(gpu.factory->MakePersistentContextCurrent());

    // Production Engine::OpenGLFramebuffer binding (RGBA8 + R32I + depth
    // texture) clears and reads back through MakeAgentGpuFboBinding.
    {
        Engine::OpenGLFramebuffer framebuffer(gl);
        ASSERT_TRUE(framebuffer.Resize(W, H));
        ASSERT_TRUE(framebuffer.IsValid());
        ASSERT_TRUE(framebuffer.HasPickTexture());
        gl.BindFramebuffer(GL_FRAMEBUFFER, framebuffer.GetFramebufferID());
        gl.Viewport(0, 0, W, H);
        gl.Disable(GL_DEPTH_TEST);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0f);
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.ClearBufferiv(GL_COLOR, 1, &clearId);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

        AgentGpuFboBinding fboBinding =
            engine_agent::MakeAgentGpuFboBinding(framebuffer, 1.0f, 3.0f);
        EXPECT_EQ(fboBinding.framebuffer, framebuffer.GetFramebufferID());
        EXPECT_EQ(fboBinding.width, W);
        EXPECT_EQ(fboBinding.height, H);
        EXPECT_TRUE(fboBinding.hasColor);
        EXPECT_TRUE(fboBinding.hasObjectId);
        EXPECT_TRUE(fboBinding.hasDepth);
        AgentGpuFboFrameSource fboSource;
        AgentFrameObserver fboObserver;
        AgentFrameObservation fboObs{};
        ASSERT_TRUE(fboSource.Observe(
            gl, fboBinding, fboObserver, 42u,
            engine_agent::kAgentGpuFboSupportedChannels, 0u, 0u, 0u, 0u, 1u,
            &fboObs));
        ExpectPixel(fboObs, 0u, 0u, black, 0xFFFFFFFFu, 3.0f);
        ExpectPixel(fboObs, W - 1u, H - 1u, black, 0xFFFFFFFFu, 3.0f);
    }

    gl.DeleteBuffers(1, &vbo);
    gl.DeleteVertexArrays(1, &vao);
    gl.DeleteProgram(program);
    gl.DeleteShader(vertexShader);
    gl.DeleteShader(fragmentShader);
    gl.DeleteRenderbuffers(1, &depthRb);
    gl.DeleteTextures(1, &idTex);
    gl.DeleteTextures(1, &colorTex);
    gl.DeleteFramebuffers(1, &fbo);
}

}  // namespace
