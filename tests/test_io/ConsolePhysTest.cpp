// Console physics commands (phys_pause/phys_speed): previously NYI
// stubs. phys_pause toggles PauseReason::Physics on the Application
// pause controller (the simulation-dispatch gate); phys_speed drives
// the global Time timescale. Without an Application they report
// unavailability (phys_speed's no-arg form still reports the live
// timescale, which needs no Application).

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "Engine/Application.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Platform/PlatformUtils.h"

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

struct TimeScaleGuard {
    ~TimeScaleGuard() { Time::SetTimeScale(1.0f); }
};

} // namespace

TEST(ConsolePhys, PauseWithoutApplicationReportsUnavailable) {
    ASSERT_EQ(Application::GetInstance(), nullptr);
    std::string out;
    ASSERT_TRUE(Execute("phys_pause", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
}

TEST(ConsolePhys, PauseAndSpeedWithHeadlessApplication) {
    TimeScaleGuard guard;
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        PauseController& pause = app.GetPauseController();
        EXPECT_FALSE(pause.HasReason(PauseReason::Physics));

        std::string out;
        ASSERT_TRUE(Execute("phys_pause", out));
        EXPECT_NE(out.find("paused"), std::string::npos) << out;
        EXPECT_TRUE(pause.HasReason(PauseReason::Physics));
        EXPECT_TRUE(pause.IsPaused());

        ASSERT_TRUE(Execute("phys_pause", out));
        EXPECT_NE(out.find("resumed"), std::string::npos) << out;
        EXPECT_FALSE(pause.HasReason(PauseReason::Physics));
        EXPECT_FALSE(pause.IsPaused());

        // Speed sets the live global timescale; no-arg reports it.
        ASSERT_TRUE(Execute("phys_speed 2.5", out));
        EXPECT_FLOAT_EQ(Time::GetTimeScale(), 2.5f);
        EXPECT_NE(out.find("2.500000"), std::string::npos) << out;
        ASSERT_TRUE(Execute("phys_speed", out));
        EXPECT_NE(out.find("2.500000"), std::string::npos) << out;

        // Non-positive / invalid multipliers rejected, scale unchanged.
        ASSERT_TRUE(Execute("phys_speed 0", out));
        EXPECT_NE(out.find("Invalid multiplier"), std::string::npos) << out;
        EXPECT_FLOAT_EQ(Time::GetTimeScale(), 2.5f);
        ASSERT_TRUE(Execute("phys_speed -1", out));
        EXPECT_NE(out.find("Invalid multiplier"), std::string::npos) << out;
        EXPECT_FLOAT_EQ(Time::GetTimeScale(), 2.5f);
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}
