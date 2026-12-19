#include "Engine/Scripting/PluginSystem.h"
#include "Engine/Core/Log.h"
#include <algorithm>
#include <filesystem>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace Engine { namespace Plugin {

    namespace {
        Logger s_Log("PluginSystem");

        void* OpenLibrary(const std::string& path) {
#if defined(_WIN32)
            return reinterpret_cast<void*>(LoadLibraryA(path.c_str()));
#else
            return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
        }

        void* FindSymbol(void* library, const char* name) {
            if (!library) return nullptr;
#if defined(_WIN32)
            return reinterpret_cast<void*>(
                GetProcAddress(static_cast<HMODULE>(library), name));
#else
            return dlsym(library, name);
#endif
        }

        void CloseLibrary(void* library) {
            if (!library) return;
#if defined(_WIN32)
            FreeLibrary(static_cast<HMODULE>(library));
#else
            dlclose(library);
#endif
        }
    }

    PluginManager& PluginManager::Get() {
        static PluginManager instance;
        return instance;
    }

    bool PluginManager::Init() {
        s_Log.Info("Plugin system initialized");
        TriggerHook(EditorHook::OnInit);
        return true;
    }

    void PluginManager::Shutdown() {
        TriggerHook(EditorHook::OnShutdown);

        // 反向卸载（最后加载的先卸载）
        for (auto it = m_Plugins.rbegin(); it != m_Plugins.rend(); ++it) {
            (*it)->OnUnload();
            s_Log.Info("Plugin unloaded: {}", (*it)->GetMeta().name);
        }
        m_Plugins.clear();
        m_MenuItems.clear();
        m_PropertyDrawers.clear();
        m_Hooks.clear();

        // Plugin libraries stay loaded for the process lifetime:
        // unloading a DLL that ran plugin code crashes/hangs during its
        // static teardown (measured 9.286: access violation on exit).
        // Plugin objects, menu items and hooks are already gone above;
        // the OS reclaims the image at process exit. This mirrors the
        // mainstream engines, which also never unload plugin DLLs.
        m_LoadedLibraries.clear();

        s_Log.Info("Plugin system shut down");
    }

    void PluginManager::LoadPluginsFromDirectory(const std::string& dir) {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::vector<fs::path> candidates;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec) || ec) continue;
            const std::string ext = entry.path().extension().string();
            if (ext == ".dll" || ext == ".so" || ext == ".dylib")
                candidates.push_back(entry.path());
        }
        if (ec || candidates.empty()) {
            s_Log.Warn("No plugin libraries found in '{}'", dir);
            return;
        }
        // Deterministic order: dependency checks (and logs) must not
        // depend on filesystem enumeration order.
        std::sort(candidates.begin(), candidates.end());

        for (const fs::path& path : candidates) {
            void* library = OpenLibrary(path.string());
            if (!library) {
                s_Log.Warn("Plugin library not loadable: {}", path.string());
                continue;
            }
            auto* createSym = FindSymbol(library, kPluginCreateSymbol);
            auto* destroySym = FindSymbol(library, kPluginDestroySymbol);
            if (!createSym || !destroySym) {
                // Ordinary shared library in the same folder: skip.
                s_Log.Info("Skipping non-plugin library: {}", path.string());
                CloseLibrary(library);
                continue;
            }
            // ABI version negotiation (9.312): a plugin built against a
            // different Plugin layout must not run.
            auto* versionSym = FindSymbol(library, kPluginAbiVersionSymbol);
            if (!versionSym) {
                s_Log.Error("Plugin rejected: '{}' exports no {} (built "
                            "against a pre-versioning ABI)",
                            path.string(), kPluginAbiVersionSymbol);
                CloseLibrary(library);
                continue;
            }
            using VersionFn = uint32 (*)();
            const uint32 abiVersion = reinterpret_cast<VersionFn>(versionSym)();
            if (abiVersion != kPluginAbiVersion) {
                s_Log.Error("Plugin rejected: '{}' ABI version {} does not "
                            "match the engine's {}",
                            path.string(), abiVersion, kPluginAbiVersion);
                CloseLibrary(library);
                continue;
            }
            using CreateFn = Plugin* (*)();
            using DestroyFn = void (*)(Plugin*);
            auto create = reinterpret_cast<CreateFn>(createSym);
            auto destroy = reinterpret_cast<DestroyFn>(destroySym);
            Plugin* raw = create ? create() : nullptr;
            if (!raw) {
                s_Log.Error("Plugin factory returned null: {}", path.string());
                CloseLibrary(library);
                continue;
            }
            std::unique_ptr<Plugin> plugin(raw);
            const std::string pluginName = plugin->GetMeta().name;
            if (!LoadPlugin(std::move(plugin))) {
                // LoadPlugin destroys the object on failure via the
                // default deleter (same CRT, /MDd) before returning.
                // The library is NOT unloaded: plugin code already ran,
                // and unloading such a DLL crashes in its static
                // teardown (same reason as Shutdown's policy).
                s_Log.Error("Plugin rejected: {} ({})", pluginName, path.string());
                m_LoadedLibraries.push_back(library);
                continue;
            }
            m_LoadedLibraries.push_back(library);
            s_Log.Info("Dynamic plugin loaded: {} ({})", pluginName, path.string());
        }
    }

    bool PluginManager::LoadPlugin(std::unique_ptr<Plugin> plugin) {
        if (!plugin) {
            s_Log.Error("Cannot load null plugin");
            return false;
        }

        auto meta = plugin->GetMeta();

        // 检查依赖
        auto missing = GetMissingDependencies(meta.dependencies);
        if (!missing.empty()) {
            s_Log.Error("Plugin '{}' missing dependencies:", meta.name);
            for (const auto& dep : missing) {
                s_Log.Error("  - {}", dep);
            }
            return false;
        }

        // 加载插件
        if (!plugin->OnLoad()) {
            s_Log.Error("Failed to load plugin: {}", meta.name);
            return false;
        }

        // 注册插件的菜单项
        for (const auto& item : plugin->GetMenuItems()) {
            RegisterMenuItem(item);
        }

        // 注册插件的属性绘制器
        for (const auto& drawer : plugin->GetPropertyDrawers()) {
            RegisterPropertyDrawer(drawer);
        }

        m_Plugins.push_back(std::move(plugin));
        s_Log.Info("Plugin loaded: {} v{}", meta.name, meta.version);
        return true;
    }

    bool PluginManager::UnloadPlugin(const std::string& name) {
        for (auto it = m_Plugins.begin(); it != m_Plugins.end(); ++it) {
            if ((*it)->GetMeta().name == name) {
                (*it)->OnUnload();

                // 移除该插件的菜单项
                m_MenuItems.erase(
                    std::remove_if(m_MenuItems.begin(), m_MenuItems.end(),
                        [&](const MenuItem& item) { return item.pluginName == name; }),
                    m_MenuItems.end());

                // 移除该插件的属性绘制器
                for (auto dit = m_PropertyDrawers.begin(); dit != m_PropertyDrawers.end();) {
                    if (dit->second.pluginName == name)
                        dit = m_PropertyDrawers.erase(dit);
                    else
                        ++dit;
                }

                m_Plugins.erase(it);
                s_Log.Info("Plugin unloaded: {}", name);
                return true;
            }
        }
        s_Log.Warn("Plugin not found: {}", name);
        return false;
    }

    std::vector<PluginMeta> PluginManager::GetLoadedPlugins() const {
        std::vector<PluginMeta> result;
        for (const auto& p : m_Plugins) {
            result.push_back(p->GetMeta());
        }
        return result;
    }

    void PluginManager::RegisterMenuItem(const MenuItem& item) {
        // 检查是否已存在相同路径的菜单项
        for (auto& existing : m_MenuItems) {
            if (existing.path == item.path) {
                existing = item;  // 替换
                return;
            }
        }
        m_MenuItems.push_back(item);

        // 按优先级排序
        std::sort(m_MenuItems.begin(), m_MenuItems.end(),
                  [](const MenuItem& a, const MenuItem& b) {
                      return a.priority < b.priority;
                  });
    }

    std::vector<MenuItem> PluginManager::GetMenuItemsByPath(
        const std::string& pathPrefix) const {
        std::vector<MenuItem> result;
        for (const auto& item : m_MenuItems) {
            if (item.path.starts_with(pathPrefix)) {
                result.push_back(item);
            }
        }
        return result;
    }

    void PluginManager::RegisterPropertyDrawer(const PropertyDrawerInfo& drawer) {
        m_PropertyDrawers[drawer.typeName] = drawer;
    }

    const PropertyDrawerInfo* PluginManager::FindPropertyDrawer(
        const std::string& typeName) const {
        auto it = m_PropertyDrawers.find(typeName);
        if (it != m_PropertyDrawers.end()) {
            return &it->second;
        }
        return nullptr;
    }

    void PluginManager::AddHook(EditorHook hook, std::function<void()> callback) {
        m_Hooks[static_cast<int>(hook)].listeners.push_back(std::move(callback));
    }

    void PluginManager::TriggerHook(EditorHook hook) {
        auto it = m_Hooks.find(static_cast<int>(hook));
        if (it != m_Hooks.end()) {
            for (const auto& listener : it->second.listeners) {
                if (listener) listener();
            }
        }
    }

    bool PluginManager::CheckDependencies(const std::vector<std::string>& deps) const {
        return GetMissingDependencies(deps).empty();
    }

    std::vector<std::string> PluginManager::GetMissingDependencies(
        const std::vector<std::string>& deps) const {
        std::vector<std::string> missing;

        // 构建已加载插件名集合
        std::set<std::string> loaded;
        for (const auto& p : m_Plugins) {
            loaded.insert(p->GetMeta().name);
        }

        for (const auto& dep : deps) {
            if (loaded.find(dep) == loaded.end()) {
                missing.push_back(dep);
            }
        }

        return missing;
    }

}} // namespace Engine::Plugin