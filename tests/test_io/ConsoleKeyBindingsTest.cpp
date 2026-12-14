// Console key bindings (bind/unbind commands): previously stubs that
// reported success without storing anything. Storage, key-name
// parsing, and the command surface are pinned here; the per-frame
// poll fires on the input edge (no input instance headless = no-op).

#include <gtest/gtest.h>

#include <string>

#include "Engine/ConsoleCommandRegistry.h"

using namespace Engine;

namespace {

struct BindingGuard {
    ~BindingGuard() {
        auto& reg = ConsoleCommandRegistry::Instance();
        reg.UnbindKey(KeyCode::F9);
        reg.UnbindKey(KeyCode::F10);
    }
};

} // namespace

TEST(ConsoleKeyBindings, ParseKeyNameCoversLettersDigitsAndNamed) {
    KeyCode key = KeyCode::COUNT;
    ASSERT_TRUE(ConsoleCommandRegistry::ParseKeyName("W", &key));
    EXPECT_EQ(key, KeyCode::W);
    ASSERT_TRUE(ConsoleCommandRegistry::ParseKeyName("w", &key));
    EXPECT_EQ(key, KeyCode::W);
    ASSERT_TRUE(ConsoleCommandRegistry::ParseKeyName("9", &key));
    EXPECT_EQ(key, KeyCode::Num9);
    ASSERT_TRUE(ConsoleCommandRegistry::ParseKeyName("f5", &key));
    EXPECT_EQ(key, KeyCode::F5);
    ASSERT_TRUE(ConsoleCommandRegistry::ParseKeyName("Space", &key));
    EXPECT_EQ(key, KeyCode::Space);
    ASSERT_TRUE(ConsoleCommandRegistry::ParseKeyName("LEFTSHIFT", &key));
    EXPECT_EQ(key, KeyCode::LeftShift);
    EXPECT_FALSE(ConsoleCommandRegistry::ParseKeyName("boguskey", &key));
    EXPECT_FALSE(ConsoleCommandRegistry::ParseKeyName("", &key));
    EXPECT_FALSE(ConsoleCommandRegistry::ParseKeyName("F13", &key));
}

TEST(ConsoleKeyBindings, KeyNameRoundTrips) {
    EXPECT_EQ(ConsoleCommandRegistry::KeyName(KeyCode::W), "W");
    EXPECT_EQ(ConsoleCommandRegistry::KeyName(KeyCode::F5), "F5");
    EXPECT_EQ(ConsoleCommandRegistry::KeyName(KeyCode::Space), "Space");
    EXPECT_EQ(ConsoleCommandRegistry::KeyName(KeyCode::Num9), "9");
}

TEST(ConsoleKeyBindings, BindUnbindFindViaApi) {
    BindingGuard guard;
    auto& reg = ConsoleCommandRegistry::Instance();
    reg.BindKey(KeyCode::F9, "echo hi");
    std::string cmd;
    ASSERT_TRUE(reg.FindKeyBinding(KeyCode::F9, &cmd));
    EXPECT_EQ(cmd, "echo hi");
    // Rebind overwrites.
    reg.BindKey(KeyCode::F9, "echo bye");
    ASSERT_TRUE(reg.FindKeyBinding(KeyCode::F9, &cmd));
    EXPECT_EQ(cmd, "echo bye");
    EXPECT_TRUE(reg.UnbindKey(KeyCode::F9));
    EXPECT_FALSE(reg.FindKeyBinding(KeyCode::F9, &cmd));
    EXPECT_FALSE(reg.UnbindKey(KeyCode::F9));
}

TEST(ConsoleKeyBindings, BindCommandsThroughExecute) {
    BindingGuard guard;
    auto& reg = ConsoleCommandRegistry::Instance();
    std::string out;
    ASSERT_TRUE(reg.Execute("bind F9 echo hello world", out));
    EXPECT_NE(out.find("hello world"), std::string::npos);
    std::string cmd;
    ASSERT_TRUE(reg.FindKeyBinding(KeyCode::F9, &cmd));
    EXPECT_EQ(cmd, "echo hello world");

    // Query form.
    ASSERT_TRUE(reg.Execute("bind F9", out));
    EXPECT_NE(out.find("echo hello world"), std::string::npos);

    // Unknown key name.
    ASSERT_TRUE(reg.Execute("bind notakey echo x", out));
    EXPECT_NE(out.find("Unknown key"), std::string::npos);

    // Unbind form.
    ASSERT_TRUE(reg.Execute("unbind F9", out));
    EXPECT_FALSE(reg.FindKeyBinding(KeyCode::F9, &cmd));
    ASSERT_TRUE(reg.Execute("unbind F9", out));
    EXPECT_NE(out.find("not bound"), std::string::npos);
}

TEST(ConsoleKeyBindings, PollWithoutInputInstanceIsHarmless) {
    BindingGuard guard;
    auto& reg = ConsoleCommandRegistry::Instance();
    reg.BindKey(KeyCode::F10, "echo never-fires-headless");
    // No input singleton installed in this process: poll must no-op.
    reg.PollKeyBindings();
    std::string cmd;
    EXPECT_TRUE(reg.FindKeyBinding(KeyCode::F10, &cmd));
}
