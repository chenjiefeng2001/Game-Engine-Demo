// ConsolePanel source-object ping dispatch: clicking a log source button
// notifies the host callback with the object name (the host then
// selects it in the hierarchy). The ImGui button itself needs a live
// UI frame; the dispatch seam (NotifyPingObject) is what is pinned
// here, plus the no-callback no-op path.

#include <gtest/gtest.h>

#include <string>

#include "Engine/ConsolePanel.h"

using namespace Engine;

TEST(ConsolePanelPing, NotifyWithoutCallbackIsHarmless) {
    ConsolePanel panel;
    SUCCEED() << "NotifyPingObject with no callback must not crash";
    panel.NotifyPingObject("Hero");
}

TEST(ConsolePanelPing, CallbackReceivesObjectName) {
    ConsolePanel panel;
    std::string received;
    int calls = 0;
    panel.SetPingObjectCallback([&](const std::string& name) {
        received = name;
        ++calls;
    });
    panel.NotifyPingObject("Hero");
    EXPECT_EQ(received, "Hero");
    EXPECT_EQ(calls, 1);
    panel.NotifyPingObject("Villain");
    EXPECT_EQ(received, "Villain");
    EXPECT_EQ(calls, 2);
}

TEST(ConsolePanelPing, ReplacementCallbackSupersedesPrevious) {
    ConsolePanel panel;
    int first = 0, second = 0;
    panel.SetPingObjectCallback([&](const std::string&) { ++first; });
    panel.SetPingObjectCallback([&](const std::string&) { ++second; });
    panel.NotifyPingObject("Hero");
    EXPECT_EQ(first, 0);
    EXPECT_EQ(second, 1);
}
