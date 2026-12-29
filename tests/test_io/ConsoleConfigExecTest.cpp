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
#include <stb_image.h>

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

    // Explicit .png writes a real PNG (top-down orientation) instead of TGA
    // bytes under a mislabeled extension.
    const std::string namedPng = guard.File("shot_named.png");
    ASSERT_TRUE(Execute(("screenshot " + namedPng).c_str(), out));
    EXPECT_NE(out.find("saved to"), std::string::npos) << out;
    EXPECT_NE(out.find("shot_named.png"), std::string::npos) << out;
    EXPECT_TRUE(std::filesystem::exists(namedPng));
    EXPECT_FALSE(std::filesystem::exists(guard.File("shot_named.tga")));
    {
        std::ifstream pngIn(namedPng, std::ios::binary);
        std::vector<char> pngBytes((std::istreambuf_iterator<char>(pngIn)),
                                   std::istreambuf_iterator<char>());
        ASSERT_GE(pngBytes.size(), 8u);
        EXPECT_EQ(static_cast<uint8_t>(pngBytes[0]), 0x89);
        EXPECT_EQ(static_cast<uint8_t>(pngBytes[1]), 0x50);
        EXPECT_EQ(static_cast<uint8_t>(pngBytes[2]), 0x4E);
        EXPECT_EQ(static_cast<uint8_t>(pngBytes[3]), 0x47);
    }
    int pw = 0, ph = 0, pch = 0;
    unsigned char* decoded = stbi_load(namedPng.c_str(), &pw, &ph, &pch, 3);
    ASSERT_NE(decoded, nullptr);
    EXPECT_EQ(pw, 2);
    EXPECT_EQ(ph, 2);
    // Captured rows are bottom-up; PNG must be top-down:
    // top row = blue, yellow; bottom row = red, green.
    EXPECT_EQ(decoded[0], 0);
    EXPECT_EQ(decoded[1], 0);
    EXPECT_EQ(decoded[2], 255);
    EXPECT_EQ(decoded[3], 255);
    EXPECT_EQ(decoded[4], 255);
    EXPECT_EQ(decoded[5], 0);
    EXPECT_EQ(decoded[6], 255);
    EXPECT_EQ(decoded[7], 0);
    EXPECT_EQ(decoded[8], 0);
    EXPECT_EQ(decoded[9], 0);
    EXPECT_EQ(decoded[10], 255);
    EXPECT_EQ(decoded[11], 0);
    stbi_image_free(decoded);
    ScreenshotCapture::Clear();
}

TEST(ConsoleScreenshot, PngEncoderSplitsWideScanlinesAcrossStoredBlocks) {
    TempDirGuard guard;
    constexpr int kWidth = 22000;  // row bytes 66001 > 65535
    std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * 3u, 0);
    const auto setPixel = [&](int x, uint8_t r, uint8_t g, uint8_t b) {
        const size_t off = static_cast<size_t>(x) * 3u;
        pixels[off + 0] = r;
        pixels[off + 1] = g;
        pixels[off + 2] = b;
    };
    setPixel(0, 1, 2, 3);
    setPixel(21844, 100, 110, 120);  // near the stored-block boundary
    setPixel(kWidth - 1, 250, 251, 252);
    ScreenshotCapture::CaptureFrame(kWidth, 1, pixels.data(), 3);
    const std::string path = guard.File("wide_shot.png");
    std::string out;
    ASSERT_TRUE(Execute(("screenshot " + path).c_str(), out));
    EXPECT_NE(out.find("saved to"), std::string::npos) << out;
    int w = 0, h = 0, ch = 0;
    unsigned char* decoded = stbi_load(path.c_str(), &w, &h, &ch, 3);
    ASSERT_NE(decoded, nullptr);
    EXPECT_EQ(w, kWidth);
    EXPECT_EQ(h, 1);
    EXPECT_EQ(decoded[0], 1);
    EXPECT_EQ(decoded[1], 2);
    EXPECT_EQ(decoded[2], 3);
    const size_t mid = 21844u * 3u;
    EXPECT_EQ(decoded[mid + 0], 100);
    EXPECT_EQ(decoded[mid + 1], 110);
    EXPECT_EQ(decoded[mid + 2], 120);
    const size_t last = static_cast<size_t>(kWidth - 1) * 3u;
    EXPECT_EQ(decoded[last + 0], 250);
    EXPECT_EQ(decoded[last + 1], 251);
    EXPECT_EQ(decoded[last + 2], 252);
    stbi_image_free(decoded);
    ScreenshotCapture::Clear();
}

TEST(ConsoleScreenshot, NormalizesExtensionToTga) {
    EXPECT_EQ(ScreenshotCapture::EnsureTgaExtension("shots/shot"),
              "shots/shot.tga");
    EXPECT_EQ(ScreenshotCapture::EnsureTgaExtension("shots/shot.png"),
              "shots/shot.tga");
    EXPECT_EQ(ScreenshotCapture::EnsureTgaExtension("shots/shot.TGA"),
              "shots/shot.TGA");
    EXPECT_EQ(ScreenshotCapture::EnsureTgaExtension("shots.v1/shot"),
              "shots.v1/shot.tga");
    EXPECT_EQ(ScreenshotCapture::EnsureTgaExtension(""), "");
    EXPECT_EQ(ScreenshotCapture::ResolveScreenshotPath("shots/shot.png"),
              "shots/shot.png");
    EXPECT_EQ(ScreenshotCapture::ResolveScreenshotPath("shots/shot.PNG"),
              "shots/shot.PNG");
    EXPECT_EQ(ScreenshotCapture::ResolveScreenshotPath("shots/shot.tga"),
              "shots/shot.tga");
    EXPECT_EQ(ScreenshotCapture::ResolveScreenshotPath("shots/shot.bmp"),
              "shots/shot.tga");
    EXPECT_EQ(ScreenshotCapture::ResolveScreenshotPath("shots/shot"),
              "shots/shot.tga");
}

TEST(ConsoleMemoryPanel, TogglesApplicationMemoryPanel) {
    ASSERT_EQ(Application::GetInstance(), nullptr);
    std::string out;
    ASSERT_TRUE(Execute("memory_panel", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;

    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        MemoryPanel& panel = app.GetMemoryPanel();
        EXPECT_FALSE(panel.IsVisible());
        ASSERT_TRUE(Execute("memory_panel", out));
        EXPECT_NE(out.find("ON"), std::string::npos) << out;
        EXPECT_TRUE(panel.IsVisible());
        ASSERT_TRUE(Execute("memory_panel off", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;
        EXPECT_FALSE(panel.IsVisible());
        ASSERT_TRUE(Execute("memory_panel on", out));
        EXPECT_TRUE(panel.IsVisible());
        ASSERT_TRUE(Execute("memory_panel bogus", out));
        EXPECT_NE(out.find("Invalid memory_panel argument"), std::string::npos)
            << out;
        EXPECT_TRUE(panel.IsVisible());
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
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
