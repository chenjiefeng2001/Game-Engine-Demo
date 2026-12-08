// E2.3 native IBL bake evidence.
//
// This test exercises the real OpenGL IBLBaker against the committed Radiance
// HDR, on a hidden production-style context. It proves:
//   1. stbi_loadf reads the .hdr and the equirect -> cubemap pass runs.
//   2. Irradiance / prefilter / BRDF LUT framebuffers are complete.
//   3. The baked irradiance cube contains real, finite, non-zero energy.
//   4. A missing HDR fails honestly instead of fabricating a cubemap.

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "Engine/Core/RenderResources/Texture.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "Engine/Platform/GlfwLifetime.h"
#include "Engine/Rendering/IBLBaker.h"

namespace {

constexpr const char* kEnvironmentPath =
    "assets/environment/studio_small_09_1k.hdr";

struct GlFixture {
    std::unique_ptr<Engine::OpenGLGraphicsFactory> factory;

    ~GlFixture() {
        if (factory) {
            factory->UncurrentPersistentContext();
            factory.reset();
        }
    }

    bool Setup(std::string& failure) {
        if (!Engine::RegisterGlfwOwnerThread()) {
            failure = "RegisterGlfwOwnerThread";
            return false;
        }
        factory = std::make_unique<Engine::OpenGLGraphicsFactory>(true);
        if (!factory->InitializePersistentHiddenContext(64, 64)) {
            failure = "InitializePersistentHiddenContext: " +
                      factory->GetLastError();
            return false;
        }
        if (!factory->MakePersistentContextCurrent()) {
            failure = "MakePersistentContextCurrent";
            return false;
        }
        return true;
    }
};

} // namespace

TEST(IBLBakerTest, CommittedHdrBakesRealIrradianceAndPrefilter) {
    GlFixture fixture;
    std::string failure;
    ASSERT_TRUE(fixture.Setup(failure)) << failure;

    // Declared after the factory so the baker (and its GL texture wrappers)
    // is destroyed while the context still exists.
    Engine::Rendering::IBLBaker baker;
    ASSERT_TRUE(baker.Initialize(*fixture.factory, kEnvironmentPath))
        << "HDR load or bake shader compilation failed";
    EXPECT_TRUE(baker.IsInitialized());
    EXPECT_GT(baker.EnvironmentSize(), 0u);

    ASSERT_TRUE(baker.ComputeAll()) << "one of the convolution passes failed";
    ASSERT_TRUE(baker.IsComputed());

    const auto& result = baker.GetResult();
    ASSERT_NE(result.irradianceMap, nullptr);
    ASSERT_NE(result.prefilteredMap, nullptr);
    ASSERT_NE(result.brdfLUT, nullptr);
    EXPECT_EQ(result.irradianceMap->GetWidth(), 32u);
    EXPECT_EQ(result.irradianceMap->GetHeight(), 32u);
    EXPECT_EQ(result.prefilteredMap->GetWidth(), 128u);
    EXPECT_EQ(result.brdfLUT->GetWidth(), 256u);
    EXPECT_EQ(result.brdfLUT->GetHeight(), 256u);

    float r = 0.0f, g = 0.0f, b = 0.0f;
    ASSERT_TRUE(baker.ReadIrradianceAverageForTesting(r, g, b))
        << "glGetTexImage readback of the irradiance cube failed";
    EXPECT_TRUE(std::isfinite(r));
    EXPECT_TRUE(std::isfinite(g));
    EXPECT_TRUE(std::isfinite(b));
    EXPECT_GT(r + g + b, 0.0f)
        << "baked irradiance is black; the HDR never reached the shader";
}

TEST(IBLBakerTest, MissingHdrFailsWithoutFabricatingACubemap) {
    GlFixture fixture;
    std::string failure;
    ASSERT_TRUE(fixture.Setup(failure)) << failure;

    Engine::Rendering::IBLBaker baker;
    EXPECT_FALSE(baker.Initialize(*fixture.factory,
                                  "assets/environment/does_not_exist.hdr"));
    EXPECT_FALSE(baker.IsInitialized());
    EXPECT_FALSE(baker.IsComputed());
    EXPECT_FALSE(baker.GetResult().IsValid());

    float r = 0.0f, g = 0.0f, b = 0.0f;
    EXPECT_FALSE(baker.ReadIrradianceAverageForTesting(r, g, b));
}
