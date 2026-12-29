// Dependent plugin for manifest DAG loading tests (U3.3).
#include "Engine/Scripting/PluginSystem.h"
#include <cstdint>

#if defined(_WIN32)
#define TEST_PLUGIN_EXPORT __declspec(dllexport)
#else
#define TEST_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

namespace {

class TestDependentPlugin final : public Engine::Plugin::Plugin {
public:
    Engine::Plugin::PluginMeta GetMeta() const override {
        Engine::Plugin::PluginMeta meta;
        meta.name = "TestDependentPlugin";
        meta.version = "1.2.0";
        meta.description = "manifest DAG dependency probe";
        meta.dependencies = {"TestPlugin"};
        return meta;
    }
    bool OnLoad() override {
        RegisterMenuItem("Tools/TestDependentPlugin", [] {});
        return true;
    }
    void OnUnload() override {}
};

} // namespace

extern "C" TEST_PLUGIN_EXPORT uint32_t EnginePlugin_AbiVersion() {
    return Engine::Plugin::kPluginAbiVersion;
}

extern "C" TEST_PLUGIN_EXPORT Engine::Plugin::Plugin* EnginePlugin_Create() {
    return new TestDependentPlugin();
}

extern "C" TEST_PLUGIN_EXPORT void EnginePlugin_Destroy(
    Engine::Plugin::Plugin* plugin) {
    delete plugin;
}
