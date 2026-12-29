// Console display commands (r_vsync/r_fps/r_fullscreen): previously
// NYI stubs. Now wired to transient Application display state:
// vsync stored+applied when a window exists, FPS cap consumed by
// the Run loop pacing, fullscreen toggled on the live window.
// Headless Application pins the stored-only paths; without an
// Application every command reports unavailability.

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "Engine/Application.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/EngineVersion.h"
#include "Engine/PerformanceWindow.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/IWindow.h"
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

class FakeRenderContext final : public IRenderContext {
public:
    bool textureDebugConsumer = false;
    bool depthBufferVisSupported = false;
    bool HasTextureDebugConsumer() const override { return textureDebugConsumer; }
    bool SupportsBufferVisMode(BufferVisMode mode) const override {
        return depthBufferVisSupported && mode == BufferVisMode::Depth;
    }
    void Init() override {}
    void ClearColor(float, float, float, float) override {}
    void SwapBuffers() override {}
    void DrawIndexed(const std::shared_ptr<VertexArray>&) override {}
    void DrawIndexed_RHI(
        const std::shared_ptr<RHI::IRHIVertexArray>&) override {}
    void OnResize(int32, int32) override {}
    void AddDrawCalls(uint32 count) override { m_DrawCallCount += count; }
    uint32 GetAndResetDrawCallCount() override {
        const uint32 count = m_DrawCallCount;
        m_DrawCallCount = 0;
        m_DroppedDrawCalls = 0;
        return count;
    }
    uint32 GetDrawCallCount() const override { return m_DrawCallCount; }

private:
    uint32 m_DrawCallCount = 0;
};

class FakeWindow final : public IWindow {
public:
    FakeWindow(int monitorCount, int primaryIndex)
        : m_MonitorCount(monitorCount), m_PrimaryIndex(primaryIndex) {}

    void OnUpdate() override {}
    void PollEvents() override {}
    void WaitEvents(double) override {}
    bool ShouldClose() const override { return m_ShouldClose; }
    void SetShouldClose(bool close) override { m_ShouldClose = close; }
    bool IsActive() const override { return true; }
    bool IsMinimized() const override { return false; }
    bool IsResizing() const override { return false; }
    IRenderContext* GetContext() override { return m_Context; }
    void SetContext(IRenderContext* context) { m_Context = context; }
    void SetEventCallback(const EventCallbackFn&) override {}
    void* GetNativeHandle() const override { return nullptr; }

    void SetFullscreen(bool fullscreen) override {
        SetFullscreen(fullscreen, fullscreen ? m_PrimaryIndex : 0);
    }
    void SetFullscreen(bool fullscreen, int monitorIndex) override {
        m_LastRequestedMonitor = monitorIndex;
        if (!fullscreen) {
            m_Fullscreen = false;
            m_FullscreenMonitor = 0;
            return;
        }
        int resolved = monitorIndex;
        if (resolved < 0 || resolved >= m_MonitorCount)
            resolved = m_PrimaryIndex;
        if (resolved < 0 || resolved >= m_MonitorCount) resolved = 0;
        m_Fullscreen = true;
        m_FullscreenMonitor = resolved;
    }
    bool IsFullscreen() const override { return m_Fullscreen; }
    int GetMonitorCount() const override { return m_MonitorCount; }
    int GetPrimaryMonitorIndex() const override { return m_PrimaryIndex; }
    int GetFullscreenMonitorIndex() const override {
        return m_Fullscreen ? m_FullscreenMonitor : 0;
    }
    void SetWindowSize(int width, int height) override {
        if (width > 0 && height > 0) {
            m_Width = width;
            m_Height = height;
        }
    }
    void SetVSync(bool enable) override { m_VSync = enable; }
    bool IsVSyncEnabled() const override { return m_VSync; }
    void SetCursorVisible(bool visible) override { m_CursorVisible = visible; }
    bool IsCursorVisible() const override { return m_CursorVisible; }

    int lastRequestedMonitor() const { return m_LastRequestedMonitor; }
    int width() const { return m_Width; }
    int height() const { return m_Height; }

private:
    IRenderContext* m_Context = nullptr;
    int m_MonitorCount = 1;
    int m_PrimaryIndex = 0;
    bool m_Fullscreen = false;
    int m_FullscreenMonitor = 0;
    int m_LastRequestedMonitor = -1;
    bool m_ShouldClose = false;
    bool m_VSync = false;
    bool m_CursorVisible = true;
    int m_Width = 640;
    int m_Height = 480;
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
    ASSERT_TRUE(Execute("r_drawcalls 100", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("cl_crosshair on", out));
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
        ASSERT_TRUE(Execute("r_fps 1001", out));
        EXPECT_NE(out.find("Invalid FPS"), std::string::npos) << out;
        EXPECT_EQ(app.ProductionTargetFpsCap(), 144);
        ASSERT_TRUE(Execute("r_fps 1000", out));
        EXPECT_EQ(app.ProductionTargetFpsCap(), 1000);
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
        // Resolution mirrors Preferences/runtime window clamps.
        ASSERT_TRUE(Execute("r_resolution 319 768", out));
        EXPECT_NE(out.find("Invalid resolution"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_resolution 1024 199", out));
        EXPECT_NE(out.find("Invalid resolution"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_resolution 16385 768", out));
        EXPECT_NE(out.find("Invalid resolution"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_resolution 1024 16385", out));
        EXPECT_NE(out.find("Invalid resolution"), std::string::npos) << out;
        app.ProductionWindowSize(&pw, &ph);
        EXPECT_EQ(pw, 1024);
        EXPECT_EQ(ph, 768);
        ASSERT_TRUE(Execute("r_resolution 16384 16384", out));
        EXPECT_NE(out.find("16384x16384"), std::string::npos) << out;
        app.ProductionWindowSize(&pw, &ph);
        EXPECT_EQ(pw, 16384);
        EXPECT_EQ(ph, 16384);
        EXPECT_FALSE(app.SetProductionWindowSize(1, 1));
        app.ProductionWindowSize(&pw, &ph);
        EXPECT_EQ(pw, 320);
        EXPECT_EQ(ph, 200);

        // Fullscreen needs a window.
        ASSERT_TRUE(Execute("r_fullscreen", out));
        EXPECT_NE(out.find("headless"), std::string::npos) << out;
        EXPECT_FALSE(app.ToggleProductionFullscreen());
        EXPECT_FALSE(app.ProductionFullscreen());
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}

TEST(ConsoleDisplay, ConsoleDisplayCommandsPersistToActiveSettings) {
    StubFactory factory;
    const auto activeDir = std::filesystem::temp_directory_path() /
                           "nova_console_display_nested";
    const auto activePath = activeDir / "engine_settings.json";
    const auto customPath = std::filesystem::temp_directory_path() /
                            "nova_console_display_custom.json";
    std::error_code ec;
    std::filesystem::remove_all(activeDir, ec);
    std::filesystem::remove(customPath, ec);
    struct Cleanup {
        std::filesystem::path a;
        std::filesystem::path b;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(a, ec);
            std::filesystem::remove(b, ec);
        }
    } cleanup{activeDir, customPath};

    EngineSettings custom;
    EngineSettings::Graphics customGfx = custom.GetGraphics();
    customGfx.targetFPS = 30;
    custom.SetGraphics(customGfx);
    EngineSettings::Audio customAudio = custom.GetAudio();
    customAudio.audioChannels = 64;
    custom.SetAudio(customAudio);
    ASSERT_TRUE(custom.Save(customPath.string()));

    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    app.SetActiveSettingsPathForTesting(activePath.string());
    // Loading a missing nested path creates the parent directory and file.
    app.LoadEngineSettingsFile(activePath.string());
    ASSERT_TRUE(std::filesystem::exists(activePath));
    // Loading another config must not redirect the production auto-persist
    // target (which stays the main engine_settings.json path).
    app.LoadEngineSettingsFile(customPath.string());
    EXPECT_EQ(Audio::GetMaxActiveOneShots(), 64);
    std::string out;
    ASSERT_TRUE(Execute("r_vsync off", out));
    ASSERT_TRUE(Execute("r_fps 90", out));
    ASSERT_TRUE(Execute("r_resolution 1024 768", out));
    ASSERT_TRUE(Execute("r_aa 8", out));
    ASSERT_TRUE(Execute("r_drawcalls 500", out));
    ASSERT_TRUE(Execute("s_volume 0.35", out));
    ASSERT_TRUE(Execute("s_mute", out));
    EngineSettings saved;
    ASSERT_TRUE(saved.Load(activePath.string()));
    const EngineSettings::Graphics gfx = saved.GetGraphics();
    EXPECT_FALSE(gfx.vsync);
    EXPECT_EQ(gfx.targetFPS, 90);
    EXPECT_EQ(gfx.drawCallLimit, 500);
    EXPECT_EQ(gfx.windowWidth, 1024);
    EXPECT_EQ(gfx.windowHeight, 768);
    EXPECT_EQ(gfx.msaaSamples, 8);
    EXPECT_FLOAT_EQ(saved.GetAudio().masterVolume, 0.35f);
    EXPECT_TRUE(saved.GetAudio().muted);
    EngineSettings customAfter;
    ASSERT_TRUE(customAfter.Load(customPath.string()));
    EXPECT_EQ(customAfter.GetGraphics().targetFPS, 30);

    app.ResetEngineSettingsToDefaults();
    EngineSettings reset;
    ASSERT_TRUE(reset.Load(activePath.string()));
    const EngineSettings::Graphics defaults = reset.GetGraphics();
    EXPECT_TRUE(defaults.vsync);
    EXPECT_EQ(defaults.targetFPS, 60);
    EXPECT_EQ(defaults.windowWidth, 1280);
    EXPECT_EQ(defaults.windowHeight, 720);
    EXPECT_EQ(defaults.msaaSamples, 4);
    EXPECT_EQ(defaults.drawCallLimit, 0);
    EXPECT_FLOAT_EQ(reset.GetAudio().masterVolume, 1.0f);
    EXPECT_FALSE(reset.GetAudio().muted);
    EXPECT_EQ(Audio::GetMaxActiveOneShots(), 32);
}

TEST(ConsoleDisplay, DrawCallLimitEnforcedByBudgetAndAppliedToContext) {
    FakeRenderContext context;
    context.SetDrawCallLimit(2);
    EXPECT_TRUE(context.TryConsumeDrawCall());
    EXPECT_TRUE(context.TryConsumeDrawCall());
    EXPECT_FALSE(context.TryConsumeDrawCall());
    EXPECT_EQ(context.GetDrawCallCount(), 2u);
    EXPECT_EQ(context.GetDroppedDrawCalls(), 1u);
    EXPECT_EQ(context.GetAndResetDrawCallCount(), 2u);
    EXPECT_EQ(context.GetDroppedDrawCalls(), 0u);
    EXPECT_TRUE(context.TryConsumeDrawCall());

    StubFactory factory;
    const auto path = std::filesystem::temp_directory_path() /
                      "nova_console_drawcalls.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};

    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    auto fakeOwned = std::make_unique<FakeWindow>(1, 0);
    fakeOwned->SetContext(&context);
    app.SetWindowForTesting(std::move(fakeOwned));
    app.LoadEngineSettingsFile(path.string());
    app.SetActiveSettingsPathForTesting(path.string());

    std::string out;
    ASSERT_TRUE(Execute("r_drawcalls 5", out));
    EXPECT_NE(out.find("set to"), std::string::npos) << out;
    EXPECT_EQ(app.ProductionDrawCallLimit(), 5);
    EXPECT_EQ(context.GetDrawCallLimit(), 5u);
    EngineSettings saved;
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_EQ(saved.GetGraphics().drawCallLimit, 5);
    ASSERT_TRUE(Execute("r_drawcalls", out));
    EXPECT_NE(out.find("Draw call limit: 5"), std::string::npos) << out;
    ASSERT_TRUE(Execute("r_drawcalls 100001", out));
    EXPECT_NE(out.find("Invalid draw call limit"), std::string::npos) << out;
    EXPECT_EQ(app.ProductionDrawCallLimit(), 5);
    ASSERT_TRUE(Execute("r_drawcalls 0", out));
    EXPECT_EQ(app.ProductionDrawCallLimit(), 0);
    EXPECT_EQ(context.GetDrawCallLimit(), 0u);
    EXPECT_NE(out.find("unlimited"), std::string::npos) << out;
}

TEST(ConsoleDisplay, VersionOutputUsesSingleSourceVersionAndPhysicsStack) {
    EXPECT_EQ(std::string(kEngineVersion),
              std::string(kEngineProjectVersion) + "-dev");
    std::string out;
    ASSERT_TRUE(Execute("version", out));
    EXPECT_NE(out.find(kEngineVersion), std::string::npos) << out;
    EXPECT_NE(out.find("Box2D + Jolt Physics"), std::string::npos) << out;
    EXPECT_EQ(FormatEngineVersionLabel("Engine Editor"),
              std::string("Engine Editor ") + kEngineVersion);
    ASSERT_TRUE(Execute("credits", out));
    EXPECT_NE(out.find("Jolt Physics"), std::string::npos) << out;
}

TEST(ConsoleDisplay, CoreEditorBuiltinsDoNotFakeStateChanges) {
    std::string out;
    ASSERT_TRUE(Execute("play", out));
    EXPECT_NE(out.find("requires an active editor session"), std::string::npos)
        << out;
    EXPECT_EQ(out.find("Play mode activated"), std::string::npos) << out;

    ASSERT_TRUE(Execute("stop", out));
    EXPECT_NE(out.find("Not in Play mode"), std::string::npos) << out;
    EXPECT_NE(out.find("requires an editor session"), std::string::npos) << out;
    EXPECT_EQ(out.find("Play mode stopped"), std::string::npos) << out;

    ASSERT_TRUE(Execute("save", out));
    EXPECT_NE(out.find("Scene save unavailable"), std::string::npos) << out;
    EXPECT_EQ(out.find("Scene saved"), std::string::npos) << out;
    ASSERT_TRUE(Execute("save some/path.scene", out));
    EXPECT_NE(out.find("Scene save unavailable"), std::string::npos) << out;
    EXPECT_NE(out.find("some/path.scene"), std::string::npos) << out;
    EXPECT_EQ(out.find("Scene saved"), std::string::npos) << out;

    ASSERT_TRUE(Execute("load", out));
    EXPECT_NE(out.find("Usage:"), std::string::npos) << out;
    ASSERT_TRUE(Execute("load some/scene.scene", out));
    EXPECT_NE(out.find("Scene load unavailable"), std::string::npos) << out;
    EXPECT_EQ(out.find("Loading scene"), std::string::npos) << out;

    ASSERT_TRUE(Execute("undo", out));
    EXPECT_NE(out.find("Undo unavailable"), std::string::npos) << out;
    ASSERT_TRUE(Execute("redo", out));
    EXPECT_NE(out.find("Redo unavailable"), std::string::npos) << out;

    ASSERT_TRUE(Execute("crash", out));
    EXPECT_NE(out.find("disabled"), std::string::npos) << out;
    EXPECT_NE(out.find("M1FCrashHarness"), std::string::npos) << out;
}

TEST(ConsoleDisplay, TextureDebugPanelRequiresRealConsumer) {
    FakeRenderContext context;
    EXPECT_FALSE(PerformanceWindow::IsTextureDebugPanelExposed(nullptr));
    EXPECT_FALSE(PerformanceWindow::IsTextureDebugPanelExposed(&context));
    context.textureDebugConsumer = true;
    EXPECT_TRUE(PerformanceWindow::IsTextureDebugPanelExposed(&context));
}

TEST(ConsoleDisplay, EngineSettingsReloadAppliesExposureWithSanitize) {
    StubFactory factory;
    const auto path = std::filesystem::temp_directory_path() /
                      "nova_console_exposure_settings.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};

    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    auto writeSettings = [&](const char* text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    };
    writeSettings(R"({"Graphics":{"exposure":2.5}})");
    app.LoadEngineSettingsFile(path.string());
    EXPECT_FLOAT_EQ(app.ProductionExposure(), 2.5f);
    writeSettings(R"({"Graphics":{"exposure":99}})");
    app.LoadEngineSettingsFile(path.string());
    EXPECT_FLOAT_EQ(app.ProductionExposure(), 16.0f);
    writeSettings(R"({"Graphics":{"exposure":-1}})");
    app.LoadEngineSettingsFile(path.string());
    EXPECT_FLOAT_EQ(app.ProductionExposure(), 0.05f);
}

TEST(ConsoleDisplay, BufferVisualizationOnlyExposesSupportedModes) {
    FakeRenderContext context;
    EXPECT_FALSE(PerformanceWindow::IsBufferVisModeExposed(
        nullptr, BufferVisMode::Depth));
    EXPECT_FALSE(PerformanceWindow::IsBufferVisModeExposed(
        &context, BufferVisMode::Depth));
    EXPECT_FALSE(PerformanceWindow::IsBufferVisModeExposed(
        &context, BufferVisMode::Normal));
    context.depthBufferVisSupported = true;
    EXPECT_TRUE(PerformanceWindow::IsBufferVisModeExposed(
        &context, BufferVisMode::Depth));
    EXPECT_FALSE(PerformanceWindow::IsBufferVisModeExposed(
        &context, BufferVisMode::Normal));
    EXPECT_FALSE(PerformanceWindow::IsBufferVisModeExposed(
        &context, BufferVisMode::Stencil));
    EXPECT_FALSE(PerformanceWindow::IsBufferVisModeExposed(
        &context, BufferVisMode::MotionVec));
}

TEST(ConsoleDisplay, PerformanceWindowTargetLabelTracksFpsCap) {
    EXPECT_EQ(PerformanceWindow::FormatTargetFpsLabel(60), "target: 60");
    EXPECT_EQ(PerformanceWindow::FormatTargetFpsLabel(144), "target: 144");
    EXPECT_EQ(PerformanceWindow::FormatTargetFpsLabel(0), "target: uncapped");
    EXPECT_EQ(PerformanceWindow::FormatTargetFpsLabel(-5), "target: uncapped");
}

TEST(ConsoleDisplay, PerformanceWindowCpuTimeSubtractsGpuWhenValid) {
    EXPECT_FLOAT_EQ(PerformanceWindow::ComputeCPUTimeMs(16.0f, 4.0f, true),
                    12.0f);
    EXPECT_FLOAT_EQ(PerformanceWindow::ComputeCPUTimeMs(16.0f, 20.0f, true),
                    0.0f);
    EXPECT_FLOAT_EQ(PerformanceWindow::ComputeCPUTimeMs(16.0f, 4.0f, false),
                    16.0f);
    EXPECT_FLOAT_EQ(PerformanceWindow::ComputeCPUTimeMs(-1.0f, 4.0f, true),
                    0.0f);
}

TEST(ConsoleDisplay, CrosshairStateAndUiScaleBoundary) {
    StubFactory factory;
    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    std::string out;
    EXPECT_TRUE(app.ProductionCrosshairEnabled());
    EXPECT_EQ(app.ProductionCrosshairStyle(), "cross");
    ASSERT_TRUE(Execute("cl_crosshair", out));
    EXPECT_NE(out.find("Crosshair: ON"), std::string::npos) << out;
    EXPECT_NE(out.find("style=cross"), std::string::npos) << out;
    ASSERT_TRUE(Execute("cl_crosshair off", out));
    EXPECT_FALSE(app.ProductionCrosshairEnabled());
    ASSERT_TRUE(Execute("cl_crosshair", out));
    EXPECT_NE(out.find("Crosshair: OFF"), std::string::npos) << out;
    ASSERT_TRUE(Execute("cl_crosshair on", out));
    EXPECT_TRUE(app.ProductionCrosshairEnabled());
    ASSERT_TRUE(Execute("cl_crosshair dot", out));
    EXPECT_EQ(app.ProductionCrosshairStyle(), "dot");
    ASSERT_TRUE(Execute("cl_crosshair t", out));
    EXPECT_EQ(app.ProductionCrosshairStyle(), "t");
    ASSERT_TRUE(Execute("cl_crosshair bogus", out));
    EXPECT_NE(out.find("Invalid crosshair argument"), std::string::npos)
        << out;
    EXPECT_EQ(app.ProductionCrosshairStyle(), "t");

    ASSERT_TRUE(Execute("ui_scale 0.25", out));
    EXPECT_EQ(out.find("Invalid scale"), std::string::npos) << out;
    ASSERT_TRUE(Execute("ui_scale 4.0", out));
    EXPECT_EQ(out.find("Invalid scale"), std::string::npos) << out;
    ASSERT_TRUE(Execute("ui_scale 0.24", out));
    EXPECT_NE(out.find("Invalid scale"), std::string::npos) << out;
    ASSERT_TRUE(Execute("ui_scale 4.01", out));
    EXPECT_NE(out.find("Invalid scale"), std::string::npos) << out;
}

TEST(ConsoleDisplay, MultiMonitorSelectionSimulated) {
    StubFactory factory;
    const auto path = std::filesystem::temp_directory_path() /
                      "nova_console_multimonitor.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};

    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    auto fakeOwned = std::make_unique<FakeWindow>(3, /*primary=*/1);
    FakeWindow* fake = fakeOwned.get();
    app.SetWindowForTesting(std::move(fakeOwned));
    app.LoadEngineSettingsFile(path.string());
    app.SetActiveSettingsPathForTesting(path.string());

    EXPECT_EQ(app.ProductionMonitorCount(), 3);
    EXPECT_EQ(app.ProductionFullscreenMonitor(), 0);
    std::string out;
    ASSERT_TRUE(Execute("r_fullscreen monitor 2", out));
    EXPECT_NE(out.find("Fullscreen monitor set to"), std::string::npos) << out;
    EXPECT_NE(out.find("of 3"), std::string::npos) << out;
    EXPECT_EQ(app.ProductionFullscreenMonitor(), 2);
    EXPECT_FALSE(fake->IsFullscreen());
    EngineSettings saved;
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_EQ(saved.GetGraphics().fullscreenMonitor, 2);

    ASSERT_TRUE(Execute("r_fullscreen on", out));
    EXPECT_NE(out.find("Fullscreen ON"), std::string::npos) << out;
    EXPECT_TRUE(app.ProductionFullscreen());
    EXPECT_TRUE(app.GetMenuManager().IsFullscreen());
    EXPECT_TRUE(fake->IsFullscreen());
    EXPECT_EQ(fake->GetFullscreenMonitorIndex(), 2);
    EXPECT_EQ(fake->lastRequestedMonitor(), 2);
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_TRUE(saved.GetGraphics().fullscreen);
    EXPECT_EQ(saved.GetGraphics().fullscreenMonitor, 2);

    ASSERT_TRUE(Execute("r_fullscreen monitor 0", out));
    EXPECT_EQ(app.ProductionFullscreenMonitor(), 0);
    EXPECT_EQ(fake->GetFullscreenMonitorIndex(), 0);
    ASSERT_TRUE(Execute("r_fullscreen monitor 3", out));
    EXPECT_NE(out.find("Invalid monitor index"), std::string::npos) << out;
    EXPECT_EQ(app.ProductionFullscreenMonitor(), 0);

    ASSERT_TRUE(Execute("r_fullscreen off", out));
    EXPECT_FALSE(fake->IsFullscreen());
    EXPECT_FALSE(app.ProductionFullscreen());
    EXPECT_FALSE(app.GetMenuManager().IsFullscreen());
    ASSERT_TRUE(Execute("r_fullscreen monitor 1", out));
    app.GetMenuManager().SetFullscreen(true);
    EXPECT_TRUE(fake->IsFullscreen());
    EXPECT_EQ(fake->GetFullscreenMonitorIndex(), 1);
    app.GetMenuManager().SetFullscreen(false);
    EXPECT_FALSE(fake->IsFullscreen());

    {
        std::ofstream outFile(path, std::ios::binary | std::ios::trunc);
        outFile << R"({"Graphics":{"fullscreen":true,
            "fullscreenMonitor":99}})";
    }
    app.LoadEngineSettingsFile(path.string());
    EXPECT_TRUE(fake->IsFullscreen());
    EXPECT_EQ(fake->GetFullscreenMonitorIndex(), 1);
    EXPECT_EQ(app.ProductionFullscreenMonitor(), 1);
}

TEST(ConsoleDisplay, FullscreenResolutionDefersWindowResize) {
    StubFactory factory;
    const auto path = std::filesystem::temp_directory_path() /
                      "nova_console_fullscreen_resolution.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};

    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    auto fakeOwned = std::make_unique<FakeWindow>(1, 0);
    FakeWindow* fake = fakeOwned.get();
    app.SetWindowForTesting(std::move(fakeOwned));
    app.LoadEngineSettingsFile(path.string());
    app.SetActiveSettingsPathForTesting(path.string());
    EXPECT_EQ(fake->width(), 1280);
    EXPECT_EQ(fake->height(), 720);

    std::string out;
    ASSERT_TRUE(Execute("r_fullscreen on", out));
    EXPECT_TRUE(fake->IsFullscreen());
    // Preferences Save & Apply does not resize a fullscreen window; the
    // console command must defer the size to the next windowed state too.
    ASSERT_TRUE(Execute("r_resolution 1024 768", out));
    EXPECT_NE(out.find("1024x768"), std::string::npos) << out;
    int32_t pw = 0, ph = 0;
    app.ProductionWindowSize(&pw, &ph);
    EXPECT_EQ(pw, 1024);
    EXPECT_EQ(ph, 768);
    EXPECT_EQ(fake->width(), 1280);
    EXPECT_EQ(fake->height(), 720);
    EngineSettings saved;
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_EQ(saved.GetGraphics().windowWidth, 1024);
    EXPECT_EQ(saved.GetGraphics().windowHeight, 768);

    // Leaving fullscreen applies the deferred size immediately.
    ASSERT_TRUE(Execute("r_fullscreen off", out));
    EXPECT_FALSE(fake->IsFullscreen());
    EXPECT_EQ(fake->width(), 1024);
    EXPECT_EQ(fake->height(), 768);

    // The in-game Settings page toggle path uses the same apply helper.
    app.GetMenuManager().SetFullscreen(true);
    ASSERT_TRUE(Execute("r_resolution 800 600", out));
    EXPECT_EQ(fake->width(), 1024);
    EXPECT_EQ(fake->height(), 768);
    app.GetMenuManager().SetFullscreen(false);
    EXPECT_FALSE(fake->IsFullscreen());
    EXPECT_EQ(fake->width(), 800);
    EXPECT_EQ(fake->height(), 600);

    // A fullscreen settings reload stores the new windowed size and applies
    // it when the window next returns to windowed mode.
    app.GetMenuManager().SetFullscreen(true);
    {
        std::ofstream outFile(path, std::ios::binary | std::ios::trunc);
        outFile << R"({"Graphics":{"windowWidth":960,"windowHeight":540,
            "fullscreen":true}})";
    }
    app.LoadEngineSettingsFile(path.string());
    EXPECT_TRUE(fake->IsFullscreen());
    EXPECT_EQ(fake->width(), 800);
    EXPECT_EQ(fake->height(), 600);
    ASSERT_TRUE(Execute("r_fullscreen off", out));
    EXPECT_EQ(fake->width(), 960);
    EXPECT_EQ(fake->height(), 540);
}

TEST(ConsoleDisplay, SettingsHotReloadTracksActivePath) {
    StubFactory factory;
    const auto path = std::filesystem::temp_directory_path() /
                      "nova_console_hot_reload.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};

    EngineSettings initial;
    EngineSettings::Graphics gfx = initial.GetGraphics();
    gfx.targetFPS = 60;
    initial.SetGraphics(gfx);
    ASSERT_TRUE(initial.Save(path.string()));

    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    app.LoadEngineSettingsFile(path.string());
    EXPECT_EQ(app.ProductionTargetFpsCap(), 60);
    EXPECT_FALSE(app.PollEngineSettingsHotReload());

    EngineSettings changed;
    EngineSettings::Graphics changedGfx = changed.GetGraphics();
    changedGfx.targetFPS = 144;
    changed.SetGraphics(changedGfx);
    ASSERT_TRUE(changed.Save(path.string()));
    const auto bumped =
        std::filesystem::last_write_time(path, ec) + std::chrono::seconds(2);
    std::filesystem::last_write_time(path, bumped, ec);
    EXPECT_TRUE(app.PollEngineSettingsHotReload());
    EXPECT_EQ(app.ProductionTargetFpsCap(), 144);
    EXPECT_FALSE(app.PollEngineSettingsHotReload());

    std::string out;
    ASSERT_TRUE(Execute("r_fps 90", out));
    EngineSettings saved;
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_EQ(saved.GetGraphics().targetFPS, 90);
}

TEST(ConsoleDisplay, MenuManagerSettingsSyncWithApplication) {
    StubFactory factory;
    const auto path = std::filesystem::temp_directory_path() /
                      "nova_console_menu_settings_sync.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};

    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());
    app.LoadEngineSettingsFile(path.string());
    app.SetActiveSettingsPathForTesting(path.string());
    MenuManager& menu = app.GetMenuManager();
    EXPECT_FLOAT_EQ(menu.GetMasterVolume(), 1.0f);
    EXPECT_FLOAT_EQ(menu.GetSfxVolume(), 1.0f);
    EXPECT_FALSE(menu.IsFullscreen());

    menu.SetMasterVolume(0.4f);
    EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 0.4f);
    menu.SetSfxVolume(0.55f);
    EXPECT_FLOAT_EQ(app.ProductionAudioSfxVolume(), 0.55f);
    menu.SetFullscreen(true);
    EXPECT_TRUE(menu.IsFullscreen());

    EngineSettings saved;
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_FLOAT_EQ(saved.GetAudio().masterVolume, 0.4f);
    EXPECT_FLOAT_EQ(saved.GetAudio().sfxVolume, 0.55f);
    EXPECT_TRUE(saved.GetGraphics().fullscreen);

    // Console-driven volume changes must keep the in-game Settings page in
    // sync (not just the reverse MenuManager -> Application direction).
    std::string out;
    ASSERT_TRUE(Execute("s_volume 0.3", out));
    EXPECT_FLOAT_EQ(menu.GetMasterVolume(), 0.3f);
    ASSERT_TRUE(Execute("s_mute", out));
    EXPECT_TRUE(app.ProductionAudioMuted());
    EXPECT_FLOAT_EQ(menu.GetMasterVolume(), 0.3f);
    ASSERT_TRUE(Execute("s_volume 0.25", out));
    EXPECT_FALSE(app.ProductionAudioMuted());
    EXPECT_FLOAT_EQ(menu.GetMasterVolume(), 0.25f);
    EngineSettings afterConsole;
    ASSERT_TRUE(afterConsole.Load(path.string()));
    EXPECT_FLOAT_EQ(afterConsole.GetAudio().masterVolume, 0.25f);
    EXPECT_FALSE(afterConsole.GetAudio().muted);
}

TEST(ConsoleDisplay, EngineSettingsReloadAppliesWindowAndDisplayState) {
    StubFactory factory;
    const auto path = std::filesystem::temp_directory_path() /
                      "nova_console_display_settings.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << R"({"Graphics":{"windowWidth":1024,"windowHeight":768,
            "fullscreen":true,"vsync":false,"targetFPS":5000,"renderScale":1.5,
            "enablePostFX":false,"shadowMapSize":1024,"msaaSamples":2,
            "shadowCascades":2,"shadowDistance":999}})";
    }
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        app.LoadEngineSettingsFile(path.string());
        int32_t width = 0, height = 0;
        app.ProductionWindowSize(&width, &height);
        EXPECT_EQ(width, 1024);
        EXPECT_EQ(height, 768);
        EXPECT_TRUE(app.GetMenuManager().IsFullscreen());
        EXPECT_FALSE(app.ProductionVSyncEnabled());
        EXPECT_EQ(app.ProductionTargetFpsCap(), 1000);
        EXPECT_FLOAT_EQ(app.BuildProductionShadowConfig().shadowDistance, 500.0f);
        EXPECT_FLOAT_EQ(app.ProductionRenderScale(), 1.5f);
        EXPECT_FALSE(app.ProductionPostFxEnabled());

        {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << R"({"Graphics":{"windowWidth":640,"windowHeight":480,
                "fullscreen":false,"vsync":true,"targetFPS":0,"renderScale":0.5,
                "enablePostFX":true,"shadowMapSize":2048,"msaaSamples":4,
                "shadowCascades":4,"shadowDistance":100}})";
        }
        app.LoadEngineSettingsFile(path.string());
        app.ProductionWindowSize(&width, &height);
        EXPECT_EQ(width, 640);
        EXPECT_EQ(height, 480);
        EXPECT_FALSE(app.GetMenuManager().IsFullscreen());
        EXPECT_TRUE(app.ProductionVSyncEnabled());
        EXPECT_EQ(app.ProductionTargetFpsCap(), 0);
        EXPECT_FLOAT_EQ(app.BuildProductionShadowConfig().shadowDistance, 100.0f);
        EXPECT_FLOAT_EQ(app.ProductionRenderScale(), 0.5f);
        EXPECT_TRUE(app.ProductionPostFxEnabled());
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}
