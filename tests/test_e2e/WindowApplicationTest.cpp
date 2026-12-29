// Real GLFW window integration for Application display commands and
// engine_settings reload: verifies the headless-test gaps for window
// resizing and fullscreen state synchronization.

#include <gtest/gtest.h>

#include <GLFW/glfw3.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "Engine/Application.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Platform/GlfwWindow.h"

using namespace Engine;

namespace {

class NullFactory final : public IGraphicsFactory {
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
    std::shared_ptr<RHI::IRHIVertexBuffer> CreateVertexBuffer_RHI(
        const void*, size_t, uint32) override {
        return nullptr;
    }
    std::shared_ptr<RHI::IRHIIndexBuffer> CreateIndexBuffer_RHI(
        const uint32*, uint32) override {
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

struct GlfwGuard {
    bool init = false;
    GlfwGuard() {
        init = glfwInit() != 0;
        if (init) {
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        }
    }
    ~GlfwGuard() {
        if (init) glfwTerminate();
    }
};

bool Execute(const char* input, std::string& out) {
    return ConsoleCommandRegistry::Instance().Execute(input, out);
}

bool WriteSettings(const std::filesystem::path& path, int width, int height,
                   bool fullscreen) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << "{\"Graphics\":{\"windowWidth\":" << width
        << ",\"windowHeight\":" << height
        << ",\"fullscreen\":" << (fullscreen ? "true" : "false") << "}}";
    return out.good();
}

} // namespace

TEST(WindowApplication, ConsoleDisplayCommandsApplyToRealGlfwWindow) {
    GlfwGuard guard;
    if (!guard.init) GTEST_SKIP() << "glfwInit failed; window test skipped";

    NullFactory factory;
    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());

    GLFWwindow* raw =
        glfwCreateWindow(640, 480, "app-display", nullptr, nullptr);
    if (!raw) GTEST_SKIP() << "hidden windows unavailable";
    app.SetWindowForTesting(std::make_unique<GlfwWindow>(raw, nullptr));
    IWindow& window = app.GetWindow();

    const std::filesystem::path savedPath =
        std::filesystem::temp_directory_path() /
        "nova_e2e_display_save.json";
    std::error_code ec;
    std::filesystem::remove(savedPath, ec);
    struct SavedCleanup {
        std::filesystem::path path;
        ~SavedCleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } savedCleanup{savedPath};
    ASSERT_TRUE(WriteSettings(savedPath, 640, 480, false));
    app.LoadEngineSettingsFile(savedPath.string());
    app.SetActiveSettingsPathForTesting(savedPath.string());

    std::string out;
    EXPECT_GE(app.ProductionMonitorCount(), 1);
    ASSERT_TRUE(Execute("r_fullscreen monitor 0", out));
    EXPECT_NE(out.find("Fullscreen monitor set to"), std::string::npos)
        << out;
    EXPECT_EQ(app.ProductionFullscreenMonitor(), 0);
    ASSERT_TRUE(Execute("r_fullscreen monitor 16", out));
    EXPECT_NE(out.find("Invalid monitor index"), std::string::npos) << out;
    ASSERT_TRUE(Execute("r_resolution 900 500", out));
    EXPECT_NE(out.find("900x500"), std::string::npos) << out;
    int width = 0, height = 0;
    glfwGetWindowSize(raw, &width, &height);
    EXPECT_EQ(width, 900);
    EXPECT_EQ(height, 500);
    EXPECT_TRUE(app.SetProductionWindowSize(800, 600));
    glfwGetWindowSize(raw, &width, &height);
    EXPECT_EQ(width, 800);
    EXPECT_EQ(height, 600);

    if (glfwGetPrimaryMonitor() == nullptr) {
        GTEST_SKIP() << "no primary monitor; fullscreen toggle skipped";
    }
    ASSERT_TRUE(Execute("r_fullscreen", out));
    EXPECT_NE(out.find("Fullscreen ON"), std::string::npos) << out;
    EXPECT_TRUE(window.IsFullscreen());
    EXPECT_TRUE(app.ProductionFullscreen());
    EXPECT_TRUE(app.GetMenuManager().IsFullscreen());
    EXPECT_EQ(glfwGetWindowMonitor(raw), glfwGetPrimaryMonitor());
    const GLFWvidmode* mode = glfwGetVideoMode(glfwGetPrimaryMonitor());
    ASSERT_NE(mode, nullptr);
    glfwGetWindowSize(raw, &width, &height);
    EXPECT_EQ(width, mode->width);
    EXPECT_EQ(height, mode->height);

    EngineSettings saved;
    ASSERT_TRUE(saved.Load(savedPath.string()));
    EXPECT_TRUE(saved.GetGraphics().fullscreen);
    EXPECT_EQ(saved.GetGraphics().windowWidth, 800);
    EXPECT_EQ(saved.GetGraphics().windowHeight, 600);

    ASSERT_TRUE(Execute("r_fullscreen", out));
    EXPECT_NE(out.find("Fullscreen OFF"), std::string::npos) << out;
    EXPECT_FALSE(window.IsFullscreen());
    EXPECT_FALSE(app.ProductionFullscreen());
    EXPECT_FALSE(app.GetMenuManager().IsFullscreen());
    EXPECT_EQ(glfwGetWindowMonitor(raw), nullptr);
    glfwGetWindowSize(raw, &width, &height);
    EXPECT_EQ(width, 800);
    EXPECT_EQ(height, 600);
    EngineSettings savedOff;
    ASSERT_TRUE(savedOff.Load(savedPath.string()));
    EXPECT_FALSE(savedOff.GetGraphics().fullscreen);
    EXPECT_EQ(savedOff.GetGraphics().windowWidth, 800);
    EXPECT_EQ(savedOff.GetGraphics().windowHeight, 600);
}

TEST(WindowApplication, InGameMenuSettingsSyncWithApplication) {
    GlfwGuard guard;
    if (!guard.init) GTEST_SKIP() << "glfwInit failed; window test skipped";

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        "nova_e2e_menu_settings_sync.json";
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
    EngineSettings::Graphics initialGfx = initial.GetGraphics();
    initialGfx.windowWidth = 640;
    initialGfx.windowHeight = 480;
    initialGfx.fullscreen = false;
    initial.SetGraphics(initialGfx);
    EngineSettings::Audio initialAudio = initial.GetAudio();
    initialAudio.masterVolume = 0.25f;
    initialAudio.sfxVolume = 0.3f;
    initial.SetAudio(initialAudio);
    ASSERT_TRUE(initial.Save(path.string()));

    NullFactory factory;
    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());

    GLFWwindow* raw =
        glfwCreateWindow(640, 480, "app-menu-sync", nullptr, nullptr);
    if (!raw) GTEST_SKIP() << "hidden windows unavailable";
    app.SetWindowForTesting(std::make_unique<GlfwWindow>(raw, nullptr));
    app.LoadEngineSettingsFile(path.string());
    app.SetActiveSettingsPathForTesting(path.string());

    MenuManager& menu = app.GetMenuManager();
    EXPECT_FLOAT_EQ(menu.GetMasterVolume(), 0.25f);
    EXPECT_FLOAT_EQ(menu.GetSfxVolume(), 0.3f);
    EXPECT_FALSE(menu.IsFullscreen());

    menu.SetMasterVolume(0.4f);
    EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 0.4f);
    EngineSettings saved;
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_FLOAT_EQ(saved.GetAudio().masterVolume, 0.4f);

    menu.SetSfxVolume(0.55f);
    EXPECT_FLOAT_EQ(app.ProductionAudioSfxVolume(), 0.55f);
    ASSERT_TRUE(saved.Load(path.string()));
    EXPECT_FLOAT_EQ(saved.GetAudio().sfxVolume, 0.55f);

    if (glfwGetPrimaryMonitor() != nullptr) {
        menu.SetFullscreen(true);
        EXPECT_TRUE(app.ProductionFullscreen());
        EXPECT_TRUE(menu.IsFullscreen());
        EXPECT_EQ(glfwGetWindowMonitor(raw), glfwGetPrimaryMonitor());
        ASSERT_TRUE(saved.Load(path.string()));
        EXPECT_TRUE(saved.GetGraphics().fullscreen);

        menu.SetFullscreen(false);
        EXPECT_FALSE(app.ProductionFullscreen());
        EXPECT_FALSE(menu.IsFullscreen());
        EXPECT_EQ(glfwGetWindowMonitor(raw), nullptr);
        ASSERT_TRUE(saved.Load(path.string()));
        EXPECT_FALSE(saved.GetGraphics().fullscreen);
    }
}

TEST(WindowApplication, EngineSettingsReloadAppliesToRealGlfwWindow) {
    GlfwGuard guard;
    if (!guard.init) GTEST_SKIP() << "glfwInit failed; window test skipped";

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        "nova_e2e_window_application_settings.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};

    NullFactory factory;
    Application app(factory, /*headless=*/true);
    ASSERT_TRUE(app.InitializeHeadless());

    GLFWwindow* raw =
        glfwCreateWindow(640, 480, "app-settings", nullptr, nullptr);
    if (!raw) GTEST_SKIP() << "hidden windows unavailable";
    app.SetWindowForTesting(std::make_unique<GlfwWindow>(raw, nullptr));
    IWindow& window = app.GetWindow();

    ASSERT_TRUE(WriteSettings(path, 1024, 768, false));
    app.LoadEngineSettingsFile(path.string());
    int width = 0, height = 0;
    glfwGetWindowSize(raw, &width, &height);
    EXPECT_EQ(width, 1024);
    EXPECT_EQ(height, 768);
    EXPECT_FALSE(window.IsFullscreen());
    EXPECT_FALSE(app.GetMenuManager().IsFullscreen());

    if (glfwGetPrimaryMonitor() != nullptr) {
        ASSERT_TRUE(WriteSettings(path, 960, 540, true));
        app.LoadEngineSettingsFile(path.string());
        EXPECT_TRUE(window.IsFullscreen());
        EXPECT_TRUE(app.ProductionFullscreen());
        EXPECT_TRUE(app.GetMenuManager().IsFullscreen());
        EXPECT_EQ(glfwGetWindowMonitor(raw), glfwGetPrimaryMonitor());

        ASSERT_TRUE(WriteSettings(path, 1024, 768, false));
        app.LoadEngineSettingsFile(path.string());
        EXPECT_FALSE(window.IsFullscreen());
        EXPECT_FALSE(app.ProductionFullscreen());
        EXPECT_FALSE(app.GetMenuManager().IsFullscreen());
        EXPECT_EQ(glfwGetWindowMonitor(raw), nullptr);
        glfwGetWindowSize(raw, &width, &height);
        EXPECT_EQ(width, 1024);
        EXPECT_EQ(height, 768);
    }
}
