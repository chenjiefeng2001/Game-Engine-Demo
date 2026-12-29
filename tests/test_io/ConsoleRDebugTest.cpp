// r_debug console command (9.269): drives the Application's
// production ViewMode (the phys_pause singleton pattern). Modes are
// limited to channels the production shader implements; uv reports
// unsupported instead of pretending.

#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <string>

#include "Engine/Application.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Core/ViewMode.h"
#include "Engine/Editor/ViewModePanel.h"
#include "Engine/PerformanceWindow.h"
#include "Engine/Core/PostProcessingDebug.h"
#include "Engine/Rendering/GPUParticleSystem.h"

using namespace Engine;

namespace {

// Same headless stub factory as ConsolePhysTest.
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

TEST(ConsoleRDebug, ApplicationRejectsInvalidProductionExposure) {
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_TRUE(app.SetProductionExposure(2.5f));
        EXPECT_FLOAT_EQ(app.ProductionExposure(), 2.5f);
        EXPECT_FALSE(app.SetProductionExposure(0.0f));
        EXPECT_FLOAT_EQ(app.ProductionExposure(), 2.5f);
        EXPECT_FALSE(app.SetProductionExposure(100.0f));
        EXPECT_FLOAT_EQ(app.ProductionExposure(), 2.5f);
        EXPECT_FALSE(app.SetProductionExposure(
            std::numeric_limits<float>::quiet_NaN()));
        EXPECT_FLOAT_EQ(app.ProductionExposure(), 2.5f);
        EXPECT_TRUE(app.SetProductionExposure(1.0f));
        EXPECT_FLOAT_EQ(app.ProductionExposure(), 1.0f);
    }
}

TEST(ConsoleRDebug, ApplicationRejectsUnsupportedProductionViewMode) {
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_TRUE(app.SetProductionViewMode(ViewMode::Rendered));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Rendered);
        EXPECT_FALSE(app.SetProductionViewMode(ViewMode::ShadedWireframe));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Rendered);
        EXPECT_FALSE(app.SetProductionViewMode(ViewMode::GBuffer_Velocity));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Rendered);
        EXPECT_FALSE(app.SetProductionViewMode(ViewMode::Overdraw));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Rendered);
        EXPECT_TRUE(app.SetProductionViewMode(ViewMode::Normal));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Normal);
    }
}

TEST(ConsoleRDebug, ViewModePanelOnlyOffersProductionSupportedModes) {
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::Normal));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::Unlit));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::Wireframe));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::XRay));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::Cavity));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::GBuffer_Normal));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::GBuffer_AO));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::LightingOnly));
    EXPECT_TRUE(ViewModePanel::IsModeSupported(ViewMode::Rendered));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::ShadedWireframe));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::GBuffer_Velocity));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::LightmapDensity));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::Overdraw));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::ShaderComplexity));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::LODColoration));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::CollisionDebug));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::UVOverlap));
    EXPECT_FALSE(ViewModePanel::IsModeSupported(ViewMode::VertexOverdraw));
    EXPECT_TRUE(PerformanceWindow::IsViewModeExposed(ViewMode::XRay));
    EXPECT_TRUE(PerformanceWindow::IsViewModeExposed(ViewMode::Cavity));
    EXPECT_TRUE(PerformanceWindow::IsViewModeExposed(ViewMode::Rendered));
    EXPECT_FALSE(PerformanceWindow::IsViewModeExposed(ViewMode::ShaderComplexity));
    EXPECT_FALSE(PerformanceWindow::IsViewModeExposed(ViewMode::GBuffer_Velocity));
}

TEST(ConsoleRDebug, WithoutApplicationReportsUnavailable) {
    ASSERT_EQ(Application::GetInstance(), nullptr);
    std::string out;
    ASSERT_TRUE(Execute("r_debug", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
    ASSERT_TRUE(Execute("r_debug normals", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;
}

TEST(ConsoleRDebug, DrivesProductionViewMode) {
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Normal);

        std::string out;
        ASSERT_TRUE(Execute("r_debug", out));
        EXPECT_NE(out.find("Lit (Normal)"), std::string::npos) << out;

        ASSERT_TRUE(Execute("r_debug normals", out));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::GBuffer_Normal) << out;
        EXPECT_NE(out.find("Normal"), std::string::npos) << out;

        // uv has no production-shader channel: honest refusal, mode kept.
        ASSERT_TRUE(Execute("r_debug uv", out));
        EXPECT_NE(out.find("not implemented"), std::string::npos) << out;
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::GBuffer_Normal);

        ASSERT_TRUE(Execute("r_debug bogus", out));
        EXPECT_NE(out.find("Invalid render debug mode"), std::string::npos) << out;
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::GBuffer_Normal);

        ASSERT_TRUE(Execute("r_debug lighting", out));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::LightingOnly) << out;

        ASSERT_TRUE(Execute("r_debug none", out));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Normal) << out;
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}

TEST(ConsoleRDebug, TaaToggleDefaultsOffAndDrivesApplication) {
    std::string out;
    ASSERT_TRUE(Execute("r_taa on", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;

    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_FALSE(app.ProductionTaaEnabled()) << "TAA is opt-in";

        ASSERT_TRUE(Execute("r_taa", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;

        ASSERT_TRUE(Execute("r_taa on", out));
        EXPECT_TRUE(app.ProductionTaaEnabled()) << out;
        ASSERT_TRUE(Execute("r_taa", out));
        EXPECT_NE(out.find("ON"), std::string::npos) << out;

        ASSERT_TRUE(Execute("r_taa bogus", out));
        EXPECT_NE(out.find("Invalid r_taa argument"), std::string::npos) << out;
        EXPECT_TRUE(app.ProductionTaaEnabled()) << "invalid arg keeps the mode";

        ASSERT_TRUE(Execute("r_taa off", out));
        EXPECT_FALSE(app.ProductionTaaEnabled()) << out;
    }
}

TEST(ConsoleRDebug, AaSelectionDerivesBothProductionFlags) {
    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_EQ(app.ProductionAAType(), AAType::FXAA) << "default is FXAA";

        app.SetProductionAAType(AAType::TAA);
        EXPECT_TRUE(app.ProductionTaaEnabled());
        EXPECT_FALSE(app.ProductionFxaaEnabled());
        EXPECT_EQ(app.ProductionAAType(), AAType::TAA);

        app.SetProductionAAType(AAType::None);
        EXPECT_FALSE(app.ProductionTaaEnabled());
        EXPECT_FALSE(app.ProductionFxaaEnabled());
        EXPECT_EQ(app.ProductionAAType(), AAType::None);

        // SMAA is unimplemented and MSAA is configured via r_aa: rejected.
        app.SetProductionAAType(AAType::SMAA);
        EXPECT_EQ(app.ProductionAAType(), AAType::None);
        app.SetProductionAAType(AAType::MSAA);
        EXPECT_EQ(app.ProductionAAType(), AAType::None);

        // r_taa shares the same derivation (console and UI cannot disagree).
        std::string out;
        ASSERT_TRUE(Execute("r_taa on", out));
        EXPECT_EQ(app.ProductionAAType(), AAType::TAA);
        ASSERT_TRUE(Execute("r_taa off", out));
        EXPECT_EQ(app.ProductionAAType(), AAType::FXAA);
    }
}

TEST(ConsoleRDebug, BloomToggleDefaultsOffAndDrivesApplication) {
    std::string out;
    ASSERT_TRUE(Execute("r_bloom on", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;

    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_FALSE(app.ProductionBloomEnabled()) << "bloom is opt-in";
        ASSERT_TRUE(Execute("r_bloom", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;
        ASSERT_TRUE(Execute("r_bloom on", out));
        EXPECT_TRUE(app.ProductionBloomEnabled()) << out;
        ASSERT_TRUE(Execute("r_bloom bogus", out));
        EXPECT_NE(out.find("Invalid r_bloom argument"), std::string::npos) << out;
        EXPECT_TRUE(app.ProductionBloomEnabled()) << "invalid arg keeps the mode";
        ASSERT_TRUE(Execute("r_bloom off", out));
        EXPECT_FALSE(app.ProductionBloomEnabled()) << out;

        // Parameters are sanitized (UI sliders write the same setters).
        app.SetProductionBloomThreshold(2.0f);
        EXPECT_FLOAT_EQ(app.ProductionBloomThreshold(), 1.0f);
        app.SetProductionBloomThreshold(-1.0f);
        EXPECT_FLOAT_EQ(app.ProductionBloomThreshold(), 0.0f);
        app.SetProductionBloomIntensity(9.0f);
        EXPECT_FLOAT_EQ(app.ProductionBloomIntensity(), 5.0f);
        app.SetProductionBloomIntensity(-2.0f);
        EXPECT_FLOAT_EQ(app.ProductionBloomIntensity(), 0.0f);
    }
}

TEST(ConsoleRDebug, StatsReportRealCountersOrUnavailability) {
    std::string out;
    ASSERT_TRUE(Execute("r_stats", out));
    EXPECT_NE(out.find("No render context"), std::string::npos) << out;

    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        ASSERT_TRUE(Execute("r_stats", out));
        if (app.GetRenderContext()) {
            EXPECT_NE(out.find("Draw calls"), std::string::npos) << out;
        } else {
            EXPECT_NE(out.find("No render context"), std::string::npos) << out;
        }
        // Never the old placeholder text.
        EXPECT_EQ(out.find("check Performance window"), std::string::npos) << out;
    }
}

TEST(ConsoleRDebug, WireframeToggleDrivesProductionViewMode) {
    std::string out;
    ASSERT_TRUE(Execute("r_wireframe on", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;

    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());

        ASSERT_TRUE(Execute("r_wireframe", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;

        ASSERT_TRUE(Execute("r_wireframe on", out));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Wireframe) << out;
        EXPECT_NE(out.find("ON"), std::string::npos) << out;

        ASSERT_TRUE(Execute("r_wireframe", out));
        EXPECT_NE(out.find("ON"), std::string::npos) << out;

        ASSERT_TRUE(Execute("r_wireframe bogus", out));
        EXPECT_NE(out.find("Invalid wireframe argument"), std::string::npos) << out;
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Wireframe);

        ASSERT_TRUE(Execute("r_wireframe off", out));
        EXPECT_EQ(app.ProductionViewMode(), ViewMode::Normal) << out;
    }
    EXPECT_EQ(Application::GetInstance(), nullptr);
}

TEST(ConsoleRDebug, ParticlesToggleDefaultsOffAndReportsUnavailableWithoutDevice) {
    std::string out;
    ASSERT_TRUE(Execute("r_particles on", out));
    EXPECT_NE(out.find("No application instance"), std::string::npos) << out;

    StubFactory factory;
    {
        Application app(factory, /*headless=*/true);
        ASSERT_TRUE(app.InitializeHeadless());
        EXPECT_FALSE(app.ProductionParticlesEnabled())
            << "production particles are opt-in";
        EXPECT_FALSE(app.ProductionParticlesReady());
        EXPECT_EQ(app.ProductionParticleActiveCount(), 0u);

        ASSERT_TRUE(Execute("r_particles", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;
        EXPECT_NE(out.find("not configured"), std::string::npos) << out;

        ASSERT_TRUE(Execute("r_particles on", out));
        EXPECT_NE(out.find("unavailable"), std::string::npos) << out;
        EXPECT_FALSE(app.ProductionParticlesEnabled())
            << "failed configure must not flip the flag";
        EXPECT_FALSE(app.ConfigureProductionParticles(GPUParticleConfig{}));

        ASSERT_TRUE(Execute("r_particles bogus", out));
        EXPECT_NE(out.find("Invalid r_particles argument"), std::string::npos)
            << out;
        EXPECT_FALSE(app.ProductionParticlesEnabled());

        ASSERT_TRUE(Execute("r_particles off", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;
    }
}

