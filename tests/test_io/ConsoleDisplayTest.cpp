// Console display commands (r_vsync/r_fps/r_fullscreen): previously
// NYI stubs. Now wired to transient Application display state:
// vsync stored+applied when a window exists, FPS cap consumed by
// the Run loop pacing, fullscreen toggled on the live window.
// Headless Application pins the stored-only paths; without an
// Application every command reports unavailability.

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "Engine/Application.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"

using namespace Engine;

namespace {

// Headless Application never touches the factory beyond storing it.
class StubFactory final : public IGraphicsFactory {
public:
    std::unique_ptr<IWindow> CreateWindow(int, int, const std::string&) override {
        return nullptr;
    }
    std::unique_ptr<IRenderContext> CreateRenderContext(void*) override {
        return nullptr;
    }
    std::shared_ptr<Shader> CreateShader(const std::string&,
                                         const std::string&) override {
        return nullptr;
    }
    std::shared_ptr<Shader> CreateShaderFromStages(
        const std::vector<ShaderStage>&) override {
        return nullptr;
    }
    std::shared_ptr<Texture> CreateTexture(const std::string&) override {
        return nullptr;
    }
    std::shared_ptr<VertexBuffer> CreateVertexBuffer(float*, uint32) override {
        return nullptr;
    }
    std::shared_ptr<IndexBuffer> CreateIndexBuffer(uint32*, uint32) override {
        return nullptr;
    }
    std::shared_ptr<VertexArray> CreateVertexArray() override { return nullptr; }
    std::shared_ptr<RHI::IRHIVertexBuffer> CreateVertexBuffer_RHI(const void*,
                                                                  size_t,
                                                                  uint32) override {
        return nullptr;
    }
    std::shared_ptr<RHI::IRHIIndexBuffer> CreateIndexBuffer_RHI(const uint32*,
                                                                uint32) override {
        return nullptr;
    }
    std::shared_ptr<RHI::IRHIVertexArray> CreateVertexArray_RHI() override {
        return nullptr;
    }
    std::shared_ptr<ISpriteBatch> CreateSpriteBatch(IRenderContext&) override {
        return nullptr;
    }
    std::unique_ptr<IPrimitiveBatch> CreatePrimitiveBatch(uint32) override {
        return nullptr;
    }
    std::unique_ptr<GBuffer> CreateGBuffer(IRenderContext&) override {
        return nullptr;
    }
    std::unique_ptr<IUIManager> CreateUIManager() override { return nullptr; }
};

bool Execute(const char* input, std::string& out) {
    return ConsoleCommandRegistry::Instance().Execute(input, out);
}

} // namespace

TEST(ConsoleDisplay, NoApplicationReportsUnavailable) {
    ASSERT_EQ(Application::GetInstance(), nullptr);
    std::string out;
    ASSERT_TRUE(Execute("r_vsync on", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("r_fps 60", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("r_fullscreen", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("r_aa 4", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("cl_sensitivity 2", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("cl_invert", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("cl_showmouse off", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("r_resolution 1024 768", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
}

TEST(ConsoleDisplay, VSyncFpsFullscreenWithHeadlessApplication) {
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());

        std::string out;
        // VSync defaults ON (member default; settings not loaded headless).
        ASSERT_TRUE(Execute("r_vsync", out));
        EXPECT_NE(out.find("VSync: ON"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_vsync off", out));
        EXPECT_FALSE(app.ProductionVSyncEnabled());
        EXPECT_NE(out.find("stored only"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_vsync bogus", out));
        EXPECT_NE(out.find("Invalid VSync"), std::string::npos) << out;
        EXPECT_FALSE(app.ProductionVSyncEnabled());
        ASSERT_TRUE(Execute("r_vsync on", out));
        EXPECT_TRUE(app.ProductionVSyncEnabled());

        // FPS cap: unlimited by default, settable, 0 clears, invalid rejected.
        ASSERT_TRUE(Execute("r_fps", out));
        EXPECT_NE(out.find("unlimited"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_fps 144", out));
        EXPECT_EQ(app.ProductionTargetFpsCap(), 144);
        EXPECT_NE(out.find("144"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_fps", out));
        EXPECT_NE(out.find("144"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_fps -3", out));
        EXPECT_NE(out.find("Invalid FPS"), std::string::npos) << out;
        EXPECT_EQ(app.ProductionTargetFpsCap(), 144);
        ASSERT_TRUE(Execute("r_fps 0", out));
        EXPECT_EQ(app.ProductionTargetFpsCap(), 0);
        EXPECT_NE(out.find("unlimited"), std::string::npos) << out;

        // AA: default x4 from settings template; settable with snapping.
        ASSERT_TRUE(Execute("r_aa", out));
        EXPECT_NE(out.find("MSAA x4"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_aa 8", out));
        EXPECT_EQ(app.ProductionMsaaSamples(), 8);
        ASSERT_TRUE(Execute("r_aa 3", out));
        EXPECT_EQ(app.ProductionMsaaSamples(), 2);
        EXPECT_NE(out.find("MSAA x2"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_aa bogus", out));
        EXPECT_NE(out.find("Invalid AA"), std::string::npos) << out;
        EXPECT_EQ(app.ProductionMsaaSamples(), 2);
        ASSERT_TRUE(Execute("r_aa off", out));
        EXPECT_EQ(app.ProductionMsaaSamples(), 0);

        // Camera sensitivity / invert (transient cache on Application).
        ASSERT_TRUE(Execute("cl_sensitivity", out));
        EXPECT_NE(out.find("1.000000"), std::string::npos) << out;
        ASSERT_TRUE(Execute("cl_sensitivity 2.5", out));
        EXPECT_FLOAT_EQ(app.ProductionCameraSensitivity(), 2.5f);
        ASSERT_TRUE(Execute("cl_sensitivity 0", out));
        EXPECT_NE(out.find("Invalid sensitivity"), std::string::npos) << out;
        EXPECT_FLOAT_EQ(app.ProductionCameraSensitivity(), 2.5f);
        ASSERT_TRUE(Execute("cl_invert on", out));
        EXPECT_TRUE(app.ProductionCameraInvertY());
        ASSERT_TRUE(Execute("cl_invert", out)); // toggle off
        EXPECT_FALSE(app.ProductionCameraInvertY());
        ASSERT_TRUE(Execute("cl_invert bogus", out));
        EXPECT_NE(out.find("Invalid invert"), std::string::npos) << out;
        EXPECT_FALSE(app.ProductionCameraInvertY());

        // Cursor visibility: stored headless, applied at window creation.
        ASSERT_TRUE(Execute("cl_showmouse", out));
        EXPECT_NE(out.find("visible"), std::string::npos) << out;
        ASSERT_TRUE(Execute("cl_showmouse off", out));
        EXPECT_FALSE(app.ProductionCursorVisible());
        EXPECT_NE(out.find("stored only"), std::string::npos) << out;
        ASSERT_TRUE(Execute("cl_showmouse bogus", out));
        EXPECT_NE(out.find("Invalid cursor"), std::string::npos) << out;
        EXPECT_FALSE(app.ProductionCursorVisible());
        ASSERT_TRUE(Execute("cl_showmouse on", out));
        EXPECT_TRUE(app.ProductionCursorVisible());

        // Resolution: stored headless, applied at next window creation.
        ASSERT_TRUE(Execute("r_resolution", out));
        EXPECT_NE(out.find("Usage: r_resolution"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_resolution 1024 768", out));
        EXPECT_NE(out.find("1024x768"), std::string::npos) << out;
        EXPECT_NE(out.find("stored for next creation"), std::string::npos) << out;
        int32_t pw = 0, ph = 0;
        app.ProductionWindowSize(&pw, &ph);
        EXPECT_EQ(pw, 1024);
        EXPECT_EQ(ph, 768);
        ASSERT_TRUE(Execute("r_resolution 0 100", out));
        EXPECT_NE(out.find("Invalid resolution"), std::string::npos) << out;
        app.ProductionWindowSize(&pw, &ph);
        EXPECT_EQ(pw, 1024);
        EXPECT_EQ(ph, 768);

        // Fullscreen needs a window.
        ASSERT_TRUE(Execute("r_fullscreen", out));
        EXPECT_NE(out.find("headless"), std::string::npos) << out;
        EXPECT_FALSE(app.ToggleProductionFullscreen());
        EXPECT_FALSE(app.ProductionFullscreen());
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}
