#pragma once

/**
 * @file PluginSystem.h
 * @brief 插件系统 — 菜单注入 + 生命周期钩子 + 包管理
 *
 * 架构设计（参考 Unity UI Toolkit + Unreal Plugin System）：
 *
 *   1. 插件管理：加载/卸载/启用/禁用插件
 *   2. 菜单注入：通过 [MenuItem] 宏在编辑器中注册菜单项
 *   3. 属性绘制器：自定义数据类型在 Inspector 中的显示
 *   4. 生命周期钩子：OnEditorUpdate / OnSceneOpen / OnBeforeBuild
 *   5. 包管理系统：版本管理 + 依赖检查
 */

#include "Engine/Types.h"
#include <string>
#include <vector>
#include <set>
#include <functional>
#include <unordered_map>
#include <memory>
#include <mutex>

namespace Engine { namespace Plugin {

    // ============================================================
    // 生命周期钩子类型
    // ============================================================
    enum class EditorHook : uint8_t {
        OnInit,             ///< 编辑器初始化完成后
        OnUpdate,           ///< 每帧更新
        OnSceneOpen,        ///< 场景打开时
        OnSceneSave,        ///< 场景保存时
        OnBeforeBuild,      ///< 构建前预处理
        OnShutdown,         ///< 编辑器关闭时
        OnSelectionChanged, ///< 选中对象变化时
        OnPlayModeChanged,  ///< 播放模式切换时
        COUNT
    };

    inline const char* EditorHookName(EditorHook hook) {
        switch (hook) {
            case EditorHook::OnInit:             return "OnInit";
            case EditorHook::OnUpdate:           return "OnUpdate";
            case EditorHook::OnSceneOpen:        return "OnSceneOpen";
            case EditorHook::OnSceneSave:        return "OnSceneSave";
            case EditorHook::OnBeforeBuild:      return "OnBeforeBuild";
            case EditorHook::OnShutdown:         return "OnShutdown";
            case EditorHook::OnSelectionChanged: return "OnSelectionChanged";
            case EditorHook::OnPlayModeChanged:  return "OnPlayModeChanged";
            default: return "Unknown";
        }
    }

    // ============================================================
    // 菜单项描述
    // ============================================================
    struct MenuItem {
        std::string path;        ///< 菜单路径，如 "Tools/MyTool"
        std::string shortcut;    ///< 快捷键，如 "Ctrl+Shift+T"
        int         priority;    ///< 排序优先级
        std::function<void()> action;
        std::string pluginName;  ///< 所属插件
    };

    // ============================================================
    // 属性绘制器描述
    // ============================================================
    struct PropertyDrawerInfo {
        std::string           typeName;
        int                   priority = 100;
        std::function<bool(void* data, void* object)> drawFn; // return true if modified
        std::string           pluginName;
    };

    // ============================================================
    // 生命周期钩子回调
    // ============================================================
    struct HookListener {
        std::function<void()> callback;
        std::string owner;
    };

    struct EditorHookCallbacks {
        std::vector<HookListener> listeners;
    };

    // ============================================================
    // 插件元数据
    // ============================================================
    struct PluginMeta {
        std::string name;
        std::string version;
        std::string description;
        std::string author;
        std::string website;
        std::vector<std::string> dependencies; ///< 依赖的其他插件名
        bool isBuiltin = false;
    };

    // ============================================================
    // 插件实例
    // ============================================================
    class Plugin {
    public:
        // The deleted copy operations below would otherwise suppress
        // the implicit default constructor, making every subclass
        // uninstantiable (found by the first real plugin, 9.286).
        Plugin() = default;
        virtual ~Plugin() = default;
        Plugin(const Plugin&) = delete;
        Plugin& operator=(const Plugin&) = delete;

        virtual PluginMeta GetMeta() const = 0;
        virtual bool OnLoad() = 0;
        virtual void OnUnload() = 0;
        virtual void OnUpdate(float dt) { (void)dt; }

        const std::vector<MenuItem>& GetMenuItems() const { return m_MenuItems; }
        const std::vector<PropertyDrawerInfo>& GetPropertyDrawers() const { return m_PropertyDrawers; }

    protected:
        friend class PluginManager;

        /** 注册一个菜单项 */
        void RegisterMenuItem(const std::string& path,
                              std::function<void()> action,
                              const std::string& shortcut = "",
                              int priority = 500) {
            m_MenuItems.push_back({path, shortcut, priority, std::move(action), GetMeta().name});
        }

        /** 注册一个属性绘制器 */
        void RegisterPropertyDrawer(const std::string& typeName,
                                     std::function<bool(void*, void*)> drawFn,
                                     int priority = 100) {
            m_PropertyDrawers.push_back({typeName, priority, std::move(drawFn), GetMeta().name});
        }

        std::vector<MenuItem> m_MenuItems;
        std::vector<PropertyDrawerInfo> m_PropertyDrawers;
    };

    // ============================================================
    // 动态插件 ABI（9.286）
    // ============================================================
    // 共享库必须用 C ABI 导出以下两个入口（避免名称修饰）：
    //   Plugin* EnginePlugin_Create();
    //   void    EnginePlugin_Destroy(Plugin*);
    // 插件对象在库内创建、由库内函数销毁。插件库一旦使用即常驻到
    // 进程结束（卸载会在库的静态析构阶段崩溃，实测 9.286；主流引擎
    // 同样从不卸载插件 DLL）。插件须与宿主同工具链/同 CRT 构建
    // （跨 DLL 传递 STL 对象的标准前提）。
    inline constexpr const char* kPluginCreateSymbol = "EnginePlugin_Create";
    inline constexpr const char* kPluginDestroySymbol = "EnginePlugin_Destroy";

    // ABI 版本协商（9.312）：插件必须导出
    //   uint32_t EnginePlugin_AbiVersion();
    // 返回其编译所依据的 ABI 版本。加载器拒绝版本不匹配的插件，
    // 避免旧 DLL 对着新 Plugin 基类布局运行（未定义行为）。
    inline constexpr uint32 kPluginAbiVersion = 1;
    inline constexpr const char* kPluginAbiVersionSymbol = "EnginePlugin_AbiVersion";

    // ============================================================
    // 声明式插件 Manifest / SemVer / 依赖 DAG（U3.3）
    // ============================================================
    struct PluginSemVer {
        uint32_t major = 0;
        uint32_t minor = 0;
        uint32_t patch = 0;
        std::string prerelease;

        static bool Parse(const std::string& text, PluginSemVer* out);
        std::string ToString() const;
        int Compare(const PluginSemVer& other) const;
    };

    struct PluginDependency {
        std::string name;
        std::string versionConstraint; ///< empty or "*" = any
        bool optional = false;
    };

    enum class PluginManifestKind {
        Native,
        Script,
        Wasm,
    };

    std::string PluginKindName(PluginManifestKind kind);

    struct PluginManifest {
        uint32_t formatVersion = 1;
        PluginManifestKind kind = PluginManifestKind::Native;
        std::string id;          ///< stable plugin identity / meta.name
        std::string name;        ///< display name (defaults to id)
        std::string version;
        std::string description;
        std::string author;
        std::string website;
        std::string entry;       ///< plugin-relative shared library path
        std::vector<std::string> permissions;
        std::vector<PluginDependency> dependencies;
    };

    bool IsKnownPluginPermission(const std::string& permission);
    bool ParsePluginManifestJson(const std::string& json,
                                 PluginManifest* out,
                                 std::string* error = nullptr);
    bool VersionSatisfies(const PluginSemVer& version,
                          const std::string& constraint,
                          std::string* error = nullptr);
    /// Resolves a manifest-relative plugin entry and fails closed if the
    /// canonical path is missing, not a regular file, or escapes the plugin
    /// directory (including through symlinks/junctions).
    bool ResolvePluginEntryPath(const std::string& directory,
                                const std::string& relativeEntry,
                                std::string* resolvedPath = nullptr,
                                std::string* error = nullptr);

    enum class PluginLoadState {
        Discovered,
        Loaded,
        RejectedManifest,
        RejectedEntry,
        RejectedMissingDependency,
        RejectedCycle,
        RejectedAbi,
        RejectedMetadata,
        LoadFailed,
    };

    struct PluginRecord {
        std::string directory;
        std::string manifestPath;
        std::string entryPath;
        PluginManifest manifest;
        PluginLoadState state = PluginLoadState::Discovered;
        std::string diagnostic;
        int loadOrder = -1;
        int64_t loadMicros = 0;
        std::string loadedVersion;
        uint64_t updateCalls = 0;
        uint64_t reloadCount = 0;

        bool IsLoaded() const { return state == PluginLoadState::Loaded; }
        const char* StateName() const;
    };

    // ============================================================
    // 插件管理器（单例）
    // ============================================================
    class PluginManager {
    public:
        static PluginManager& Get();

        PluginManager(const PluginManager&) = delete;
        PluginManager& operator=(const PluginManager&) = delete;

        // ── 插件生命周期 ──
        /** 初始化插件系统 */
        bool Init();

        /** 关机，卸载所有插件 */
        void Shutdown();

        /** 从目录加载所有插件。
         * requireNativePermission=true skips loose libraries and only loads
         * native manifests declaring the explicit "native.load" permission. */
        void LoadPluginsFromDirectory(
            const std::string& dir, bool requireNativePermission = false,
            const std::set<std::string>& reservedPluginIds = {});

        /** 加载单个插件 */
        bool LoadPlugin(std::unique_ptr<Plugin> plugin);

        /** 驱动已加载插件的 OnUpdate（dt 必须为有限非负值） */
        void Update(float dt);

        /** 卸载指定插件 */
        bool UnloadPlugin(const std::string& name);

        /** 获取已加载的插件列表 */
        std::vector<PluginMeta> GetLoadedPlugins() const;

        /** 最近一次目录扫描/加载的逐插件记录（含失败原因与耗时） */
        std::vector<PluginRecord> GetPluginRecords() const;
        /** 导出管理面板/诊断用的只读 JSON 报告。 */
        bool WriteReportJson(const std::string& path,
                             std::string* error = nullptr) const;
        /** 序列化与 WriteReportJson 相同格式的报告文本。 */
        std::string SerializeReportJson() const;

        // ── 菜单系统 ──
        /** 注册一个菜单项 */
        void RegisterMenuItem(const MenuItem& item);

        /** 获取所有已注册的菜单项 */
        const std::vector<MenuItem>& GetAllMenuItems() const { return m_MenuItems; }

        /** 按路径获取菜单项 */
        std::vector<MenuItem> GetMenuItemsByPath(const std::string& pathPrefix) const;

        // ── 属性绘制器 ──
        /** 注册一个自定义属性绘制器 */
        void RegisterPropertyDrawer(const PropertyDrawerInfo& drawer);

        /** 获取匹配的绘制器 */
        const PropertyDrawerInfo* FindPropertyDrawer(const std::string& typeName) const;

        // ── 生命周期钩子 ──
        /** 注册一个生命周期钩子回调 */
        void AddHook(EditorHook hook, std::function<void()> callback);

        /** 触发生命周期钩子 */
        void TriggerHook(EditorHook hook);

        // ── 包管理 ──
        /** 检查依赖是否满足 */
        bool CheckDependencies(const std::vector<std::string>& deps) const;

        /** 获取有冲突的依赖 */
        std::vector<std::string> GetMissingDependencies(
            const std::vector<std::string>& deps) const;

    private:
        using DestroyFn = void (*)(Plugin*);

        static void DestroyWithDefaultDeleter(Plugin* plugin);
        bool LoadPluginWithDeleter(Plugin* raw, DestroyFn destroy);

        PluginManager() = default;
        ~PluginManager() = default;

        std::vector<std::unique_ptr<Plugin, DestroyFn>> m_Plugins;
        /// Shared-library handles opened by LoadPluginsFromDirectory.
        /// Kept loaded for the process lifetime (see the ABI comment).
        std::vector<void*> m_LoadedLibraries;
        std::vector<PluginRecord> m_Records;
        std::vector<MenuItem> m_MenuItems;
        std::unordered_map<std::string, PropertyDrawerInfo> m_PropertyDrawers;
        std::unordered_map<int, EditorHookCallbacks> m_Hooks;
        std::string m_LoadingPluginName;
        mutable std::recursive_mutex m_Mutex;
    };

}} // namespace Engine::Plugin

// ============================================================
// 便捷宏 — 在插件实现中使用
// ============================================================
#define ENGINE_MENU_ITEM(path, action) \
    RegisterMenuItem(path, action)

#define ENGINE_PROPERTY_DRAWER(type, drawFn) RegisterPropertyDrawer(#type, drawFn)
