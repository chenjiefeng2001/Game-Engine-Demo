// EditorSession console commands (save/load/undo/redo): the
// EngineCore builtins are NYI stubs; a live EditorSession shadows
// them with handlers bound to its real project APIs for exactly its
// lifetime (register in ctor, unregister in dtor).

#include <gtest/gtest.h>

#include <string>

#include "EditorSession.h"
#include "Engine/ConsoleCommandRegistry.h"

using namespace Engine;

namespace {

bool Execute(const char* input, std::string& out) {
    return ConsoleCommandRegistry::Instance().Execute(input, out);
}

} // namespace

TEST(EditorConsole, BuiltinStubsShownWithoutSession) {
    // No live session in this process at this point (previous suites
    // balance their register/unregister pairs).
    std::string out;
    ASSERT_TRUE(Execute("undo", out));
    EXPECT_NE(out.find("Undo unavailable"), std::string::npos) << out;
    EXPECT_NE(out.find("no editor session"), std::string::npos) << out;
}

TEST(EditorConsole, SessionShadowsStubsAndUnregistersAfter) {
    {
        editor_bridge::EditorSession session;

        std::string out;
        ASSERT_TRUE(Execute("undo", out));
        EXPECT_NE(out.find("Nothing to undo"), std::string::npos) << out;

        ASSERT_TRUE(Execute("redo", out));
        EXPECT_NE(out.find("Nothing to redo"), std::string::npos) << out;

        ASSERT_TRUE(Execute("save", out));
        EXPECT_NE(out.find("Save failed"), std::string::npos) << out;

        ASSERT_TRUE(Execute("save some/path.scene", out));
        EXPECT_NE(out.find("Save failed"), std::string::npos) << out;
        EXPECT_NE(out.find("path ignored"), std::string::npos) << out;

        ASSERT_TRUE(Execute("load", out));
        EXPECT_NE(out.find("Usage:"), std::string::npos) << out;

        ASSERT_TRUE(Execute("load no/manifest.json no/scene.scene", out));
        EXPECT_NE(out.find("Load failed"), std::string::npos) << out;
    }
    // Session destroyed: builtin stubs restored by Unregister.
    std::string out;
    ASSERT_TRUE(Execute("undo", out));
    EXPECT_NE(out.find("Undo unavailable"), std::string::npos) << out;
    ASSERT_TRUE(Execute("save", out));
    EXPECT_NE(out.find("Scene save unavailable"), std::string::npos) << out;
    EXPECT_EQ(out.find("Scene saved"), std::string::npos) << out;
}

TEST(EditorConsole, PlayStopShadowLifecycle) {
    std::string out;
    ASSERT_TRUE(Execute("play", out));
    EXPECT_NE(out.find("requires an active editor session"), std::string::npos) << out;
    EXPECT_NE(out.find("Click the Play button"), std::string::npos) << out;
    EXPECT_EQ(out.find("Play mode activated"), std::string::npos) << out;
    ASSERT_TRUE(Execute("stop", out));
    EXPECT_NE(out.find("Not in Play mode"), std::string::npos) << out;
    EXPECT_NE(out.find("requires an editor session"), std::string::npos) << out;

    {
        editor_bridge::EditorSession session;
        // Session live without a project: play fails cleanly instead of
        // printing the builtin instruction text.
        ASSERT_TRUE(Execute("play", out));
        EXPECT_NE(out.find("Play failed"), std::string::npos) << out;
        EXPECT_FALSE(session.IsPlaying());

        ASSERT_TRUE(Execute("stop", out));
        EXPECT_NE(out.find("Not playing"), std::string::npos) << out;
    }
    // Session destroyed: builtin stubs restored by Unregister.
    ASSERT_TRUE(Execute("play", out));
    EXPECT_NE(out.find("requires an active editor session"), std::string::npos) << out;
    EXPECT_NE(out.find("Click the Play button"), std::string::npos) << out;
    ASSERT_TRUE(Execute("stop", out));
    EXPECT_NE(out.find("Not in Play mode"), std::string::npos) << out;
}

TEST(EditorConsole, PhysGravityShadowLifecycle) {
    // No session: the EngineCore stub must not fabricate a value.
    std::string out;
    ASSERT_TRUE(Execute("phys_gravity", out));
    EXPECT_NE(out.find("Gravity unavailable"), std::string::npos) << out;
    ASSERT_TRUE(Execute("phys_gravity 0 -20", out));
    EXPECT_NE(out.find("No live physics world"), std::string::npos) << out;

    {
        editor_bridge::EditorSession session;

        // Session live but not Playing: worlds do not exist yet.
        ASSERT_TRUE(Execute("phys_gravity", out));
        EXPECT_NE(out.find("Physics not running"), std::string::npos) << out;

        ASSERT_TRUE(Execute("phys_gravity 0 -20", out));
        EXPECT_NE(out.find("Physics not running"), std::string::npos) << out;

        ASSERT_TRUE(Execute("phys_gravity abc def", out));
        EXPECT_NE(out.find("Invalid gravity"), std::string::npos) << out;

        ASSERT_TRUE(Execute("phys_gravity 0", out));
        EXPECT_NE(out.find("Physics not running"), std::string::npos) << out;
    }
    // Session destroyed: stub restored.
    ASSERT_TRUE(Execute("phys_gravity", out));
    EXPECT_NE(out.find("Gravity unavailable"), std::string::npos) << out;
}

TEST(EditorConsole, PhysDebugShadowLifecycle) {
    std::string out;
    ASSERT_TRUE(Execute("phys_debug on", out));
    EXPECT_NE(out.find("core layer: no backend installed"), std::string::npos) << out;

    {
        editor_bridge::EditorSession session;

        ASSERT_TRUE(Execute("phys_debug", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;

        ASSERT_TRUE(Execute("phys_debug on", out));
        EXPECT_NE(out.find("ON"), std::string::npos) << out;
        EXPECT_NE(out.find("no renderer backend installed yet"),
                  std::string::npos) << out;

        ASSERT_TRUE(Execute("phys_debug bogus", out));
        EXPECT_NE(out.find("Invalid phys_debug argument"), std::string::npos) << out;

        ASSERT_TRUE(Execute("phys_debug off", out));
        EXPECT_NE(out.find("OFF"), std::string::npos) << out;
        EXPECT_EQ(out.find("no renderer backend installed yet"),
                  std::string::npos) << out;
    }
    ASSERT_TRUE(Execute("phys_debug on", out));
    EXPECT_NE(out.find("core layer: no backend installed"), std::string::npos) << out;
}
