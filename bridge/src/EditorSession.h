#pragma once

/**
 * @file EditorSession.h
 * @brief 无头编辑会话核心 —— AV-005 防腐层（Phase 0）
 *
 * 职责：把 GP01ProductionSession 已验证的无头路径（manifest 加载 /
 * 场景实例化 / 实体 CRUD / 存盘）收编为 UI 无关的会话对象，
 * 供 C ABI（capi.cpp）与未来任何 frontend 消费。
 *
 * 禁止：此头文件 include imgui / EngineEditor / 任何面板头。
 *        .cpp 实现允许使用 Engine/Application.h 等引擎头文件（转发视口操作），
 *        但不得将引擎类型泄漏到此头文件的公共接口中。
 *        例外：Engine/Editor/EditorCameraInput.h 是纯 POD 结构体（零依赖），
 *        允许包含以支持输入转发。
 * 纪律：只使用冻结契约（ContentRegistry / SceneSerializerV1 / Scene）。
 */

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <set>
#include <vector>
#include <functional>
#include <unordered_map>
#include <Engine/Editor/EditorCameraInput.h>

#include <Engine/Core/Content/ContentAsset.h>
#include <Engine/Core/Content/ProjectPaths.h>
#include <Engine/Core/Content/RevisionStore.h>
#include <Engine/Core/Content/SceneSerializerV1.h>
#include <Engine/Core/Content/PrefabAsset.h>
#include <Engine/Core/Content/PrefabApplyCandidate.h>
#include <Engine/Core/Content/PrefabApplyRecord.h>
#include <Engine/Core/Content/PrefabReconciliationSources.h>
#include <Engine/Core/Content/PrefabReconciliation.h>
#include <Engine/Core/Scene/Scene.h>
#include <Engine/Core/Scene/PrefabInstanceMetadata.h>
#include <Engine/Core/RenderResources/TextureManager.h>
#include <Engine/OpenGL/OpenGLGraphicsFactory.h>
#include <Engine/Scripting/ScriptInstance.h>
#include <Engine/Scripting/LuaScriptPluginHost.h>
#include <Engine/Scripting/WasmScriptPluginHost.h>
#include <Engine/Wasm/WasmScriptInstance.h>

namespace Engine {
class Application;
class PhysicsRuntime2D;
class PhysicsRuntime3D;
}

namespace editor_bridge {

class EditorSession {
public:
    using EventFn = std::function<void(int32_t type, const char* payload)>;

    EditorSession();
    EditorSession(Engine::OpenGLGraphicsFactory& factory,
                 Engine::Application* application);
    ~EditorSession();
    EditorSession(const EditorSession&) = delete;
    EditorSession& operator=(const EditorSession&) = delete;

    /// 打开工程（legacy 入口）：manifest/scene 相对进程 CWD 解析。
    /// M1-A 起该入口在边界处把 CWD 一次性捕获为显式 legacy root；
    /// 新调用方应使用 OpenProjectRooted（K4.1 禁止从 CWD 推断工程根）。
    bool OpenProject(const std::string& manifestPath,
                     const std::string& scenePath);
    /// 打开工程（M1-A 规范入口）：工程根显式提供且固定；
    /// manifest/scene 是工程相对路径（根内绝对路径也接受，用于兼容读）。
    bool OpenProjectRooted(const std::string& projectRoot,
                           const std::string& manifestPath,
                           const std::string& scenePath);
    bool SaveProject();

    /// Mesh edit writeback: atomically replace a committed mesh asset
    /// file, then publish a new revision via SaveProject.
    bool SaveMeshAssetFile(const std::string& assetPath,
                           const std::string& bytes);

    int32_t GetEntityCount() const;
    int32_t GetAssetCount() const { return static_cast<int32_t>(m_Reg.Count()); }
    int32_t CreateEntity(const char* name);
    bool GetEntityName(int32_t index, std::string* out) const;
    bool GetEntityPosition(int32_t index, float out3[3]) const;
    bool SetEntityPosition(int32_t index, const float pos3[3]);

    // ── Phase 2 (AV-G2) ──
    bool DeleteEntity(int32_t index);
    uint64 GetEntitySceneId(int32_t index) const;
    bool SetEntityParent(uint64 childId, uint64 parentId, int32_t mode);
    bool DeleteEntityById(uint64 entityId);
    int32_t GetTotalEntityCount() const;
    bool GetEntityNameById(uint64 entityId, std::string* out) const;
    uint64 GetEntityParentId(uint64 entityId) const;
    int32_t GetEntityChildCount(uint64 entityId) const;
    uint64 GetEntityChildId(uint64 entityId, int32_t childIndex) const;
    bool GetEntityTransformById(uint64 entityId, float out9[9]) const;
    bool GetPrefabInstanceJsonForEntity(uint64 entityId, std::string* out) const;
    bool BuildPrefabApplyCandidateForInstance(
        uint64 rootEntityId, Engine::Content::PrefabApplyCandidateResult* out) const;
    bool PublishPrefabApplyPhase1(uint64 rootEntityId);
    bool PublishPrefabApplyPhase2(uint64 rootEntityId);
    bool ApplyPrefabOverrides(uint64 rootEntityId);
    bool LoadPrefabReconciliationSources(
        uint64 rootEntityId,
        Engine::Content::PrefabReconciliationSources* out);
    bool PreviewPrefabReconciliation(
        uint64 rootEntityId,
        Engine::Content::PrefabReconciliationPlan* out);
    bool PersistPrefabReconciliationConflicts(
        uint64 rootEntityId,
        const Engine::Content::PrefabReconciliationPlan& plan);
    bool ResolvePrefabReconciliationConflict(
        uint64 rootEntityId, const std::string& conflictId,
        const std::string& action, const nlohmann::json& value);
    bool ExecutePrefabReconciliation(uint64 rootEntityId);
    bool GetPrefabReconciliationStatusJson(uint64 rootEntityId,
                                           std::string* out);
    bool GetPrefabReconciliationPreviewJson(uint64 rootEntityId,
                                            std::string* out);
    bool RevertPrefabOverride(uint64 rootEntityId, uint64 localId,
                              const std::string& component,
                              const std::string& field);
    bool RevertPrefabInstance(uint64 rootEntityId);
    bool SetEntityTransformById(uint64 entityId, const float pos3[3],
                               const float euler3[3], const float scale3[3]);
    bool RenameEntityById(uint64 entityId, const std::string& newName);
    int32_t CreatePrefabFromEntity(uint64 entityId, const char* assetName);
    bool InstantiatePrefab(int32_t assetIndex, uint64 parentEntityId, uint64* newRootId);
    bool DuplicateEntityById(uint64 entityId, bool includeSubtree, uint64* newRootId);
    bool RenameEntity(int32_t index, const std::string& newName);
    bool GetEntitySprite(int32_t index, std::string* out) const;
    bool AssignSprite(int32_t assetIndex, int32_t entityIndex);

    // ── F1（Component Contract）：约定组件（Camera 等）──
    /// 挂载契约组件（单实例语义；类型未注册拒绝）。会置 dirty + 事件。
    bool AddComponent(int32_t entityIndex, const std::string& typeName);
    /// 移除契约组件（未找到拒绝）。会置 dirty + 事件。
    bool RemoveComponent(int32_t entityIndex, const std::string& typeName);
    /// 实体是否已挂载该契约组件。
    int32_t GetComponentCountById(uint64 entityId) const;
    bool GetComponentTypeAtById(uint64 entityId, int32_t compIndex,
                                std::string* out) const;
    bool GetComponentPropertyById(uint64 entityId, const std::string& typeName,
                                  const std::string& propName, std::string* out) const;
    bool SetComponentPropertyById(uint64 entityId, const std::string& typeName,
                                  const std::string& propName,
                                  const std::string& valueStr);
    bool MoveEntitySibling(uint64 entityId, int32 siblingIndex);
    bool HasComponent(int32_t entityIndex, const std::string& typeName) const;
    /// 实体上已挂载的契约组件数量（-1=失败）。
    int32_t GetComponentCount(int32_t entityIndex) const;
    /// 按序读契约组件稳定类型名（false=越界/无项目）。
    bool GetComponentTypeAt(int32_t entityIndex, int32_t compIndex,
                            std::string* out) const;
    /// 读契约组件反射属性（字符串值）。false=实体/组件/属性不存在。
    bool GetComponentProperty(int32_t entityIndex, const std::string& typeName,
                              const std::string& propName,
                              std::string* out) const;
    /// 写契约组件反射属性（编辑态；字符串按类型解析）。会置 dirty + 事件。
    bool SetComponentProperty(int32_t entityIndex, const std::string& typeName,
                              const std::string& propName,
                              const std::string& valueStr);
    /// P3-B：读实体脚本绑定路径（空串=无绑定；契约内 scriptGuid 是真实数据）
    bool GetEntityScript(int32_t index, std::string* out) const;
    /// P3-B：Assign Script —— 只写 binding 表（运行时由 Play 消费 director），
    /// 必须 Script 类型资产；置 dirty + 广播 EV_ENTITY_SCRIPT_ASSIGNED。
    bool AssignScript(int32_t assetIndex, int32_t entityIndex);

    bool GetAssetPath(int32_t index, std::string* out) const;
    int32_t GetAssetType(int32_t index) const;
    /// B6: committed asset availability (0=available,1=missing file,
    /// 2=path rejected, -1=bad index).
    int32_t GetAssetStatus(int32_t index) const;
    /// P7-A: material JSON read/update, dependency query, controlled reimport.
    bool GetMaterialJson(int32_t assetIndex, std::string* out) const;
    bool UpdateMaterial(int32_t assetIndex, const std::string& fieldsJson);
    bool GetAssetDependencies(int32_t assetIndex, std::string* out) const;
    int32_t ReimportAsset(int32_t assetIndex, bool discardLocalEdits);
    bool GetEntityTransform(int32_t index, float out9[9]) const;
    bool GetEditorViewProjection(float out16[16]) const;
    bool SetEntityTransform(int32_t index, const float pos3[3],
                            const float euler3[3],
                            const float scale3[3]);
    bool BeginSceneEdit(const std::string& label);
    bool CommitSceneEdit();
    bool CancelSceneEdit();
    bool UndoSceneEdit();
    bool RedoSceneEdit();
    bool CanUndoSceneEdit() const;
    bool CanRedoSceneEdit() const;
    void LoadMaterialEdits();
    std::string CaptureSceneJson();
    bool ApplySceneJson(const std::string& json);
    void RefreshDirtyFromScene();
    struct SceneEditHistoryEntry {
        std::string label;
        std::string before;
        std::string after;
    };
    std::vector<SceneEditHistoryEntry> m_SceneHistory;
    size_t m_SceneHistoryCursor = 0;
    bool m_SceneTxnActive = false;
    std::string m_SceneTxnLabel;
    std::string m_SceneTxnBefore;
    std::string m_SavedSceneJson;
    bool m_HasSavedScene = false;
    bool SaveMaterialEdits();
    bool GetAssetGuid(int32_t index, std::string* out) const;

    // ── Phase 3-C (Asset Browser) ──
    /// 导入资产（ContentRegistry::Import 幂等）。成功返回资产索引，失败 -1。
    int32_t ImportAsset(const std::string& path, int32_t type);
    /// 重命名资产（GUID 不变 → 场景绑定稳定）。物理文件改名 + 注册表更新。
    bool RenameAsset(int32_t assetIndex, const std::string& newName);
    /// M1-E：显式 reattach —— 用指定缺失 GUID 导入源文件（K3.5）。
    bool ReattachAsset(const std::string& missingGuidHex,
                       const std::string& sourcePath, int32_t type);

    bool ScriptRead(int32_t assetIndex, std::string* out);
    bool ScriptSave(int32_t assetIndex, const std::string& text);

    // ── Phase 3-D (P3-D) Runtime：Play / Reload / Stop ──
    /// 启动运行时：克隆编辑场景为新运行场景，绑定 GameplayAPI 句柄，
    /// 用 ScriptInstance 加载并执行指定脚本资产（assetIndex<0 = 项目 director：
    /// 第一个非空 scriptGuid）。失败返回 false 并在 Error/RuntimeError 取原因。
    bool Play(int32_t assetIndex);
    /// 热重载当前运行脚本：保留 _PERSIST 表（S4），随后重新 OnCreate。
    /// 语法/运行错误经 pcall 捕获，Session 不崩溃；返回 false + RuntimeError。
    bool Reload();
    /// 停止运行时并回到编辑态（重新绑定编辑场景）。非运行态为空操作。
    void Stop();
    /// 运行态单帧推进（可选；编辑器不发常驻帧时 gate 可手动 tick 验证 OnUpdate）
    bool RuntimeTick(float dt);
    struct RuntimeStats {
        uint32_t stopCount = 0;
        uint32_t onCreateCount = 0;
        uint32_t onDestroyCount = 0;
        uint32_t gameplayHandleCount = 0;
        bool playing = false;
        bool runtimeScenePresent = false;
        bool scriptValid = false;
        bool callbackAttached = false;
        bool gameplayScenePresent = false;
        bool hudDirty = false;
        /// Number of OnFixedUpdate steps dispatched since Play started.
        uint32_t fixedStepCount = 0;
        /// Fixed steps dropped because a frame stalled past the catch-up cap.
        uint32_t fixedStepDropped = 0;
        /// Effective fixed step (seconds) read from Physics::fixedTimestep.
        float fixedStepSeconds = 1.0f / 60.0f;
        /// Max catch-up steps allowed per frame for that fixed step.
        uint32_t fixedStepCap = 4;
    };
    bool GetRuntimeStats(RuntimeStats* out) const;
    /// 运行态探针：执行 `<probe> = _PERSIST[key]` 并返回整数值（D3b _PERSIST 验证）。
    /// 非运行态或取不到时返回 def。
    int32_t RuntimePersistInt(const std::string& key, int32_t def);
    /// 最近一次运行时动作（Play/Reload/Tick）的 Lua 诊断文本（成功时空串）
    const std::string& GetRuntimeError() const { return m_RuntimeError; }

    // ── Viewport（Phase 7）──
    /// 获取视口 FBO 颜色纹理的 OpenGL 句柄（GLuint）。未初始化返回 0。
    uint32_t GetViewportTextureHandle() const;
    /// 获取视口当前渲染尺寸。
    void GetViewportSize(int32_t* outWidth, int32_t* outHeight) const;
    /// 通知视口尺寸变化（Avalonia 控件 resize 时调用）。
    void SetViewportSize(int32_t width, int32_t height);
    /// 触发视口重绘（标记 dirty）。每帧由 Avalonia 调用一次。
    void ViewportTick(float dt);

    /// 设置视口相机位置（编辑态）。
    void SetViewportCameraPosition(float x, float y, float z);
    /// 获取视口相机位置。
    void GetViewportCameraPosition(float out3[3]) const;
    /// 设置视口相机投影类型：0=Perspective, 1=Orthographic。
    void SetViewportCameraProjection(int32_t type);
    /// 设置视口相机缩放（正交模式）。
    void SetViewportCameraZoom(float zoom);

    /// 转发鼠标移动事件到视口。
    void ViewportMouseMove(float x, float y);
    /// 转发鼠标按钮事件到视口（0=Left, 1=Right, 2=Middle; pressed=1/0）。
    void ViewportMouseButton(int32_t button, int32_t pressed);
    /// 转发鼠标滚轮事件到视口。
    void ViewportScroll(float delta);
    /// 转发键盘按键事件到视口。
    void ViewportKeyDown(int32_t key);
    void ViewportKeyUp(int32_t key);

    /// 视口鼠标拾取：返回实体索引（>=0），无命中返回 -1。
    int32_t ViewportPick(float ndcX, float ndcY);

    /// Gizmo 操作模式：0=Select, 1=Translate, 2=Rotate, 3=Scale。
    void SetGizmoMode(int32_t mode);
    /// Gizmo 坐标空间：0=World, 1=Local。
    void SetGizmoSpace(int32_t space);
    /// Gizmo 吸附开关及步长。
    void SetGizmoSnap(int32_t enabled, float value);
    /// 获取当前 Gizmo 状态。
    int32_t GetGizmoMode() const;
    int32_t GetGizmoSpace() const;
    int32_t GetGizmoSnapEnabled() const;
    float GetGizmoSnapValue() const;

    /// 视口网格可见性。
    void SetViewportGridVisible(int32_t visible);
    int32_t GetViewportGridVisible() const;

    /// Phase 7-B: 引擎 EditorCamera 外部输入模式。
    void SetCameraExternalInput(int32_t enabled);
    int32_t GetCameraExternalInput() const;

    /// Phase 7: 获取视口 FBO 像素（RGBA8）。返回所需字节数。
    int32_t GetViewportPixels(uint8_t* outBuffer, int32_t bufferSize);

    bool IsGraphicsReady() const { return m_Gfx && m_Gfx->IsReady(); }
    bool IsCreationThread() const { return m_CreationThreadId == std::this_thread::get_id(); }
    bool IsDirty() const { return m_Dirty; }
    /// K2.7：提交状态或身份完整性不可判定时置位，保存与 Play 被拒绝。
    bool IsRecoveryRequired() const { return m_RecoveryRequired; }

    void SetEventCallback(EventFn cb);
    const std::string& GetLastError() const { return m_LastError; }
    /// 最近一次 OpenProject 的非致命告警（如缺失 GUID 资产，契约内保留实体）。
    /// 空串 = 无告警。用于 E3 负路径观察。
    const std::string& GetWarnings() const { return m_Warnings; }
    /// 是否处于运行态（P3-D Play/Reload/Stop 维护）
    bool IsPlaying() const { return m_Playing.load(); }

    /// <summary>Runtime scene for presentation while Play is active; otherwise null.</summary>
    Engine::Scene* GetRuntimeScene() const {
        return m_Playing.load() ? m_Runtime.get() : nullptr;
    }

    // ── HRC-3 P1：production render 的内容来源（bridge 内部，非 C ABI）──
    //
    // EngineHost 的 production render step 需要拿到"当前打开的编辑场景"。
    // 刻意只暴露指针访问，不新增 C 导出（HRC-3 P2 才引入 managed 侧 Fetch op）。
    Engine::Scene* GetEditScene() const { return m_EditScene.get(); }
    /// EC-ALIGN: atomically replace the edit scene with a managed projection.
    /// JSON uses the versioned envelope documented in UI-EC-ABI-Behavior-Matrix.
    bool ApplySceneProjection(const std::string& projectionJson,
                              uint64_t* appliedRevision,
                              uint64_t* projectionGeneration);
    uint64_t ProjectionRevision() const { return m_ProjectionRevision; }
    uint64_t ProjectionGeneration() const { return m_ProjectionGeneration; }
    /// P6-1B B5-G4: bridge-internal committed asset access (no C ABI change).
    const Engine::Content::ProjectRoot* GetProjectRootForRuntime() const {
        return m_Root.IsValid() ? &m_Root : nullptr;
    }
    const Engine::Content::RevisionStore* GetRevisionStoreForRuntime() const {
        return m_Root.IsValid() ? &m_Revisions : nullptr;
    }
    /// 编辑场景里的可渲染内容数量（HRC-3 P1 的前置：0 ⇒ insufficient scene content）。
    int32_t CountEditSceneRenderables() const;
    /// 把编辑场景里"已有 sprite GUID 但尚未绑定纹理"的 sprite 绑上纹理。
    ///
    /// 背景（HRC-3 P1 实测发现）：场景反序列化只保留 sprite GUID
    /// （`SceneSerializerV1` → `EntityContentBinding::spriteGuid`），
    /// 纹理只在 `AssignSprite` 这种显式编辑动作里才被绑到 `SpriteComponent` 上。
    /// 于是 production render 收集到的 `RenderCommand::texture` 全是 null，
    /// `SceneRenderer::Render` 会跳过它们 —— 帧里一个 sprite 都画不出来。
    ///
    /// 本函数是**幂等**的、只读 GUID 不改语义，因此不属于新的编辑能力；
    /// 返回成功绑定的数量（0 表示场景里没有待绑定的 sprite）。
    int32_t BindEditSceneSpriteTextures();

private:
    /// Register session-backed console commands (save/load/undo/redo)
    /// in the EngineCore registry, shadowing the built-in NYI stubs
    /// for the session's lifetime; unregistered in the destructor.
    void RegisterEditorConsoleCommands();
    void UnregisterEditorConsoleCommands();

    void Emit(int32_t type, const std::string& payload);
    void PublishRuntimeState() noexcept;
    void RealignBindings();
    /// 按会话内稳定索引取资产条目（按值拷贝；false=越界/未找到）。
    /// 索引唯一事实源是 m_AssetOrder（只追加序）：OpenProject 时按注册表
    /// 快照建立，Import 时只 append，Rename 不改 GUID/位置 → 既有索引永不
    /// 位移。禁止直接 m_Reg.GetAllEntries()[i]：unordered_map 迭代序随
    /// 插入/重排变化，二次导入后旧索引会指向别的资产（P3-C 实证）。
    bool AssetAt(int32_t index, Engine::Content::AssetEntry* out) const;
    bool LoadPrefabSourceForInstance(
        const Engine::PrefabInstanceMetadata& metadata,
        Engine::Content::PrefabModel* model,
        std::string* error) const;
    /// 记录失败并返回 false（统一错误出口，供 ABI 层读取）
    bool Fail(const std::string& msg);
    /// 置 dirty（任何编辑路径统一入口）
    void MarkDirty();
    /// 共用打开实现：root 已在边界显式给出（legacy 入口传 CWD）。
    bool OpenProjectInternal(const std::string& projectRoot,
                             const std::string& manifestPath,
                             const std::string& scenePath);
    /// 把 registry path 解析为可读写文件路径：锚定 m_Root（M1-A，无 CWD）。
    Engine::Content::PathResolution ResolveContentPath(
        const std::string& path) const;
    /// 同上，失败返回空串（InstantiateScene 的可选解析器契约）。
    std::string ResolveAssetPath(const std::string& stored) const;
    /// K2.4：重试已提交但清理未完成的旧源删除（幂等）。
    void RetryPendingCleanup();
    /// M1-E：统一导入服务（工程内登记 / 外部源拷贝 / 显式 reattach 共用）。
    int32_t ImportAssetInternal(const std::string& input, int32_t type,
                                const std::string& reattachHex);
    /// P6-1B B3：静态模型导入（Mesh + Material 组原子提交；C-2 hash 幂等；
    /// C-1 单 Mesh 资产 + 内部 primitive spans，首材质渲染 + 显式 warning）。
    int32_t ImportModelAsset(const std::string& input,
                             const std::string& fwd, bool absolute,
                             const std::string& reattachHex,
                             bool forceReimport = false);
    /// Project-level script plugins (`<projectRoot>/plugins`) loaded for Play:
    /// Lua and WASM hosts share GameplayAPI scene context, update before
    /// physics each RuntimeTick, and publish runtime-report.json for the
    /// editor Plugins panel.
    struct AuxiliaryRuntimeScript {
        std::string path;
        bool isWasm = false;
        std::unique_ptr<Engine::Scripting::ScriptInstance> lua;
        std::unique_ptr<Engine::Wasm::WasmScriptInstance> wasm;
    };
    void ShutdownAuxiliaryScripts() noexcept;
    bool ReloadAuxiliaryScripts(std::string* error);

    void StartProjectScriptPlugins();
    void UpdateProjectScriptPlugins(float dt);
    /// Fixed-step dispatch for the director, scene auxiliary scripts and
    /// project script plugins (Lua coroutines advance on these steps).
    bool StepFixedSceneScripts(float fixedDt);
    /// Advance the live 2D/3D physics runtimes by exactly `substeps` fixed
    /// steps and sync results to the runtime scene. On failure records
    /// m_RuntimeError, stops Play and returns false.
    bool StepRuntimePhysics(int32_t substeps);
    void UpdateProjectScriptPluginsFixed(float fixedDt);
    void StopProjectScriptPlugins();
    void StartProjectNativePlugins();
    void StopProjectNativePlugins() noexcept;
    void ResetProjectNativePlugins() noexcept;
    void SyncProjectPluginReport() noexcept;

    std::thread::id m_CreationThreadId = std::this_thread::get_id();
    std::unique_ptr<Engine::OpenGLGraphicsFactory> m_OwnedGfx;
    Engine::OpenGLGraphicsFactory* m_Gfx = nullptr;
    Engine::Application* m_Application = nullptr;
    Engine::TextureManager m_TexMgr;
    Engine::Content::ContentRegistry m_Reg;
    /// 显式工程根（M1-A）：打开成功后固定；所有内容路径解析的唯一锚点。
    Engine::Content::ProjectRoot m_Root;
    /// M1-D：K1 单一提交点（current/Revision）。
    Engine::Content::RevisionStore m_Revisions;
    std::shared_ptr<Engine::Scene> m_EditScene;
    uint64_t m_ProjectionRevision = 0;
    uint64_t m_ProjectionGeneration = 0;
    std::vector<Engine::Content::EntityContentBinding> m_Bindings;
    std::unordered_map<uint64, Engine::Content::EntityContentBinding> m_BindingsById;
    /// 会话内稳定资产序（只追加 GUID；索引语义 = 此 vector 下标）
    std::vector<Engine::ResourceGUID> m_AssetOrder;

    std::string m_ScenePath;
    std::string m_ManifestPath;
    std::set<std::string> m_EditedMaterials;
    EventFn m_Event;
    mutable std::recursive_mutex m_EventMutex;
    mutable std::mutex m_ProofMutex;
    std::string m_LastError;
    std::string m_Warnings;
    /// 最近一次运行时动作的 Lua 诊断文本（Play/Reload/Tick 失败原因）
    std::string m_RuntimeError;
    Engine::Scripting::ScriptInstance m_Inst;   ///< 运行态导演脚本实例
    Engine::Wasm::WasmScriptInstance m_WasmInst; ///< 运行态 WASM 导演脚本实例
    std::vector<AuxiliaryRuntimeScript> m_AuxScripts; ///< 场景额外脚本绑定实例
    Engine::Scripting::LuaScriptPluginHost m_LuaPlugins; ///< 运行态 Lua 脚本插件宿主
    Engine::Scripting::WasmScriptPluginHost m_WasmPlugins; ///< 运行态 WASM 脚本插件宿主
    std::string m_ProjectPluginsRoot;            ///< 当前 Play 加载的插件目录（空=无）
    std::string m_ProjectPluginsSignature;       ///< 已发布插件报告的同步签名
    float m_ProjectPluginsReportTimer = 0.0f;    ///< 运行报告周期刷新计时（秒）
    float m_FixedStepAccumulator = 0.0f;         ///< 固定步累加器（秒，仅 Play 期有效）
    float m_FixedStepSeconds = 1.0f / 60.0f;      ///< 生效固定步长（Play 时读 Physics 设置）
    int m_FixedStepsPerTickCap = 4;               ///< 每帧追帧上限（由固定步长推导）
    uint32_t m_FixedStepCount = 0;               ///< Play 期已派发的固定步数
    uint32_t m_FixedStepDropped = 0;             ///< 追帧上限外丢弃的固定步数
    std::set<std::string> m_ProjectNativePluginIds; ///< 本次 Play 由会话管理的 native 插件 id
    bool m_ProjectNativePluginsOwned = false;    ///< 本会话是否调用过 PluginManager 加载 native 插件
    std::shared_ptr<Engine::Scene> m_Runtime;    ///< 运行态场景（编辑场景克隆）
    std::unique_ptr<Engine::PhysicsRuntime2D> m_Physics; ///< 运行态 2D 物理（Play 生命周期）
    std::unique_ptr<Engine::PhysicsRuntime3D> m_Physics3D; ///< 运行态 3D 物理（Play 生命周期）
    bool m_PhysicsDebugDrawEnabled = false; ///< phys_debug 开关（跨 Play 保值，Play 开始时注入运行时）
    std::string m_RuntimeScriptPath;             ///< 当前运行脚本的绝对路径
    bool m_RuntimeScriptIsWasm = false;          ///< 当前/最近导演脚本是否为 WASM
    std::atomic<bool> m_Playing{false};
    std::atomic<bool> m_RuntimeScenePresent{false};
    std::atomic<bool> m_ScriptValid{false};
    std::atomic<bool> m_PlayingSnapshot{false};
    std::atomic<bool> m_CallbackAttached{false};
    std::atomic<uint32_t> m_StopCount{0};
    RuntimeStats m_LastStats;
    bool m_Dirty = false;
    /// K2.4：提交成功但旧源清理失败的路径；重试幂等，成功即移除。
    std::vector<std::string> m_PendingCleanup;
    /// K2.7：提交状态不可证明时阻止保存与 Play（M1-D 将提供显式恢复入口）。
    bool m_RecoveryRequired = false;

    // ── Viewport state（Phase 7）──
    int32_t  m_ViewportWidth = 0;        ///< Bridge 侧缓存的视口宽度（用于 GetViewportSize 快速查询）
    int32_t  m_ViewportHeight = 0;       ///< Bridge 侧缓存的视口高度
    bool     m_ViewportInitialized = false;
    int32_t  m_GizmoMode = 0;            ///< 0=Select, 1=Translate, 2=Rotate, 3=Scale
    int32_t  m_GizmoSpace = 0;           ///< 0=World, 1=Local
    int32_t  m_GizmoSnapEnabled = 0;
    float    m_GizmoSnapValue = 0.5f;
    int32_t  m_ViewportGridVisible = 1;
    float    m_LastMouseX = 0.0f;
    float    m_LastMouseY = 0.0f;
    bool     m_CameraExternalInput = false;
    Engine::EditorCameraInput m_PendingInput;
};

} // namespace editor_bridge
