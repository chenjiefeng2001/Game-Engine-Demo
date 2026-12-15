// Console audio commands (s_volume/s_mute/s_debug/s_restart):
// previously NYI stubs. Now wired to the Application-owned audio
// engine state: without an Application they report unavailability;
// with a headless Application the volume/mute cache semantics are
// pinned (device stays absent headless, restart reports so).

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "Engine/Application.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"

using namespace Engine;

namespace {

// Headless Application never touches the factory beyond storing it
// (all subsystem inits early-return when headless), so nulls suffice.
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

TEST(ConsoleAudio, NoApplicationReportsUnavailable) {
    ASSERT_EQ(Application::GetInstance(), nullptr)
        << "test assumes no live Application in test_io process";
    std::string out;
    ASSERT_TRUE(Execute("s_volume 0.5", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("s_mute", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("s_debug", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("s_restart", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
}

TEST(ConsoleAudio, VolumeMuteDebugRestartWithHeadlessApplication) {
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        ASSERT_EQ(Application::GetInstance(), &app);
        ASSERT_FALSE(app.ProductionAudioReady()); // headless: no device

        std::string out;
        ASSERT_TRUE(Execute("s_volume", out));
        EXPECT_NE(out.find("100%"), std::string::npos) << out;

        ASSERT_TRUE(Execute("s_volume 0.35", out));
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 0.35f);
        EXPECT_NE(out.find("35%"), std::string::npos) << out;

        // Out-of-range clamps; invalid text leaves value unchanged.
        ASSERT_TRUE(Execute("s_volume 2.5", out));
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 1.0f);
        ASSERT_TRUE(Execute("s_volume banana", out));
        EXPECT_NE(out.find("Invalid volume"), std::string::npos) << out;
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 1.0f);

        // Mute remembers and restores.
        ASSERT_TRUE(Execute("s_mute", out));
        EXPECT_TRUE(app.ProductionAudioMuted());
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 0.0f);
        ASSERT_TRUE(Execute("s_volume", out));
        EXPECT_NE(out.find("[muted]"), std::string::npos) << out;
        ASSERT_TRUE(Execute("s_mute", out));
        EXPECT_FALSE(app.ProductionAudioMuted());
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 1.0f);

        // Explicit volume set clears mute.
        app.SetProductionAudioMuted(true);
        ASSERT_TRUE(app.ProductionAudioMuted());
        ASSERT_TRUE(Execute("s_volume 0.5", out));
        EXPECT_FALSE(app.ProductionAudioMuted());
        EXPECT_FLOAT_EQ(app.ProductionAudioMasterVolume(), 0.5f);

        // Production one-shot dispatch requires a ready engine.
        AudioClip clip;
        EXPECT_FALSE(app.PlayProductionOneShot(clip, Audio::AudioBus::Sfx));

        ASSERT_TRUE(Execute("s_debug", out));
        EXPECT_NE(out.find("ready=false"), std::string::npos) << out;
        EXPECT_NE(out.find("headless=true"), std::string::npos) << out;
        EXPECT_NE(out.find("channels=32"), std::string::npos) << out;
        EXPECT_NE(out.find("active one-shots: 0"), std::string::npos) << out;
        EXPECT_NE(out.find("hi-z culled (last frame): 0"), std::string::npos) << out;

        ASSERT_TRUE(Execute("s_restart", out));
        EXPECT_NE(out.find("Headless"), std::string::npos) << out;
        EXPECT_FALSE(app.ProductionAudioReady());
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}
