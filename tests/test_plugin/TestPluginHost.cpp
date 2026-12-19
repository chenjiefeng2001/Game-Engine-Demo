// Dynamic plugin loading (9.286): PluginManager::LoadPluginsFromDirectory
// opens every shared library in a directory, loads the ones exporting the
// plugin C ABI (EnginePlugin_Create/Destroy) and skips ordinary libraries.
// TEST_PLUGIN_DIR points at the MODULE target's output directory.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "Engine/Scripting/PluginSystem.h"

using namespace Engine::Plugin;

namespace {

bool HasLoadedPlugin(const std::vector<PluginMeta>& metas, const std::string& name) {
    for (const PluginMeta& meta : metas) {
        if (meta.name == name) return true;
    }
    return false;
}

} // namespace

TEST(PluginSystemDynamic, LoadsExportedPluginFromDirectory) {
    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory(TEST_PLUGIN_DIR);

    const auto loaded = manager.GetLoadedPlugins();
    EXPECT_TRUE(HasLoadedPlugin(loaded, "TestPlugin"))
        << "TestPlugin not loaded from " << TEST_PLUGIN_DIR;
    // ABI negotiation (9.312): the stale-ABI DLL sits in the same folder
    // but must be rejected, so exactly one plugin is loaded.
    EXPECT_FALSE(HasLoadedPlugin(loaded, "StaleAbiPlugin"))
        << "an incompatible ABI version must never load";
    EXPECT_EQ(loaded.size(), 1u);

    bool menuFound = false;
    for (const MenuItem& item : manager.GetAllMenuItems()) {
        if (item.path == "Tools/TestPlugin") menuFound = true;
    }
    EXPECT_TRUE(menuFound) << "plugin menu item must be registered by OnLoad";

    manager.Shutdown();
    EXPECT_TRUE(manager.GetLoadedPlugins().empty());
    EXPECT_TRUE(manager.GetAllMenuItems().empty());
}

TEST(PluginSystemDynamic, MissingDirectoryIsSafe) {
    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory("this/dir/does/not/exist");
    EXPECT_TRUE(manager.GetLoadedPlugins().empty());
    manager.Shutdown();
}
