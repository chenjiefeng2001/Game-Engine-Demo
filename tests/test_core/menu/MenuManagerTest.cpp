// Pure in-game menu state machine coverage. MenuManager's page navigation and
// key handling do not touch ImGui, so this test can run headless against the
// same implementation the sandbox and headless Application use.
#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>

#include "Engine/Core/MenuManager.h"

using namespace Engine;

namespace {

std::filesystem::path TempSettingsPath() {
    static std::uint64_t counter = 0;
    return std::filesystem::temp_directory_path() /
        ("nova-menu-settings-" + std::to_string(++counter) + ".json");
}

TEST(MenuManagerTest, NavigateToResetsThePageAndExposesTheFriendlyName) {
    MenuManager menu;
    EXPECT_EQ(MenuManager::Page::None, menu.GetPage());
    EXPECT_TRUE(menu.IsVisible());

    menu.NavigateTo(MenuManager::Page::MainMenu);
    EXPECT_EQ(MenuManager::Page::MainMenu, menu.GetPage());
    EXPECT_STREQ("Main Menu", MenuManager::PageName(menu.GetPage()));
}

TEST(MenuManagerTest, MainMenuEnterInvokesTheStartCallback) {
    MenuManager menu;
    int starts = 0;
    menu.SetStartGameCallback([&starts]() { ++starts; });
    menu.NavigateTo(MenuManager::Page::MainMenu);

    menu.OnKeyPressed(KeyCode::Enter);

    EXPECT_EQ(1, starts);
    EXPECT_EQ(MenuManager::Page::MainMenu, menu.GetPage());
}

TEST(MenuManagerTest, MainMenuDownEnterOpensSettingsAndEscapeReturns) {
    MenuManager menu;
    menu.NavigateTo(MenuManager::Page::MainMenu);

    menu.OnKeyPressed(KeyCode::Down);
    menu.OnKeyPressed(KeyCode::Enter);
    EXPECT_EQ(MenuManager::Page::Settings, menu.GetPage());

    menu.OnKeyPressed(KeyCode::Escape);
    EXPECT_EQ(MenuManager::Page::MainMenu, menu.GetPage());
}

TEST(MenuManagerTest, PauseEnterResumesIntoTheGameHud) {
    MenuManager menu;
    menu.NavigateTo(MenuManager::Page::Pause);

    menu.OnKeyPressed(KeyCode::Enter);
    EXPECT_EQ(MenuManager::Page::GameUI, menu.GetPage());
}

TEST(MenuManagerTest, PauseEscapeReturnsToTheGameHud) {
    MenuManager menu;
    menu.NavigateTo(MenuManager::Page::Pause);

    menu.OnKeyPressed(KeyCode::Escape);
    EXPECT_EQ(MenuManager::Page::GameUI, menu.GetPage());
}

TEST(MenuManagerTest, HiddenMenuIgnoresInput) {
    MenuManager menu;
    int starts = 0;
    menu.SetStartGameCallback([&starts]() { ++starts; });
    menu.NavigateTo(MenuManager::Page::MainMenu);
    menu.SetVisible(false);

    menu.OnKeyPressed(KeyCode::Enter);
    EXPECT_EQ(0, starts);
}

TEST(MenuManagerTest, QuitItemInvokesTheQuitCallback) {
    MenuManager menu;
    int quits = 0;
    menu.SetQuitCallback([&quits]() { ++quits; });
    menu.NavigateTo(MenuManager::Page::MainMenu);

    menu.OnKeyPressed(KeyCode::Down);
    menu.OnKeyPressed(KeyCode::Down);
    menu.OnKeyPressed(KeyCode::Enter);

    EXPECT_EQ(1, quits);
}

TEST(MenuManagerTest, SettingsBackFromPauseReturnsToPause) {
    MenuManager menu;
    menu.NavigateTo(MenuManager::Page::Pause);
    menu.OnKeyPressed(KeyCode::Down);
    menu.OnKeyPressed(KeyCode::Enter);
    EXPECT_EQ(MenuManager::Page::Settings, menu.GetPage());

    menu.OnKeyPressed(KeyCode::Escape);
    EXPECT_EQ(MenuManager::Page::Pause, menu.GetPage());
}

TEST(MenuManagerTest, GameplayPauseCoversOnlyInteractivePages) {
    MenuManager menu;
    EXPECT_FALSE(menu.IsGameplayPaused());
    EXPECT_FALSE(menu.IsInteractiveMenuOpen());

    menu.NavigateTo(MenuManager::Page::MainMenu);
    EXPECT_TRUE(menu.IsGameplayPaused());
    EXPECT_TRUE(menu.IsInteractiveMenuOpen());

    menu.NavigateTo(MenuManager::Page::Settings);
    EXPECT_TRUE(menu.IsGameplayPaused());

    menu.NavigateTo(MenuManager::Page::Pause);
    EXPECT_TRUE(menu.IsGameplayPaused());

    menu.NavigateTo(MenuManager::Page::GameUI);
    EXPECT_FALSE(menu.IsGameplayPaused());
    EXPECT_FALSE(menu.IsInteractiveMenuOpen());

    menu.NavigateTo(MenuManager::Page::MainMenu);
    menu.SetVisible(false);
    EXPECT_FALSE(menu.IsGameplayPaused());
    EXPECT_FALSE(menu.IsInteractiveMenuOpen());
}

TEST(MenuManagerTest, TextProviderOverridesFallbackForEveryMenuLabel) {
    MenuManager menu;
    menu.SetTextProvider([](const std::string& key, const std::string& fallback) {
        if (key == "menu.new-game") return std::string("New");
        return fallback;
    });
    EXPECT_EQ("New", menu.Text("menu.new-game", "New Game"));
    EXPECT_EQ("Quit", menu.Text("menu.quit", "Quit"));
}

TEST(MenuManagerTest, OpenAndCloseDriveVisibilityAndPage) {
    MenuManager menu;
    EXPECT_EQ(MenuManager::Page::None, menu.GetPage());

    menu.Open(MenuManager::Page::MainMenu);
    EXPECT_TRUE(menu.IsVisible());
    EXPECT_EQ(MenuManager::Page::MainMenu, menu.GetPage());

    menu.Close();
    EXPECT_FALSE(menu.IsVisible());
    EXPECT_EQ(MenuManager::Page::None, menu.GetPage());
}

TEST(MenuManagerTest, BackFromPauseReturnsToThePageThatOpenedIt) {
    MenuManager menu;
    menu.Open(MenuManager::Page::MainMenu);
    menu.Open(MenuManager::Page::GameUI);
    EXPECT_EQ(MenuManager::Page::GameUI, menu.GetPage());

    menu.OnKeyPressed(KeyCode::Escape);
    EXPECT_EQ(MenuManager::Page::Pause, menu.GetPage());

    menu.OnKeyPressed(KeyCode::Escape);
    EXPECT_EQ(MenuManager::Page::GameUI, menu.GetPage());
}

TEST(MenuManagerTest, BackFromSettingsClosesTheDirtySettingsPath) {
    MenuManager menu;
    menu.Open(MenuManager::Page::MainMenu);
    menu.OnKeyPressed(KeyCode::Down);
    menu.OnKeyPressed(KeyCode::Enter);
    EXPECT_EQ(MenuManager::Page::Settings, menu.GetPage());

    menu.SetMasterVolume(0.5f);
    menu.OnKeyPressed(KeyCode::Escape);
    EXPECT_EQ(MenuManager::Page::MainMenu, menu.GetPage());
    EXPECT_FLOAT_EQ(0.5f, menu.GetMasterVolume());
}

TEST(MenuManagerTest, SemanticActionsProxyToKeyHandling) {
    MenuManager menu;
    menu.Open(MenuManager::Page::MainMenu);

    menu.OnAction(MenuManager::Action::NavigateDown);
    menu.OnAction(MenuManager::Action::Accept);
    EXPECT_EQ(MenuManager::Page::Settings, menu.GetPage());

    menu.OnAction(MenuManager::Action::Cancel);
    EXPECT_EQ(MenuManager::Page::MainMenu, menu.GetPage());
}

TEST(MenuManagerTest, VolumeSettersClampToUnitRange) {
    MenuManager menu;
    menu.SetMasterVolume(2.0f);
    EXPECT_FLOAT_EQ(1.0f, menu.GetMasterVolume());
    menu.SetMasterVolume(-1.0f);
    EXPECT_FLOAT_EQ(0.0f, menu.GetMasterVolume());

    menu.SetSfxVolume(0.25f);
    EXPECT_FLOAT_EQ(0.25f, menu.GetSfxVolume());
    menu.SetSfxVolume(5.0f);
    EXPECT_FLOAT_EQ(1.0f, menu.GetSfxVolume());
}

TEST(MenuBlockTest, MenuBlockIsIndependentFromTheImGuiBlock) {
    Input::SetBlockInput(false, false);
    Input::SetMenuBlockInput(true, true);
    EXPECT_TRUE(Input::IsMenuBlockingKeyboard());
    EXPECT_FALSE(Input::IsKeyboardBlocked());
    EXPECT_FALSE(Input::IsMouseBlocked());

    Input::SetMenuBlockInput(false, false);
    EXPECT_FALSE(Input::IsMenuBlockingKeyboard());
}

TEST(MenuManagerTest, SettingsRoundTripThroughTheVersionedJsonFile) {
    const auto path = TempSettingsPath();
    {
        MenuManager menu;
        menu.SetSettingsPath(path.string());
        menu.SetMasterVolume(0.4f);
        menu.SetSfxVolume(0.6f);
        menu.SetFullscreen(true);
        EXPECT_TRUE(menu.SaveSettings());
    }
    ASSERT_TRUE(std::filesystem::exists(path));

    MenuManager restored;
    restored.SetSettingsPath(path.string());
    EXPECT_TRUE(restored.LoadSettings());
    EXPECT_FLOAT_EQ(0.4f, restored.GetMasterVolume());
    EXPECT_FLOAT_EQ(0.6f, restored.GetSfxVolume());
    EXPECT_TRUE(restored.IsFullscreen());
    std::filesystem::remove(path);
}

TEST(MenuManagerTest, LoadingAMissingSettingsFileKeepsDefaults) {
    const auto path = TempSettingsPath();
    ASSERT_FALSE(std::filesystem::exists(path));

    MenuManager menu;
    menu.SetSettingsPath(path.string());
    EXPECT_FALSE(menu.LoadSettings());
    EXPECT_FLOAT_EQ(1.0f, menu.GetMasterVolume());
    EXPECT_FLOAT_EQ(1.0f, menu.GetSfxVolume());
    EXPECT_FALSE(menu.IsFullscreen());
}

TEST(MenuManagerTest, CorruptSettingsFallBackToDefaultsWithoutThrowing) {
    const auto path = TempSettingsPath();
    {
        std::ofstream file(path);
        file << "{ this is not json";
    }

    MenuManager menu;
    menu.SetSettingsPath(path.string());
    EXPECT_FALSE(menu.LoadSettings());
    EXPECT_FLOAT_EQ(1.0f, menu.GetMasterVolume());
    EXPECT_FALSE(menu.IsFullscreen());
    std::filesystem::remove(path);
}

TEST(MenuManagerTest, SettingsCallbacksPublishCurrentValueOnRegistrationChangeAndLoad) {
    MenuManager menu;
    float32 master = -1.0f;
    menu.SetMasterVolumeChangedCallback([&master](float32 value) { master = value; });
    EXPECT_FLOAT_EQ(1.0f, master);

    menu.SetMasterVolume(0.25f);
    EXPECT_FLOAT_EQ(0.25f, master);

    bool fullscreen = false;
    const auto path = TempSettingsPath();
    {
        std::ofstream file(path);
        file << "{\"version\":1,\"masterVolume\":0.5,\"sfxVolume\":0.5,\"fullscreen\":true}";
    }
    menu.SetSettingsPath(path.string());
    menu.SetFullscreenChangedCallback([&fullscreen](bool value) { fullscreen = value; });
    EXPECT_FALSE(fullscreen);

    EXPECT_TRUE(menu.LoadSettings());
    EXPECT_TRUE(fullscreen);
    EXPECT_FLOAT_EQ(0.5f, master);
    std::filesystem::remove(path);
}

} // namespace
