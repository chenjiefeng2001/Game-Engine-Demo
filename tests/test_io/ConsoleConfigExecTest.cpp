// Console exec/config commands: exec runs a command file line by
// line (comments/blank skipped, ok/failed counted, recursion depth
// guarded); config save/load/reset operate on the Application-owned
// EngineSettings with immediate apply. Previously both were NYI
// stubs that reported success without doing anything.

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "Engine/Application.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/ConsolePanel.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Debug/ScreenshotCapture.h"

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

struct TempDirGuard {
    std::filesystem::path dir;
    TempDirGuard() {
        dir = std::filesystem::temp_directory_path() / "engine_console_exec_tests";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
    std::string File(const char* name) const { return (dir / name).string(); }
    void Write(const char* name, const std::string& content) const {
        std::ofstream f(File(name));
        f << content;
    }
};

} // namespace

TEST(ConsoleExec, MissingFileReportsOpenFailure) {
    TempDirGuard guard;
    std::string out;
    ASSERT_TRUE(Execute(("exec " + guard.File("does_not_exist.cfg")).c_str(), out));
    EXPECT_NE(out.find("Cannot open script"), std::string::npos) << out;
}

TEST(ConsoleExec, RunsLinesSkipsCommentsAndCounts) {
    TempDirGuard guard;
    guard.Write("autoexec.cfg",
                "# a comment\n"
                "\n"
                "s_volume 0.5\n"
                "bogus_command_xyz\n"
                "r_fps 90\n");
    std::string out;
    ASSERT_TRUE(Execute(("exec " + guard.File("autoexec.cfg")).c_str(), out));
    EXPECT_NE(out.find("2 ok, 1 failed"), std::string::npos) << out;
}

TEST(ConsoleExec, WithHeadlessApplicationAppliesEffects) {
    TempDirGuard guard;
    guard.Write("apply.cfg",
                "s_volume 0.25\n"
                "r_fps 90\n");
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        std::string out;
        ASSERT_TRUE(Execute(("exec " + guard.File("apply.cfg")).c_str(), out));
        EXPECT_NE(out.find("2 ok, 0 failed"), std::string::npos) << out;
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 0.25f);
        EXPECT_EQ(app.ProductionTargetFpsCap(), 90);
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}

TEST(ConsoleConfig, NoApplicationReportsUnavailable) {
    ASSERT_EQ(Application::GetInstance(), nullptr);
    std::string out;
    ASSERT_TRUE(Execute("config save", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("config reset", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
}

TEST(ConsoleLog, LevelGlobalAndPerCategory) {
    std::string out;
    ASSERT_TRUE(Execute("log level warn", out));
    EXPECT_NE(out.find("warn"), std::string::npos) << out;
    ASSERT_TRUE(Execute("log level Physics error", out));
    EXPECT_NE(out.find("Physics"), std::string::npos) << out;
    EXPECT_NE(out.find("error"), std::string::npos) << out;
    ASSERT_TRUE(Execute("log level bogus", out));
    EXPECT_NE(out.find("Invalid log level"), std::string::npos) << out;
    ASSERT_TRUE(Execute("log status", out));
    EXPECT_NE(out.find("write-only"), std::string::npos) << out;
    ASSERT_TRUE(Execute("log filter foo", out));
    EXPECT_NE(out.find("No keyword filter support"), std::string::npos) << out;
    // Restore a neutral global level for later suites in this process.
    ASSERT_TRUE(Execute("log level info", out));
}

TEST(ConsoleQuit, NoApplicationReportsUnavailable) {
    ASSERT_EQ(Application::GetInstance(), nullptr);
    std::string out;
    ASSERT_TRUE(Execute("quit", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("exit", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
}

TEST(ConsoleQuit, HeadlessApplicationCannotQuit) {
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_FALSE(app.RequestQuit());
        std::string out;
        ASSERT_TRUE(Execute("quit", out));
        EXPECT_NE(out.find("headless"), std::string::npos) << out;
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}

TEST(ConsoleScreenshot, NoFrameYetReportsUnavailable) {
    ScreenshotCapture::Clear();
    TempDirGuard guard;
    std::string out;
    ASSERT_TRUE(Execute(("screenshot " + guard.File("none.png")).c_str(), out));
    EXPECT_NE(out.find("No captured frame"), std::string::npos) << out;
}

TEST(ConsoleScreenshot, SavesCapturedFrameAsTga) {
    TempDirGuard guard;
    // 2x2 RGBA frame with distinct pixels.
    const uint8_t px[16] = {
        255, 0, 0, 255, 0, 255, 0, 255,
        0, 0, 255, 255, 255, 255, 0, 255,
    };
    ScreenshotCapture::CaptureFrame(2, 2, px, 4);
    const std::string base = guard.File("shot");
    std::string out;
    ASSERT_TRUE(Execute(("screenshot " + base).c_str(), out));
    EXPECT_NE(out.find("saved to"), std::string::npos) << out;
    EXPECT_NE(out.find(".tga"), std::string::npos) << out;

    const std::string tgaPath = base + ".tga";
    ASSERT_TRUE(std::filesystem::exists(tgaPath));
    std::ifstream in(tgaPath, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
    ASSERT_EQ(bytes.size(), 18u + 2u * 2u * 3u); // header + RGB24 payload
    EXPECT_EQ(static_cast<uint8_t>(bytes[2]), 2); // TGA truecolor
    EXPECT_EQ(static_cast<uint8_t>(bytes[12]) +
                  (static_cast<uint8_t>(bytes[13]) << 8),
              2); // width
    ScreenshotCapture::Clear();
}

TEST(ConsoleHeight, NoPanelReportsUnavailable) {
    ASSERT_EQ(Application::GetConsolePanel(), nullptr);
    std::string out;
    ASSERT_TRUE(Execute("con_height 0.75", out));
    EXPECT_NE(out.find("No console panel registered"), std::string::npos) << out;
}

TEST(ConsoleHeight, WithRegisteredPanel) {
    ConsolePanel panel;
    struct PanelGuard {
        ~PanelGuard() { Application::SetConsolePanel(nullptr); }
    } guard;
    Application::SetConsolePanel(&panel);

    std::string out;
    ASSERT_TRUE(Execute("con_height", out));
    EXPECT_NE(out.find("0.500000"), std::string::npos) << out;

    ASSERT_TRUE(Execute("con_height 0.75", out));
    EXPECT_FLOAT_EQ(panel.GetHeightRatio(), 0.75f);
    EXPECT_NE(out.find("0.750000"), std::string::npos) << out;

    ASSERT_TRUE(Execute("con_height 2", out));
    EXPECT_FLOAT_EQ(panel.GetHeightRatio(), 1.0f);

    ASSERT_TRUE(Execute("con_height -1", out));
    EXPECT_NE(out.find("Invalid height ratio"), std::string::npos) << out;
    EXPECT_FLOAT_EQ(panel.GetHeightRatio(), 1.0f);
}

TEST(ConsoleConfig, SaveLoadResetRoundTrip) {
    TempDirGuard guard;
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        const std::string savedPath = guard.File("saved.json");
        const std::string craftedPath = guard.File("crafted.json");

        std::string out;
        ASSERT_TRUE(Execute(("config save " + savedPath).c_str(), out));
        EXPECT_TRUE(std::filesystem::exists(savedPath)) << out;

        // Craft a settings file with a distinctive master volume.
        EngineSettings src;
        EngineSettings::Audio audio = src.GetAudio();
        audio.masterVolume = 0.25f;
        src.SetAudio(audio);
        ASSERT_TRUE(src.Save(craftedPath));

        ASSERT_TRUE(Execute(("config load " + craftedPath).c_str(), out));
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 0.25f);

        ASSERT_TRUE(Execute("config reset", out));
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 1.0f);

        ASSERT_TRUE(Execute("config bogus", out));
        EXPECT_NE(out.find("Unknown subcommand"), std::string::npos) << out;
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}
