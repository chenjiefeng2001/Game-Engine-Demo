// Stale-ABI plugin (9.312): exports the full plugin ABI but declares a
// version the engine must reject. Built as a MODULE next to TestPlugin
// so the loader's version negotiation is exercised on a real DLL.

#include "Engine/Scripting/PluginSystem.h"
#include <cstdint>

#if defined(_WIN32)
#define TEST_PLUGIN_EXPORT __declspec(dllexport)
#else
#define TEST_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

namespace {

class StaleAbiPlugin final : public Engine::Plugin::Plugin {
public:
    Engine::Plugin::PluginMeta GetMeta() const override {
        Engine::Plugin::PluginMeta meta;
        meta.name = "StaleAbiPlugin";
        meta.version = "0.0.1";
        return meta;
    }
    bool OnLoad() override { return true; }
    void OnUnload() override {}
};

} // namespace

extern "C" TEST_PLUGIN_EXPORT uint32_t EnginePlugin_AbiVersion() {
    return Engine::Plugin::kPluginAbiVersion + 999; // deliberately incompatible
}

extern "C" TEST_PLUGIN_EXPORT Engine::Plugin::Plugin* EnginePlugin_Create() {
    return new StaleAbiPlugin();
}

extern "C" TEST_PLUGIN_EXPORT void EnginePlugin_Destroy(
    Engine::Plugin::Plugin* plugin) {
    delete plugin;
}
