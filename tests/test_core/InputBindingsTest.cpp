// InputManager SaveBindings/LoadBindings round-trip: LoadBindings was
// a stub that only logged a content preview, so saved bindings could
// never be restored. Load must parse the exact SaveBindings schema
// and apply atomically (malformed files leave live bindings intact).

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include "Engine/Core/InputManager.h"

using namespace Engine;

namespace {

std::string TempPath(const char* tag) {
    return (std::filesystem::temp_directory_path() /
            (std::string("engine_input_bindings_") + tag + ".json"))
        .string();
}

void WriteText(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::trunc);
    out << text;
}

} // namespace

TEST(InputBindings, SaveLoadRoundTripRestoresActions) {
    const std::string path = TempPath("roundtrip");
    {
        InputManager mgr;
        InputAction& jump = mgr.CreateAction("jump");
        jump.AddBinding(KeyBinding::FromKey(KeyCode::Space));
        InputAction& fire = mgr.CreateAction("fire");
        fire.AddBinding(KeyBinding::FromMouse(MouseCode::ButtonLeft));
        fire.AddBinding(KeyBinding::FromKey(KeyCode::W));
        mgr.SaveBindings(path);
    }

    InputManager restored;
    restored.LoadBindings(path);
    InputAction* jump = restored.GetAction("jump");
    ASSERT_NE(jump, nullptr);
    ASSERT_EQ(jump->GetBindings().size(), 1u);
    EXPECT_EQ(jump->GetBindings()[0].type, KeyBinding::Type::Keyboard);
    EXPECT_EQ(jump->GetBindings()[0].keyCode, KeyCode::Space);

    InputAction* fire = restored.GetAction("fire");
    ASSERT_NE(fire, nullptr);
    ASSERT_EQ(fire->GetBindings().size(), 2u);
    EXPECT_EQ(fire->GetBindings()[0].type, KeyBinding::Type::Mouse);
    EXPECT_EQ(fire->GetBindings()[0].mouseCode, MouseCode::ButtonLeft);
    EXPECT_EQ(fire->GetBindings()[1].keyCode, KeyCode::W);

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST(InputBindings, LoadReplacesExistingBindings) {
    const std::string path = TempPath("replace");
    WriteText(path,
              "{\n"
              "  \"jump\": [\n"
              "    { \"type\": \"key\", \"code\": 22 }\n"
              "  ]\n"
              "}\n");
    InputManager mgr;
    mgr.CreateAction("jump").AddBinding(
        KeyBinding::FromKey(KeyCode::Space));
    mgr.LoadBindings(path);
    InputAction* jump = mgr.GetAction("jump");
    ASSERT_NE(jump, nullptr);
    ASSERT_EQ(jump->GetBindings().size(), 1u);
    EXPECT_EQ(jump->GetBindings()[0].keyCode, KeyCode::W); // 22 == W

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST(InputBindings, MalformedFilesLeaveBindingsUntouched) {
    InputManager mgr;
    mgr.CreateAction("jump").AddBinding(
        KeyBinding::FromKey(KeyCode::Space));

    const std::string badJson = TempPath("badjson");
    WriteText(badJson, "{ this is not json ]");
    mgr.LoadBindings(badJson);

    const std::string badType = TempPath("badtype");
    WriteText(badType,
              "{\"jump\": [{\"type\": \"gamepad\", \"code\": 1}]}");
    mgr.LoadBindings(badType);

    const std::string badEntry = TempPath("badentry");
    WriteText(badEntry, "{\"jump\": [{\"type\": \"key\"}]}");
    mgr.LoadBindings(badEntry);

    InputAction* jump = mgr.GetAction("jump");
    ASSERT_NE(jump, nullptr);
    ASSERT_EQ(jump->GetBindings().size(), 1u);
    EXPECT_EQ(jump->GetBindings()[0].keyCode, KeyCode::Space);

    mgr.LoadBindings(TempPath("missing_file_xyz"));
    EXPECT_EQ(jump->GetBindings().size(), 1u);

    std::error_code ec;
    std::filesystem::remove(badJson, ec);
    std::filesystem::remove(badType, ec);
    std::filesystem::remove(badEntry, ec);
}
