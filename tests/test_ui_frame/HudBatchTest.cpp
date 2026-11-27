// UI-BATCH-1 gate: proves GameHUD::Render submits the whole HUD as ONE
// DrawElements, i.e. the per-glyph Commit() loop is gone.
//
// The proof deliberately uses the real production path:
//   OpenGLGraphicsFactory (persistent hidden context) -> GameHUD -> IPrimitiveBatch
//   -> IRenderContext::GetAndResetDrawCallCount()
// Nothing is stubbed, so a regression that reintroduces per-line Commit()
// shows up as drawCalls > 1 and fails here.
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/Platform/GlfwLifetime.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Rendering/GameHUD.h"
#include "Engine/Rendering/TextRenderer.h"

namespace {

class HudBatchFixture : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        if (!Engine::RegisterGlfwOwnerThread()) return;
        s_Factory = std::make_unique<Engine::OpenGLGraphicsFactory>(true);
        if (!s_Factory->InitializePersistentHiddenContext(64, 64)) {
            s_Factory.reset();
            return;
        }
        if (!s_Factory->MakePersistentContextCurrent()) {
            s_Factory.reset();
            return;
        }
        s_Context = std::make_unique<Engine::OpenGLContext>(
            s_Factory->GetPersistentWindow(), s_Factory->GetGLContext());
    }

    static void TearDownTestSuite() {
        s_Context.reset();
        if (s_Factory) {
            s_Factory->ShutdownPersistentContext();
        }
        s_Factory.reset();
    }

    void SetUp() override {
        if (!s_Context) GTEST_SKIP() << "no GL context available on this runner";
    }

    static std::unique_ptr<Engine::OpenGLGraphicsFactory> s_Factory;
    static std::unique_ptr<Engine::OpenGLContext> s_Context;
};

std::unique_ptr<Engine::OpenGLGraphicsFactory> HudBatchFixture::s_Factory;
std::unique_ptr<Engine::OpenGLContext> HudBatchFixture::s_Context;

// A HUD with 5 stat lines + a centered custom line used to issue 6 DrawCalls
// (one per DrawText call). It must now be exactly 1.
TEST_F(HudBatchFixture, FullHudIsSingleDrawCall) {
    Engine::GameHUD hud;
    ASSERT_TRUE(hud.Initialize(*s_Factory, *s_Context)) << "HUD init failed";

    hud.UpdateScreenSize(1280.0f, 720.0f);
    hud.SetFlags(Engine::HUDTextFlags::All);
    hud.SetVisible(true);
    hud.SetFPS(60.0f);
    hud.SetFrameTime(16.6f);
    hud.SetDrawCalls(7);
    hud.SetObjectCount(120);
    hud.SetVisibleCount(80);
    hud.SetMemoryUsage(64ull * 1024ull * 1024ull);
    hud.SetPosition(Engine::Vec3(1.0f, 2.0f, 3.0f));
    hud.SetCustomText("batch gate: whole HUD in one submit");

    auto batch = s_Factory->CreatePrimitiveBatch(65536);
    ASSERT_TRUE(batch != nullptr);
    // The factory cannot know which context owns the counter for a manually
    // created batch, so bind it explicitly (MeshRenderer does the same in
    // production). Without this the submission is invisible to the counter.
    batch->SetDrawCallSink(s_Context.get());

    (void)s_Context->GetAndResetDrawCallCount(); // start from a clean window

    batch->Begin(Engine::PrimitiveType::Triangles);
    hud.Render(*batch);
    batch->End();

    const uint32 drawCalls = s_Context->GetAndResetDrawCallCount();
    EXPECT_EQ(drawCalls, 1u)
        << "GameHUD::Render must submit the whole HUD once; got " << drawCalls;

    EXPECT_EQ(hud.GetLastFrameDrawCalls(), 1u);
    EXPECT_GT(hud.GetTextRenderer().GetLastFrameQuadCount(), 0u)
        << "no glyphs were emitted, the font atlas may not have loaded";
    EXPECT_FALSE(hud.IsFontAtlasFull());
}

// Empty HUD must not submit at all (0), so the counter is not inflated by
// a no-op Commit().
TEST_F(HudBatchFixture, InvisibleHudSubmitsNothing) {
    Engine::GameHUD hud;
    ASSERT_TRUE(hud.Initialize(*s_Factory, *s_Context));

    hud.UpdateScreenSize(1280.0f, 720.0f);
    hud.SetVisible(false);

    auto batch = s_Factory->CreatePrimitiveBatch(65536);
    ASSERT_TRUE(batch != nullptr);

    (void)s_Context->GetAndResetDrawCallCount();

    batch->Begin(Engine::PrimitiveType::Triangles);
    hud.Render(*batch);
    batch->End();

    EXPECT_EQ(s_Context->GetAndResetDrawCallCount(), 0u);
    EXPECT_EQ(hud.GetLastFrameDrawCalls(), 0u);
}

} // namespace
