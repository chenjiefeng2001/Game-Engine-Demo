// Test plugin for dynamic loading (9.286): exports the C ABI entry
// points the loader looks up by name. Built as a MODULE library into
// tests/plugins/<config>/ so the host test can load it by directory.

#include "Engine/Scripting/PluginSystem.h"
#include <cstdint>

#if defined(_WIN32)
#define TEST_PLUGIN_EXPORT __declspec(dllexport)
#else
#define TEST_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

namespace {

class TestPlugin final : public Engine::Plugin::Plugin {
public:
    Engine::Plugin::PluginMeta GetMeta() const override {
        Engine::Plugin::PluginMeta meta;
        meta.name = "TestPlugin";
        meta.version = "1.0.0";
        meta.description = "dynamic-loading probe";
        return meta;
    }
    bool OnLoad() override {
        RegisterMenuItem("Tools/TestPlugin", [] {});
        return true;
    }
    void OnUnload() override {}
};

} // namespace

extern "C" TEST_PLUGIN_EXPORT uint32_t EnginePlugin_AbiVersion() {
    return Engine::Plugin::kPluginAbiVersion;
}

extern "C" TEST_PLUGIN_EXPORT Engine::Plugin::Plugin* EnginePlugin_Create() {
    return new TestPlugin();
}

extern "C" TEST_PLUGIN_EXPORT void EnginePlugin_Destroy(
    Engine::Plugin::Plugin* plugin) {
    delete plugin;
}
