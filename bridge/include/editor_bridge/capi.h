#pragma once

/**
 * @file capi.h
 * @file EditorBridge C ABI —— Avalonia ↔ C++ Engine 的唯一边界（AV-002）
 *
 * 规则（docs/Avalonia-Editor-Migration-v1.md §3/§4）：
 *   - 只暴露不透明句柄，绝不泄漏 C++ 指针/引用/STL 类型
 *   - 字符串一律 UTF-8，调用方分配缓冲区
 *   - 单线程约定：所有句柄操作必须在创建线程上执行（Phase 0 无锁）
 *   - 事件经回调投递（同步，调用栈内触发），Phase 0 不做跨线程队列
 *   - 字符串输出函数（out+cap 模式）支持两调用法：
 *       第一次调用 out=NULL/cap=0 获取完整长度，第二次分配缓冲区后拷贝。
 *       返回 -1 表示错误，>=0 表示实际长度（含截断）。
 */

#include <stddef.h>
#include <stdint.h>

#if defined(__cplusplus)
#if defined(_WIN32) && defined(EDITOR_BRIDGE_EXPORTS)
#define EDITOR_BRIDGE_API extern "C" __declspec(dllexport)
#else
#define EDITOR_BRIDGE_API extern "C"
#endif
#elif defined(_WIN32) && defined(EDITOR_BRIDGE_EXPORTS)
#define EDITOR_BRIDGE_API __declspec(dllexport)
#elif defined(_WIN32)
#define EDITOR_BRIDGE_API __declspec(dllimport)
#else
#define EDITOR_BRIDGE_API
#endif

typedef void* EditorSessionHandle;

#pragma pack(push, 1)
typedef struct EditorSessionRuntimeStats {
    uint32_t struct_size;
    uint32_t stop_count;
    uint32_t on_create_count;
    uint32_t on_destroy_count;
    uint32_t gameplay_handle_count;
    int32_t playing;
    int32_t runtime_scene_present;
    int32_t script_valid;
    int32_t callback_attached;
    int32_t gameplay_scene_present;
    int32_t hud_dirty;
    int32_t session_present;
    int32_t allocator_present;
} EditorSessionRuntimeStats;

typedef struct EditorCameraState {
    uint32_t struct_size;
    uint32_t state_revision;
    int32_t projection;
    float position_x, position_y, position_z;
    float focus_x, focus_y, focus_z;
    float yaw, pitch, distance;
    float field_of_view, orthographic_size;
    float near_plane, far_plane;
    /// v1.32 additive camera roll in degrees, applied to the view up vector.
    float roll;
} EditorCameraState;
#pragma pack(pop)

/// C++ → C# 事件回调（同步触发；payload 为 UTF-8 文本，仅当次调用有效）
typedef void (*EditorEventCallback)(int32_t eventType,
                                    const char* payload,
                                    void* userData);

/// M1-F 测试专用故障注入钩子（生产默认空）。point 对应 RevisionStore
/// RevisionFaultPoint / ContentFaultPoint 的枚举值。
typedef void (*EditorFaultPointCallback)(int32_t point, void* userData);
/// 返回非 0 = 注入失败；tempPath/targetPath 为 UTF-8。
typedef int32_t (*EditorAtomicFaultCallback)(int32_t point,
                                             const char* tempPath,
                                             const char* targetPath,
                                             void* userData);

enum {
    EV_PROJECT_LOADED  = 1, ///< payload: "objects=<n>;assets=<n>"
    EV_ENTITY_CREATED  = 2, ///< payload: 实体名
    EV_ENTITY_MOVED    = 3, ///< payload: "idx=<i>;x=<f>;y=<f>;z=<f>"

    // ── Phase 2 (AV-G2) ──
    EV_PROJECT_SAVED   = 4, ///< payload: "entities=<n>"
    EV_ENTITY_DELETED  = 5, ///< payload: "idx=<i>;name=<n>"
    EV_ENTITY_RENAMED  = 6, ///< payload: "idx=<i>;old=<s>;new=<s>"
    EV_ENTITY_ASSIGNED = 7, ///< payload: "idx=<i>;asset=<assetIndex>;sprite=<path>"
    EV_ENTITY_SCRIPT_ASSIGNED = 8, ///< payload: "idx=<i>;asset=<assetIndex>;script=<path>"
    /// P3-C：资产导入（幂等）。payload: "idx=<i>;guid=<hex>;path=<p>;type=<t>"
    EV_ASSET_IMPORTED = 9,
    /// P3-C：资产重命名（GUID 不变，路径变）。payload: "idx=<i>;guid=<hex>;old=<p>;new=<p>"
    EV_ASSET_RENAMED = 10,
    /// P3-D：进入运行态（Play 成功）。payload: "script=<path>"
    EV_PLAY_STARTED = 11,
    /// P3-D：回到编辑态（Stop）。payload: ""
    EV_PLAY_STOPPED = 12,
    /// F1（Component Contract）：实体组件增删/属性变更。
    /// payload: "idx=<i>;type=<t>;action=<add|remove|set>"（Camera 等契约组件）
    EV_COMPONENT_CHANGED = 13,
    EV_COUNT             = 14, ///< 事件类型总数（用于边界检查）
};

// ── 会话生命周期 ──────────────────────────────────────────────

/// 返回 EditorBridge ABI 版本号（高位.低位）。版本不匹配时消费方应拒绝加载。
/// 例：返回 (1 << 16) | 0 表示 v1.0。
EDITOR_BRIDGE_API int32_t EditorBridge_GetVersion(void);
EDITOR_BRIDGE_API int32_t EditorBridge_RegisterMainThread(void);

/// 创建编辑会话。失败返回 NULL（内存不足）。
EDITOR_BRIDGE_API EditorSessionHandle EditorSession_Create(void);
/// 销毁编辑会话（若正在运行则先 Stop）。h 为 NULL 时为空操作。
EDITOR_BRIDGE_API void EditorSession_Destroy(EditorSessionHandle h);

// ── 工程 ─────────────────────────────────────────────────────

/// 打开工程（manifest + scene）。成功后广播 EV_PROJECT_LOADED。
/// Legacy 兼容入口（K4.4）：相对路径以进程 CWD 为 legacy root 解析；
/// CWD 在调用边界一次性捕获为显式根，之后不再读取。新调用方用 Rooted 版本。
EDITOR_BRIDGE_API int32_t EditorSession_OpenProject(EditorSessionHandle h,
                                                    const char* manifestPath,
                                                    const char* scenePath);
/// 打开工程（M1-A 规范入口）：工程根显式提供（必须为已存在的绝对目录）。
/// manifestPath / scenePath 为工程相对路径（根内绝对路径兼容接受）；
/// 解析不读取进程 CWD，越界/UNC/盘符/`.`/`..` 以结构化错误拒绝。
EDITOR_BRIDGE_API int32_t EditorSession_OpenProjectRooted(EditorSessionHandle h,
                                                          const char* projectRoot,
                                                          const char* manifestPath,
                                                          const char* scenePath);
EDITOR_BRIDGE_API int32_t EditorSession_SaveProject(EditorSessionHandle h);

// ── 场景查询 / 实体操作 ────────────────────────────────────────

EDITOR_BRIDGE_API int32_t EditorSession_GetEntityCount(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_GetAssetCount(EditorSessionHandle h);

/// 创建实体；name==NULL 或空串时自动命名 Entity/_2/_3...
/// 返回索引（失败 -1）。成功广播 EV_ENTITY_CREATED。
EDITOR_BRIDGE_API int32_t EditorSession_CreateEntity(EditorSessionHandle h,
                                                     const char* name);
/// 按 index 读实体名到 out（UTF-8，截断安全）。返回实际长度（失败 -1）。
EDITOR_BRIDGE_API int32_t EditorSession_GetEntityName(EditorSessionHandle h,
                                                      int32_t index,
                                                      char* out,
                                                      int32_t cap);
/// 读实体位置（Scene 冻结契约：仅 px/py/pz）。失败返回非 0。
EDITOR_BRIDGE_API int32_t EditorSession_GetEntityPosition(EditorSessionHandle h,
                                                          int32_t index,
                                                          float out3[3]);
/// 写实体位置（编辑态；越界索引拒绝；会置 dirty）。成功广播 EV_ENTITY_MOVED。
EDITOR_BRIDGE_API int32_t EditorSession_SetEntityPosition(EditorSessionHandle h,
                                                          int32_t index,
                                                          const float pos3[3]);
/// P7-B: 9 floats = position[3], Euler degrees[3], scale[3].
EDITOR_BRIDGE_API int32_t EditorSession_GetEditorViewProjection(
    EditorSessionHandle h, float out16[16]);
EDITOR_BRIDGE_API int32_t EditorSession_GetEntityTransform(EditorSessionHandle h,
                                                           int32_t index,
                                                           float out9[9]);
EDITOR_BRIDGE_API int32_t EditorSession_SetEntityTransform(
    EditorSessionHandle h, int32_t index, const float pos3[3],
    const float euler3[3], const float scale3[3]);

EDITOR_BRIDGE_API uint64_t EditorSession_GetEntitySceneId(
    EditorSessionHandle h, int32_t index);
EDITOR_BRIDGE_API int32_t EditorSession_GetTotalEntityCount(EditorSessionHandle h);
EDITOR_BRIDGE_API uint64_t EditorSession_GetEntityParentId(
    EditorSessionHandle h, uint64_t entityId);
EDITOR_BRIDGE_API int32_t EditorSession_GetEntityChildCount(
    EditorSessionHandle h, uint64_t entityId);
EDITOR_BRIDGE_API uint64_t EditorSession_GetEntityChildId(
    EditorSessionHandle h, uint64_t entityId, int32_t childIndex);
EDITOR_BRIDGE_API int32_t EditorSession_GetEntityNameById(
    EditorSessionHandle h, uint64_t entityId, char* out, int32_t cap);

EDITOR_BRIDGE_API int32_t EditorSession_GetEntityTransformById(
    EditorSessionHandle h, uint64_t entityId, float out9[9]);
EDITOR_BRIDGE_API int32_t EditorSession_SetEntityTransformById(
    EditorSessionHandle h, uint64_t entityId, const float pos3[3],
    const float euler3[3], const float scale3[3]);
EDITOR_BRIDGE_API int32_t EditorSession_SetEntityParent(
    EditorSessionHandle h, uint64_t childId, uint64_t parentId, int32_t mode);
EDITOR_BRIDGE_API int32_t EditorSession_DeleteEntityById(
    EditorSessionHandle h, uint64_t entityId);
/// G3: duplicate an entity/subtree by Scene Entity ID; returns new root via out param.
EDITOR_BRIDGE_API int32_t EditorSession_DuplicateEntity(
    EditorSessionHandle h, uint64_t entityId, int32_t includeSubtree,
    uint64_t* outNewRootId);

/// G4-3: create a committed Prefab Asset from a Scene subtree. Returns asset index or -1.
EDITOR_BRIDGE_API int32_t EditorSession_CreatePrefabFromEntity(
    EditorSessionHandle h, uint64_t entityId, const char* assetName);

/// G5: instantiate a committed Prefab under parentId (0 = scene root).
EDITOR_BRIDGE_API int32_t EditorSession_InstantiatePrefab(
    EditorSessionHandle h, int32_t assetIndex, uint64_t parentEntityId,
    uint64_t* outRootEntityId);

/// G6: Prefab instance metadata/override JSON for an entity.
EDITOR_BRIDGE_API int32_t EditorSession_GetPrefabInstanceJson(
    EditorSessionHandle h, uint64_t entityId, char* out, int32_t cap);

/// G6: revert one/few/all instance overrides.
EDITOR_BRIDGE_API int32_t EditorSession_RevertOverride(
    EditorSessionHandle h, uint64_t rootEntityId, uint64_t localId,
    const char* component, const char* field);
EDITOR_BRIDGE_API int32_t EditorSession_RevertPrefabInstance(
    EditorSessionHandle h, uint64_t rootEntityId);

/// G6-4: apply all instance overrides through Phase 1 + Phase 2.
EDITOR_BRIDGE_API int32_t EditorSession_ApplyPrefabOverrides(
    EditorSessionHandle h, uint64_t rootEntityId);
EDITOR_BRIDGE_API int32_t EditorSession_RenameEntityById(
    EditorSessionHandle h, uint64_t entityId, const char* newName);
EDITOR_BRIDGE_API int32_t EditorSession_BeginSceneEdit(EditorSessionHandle h,
                                                       const char* label);
EDITOR_BRIDGE_API int32_t EditorSession_CommitSceneEdit(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_CancelSceneEdit(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_UndoSceneEdit(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_RedoSceneEdit(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_CanUndoSceneEdit(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_CanRedoSceneEdit(EditorSessionHandle h);
/// 删除实体（编辑态；越界拒绝；会置 dirty）。成功广播 EV_ENTITY_DELETED。
EDITOR_BRIDGE_API int32_t EditorSession_DeleteEntity(EditorSessionHandle h,
                                                     int32_t index);
/// 重命名实体（编辑态；空名/重名拒绝；会置 dirty）。成功广播 EV_ENTITY_RENAMED。
EDITOR_BRIDGE_API int32_t EditorSession_RenameEntity(EditorSessionHandle h,
                                                      int32_t index,
                                                      const char* newName);
/// 读实体当前 Sprite 绑定的资产路径（无绑定返回空串，失败返回 -1）。
EDITOR_BRIDGE_API int32_t EditorSession_GetEntitySprite(EditorSessionHandle h,
                                                        int32_t index,
                                                        char* out,
                                                        int32_t cap);
/// 给实体 Assign Sprite：assetIndex 必须是 Texture 资产；会置 dirty。
/// 成功广播 EV_ENTITY_ASSIGNED。
EDITOR_BRIDGE_API int32_t EditorSession_AssignSprite(EditorSessionHandle h,
                                                     int32_t assetIndex,
                                                     int32_t entityIndex);
/// 读实体脚本绑定路径（无绑定返回空串，失败返回 -1）。P3-B。
EDITOR_BRIDGE_API int32_t EditorSession_GetEntityScript(EditorSessionHandle h,
                                                        int32_t index,
                                                        char* out,
                                                        int32_t cap);
/// 给实体 Assign Script（binding 表）：assetIndex 必须是 Script 资产；
/// 会置 dirty。成功广播 EV_ENTITY_SCRIPT_ASSIGNED。P3-B。
EDITOR_BRIDGE_API int32_t EditorSession_AssignScript(EditorSessionHandle h,
                                                     int32_t assetIndex,
                                                     int32_t entityIndex);
/// 导入资产（ContentRegistry::Import，幂等）：path 为工程相对路径
/// （M1-A 起锚定打开时的 ProjectRoot，不再相对 CWD），type 0=Texture 1=Script。
/// 文件必须已存在。成功返回资产索引（≥0），失败 -1。
/// 会置 dirty。成功广播 EV_ASSET_IMPORTED。P3-C。
EDITOR_BRIDGE_API int32_t EditorSession_ImportAsset(EditorSessionHandle h,
                                                    const char* path,
                                                    int32_t type);
/// M1-E：显式 reattach —— 用指定缺失 GUID 导入源文件（K3.5）。
EDITOR_BRIDGE_API int32_t EditorSession_ReattachAsset(EditorSessionHandle h,
                                                      const char* missingGuid,
                                                      const char* sourcePath,
                                                      int32_t type);
/// 重命名资产（GUID 不变 → 场景绑定稳定）：物理文件改名 + 注册表路径更新。
/// newName 不含扩展名（按原扩展名补全）。成功 0，失败 -1。会置 dirty。
/// 成功广播 EV_ASSET_RENAMED。P3-C。
EDITOR_BRIDGE_API int32_t EditorSession_RenameAsset(EditorSessionHandle h,
                                                    int32_t assetIndex,
                                                    const char* newName);

// ── 资产查询（Asset Browser Phase 4 的最小前驱）────────────────

EDITOR_BRIDGE_API int32_t EditorSession_GetAssetPath(EditorSessionHandle h,
                                                     int32_t index,
                                                     char* out,
                                                     int32_t cap);
/// B6/P8: 0=Texture 1=Script 2=Mesh 3=Material 4=Prefab; -1 = bad index.
EDITOR_BRIDGE_API int32_t EditorSession_GetAssetType(EditorSessionHandle h,
                                                     int32_t index);
/// B6: committed asset availability (0=available,1=missing file,2=path rejected,-1=bad index).
EDITOR_BRIDGE_API int32_t EditorSession_GetAssetStatus(EditorSessionHandle h,
                                                       int32_t index);
/// P7-A: material JSON read/update, dependency graph, controlled reimport.
EDITOR_BRIDGE_API int32_t EditorSession_GetMaterialJson(EditorSessionHandle h,
                                                        int32_t assetIndex,
                                                        char* out, int32_t cap);
EDITOR_BRIDGE_API int32_t EditorSession_UpdateMaterial(
    EditorSessionHandle h, int32_t assetIndex, const char* fieldsJson);
EDITOR_BRIDGE_API int32_t EditorSession_GetAssetDependencies(
    EditorSessionHandle h, int32_t assetIndex, char* out, int32_t cap);
/// discardLocalEdits=0 blocks reimport when any referenced material was edited.
EDITOR_BRIDGE_API int32_t EditorSession_ReimportAsset(
    EditorSessionHandle h, int32_t assetIndex, int32_t discardLocalEdits);
/// 读资产 GUID（32 字符 hex）。越界失败返回 -1，否则返回长度。
EDITOR_BRIDGE_API int32_t EditorSession_GetAssetGuid(EditorSessionHandle h,
                                                     int32_t index,
                                                     char* out,
                                                     int32_t cap);

// ── 脚本文档（Script Editor；纯内容文件 IO，走 registry 解析 + manifest 目录兜底）─

/// 读取脚本资产全文（UTF-8）。失败返回 -1，否则返回实际长度。
/// 路径解析：registry 路径锚定打开时的 ProjectRoot（M1-A；不读 CWD），
/// 使 scratch 工程自包含。
EDITOR_BRIDGE_API int32_t EditorSession_ScriptRead(EditorSessionHandle h,
                                                   int32_t assetIndex,
                                                   char* out,
                                                   int32_t cap);
/// 写回脚本资产全文（覆盖）。以真实写盘结果为准；成功再清 dirty。
EDITOR_BRIDGE_API int32_t EditorSession_ScriptSave(EditorSessionHandle h,
                                                   int32_t assetIndex,
                                                   const char* text);

// ── 运行时（Phase 3-D）：Play / Reload / Stop / Tick ────────────────

/// 启动运行时：资产索引（assetIndex>=0）或项目 director（assetIndex<0）。
/// 克隆编辑场景为运行场景，加载并 OnCreate 指定导演脚本。
/// 成功返回 1，失败 0（原因经 GetLastError / GetRuntimeError）。
/// 成功广播 EV_PLAY_STARTED。
EDITOR_BRIDGE_API int32_t EditorSession_Play(EditorSessionHandle h,
                                             int32_t assetIndex);
/// 热重载当前运行脚本（保留 _PERSIST 表）。成功 1，失败 0（语法/运行错误
/// 经 GetRuntimeError 取回；Session 不崩溃）。
EDITOR_BRIDGE_API int32_t EditorSession_Reload(EditorSessionHandle h);
/// 停止运行时，回到编辑态。非运行态为空操作。广播 EV_PLAY_STOPPED。
EDITOR_BRIDGE_API void     EditorSession_Stop(EditorSessionHandle h);
/// 运行态单帧推进（GameplayAPI::OnUpdate）。非运行态空操作。
EDITOR_BRIDGE_API void     EditorSession_RuntimeTick(EditorSessionHandle h,
                                                     float dt);
EDITOR_BRIDGE_API int32_t  EditorSession_GetRuntimeStats(
    EditorSessionHandle h,
    EditorSessionRuntimeStats* stats);
/// 是否处于运行态。
EDITOR_BRIDGE_API int32_t EditorSession_IsPlaying(EditorSessionHandle h);
/// 最近一次运行时动作（Play/Reload/Tick）的 Lua 诊断文本（成功时空串）。
EDITOR_BRIDGE_API int32_t EditorSession_GetRuntimeError(EditorSessionHandle h,
                                                        char* out,
                                                        int32_t cap);
/// 运行态探针：返回 `_PERSIST[key]`（整数）。key 为裸键名（不含引号）。
/// 非运行态/取不到时返回 defaultVal。
EDITOR_BRIDGE_API int32_t EditorSession_RuntimePersistInt(
    EditorSessionHandle h, const char* key, int32_t defaultVal);

// ── Component Contract（F1）：实体契约组件（Camera 等）─────────────
// 契约身份 = 稳定类型名（与 Serialization/Lua 共用）。typeName 必须为已
// 注册的契约组件类型，否则 Add 拒绝。属性经反射元数据读写（字符串值）。

/// 给实体挂载一个契约组件（类型已注册才成功）；单实例语义（重复 = 幂等返回既有）。
/// 会置 dirty。成功 0，失败 -1。成功广播 EV_COMPONENT_CHANGED(action=add)。
EDITOR_BRIDGE_API int32_t EditorSession_AddComponent(EditorSessionHandle h,
                                                     int32_t entityIndex,
                                                     const char* typeName);
/// 从实体移除契约组件（按其稳定类型名）。会置 dirty。成功 0，失败 -1。
/// 成功广播 EV_COMPONENT_CHANGED(action=remove)。
EDITOR_BRIDGE_API int32_t EditorSession_RemoveComponent(EditorSessionHandle h,
                                                        int32_t entityIndex,
                                                        const char* typeName);
/// 实体是否已挂载该契约组件：1/0；失败 -1。
EDITOR_BRIDGE_API int32_t EditorSession_HasComponent(EditorSessionHandle h,
                                                     int32_t entityIndex,
                                                     const char* typeName);
/// 实体上已挂载的契约组件数量；失败 -1。
EDITOR_BRIDGE_API int32_t EditorSession_GetComponentCount(EditorSessionHandle h,
                                                          int32_t entityIndex);
/// 按序读实体上第 compIndex 个契约组件的稳定类型名。返回长度或 -1。
EDITOR_BRIDGE_API int32_t EditorSession_GetComponentTypeAt(
    EditorSessionHandle h, int32_t entityIndex, int32_t compIndex,
    char* out, int32_t cap);
/// 读组件反射属性值（字符串形式：bool->"true/false"，float->%g，int->十进制，
/// string->原样）。返回长度或 -1（实体/组件/属性不存在）。
EDITOR_BRIDGE_API int32_t EditorSession_GetComponentProperty(
    EditorSessionHandle h, int32_t entityIndex, const char* typeName,
    const char* propName, char* out, int32_t cap);
/// 写组件反射属性值（编辑态；字符串按属性类型解析）。会置 dirty。成功 0，失败 -1。
/// 成功广播 EV_COMPONENT_CHANGED(action=set)。
EDITOR_BRIDGE_API int32_t EditorSession_SetComponentProperty(
    EditorSessionHandle h, int32_t entityIndex, const char* typeName,
    const char* propName, const char* valueStr);

// ── Viewport（Phase 7）：纹理共享 / 相机 / 输入 / Gizmo ──────────

/// 获取视口 FBO 颜色纹理的 OpenGL 句柄（GLuint）— Legacy 占位入口。
/// Wave 4 (9.364) 决策：此旧 EditorSession 接口保持 CPU-readback 语义，
/// 恒返回 0（不伪造跨上下文 GLuint）；GPU 共享纹理请使用 EngineHost
/// FETCH op 92 GET_PRESENTATION_SHARED_TEXTURE + PBO 自动降级。
/// 非编辑态/未初始化时同样返回 0；尺寸经 GetViewportSize 获取。
EDITOR_BRIDGE_API uint32_t EditorSession_GetViewportTextureHandle(
    EditorSessionHandle h);
/// 获取视口当前渲染尺寸（像素）。outWidth/outHeight 不可为 NULL。
EDITOR_BRIDGE_API int32_t EditorSession_GetViewportSize(
    EditorSessionHandle h, int32_t* outWidth, int32_t* outHeight);
/// 通知视口尺寸变化（Avalonia 控件 resize 时调用）。引擎按需重建 FBO。
EDITOR_BRIDGE_API void EditorSession_SetViewportSize(
    EditorSessionHandle h, int32_t width, int32_t height);
/// 触发视口重绘（标记 dirty）。每帧由 Avalonia 调用一次。
EDITOR_BRIDGE_API void EditorSession_ViewportTick(EditorSessionHandle h, float dt);

/// 设置视口相机位置（编辑态）。x/y/z 世界坐标。
EDITOR_BRIDGE_API void EditorSession_SetViewportCameraPosition(
    EditorSessionHandle h, float x, float y, float z);
/// 获取视口相机位置。out3 不可为 NULL。
EDITOR_BRIDGE_API void EditorSession_GetViewportCameraPosition(
    EditorSessionHandle h, float out3[3]);
/// 设置视口相机投影类型：0=Perspective, 1=Orthographic。
EDITOR_BRIDGE_API void EditorSession_SetViewportCameraProjection(
    EditorSessionHandle h, int32_t type);
/// 设置视口相机缩放（正交模式）。
EDITOR_BRIDGE_API void EditorSession_SetViewportCameraZoom(
    EditorSessionHandle h, float zoom);

/// 转发鼠标移动事件到视口（Avalonia PointerMoved 调用）。x/y 为控件内局部坐标。
EDITOR_BRIDGE_API void EditorSession_ViewportMouseMove(
    EditorSessionHandle h, float x, float y);
/// 转发鼠标按钮事件到视口（0=Left, 1=Right, 2=Middle; pressed=1/0）。
EDITOR_BRIDGE_API void EditorSession_ViewportMouseButton(
    EditorSessionHandle h, int32_t button, int32_t pressed);
/// 转发鼠标滚轮事件到视口。delta>0 向上，delta<0 向下。
EDITOR_BRIDGE_API void EditorSession_ViewportScroll(
    EditorSessionHandle h, float delta);
/// 转发键盘按键事件到视口（Avalonia KeyDown/KeyUp 调用）。key 为 Avalonia Key 枚举值。
EDITOR_BRIDGE_API void EditorSession_ViewportKeyDown(
    EditorSessionHandle h, int32_t key);
EDITOR_BRIDGE_API void EditorSession_ViewportKeyUp(
    EditorSessionHandle h, int32_t key);

/// 视口鼠标拾取：ndcX/ndcY 为 [-1,1] 归一化设备坐标。返回实体索引（>=0），
/// 无命中返回 -1。仅在编辑态有效。
EDITOR_BRIDGE_API int32_t EditorSession_ViewportPick(
    EditorSessionHandle h, float ndcX, float ndcY);

/// Gizmo 操作模式：0=Select, 1=Translate, 2=Rotate, 3=Scale。
EDITOR_BRIDGE_API void EditorSession_SetGizmoMode(
    EditorSessionHandle h, int32_t mode);
/// Gizmo 坐标空间：0=World, 1=Local。
EDITOR_BRIDGE_API void EditorSession_SetGizmoSpace(
    EditorSessionHandle h, int32_t space);
/// Gizmo 吸附开关及步长。enabled=1/0, value=吸附步长（如 0.5, 45.0）。
EDITOR_BRIDGE_API void EditorSession_SetGizmoSnap(
    EditorSessionHandle h, int32_t enabled, float value);
/// 获取当前 Gizmo 模式/空间/吸附状态。
EDITOR_BRIDGE_API int32_t EditorSession_GetGizmoMode(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_GetGizmoSpace(EditorSessionHandle h);
EDITOR_BRIDGE_API int32_t EditorSession_GetGizmoSnapEnabled(EditorSessionHandle h);
EDITOR_BRIDGE_API float   EditorSession_GetGizmoSnapValue(EditorSessionHandle h);

/// 视口网格可见性：visible=1/0。
EDITOR_BRIDGE_API void EditorSession_SetViewportGridVisible(
    EditorSessionHandle h, int32_t visible);
EDITOR_BRIDGE_API int32_t EditorSession_GetViewportGridVisible(
    EditorSessionHandle h);

/// Phase 7-B: 启用/禁用引擎 EditorCamera 的外部输入模式。
/// 启用后 EditorCamera 不再读取 ImGui::GetIO()，而是使用 ViewportMouseMove/Button/Scroll/Key 系列调用。
EDITOR_BRIDGE_API void EditorSession_SetCameraExternalInput(
    EditorSessionHandle h, int32_t enabled);
EDITOR_BRIDGE_API int32_t EditorSession_GetCameraExternalInput(
    EditorSessionHandle h);

/// Phase 7 纹理读取：将视口 FBO 的 RGBA8 像素拷贝到 outBuffer（调用者分配）。
/// 返回值 = 实际拷贝的字节数；outBuffer 为 NULL 或 bufferSize 不足时返回所需字节数（含 4 字节宽高头）。
/// 数据布局：[int32 width][int32 height][uint8 RGBA × width×height]。
EDITOR_BRIDGE_API int32_t EditorSession_GetViewportPixels(
    EditorSessionHandle h, uint8_t* outBuffer, int32_t bufferSize);

// ── 脏状态（P2-E：Clean->Edit->Dirty->Save->Clean）─────────────

/// 会话是否发生过未保存的编辑（Create/Delete/Rename/SetPosition/Assign 置位；Save 清位）。
EDITOR_BRIDGE_API int32_t EditorSession_IsDirty(EditorSessionHandle h);

// ── 事件 ─────────────────────────────────────────────────────

EDITOR_BRIDGE_API void EditorSession_SetEventCallback(
    EditorSessionHandle h, EditorEventCallback cb, void* userData);

/// M1-F 测试专用：进程级故障注入钩子；cb=null 清除。
EDITOR_BRIDGE_API void EditorSession_SetRevisionFaultHookForTesting(
    EditorFaultPointCallback cb, void* userData);
EDITOR_BRIDGE_API void EditorSession_SetContentFaultHookForTesting(
    EditorFaultPointCallback cb, void* userData);
EDITOR_BRIDGE_API void EditorSession_SetAtomicFaultHookForTesting(
    EditorAtomicFaultCallback cb, void* userData);

// ── 诊断 ─────────────────────────────────────────────────────

/// 取最近一次失败的 UTF-8 错误文本（无错误返回空串）。
EDITOR_BRIDGE_API int32_t EditorSession_GetLastError(EditorSessionHandle h,
                                                     char* out,
                                                     int32_t cap);
/// 取最近一次 OpenProject 的非致命告警（如缺失 GUID 资产；实体保留）。空串=无。
EDITOR_BRIDGE_API int32_t EditorSession_GetWarnings(EditorSessionHandle h,
                                                     char* out,
                                                     int32_t cap);

typedef void* EngineHostHandle;
typedef int32_t EngineHostStatus;
typedef int32_t EngineHostStage;

/// A7-1 起冻结的 EngineHost ABI 版本。单一来源；native 与 managed 都必须引用此值。
///
/// **HRC-3 P2：v1.1 → v1.2（明确的 ABI increment）**
/// 增量内容**只有一个**：在既有 `EngineHost_Fetch` 的 op 空间内新增
/// `ENGINE_HOST_OP_GET_PRESENTATION_FRAME`（additive op）。
/// 明确**没有**做的事：
///   - 不新增任何 export function（`EngineHost_Fetch` 复用既有导出）；
///   - 不改 `RuntimeResult`（仍为 76B，字段/顺序/packing 全部不变）；
///   - 不改任何既有 op 的编号、容量或语义（新增 op 取 28，既有 0..27 不动）；
///   - 不改 `ENGINE_HOST_STAGE_*` 与既有 `ENGINE_HOST_STATUS_*` 的取值。
/// 新增的 `ENGINE_HOST_STATUS_NO_NEW_FRAME = 11` 是**追加**取值，不占用既有值。
/// v1.3 -> v1.4（Slice D / P-1）：**不新增任何导出、op、status**，
/// 只把 `PickResultPacket` 的 `reserved` 正式定义为 `entity_index`。
///
/// 为什么必须升版本：`reserved` 在 v1.3 的契约是"必须为 0"（managed 解码器
/// 曾显式断言 `reserved == 0`），因此"改用该字段"是一次**真实的契约变更**，
/// 不是新增字段。升版本让 lockstep 校验（M1 / M8-B / test_bridge）能抓住
/// native/managed 混搭，而不是让 v1.4 被静默当作 v1.3。
/// v1.4 -> v1.5（Slice E）：新增 append-only op `SET_VIEWPORT_SIZE = 30`
/// （`OP_COUNT` 30 -> 31），并把 presentation 容量常量拆分为
/// 「默认尺寸 / 最大尺寸 / 分配容量」。**不新增导出、不新增 status、
/// 不改任何 packet 结构**（frame packet 的 header 本来就带 w/h）。
///
/// 为什么必须升版本：`ENGINE_HOST_FRAME_PACKET_BYTES` 的**语义与数值**都变了
/// （从"帧大小"变成"最大容量"）。不升版本时，v1.4 managed（按 1.92 MB 分配）
/// 与 v1.5 native（可能产出更大帧）会在**运行时**才失败，而不是在 `Create()`
/// 处被 lockstep 抓住。
///
/// v1.5 -> v1.6（Content v2 M1-A）：新增两个导出
/// `EditorSession_OpenProjectRooted` 与 `EngineHost_OpenProjectRooted`，
/// 打开工程时显式接收 `ProjectRoot`（K4.1），既有导出/结构/op/status 不变。
/// 为什么必须升版本：导出本身是 additive，但 managed 生产打开路径改为 rooted 后，
/// 与 v1.5 native 混搭只会在**首次打开工程**时失败；升版本让 lockstep 在 `Create()`
/// 处抓住混搭，而不是让 rooted 调用在运行期才暴露缺失符号。
///
/// v1.6 -> v1.7（Content v2 M1-E）：新增导出 `EditorSession_ReattachAsset`
/// （显式缺失 GUID reattach）。既有导出、结构、op、status 不变。
/// v1.7 -> v1.8（M1-F）：新增**测试专用**故障注入钩子导出；生产默认空，
/// 不改变正常路径语义。既有导出、结构、op、status 不变。
///
/// v1.8 -> v1.9（T-6-B）：新增导出 `EngineHost_PollEngineLogs` 与两个
/// **自然对齐** POD（`EngineLogRecordV1` 2392B / `EngineLogPollStatsV1` 40B）。
/// 既有导出、`EV_*`、op 空间、status 取值、`RuntimeResult`（仍 76B）全部不变。
/// 为什么必须升版本：新增导出是 additive，但 managed 日志轮询会直接按新结构
/// 布局解释 native 输出；v1.8 native + v1.9 managed 混搭若不升版本，只会在
/// 首次 poll 时才以错误布局暴露。升版本让 lockstep 在 `Create()` 处失败。
/// v1.9 -> v1.10 (P6-1B B6): additive EngineHost op GET_ASSET_STATUS=32;
/// GetAssetType now returns 3 for Material (2 remains Mesh). No export/struct/
/// RuntimeResult layout changes.
/// v1.10 -> v1.11 (P7-A): additive material edit/dependency/reimport exports
/// and EngineHost ops 33..36. Existing layouts/op numbers unchanged.
/// v1.22 -> v1.23 (VP3-B): additive Fetch-only Region Pick op 75 (count 76)
/// and 64B RegionPickResultHeader / 8B RegionPickEntity. Existing 32B
/// PickResultPacket, exports, op IDs 0..74 and RuntimeResult are unchanged.
/// v1.23 -> v1.24 (VP5): additive Dispatch op 76 SET_VIEWPORT_GRID
/// (visible, base cell size, opacity). Existing exports, packets, RuntimeResult
/// and op IDs 0..75 are unchanged.
/// v1.24 -> v1.25 (VP6): additive Dispatch op 77 SET_VIEWPORT_OVERLAYS
/// (bit mask: origin/bounds/colliders). Existing exports, packets,
/// RuntimeResult and op IDs 0..76 are unchanged.
/// v1.25 -> v1.26 (UI-EC EC-05): additive presentation ops 78..82
/// (SET/GET view mode, GET draw-call count, SET/GET camera fly speed).
/// All are value-only: no new struct, no packet, RuntimeResult stays 76B and
/// op IDs 0..77 keep their meaning.
/// v1.27 -> v1.28 (EC-ALIGN): additive Game View/PiP second surface ops
/// 86 SET_GAME_VIEW (enable + dimensions) and 87 GET_GAME_VIEW_FRAME.
/// Existing exports, structs, ops and status values stay frozen.
/// v1.29 -> v1.30: additive presentation-surface ops 90 SET_PRESENTATION_SURFACE
/// and 91 GET_PRESENTATION_SURFACE_STATE plus PresentationSurfaceStateV1 (64B).
/// No existing op, export, packet or status value changed; version is bumped so
/// mixed v1.29/v1.30 hosts fail the managed lockstep check.
/// v1.30 -> v1.31: additive EngineLogRecordV2 drain (no op-number change).
/// v1.31 -> v1.32: additive camera roll, ViewportPickDetailV1, SnapDetailV1 and
/// the two pick/snap detail exports. Op count stayed 92.
/// v1.32 -> v1.33: additive multi-viewport camera slots (exports
/// EngineHost_Set/GetViewportCameraState, no new struct/op), additive
/// GET_PRESENTATION_SHARED_TEXTURE (op 92, 64B PresentationSharedTextureV1),
/// and native PICK arg0=2/3 circle/polygon masks over the existing op payload
/// (floatArg carries the shape/bbox, strArg carries "x,y;x,y;..." points).
/// Existing exports, structs, packets, op IDs 0..91 and status values are frozen.
/// v1.33 -> v1.34: additive quad-view layout (exports
/// EngineHost_Set/GetViewportLayout, no new struct/op). Layout 0 renders one
/// full-frame camera; layout 1 composites the four camera slots into a 2x2
/// grid on the same presentation surface, with the active slot receiving live
/// navigation input. Op count stays 93.
/// v1.34 -> v1.35: additive asymmetric quad split (exports
/// EngineHost_Set/GetViewportSplit, no new struct/op). Ratios are presentation
/// state and gate on 0.1..0.9; pane scissors, separators, hit testing and CPU
/// pick rays all read the same rounded split pixels. Op count stays 93.
/// v1.35 -> v1.36: additive top-left async frame rows (no new struct/op).
/// GET_PRESENTATION_FRAME arg0=3 and GET_GAME_VIEW_FRAME arg0=2 use the same
/// bounded PBO/fence ring but write the packet rows in Avalonia top-left order,
/// so the managed presenter copies the packet payload directly into the bitmap
/// instead of paying a second full-frame reorder copy. Op count stays 93.
/// v1.36 -> v1.37: additive overlay presentation style on the existing op-77
/// payload (no new struct/op). When floatArg is present, [0] is a 0..1 opacity
/// multiplier, [1..3] a 0..1 RGB tint, and [4] a 0.25..4 marker-scale multiplier
/// for screen-constant icon crosses. Callers that pass no floatArg keep the
/// historical fully opaque, untinted, unit-scale overlay. Op count stays 93.
/// v1.37 -> v1.38: additive mesh-attribute overlay bits on the same op-77 mask
/// (no new struct/op): bit9 tangents/bitangents, bit10 UV seam edges. The data
/// comes from authored mesh vertices (TANGENT/UV0), never synthesized from a
/// fake buffer. Op count stays 93.
/// v1.38 -> v1.39: additive overlay line-width float on the same op-77 payload.
/// When op-77 arg1 equals ENGINE_HOST_OVERLAY_ARG_STYLE_EXTENDED, floatArg[5]
/// carries a 1..6 physical-pixel line width that the host clamps to the driver's
/// aliased line-width range. A v1.37/v1.38 caller keeps passing arg1=0 and a
/// five-element array, so the host never reads past the array it was handed.
/// Op count stays 93.
/// v1.39 -> v1.40: additive two-pane layout values on the existing
/// EngineHost_Set/GetViewportLayout exports (no new struct/op). Layout 2 is a
/// left/right split, layout 3 a top/bottom split; each uses camera slots 1 and
/// 2 with the same rounded split ratios. A v1.39 host rejects those values, so
/// the managed UI only offers them after the ABI gate.
/// Op count stays 93.
/// v1.40 -> v1.41: op 92 (GET_PRESENTATION_SHARED_TEXTURE) now reports a real
/// D3D11 keyed-mutex producer registered into the GL context through
/// WGL_NV_DX_interop2 and exported as a legacy global share handle.
/// `available == 1` only after the GPU texture was actually created; hosts
/// without the extension keep `status == 1` and the PBO readback path.
/// No new struct/op: op count stays 93.
/// v1.41 -> v1.42: additive Dispatch op 93 SET_VIEWPORT_SSAO. arg0 = enabled
/// (0/1), floatArg[0] = strength in [0,1] for the depth-based screen-space
/// occlusion pass applied to the Shaded channel. Out-of-range values are
/// rejected, never clamped. No existing op, export or struct changed.
/// v1.42 -> v1.43: additive Fetch-only op 94 GET_RENDER_STATS returning
/// RenderStatsV1 (32B), the per-frame draw-call/triangle/vertex/entity
/// counters. The counters are read non-destructively (baseline delta on the
/// runtime thread), so the in-engine HUD keeps owning its destructive reset.
/// RenderFrameMetadataV1 stays frozen; existing ops 0..93 are unchanged.
/// v1.43 -> v1.44: additive op 95 GET_ENVIRONMENT_STATE returning
/// EnvironmentStateV1 (160B) with the real IBL enabled/active/baked flags and
/// the Radiance HDR source the baker attempted, plus op 96
/// SET_ENVIRONMENT_ENABLED (arg0 = 0/1) to toggle the same baked IBL the
/// renderer samples. Existing ops 0..94 and all structs stay frozen.
/// v1.44 -> v1.45: additive overlay bit 11 (2048) on the existing op-77 mask
/// draws the real skeleton pose from each SkinningComponent. No new op and no
/// struct change; op count stays 97.
/// v1.45 -> v1.46: additive overlay bit 12 (4096) draws the real per-vertex
/// bone weights of each SkinnedMesh (max influence, blue->red). Same op-77
/// mask, no new op, op count stayed 97.
/// v1.46 -> v1.47: additive Fetch-only op 97 GET_SKINNING_BONES returns the
/// sorted, newline-separated, unique bone names of every visible
/// SkinningComponent (UTF-8, no trailing newline; 0 when the scene has none),
/// and Dispatch op 98 SET_WEIGHT_BONE takes the chosen name in strArg (null or
/// empty = the v1.46 max-influence view) and filters overlay bit 12 to that
/// bone. Existing ops 0..96 and all structs stay frozen.
/// v1.47 -> v1.48: additive Dispatch op 99 SET_ENVIRONMENT_SOURCE takes the
/// Radiance .hdr path in strArg and rebakes the production IBL from it on the
/// runtime thread (GL make-current bracketing like presentation readback).
/// The attempted path is reported through the existing op-95 state; a failed
/// bake is not a dispatch failure. Existing ops 0..98 and structs stay frozen.
/// v1.48 -> v1.49: additive Fetch-only op 100 GET_MATERIAL_PREVIEW renders a
/// preview sphere with the given committed Material asset's binding into a
/// 256x256 offscreen target on the runtime thread and returns the usual
/// frame packet (16B header + bottom-up RGBA). Existing ops 0..99 and all
/// structs stay frozen.
/// v1.49 -> v1.50: additive Dispatch op 101 BAKE_LIGHT_PROBE (strArg = decimal
/// scene entity id) captures a light probe's six-face bake on the runtime
/// thread, plus Fetch-only op 102 GET_LIGHT_PROBE_STATE reporting
/// LightProbeStateV1 (24B) for the same id; overlay mask bit 13 draws probe
/// influence spheres. Existing ops 0..100 and structs stay frozen.
/// v1.50 -> v1.51: additive Dispatch op 103 BAKE_NAVMESH builds the flat
/// navmesh from mesh bounds, Dispatch op 104 FIND_NAVMESH_PATH stores a BFS
/// path for floatArg [fromXYZ, toXYZ], Fetch op 105 GET_NAVMESH_PATH returns
/// it as [u32 count][u32 reserved][count x 3 x f32], and Fetch op 106
/// GET_NAVMESH_STATE reports NavMeshStateV1 (24B); overlay bit 14 draws the
/// walkable boundary and last path. Ops 0..102 and structs stay frozen.
/// v1.51 -> v1.52: additive Dispatch op 107 EXECUTE_EDITOR_SCRIPT runs a
/// sandboxed Lua editor script and records its editor operations, plus
/// Fetch-only op 108 GET_EDITOR_SCRIPT_RESULT returning the recorded ops as
/// JSON. Ops 0..106 and structs stay frozen.
/// v1.52 -> v1.53: additive Dispatch op 109 SET_SHADOW_ENABLED (arg0 = 0/1)
/// toggles production shadow mapping, plus Fetch-only op 110
/// GET_SHADOW_STATE returning ShadowStateV1 (24B). Ops 0..108 and structs
/// stay frozen.
/// v1.53 -> v1.54: additive Dispatch ops 111 SET_TRANSFORM_OVERRIDE and
/// 112 CLEAR_TRANSFORM_OVERRIDES for ephemeral gizmo-drag transforms.
/// Ops 0..110 and structs stay frozen.
/// v1.54 -> v1.55: additive Fetch-only op 113 GET_OP_CAPABILITIES returns
/// the implemented-op bitmask (OpCapabilitiesV1, 40B). Ops 0..112 and
/// structs stay frozen.
/// v1.55 -> v1.56: additive Dispatch op 114 SET_ANIMATION_SCRUB plus
/// Fetch-only op 115 GET_ANIMATION_SCRUB_STATE for edit-mode animation
/// scrubbing. Ops 0..113 and structs stay frozen.
/// v1.56 -> v1.57: additive Dispatch op 116 SET_RENDER_EXPOSURE and the
/// Rendered view mode (ViewMode 21) with ACES + sRGB output. Ops 0..115
/// and structs stay frozen.
/// v1.57 -> v1.58: additive Dispatch op 117 SET_ANIMATION_TRANSPORT plus
/// Fetch-only op 118 GET_ANIMATION_TRANSPORT_STATE for edit-mode clip
/// playback transport (play/pause/loop/speed over the scrub channel).
/// Ops 0..116 and structs stay frozen.
/// v1.58 -> v1.59: additive Fetch-only op 119 GET_ANIMATION_CLIPS plus
/// Dispatch op 120 SET_ANIMATION_CLIP for per-entity clip selection.
/// Ops 0..118 and structs stay frozen.
/// v1.59 -> v1.60: additive Dispatch op 121 SET_MESH_VERTEX_POSITIONS
/// (JSON batch of absolute local vertex positions; session-scoped mesh
/// editing). Ops 0..119 and structs stay frozen.
/// v1.60 -> v1.61: additive Dispatch ops 122 DELETE_MESH_FACES,
/// 123 DELETE_MESH_VERTICES and 124 EXTRUDE_MESH_FACES (JSON payloads).
/// Ops 0..121 and structs stay frozen.
/// v1.61 -> v1.62: additive Dispatch op 125 SAVE_MESH_ASSET (writes the
/// retained edited mesh asset back to its committed file + publishes).
/// Ops 0..124 and structs stay frozen.
/// v1.62 -> v1.63: additive Dispatch op 126 REPLACE_MESH_GEOMETRY
/// (whole-geometry restore for mesh-edit undo/redo). Ops 0..125 frozen.
/// v1.63 -> v1.64: additive Dispatch op 127 SPLIT_MESH_EDGES (midpoint
/// edge split for mesh editing). Ops 0..126 and structs stay frozen.
/// v1.64 -> v1.65: additive Dispatch op 128 SET_CUSTOM_GIZMO (strArg = UTF-8
/// JSON custom native gizmo shape: pivot/activeId/segments in normalized
/// screen-plane handle units; arg0=0 clears, arg0=1 replaces atomically).
/// The shape is drawn depth-aware in the same two-pass path as the built-in
/// gizmo; legacy ops 0..127 and structs stay frozen.
#define ENGINE_HOST_ABI_VERSION ((1 << 16) | 65)

/// v1.39 op-77 arg1 marker: the style floatArg also carries [5] = line width.
/// Passing any other arg1 keeps the v1.37 payload length (five floats).
#define ENGINE_HOST_OVERLAY_ARG_STYLE_EXTENDED 1

/// HRC-3 P1（D4 已后置 ⇒ v1 目标尺寸固定）：production presentation target 的**初始**尺寸。
/// 单一来源，供 P1 的 presentation FBO、P2 的 Fetch 静态容量、P3 的 gate 断言共用。
/// 这是**编译期常量**，不改变任何导出、结构体布局或既有 op 语义，因此
/// **不构成 ABI increment**（P2 新增 op 时才做 v1.1 → v1.2 的版本递增）。
///
/// Slice E：上面这句"尺寸固定"已不再成立。常量拆成三层：
///   - **默认尺寸**：project 打开后、尚未收到 SET_VIEWPORT_SIZE 时的尺寸。
///     保持不变（800×600），使 P1/P2 的既有证据面与非 resize gate 继续成立。
///   - **最大尺寸**：协议允许的上界，决定分配容量。超出即拒绝，不截断。
///   - **分配容量**：见 `ENGINE_HOST_FRAME_PACKET_MAX_BYTES`。
/// 帧的**实际**尺寸一律取 frame packet header 的 width/height，不是这三个常量。
#define ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH 800
#define ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT 600

/// 协议允许的最大呈现尺寸（3840×2160，4K UHD）。超出该范围的重置请求被拒绝。
/// 这是编译期常量；放大上界不改变导出、结构体布局或 op 语义，不构成 ABI increment。
#define ENGINE_HOST_PRESENTATION_MAX_WIDTH 3840
#define ENGINE_HOST_PRESENTATION_MAX_HEIGHT 2160

/// 兼容别名：既有断言/证据把"presentation 尺寸"读作**默认尺寸**。
/// 新代码请直接使用 `_DEFAULT_` / `_MAX_` 两者，不要依赖别名的歧义。
#define ENGINE_HOST_PRESENTATION_WIDTH ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH
#define ENGINE_HOST_PRESENTATION_HEIGHT ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT

enum {
    ENGINE_HOST_STATUS_SUCCESS = 0,
    ENGINE_HOST_STATUS_SKIPPED_NOT_PLAYING = 1,
    ENGINE_HOST_STATUS_INVALID_STATE = 2,
    ENGINE_HOST_STATUS_WRONG_THREAD = 3,
    ENGINE_HOST_STATUS_INIT_FAILED = 4,
    ENGINE_HOST_STATUS_GL_FAILED = 5,
    ENGINE_HOST_STATUS_SESSION_FAILED = 6,
    ENGINE_HOST_STATUS_TICK_FAULT = 7,
    ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE = 8,
    ENGINE_HOST_STATUS_SHUTDOWN_FAILED = 9,
    ENGINE_HOST_STATUS_EDIT_ACCEPTED = 10,
    /// HRC-3 P2 新增（追加取值，v1.2）：请求的 presentation frame 自上次成功 fetch 之后
    /// **没有新的帧**。此时 `EngineHost_Fetch` 返回 0，**不写出任何 packet 字节**，
    /// 调用方必须复用自己已持有的上一帧 packet —— 但**由调用方决定**，本层绝不
    /// 静默重发旧像素来伪装成"新帧"。
ENGINE_HOST_STATUS_NO_NEW_FRAME = 11,
/// HRC-3 D3：已有 pending pick 结果尚未被取走时再次提交请求。
/// append-only，接在 `NO_NEW_FRAME = 11` 之后；**不重新编号任何既有 status**。
/// 配对 stage = `ENGINE_HOST_STAGE_EDIT`（既有值：busy 的成因就是 pending/edit 队列已占用）。
/// 注意：本 status **不**消费、也不替换 outstanding request。
ENGINE_HOST_STATUS_PICK_BUSY = 12
};

enum {
    ENGINE_HOST_STAGE_BOOTSTRAP = 0,
    ENGINE_HOST_STAGE_PLATFORM = 1,
    ENGINE_HOST_STAGE_GL_CONTEXT = 2,
    ENGINE_HOST_STAGE_GLAD = 3,
    ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM = 4,
    ENGINE_HOST_STAGE_FBO = 5,
    ENGINE_HOST_STAGE_SESSION = 6,
    ENGINE_HOST_STAGE_OPEN_PROJECT = 7,
    ENGINE_HOST_STAGE_PLAY = 8,
    ENGINE_HOST_STAGE_TICK = 9,
    ENGINE_HOST_STAGE_SHUTDOWN = 10,
    ENGINE_HOST_STAGE_EDIT = 11
};

/// A7 op-dispatch seam：不带输出缓冲的 editor session 操作。
/// 全部经 EngineHost 的单一 Submit executor 进入 native runtime thread。
/// 参数按固定槽位解释（无序列化协议）：
///   arg0/arg1 = int32 索引或类型码；strArg = UTF-8 字符串；floatArg = 3 float。
enum {
    ENGINE_HOST_OP_NONE = 0,
    ENGINE_HOST_OP_CREATE_ENTITY = 1,
    ENGINE_HOST_OP_DELETE_ENTITY = 2,
    ENGINE_HOST_OP_RENAME_ENTITY = 3,
    ENGINE_HOST_OP_SET_ENTITY_POSITION = 4,
    ENGINE_HOST_OP_GET_ENTITY_COUNT = 5,
    ENGINE_HOST_OP_GET_ENTITY_NAME = 6,
    ENGINE_HOST_OP_GET_ASSET_COUNT = 7,
    ENGINE_HOST_OP_GET_ASSET_PATH = 8,
    ENGINE_HOST_OP_GET_ASSET_TYPE = 9,
    ENGINE_HOST_OP_GET_ASSET_GUID = 10,
    ENGINE_HOST_OP_IMPORT_ASSET = 11,
    ENGINE_HOST_OP_RENAME_ASSET = 12,
    ENGINE_HOST_OP_GET_ENTITY_SPRITE = 13,
    ENGINE_HOST_OP_GET_ENTITY_SCRIPT = 14,
    ENGINE_HOST_OP_ASSIGN_SCRIPT = 15,
    ENGINE_HOST_OP_SCRIPT_READ = 16,
    ENGINE_HOST_OP_SCRIPT_SAVE = 17,
    ENGINE_HOST_OP_SAVE_PROJECT = 18,
    ENGINE_HOST_OP_ADD_COMPONENT = 19,
    ENGINE_HOST_OP_REMOVE_COMPONENT = 20,
    ENGINE_HOST_OP_HAS_COMPONENT = 21,
    ENGINE_HOST_OP_GET_COMPONENT_PROPERTY = 22,
    ENGINE_HOST_OP_SET_COMPONENT_PROPERTY = 23,
    ENGINE_HOST_OP_IS_DIRTY = 24,
    ENGINE_HOST_OP_GET_WARNINGS = 25,
    ENGINE_HOST_OP_ASSIGN_SPRITE = 26,
    ENGINE_HOST_OP_GET_ENTITY_POSITION = 27,
    /// HRC-3 P2 新增（**Fetch-only**，v1.2）。通过既有 `EngineHost_Fetch` 取一整个
    /// presentation 帧。packet 是**静态容量**的（尺寸编译期固定，见
    /// ENGINE_HOST_PRESENTATION_* 与 ENGINE_HOST_FRAME_PACKET_*），无协商、无分配。
    /// 布局（packed，小端，偏移以字节计）：
    ///     0  int32  width
    ///     4  int32  height
    ///     8  uint64 frame_id      ← 与像素在**同一次 runtime-thread Submit** 内取得
    ///    16  uint8  rgba[width * height * 4]   ← GL 原生布局：行优先、左下角起
    /// 语义：
    ///   - 有新帧：返回 packet 字节数，`result->status = ENGINE_HOST_STATUS_SUCCESS`；
    ///   - 无新帧：返回 0，`result->status = ENGINE_HOST_STATUS_NO_NEW_FRAME`，
    ///     **不写任何字节**（调用方不会读到被污染/过期的数据）。
    /// `strArg*` 忽略. EC-ALIGN additive mode `arg0=2`: one bounded PBO+fence
/// async readback slot; returns NO_NEW_FRAME without writing while pending.
/// v1.36 additive `arg0=3`: same async slot, rows already in top-left order.
ENGINE_HOST_OP_GET_PRESENTATION_FRAME = 28,
/// HRC-3 D3：pick 请求 / 结果。
///
/// 同一个 op 值在两个入口上语义不同（这正是"结果读取不得走普通 Dispatch 执行路径"
/// 的实现方式）：
///   - `EngineHost_Dispatch(PICK, floatArg=[x,y])` → 提交请求，返回 pending
///     operation_id（`RuntimeResult.operation_id`），status = `EDIT_ACCEPTED`；
///     仅表示"已受理"，执行发生在下一次 `PumpOneFrame` 内。
///   - `EngineHost_Fetch(PICK, out=packet)` → 取回 typed pick 结果。
/// v1.23: Dispatch(PICK, arg0=1, floatArg=[x0,y0,x1,y1]) submits one
/// Region Pick. Fetch its result with
/// FETCH_VIEWPORT_REGION_PICK_RESULT through EngineHost_Fetch. Region and
/// point picks share the same capacity=1 / PICK_BUSY state.
/// v1.33 additive modes on the *same* PICK op (no new op number):
///   arg0=2 CIRCLE:  floatArg=[cx, cy, radius, 0] in top-left canonical pixels;
///   arg0=3 POLYGON: floatArg=[x0,y0,x1,y1] is the bounding rect used for the
///                   depth-tested readback, strArg carries the closed outline
///                   as "x,y;x,y;..." (even-odd fill, max 256 points).
/// The mask is evaluated per read-back pixel in canonical screen space, so the
/// result keeps the native depth/occlusion pass instead of a managed projection
/// filter. Box remains arg0=1 and is unchanged.
ENGINE_HOST_OP_PICK = 29,
/// Slice E：设置 presentation viewport 尺寸（**只登记**，不即时重建）。
///
/// 参数：`floatArg[0] = width`、`floatArg[1] = height`（像素）。
/// 语义：
///   - 仅当 `0 < w,h <= ENGINE_HOST_PRESENTATION_MAX_*` 且有限时受理；
///   - **last-wins**：连续请求只保留最新一个，不排队、不逐次重建；
///   - 真正生效发生在**下一次** `PumpOneFrame` 的 current-context 窗口内、
///     渲染**之前** —— 因此"新尺寸"与"新像素"永远同帧，不存在
///     "新尺寸 + 旧内容"的混用；
///   - 生效那一帧会**作废**该帧的 pending pick（其坐标属于旧尺寸空间），
///     产出 `ENGINE_HOST_PICK_NOT_READY`；
///   - 零尺寸 / 超限 / 非有限值一律**拒绝**（不 clamp、不截断），
///     保持当前 FBO 尺寸不变并记录诊断。
ENGINE_HOST_OP_SET_VIEWPORT_SIZE = 30,
/// EC-ALIGN additive mode: payloadVersion=2 keeps the 39-float layout and may
/// carry exact uint64 selection ids as comma-separated decimal text in strArg.
ENGINE_HOST_OP_SET_CAMERA_INPUT = 31,
/// B6: committed asset availability (0=available, 1=missing/unreadable,
/// 2=path rejected, -1=bad index). Dispatch op; returns int.
ENGINE_HOST_OP_GET_ASSET_STATUS = 32,
/// P7-A additive ops (fetch strings return JSON/raw material string).
ENGINE_HOST_OP_GET_MATERIAL_JSON = 33,
ENGINE_HOST_OP_UPDATE_MATERIAL = 34,
ENGINE_HOST_OP_GET_ASSET_DEPENDENCIES = 35,
ENGINE_HOST_OP_REIMPORT_ASSET = 36,
ENGINE_HOST_OP_GET_ENTITY_TRANSFORM = 37,
ENGINE_HOST_OP_SET_ENTITY_TRANSFORM = 38,
ENGINE_HOST_OP_UNDO_SCENE = 39,
ENGINE_HOST_OP_REDO_SCENE = 40,
ENGINE_HOST_OP_CAN_UNDO_SCENE = 41,
ENGINE_HOST_OP_CAN_REDO_SCENE = 42,
ENGINE_HOST_OP_BEGIN_SCENE_EDIT = 43,
ENGINE_HOST_OP_COMMIT_SCENE_EDIT = 44,
ENGINE_HOST_OP_CANCEL_SCENE_EDIT = 45,
/// P7-B: editor camera view-projection matrix (16 floats, column-major).
ENGINE_HOST_OP_GET_EDITOR_VIEW_PROJECTION = 46,
/// EC-ALIGN additive mode: arg0=-1 + strArg=<GameObject::ID> resolves an object
/// id (including children) to its stable scene entity id; index mode unchanged.
ENGINE_HOST_OP_GET_ENTITY_SCENE_ID = 47,
ENGINE_HOST_OP_GET_TOTAL_ENTITY_COUNT = 48,
ENGINE_HOST_OP_GET_ENTITY_PARENT_ID = 49,
ENGINE_HOST_OP_GET_ENTITY_CHILD_COUNT = 50,
ENGINE_HOST_OP_GET_ENTITY_CHILD_ID = 51,
ENGINE_HOST_OP_GET_ENTITY_NAME_BY_ID = 52,
ENGINE_HOST_OP_GET_ENTITY_TRANSFORM_BY_ID = 53,
ENGINE_HOST_OP_SET_ENTITY_TRANSFORM_BY_ID = 54,
ENGINE_HOST_OP_SET_ENTITY_PARENT = 55,
ENGINE_HOST_OP_DELETE_ENTITY_BY_ID = 56,
    ENGINE_HOST_OP_RENAME_ENTITY_BY_ID = 57,
    ENGINE_HOST_OP_DUPLICATE_ENTITY = 58,
    ENGINE_HOST_OP_GET_LAST_DUPLICATED_ENTITY_ID = 59,
    ENGINE_HOST_OP_CREATE_PREFAB_FROM_ENTITY = 60,
    ENGINE_HOST_OP_INSTANTIATE_PREFAB = 61,
    ENGINE_HOST_OP_GET_LAST_INSTANTIATED_ENTITY_ID = 62,
    ENGINE_HOST_OP_GET_PREFAB_INSTANCE_JSON = 63,
    ENGINE_HOST_OP_REVERT_OVERRIDE = 64,
    ENGINE_HOST_OP_APPLY_PREFAB_OVERRIDES = 65,
    ENGINE_HOST_OP_GET_PREFAB_RECONCILIATION_STATUS = 66,
    ENGINE_HOST_OP_PREVIEW_PREFAB_RECONCILIATION = 67,
    ENGINE_HOST_OP_APPLY_PREFAB_RECONCILIATION = 68,
    ENGINE_HOST_OP_RESOLVE_RECONCILIATION_CONFLICT = 69,
    ENGINE_HOST_OP_GET_COMPONENT_COUNT_BY_ID = 70,
    ENGINE_HOST_OP_GET_COMPONENT_TYPE_AT_BY_ID = 71,
    ENGINE_HOST_OP_GET_COMPONENT_PROPERTY_BY_ID = 72,
    ENGINE_HOST_OP_SET_COMPONENT_PROPERTY_BY_ID = 73,
    ENGINE_HOST_OP_MOVE_ENTITY_SIBLING = 74,
    /// v1.23 additive Fetch-only: copy the completed Region Pick result.
    ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT = 75,
    /// v1.24 additive Dispatch: floatArg=[visible, baseCellSize, opacity].
    /// 0 turns the production world grid off. Cell size and opacity are clamped
    /// to valid ranges; effective adaptive spacing is computed per frame.
    ENGINE_HOST_OP_SET_VIEWPORT_GRID = 76,
    /// v1.25 additive Dispatch: arg0 bit mask.
    /// bit0 origin axis, bit1 mesh/Sprite/component bounds, bit2 2D collider
    /// outlines, bit3 camera frusta, bit4 light markers, bit5 selection outline
    /// off, bit6 vertex normals, bit7 hierarchy relationships, bit8 empty-object
    /// markers, bit9 tangents/bitangents, bit10 UV seams. Game View sends 0.
    /// v1.37 optional floatArg: [0]=opacity 0..1, [1..3]=RGB tint 0..1,
    /// [4]=marker scale 0.25..4. Null floatArg keeps the historical defaults.
    /// v1.39: when arg1==ENGINE_HOST_OVERLAY_ARG_STYLE_EXTENDED, [5] is the
    /// line width in 1..6 physical pixels (clamped to the driver range).
    /// Bits 9 and 10 are v1.38: callers must gate them on the ABI version
    /// because older hosts silently ignore unknown mask bits.
    ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS = 77,
    /// v1.26 additive Dispatch: arg0 = Engine::ViewMode enum value
    /// (0 Normal/Lit, 1 Unlit, 2 Wireframe, 4 X-Ray, 5 Cavity,
    /// 10 Normal, 11 Depth, 12 Albedo, 13 Roughness, 14 Metallic,
    /// 15 Specular, 16 AO, 20 Lighting Only).
    /// Presentation state only; it changes how the next frame renders, never
    /// the scene document. Unknown values are rejected, not clamped; enum
    /// values without a production data source are rejected too.
    ENGINE_HOST_OP_SET_VIEW_MODE = 78,
    /// v1.26 additive Fetch-only: 4 bytes int32 = the effective ViewMode.
    ENGINE_HOST_OP_GET_VIEW_MODE = 79,
    /// v1.26 additive Fetch-only: 4 bytes uint32 = draw calls submitted by the
    /// last frame. Read-only observation of the renderer counter; it does not
    /// reset it (GetAndResetDrawCallCount stays reserved for the in-engine HUD).
    ENGINE_HOST_OP_GET_DRAW_CALLS = 80,
    /// v1.26 additive Dispatch: floatArg[0] = EditorCamera fly speed
    /// (world units/second), accepted range [0.05, 100]. Applies to the
    /// production 3D camera from the next frame on.
    ENGINE_HOST_OP_SET_FLY_SPEED = 81,
    /// v1.26 additive Fetch-only: 4 bytes float32 = the effective fly speed.
    ENGINE_HOST_OP_GET_FLY_SPEED = 82,
    /// v1.27 additive Dispatch: strArg = UTF-8 JSON projection envelope.
    /// Full snapshots and incremental upsert/delete patches share one atomic
    /// candidate-scene apply path. Rejected while the runtime is playing.
    ENGINE_HOST_OP_APPLY_SCENE_PROJECTION = 83,
    /// v1.27 additive Fetch-only: RenderFrameMetadataV1 (64 bytes).
    ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA = 84,
    /// v1.27 additive Fetch-only: SceneProjectionStateV1 (40 bytes).
    ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE = 85,
    /// v1.28 additive Dispatch: configure the Game View/PiP surface.
    /// arg0 = enabled (0/1), floatArg[0..1] = width/height in physical pixels.
    ENGINE_HOST_OP_SET_GAME_VIEW = 86,
    /// v1.28 additive Fetch-only: the latest Game View frame using the same
    /// width/height/frame_id/RGBA packet layout as GET_PRESENTATION_FRAME.
    /// v1.29 `arg0=1` uses the bounded async readback ring; v1.36 `arg0=2`
    /// returns the same packet with top-left rows.
    ENGINE_HOST_OP_GET_GAME_VIEW_FRAME = 87,
    /// v1.29 additive Fetch-only: RuntimeGameCameraStateV1 (48 bytes).
    /// Reports the runtime scene camera resolved for Game View and whether
    /// the editor camera is used as a fallback. No dispatch op or scene write.
    ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA = 88,
    /// v1.29 additive Fetch-only: TransportStateV1 (32 bytes).
    /// Native-authoritative playback state and counters; read-only.
    ENGINE_HOST_OP_GET_TRANSPORT_STATE = 89,
    /// v1.30 additive Dispatch: configure the native D3D12 presentation surface.
    /// arg0 = backend selector (0 = detach/restore GL-only, 2 = D3D12);
    /// strArg = decimal uint64 HWND; floatArg[0..1] = width/height physical pixels.
    ENGINE_HOST_OP_SET_PRESENTATION_SURFACE = 90,
    /// v1.30 additive Fetch-only: PresentationSurfaceStateV1 (64 bytes).
    ENGINE_HOST_OP_GET_PRESENTATION_SURFACE_STATE = 91,
    /// v1.33 additive Fetch-only: PresentationSharedTextureV1 (64 bytes).
    /// Reports whether the native presentation target can be shared as a GPU
    /// texture handle. `available == 0` is a normal, honest answer: the current
    /// GL render path has no WGL/D3D interop producer, so the managed presenter
    /// must keep using the RGBA readback frames.
    ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE = 92,
    /// v1.42 additive Dispatch: depth-based screen-space ambient occlusion for
    /// the Shaded channel. arg0 = enabled (0/1); floatArg[0] = strength in
    /// [0,1]. The pass reads the presentation depth buffer after the mesh pass
    /// and composites before overlays, so outlines/gizmos are never dimmed.
    /// Off by default; a missing floatArg means full strength.
    ENGINE_HOST_OP_SET_VIEWPORT_SSAO = 93,
    /// v1.43 additive Fetch-only: RenderStatsV1 (32 bytes). Reports this
    /// frame's draw calls plus the submitted triangle/vertex counts observed on
    /// the runtime thread. Non-destructive: the in-engine HUD still owns the
    /// destructive reset, so both readers coexist.
    ENGINE_HOST_OP_GET_RENDER_STATS = 94,
    /// v1.44 additive Fetch-only: EnvironmentStateV1 (160 bytes). Reports the
    /// real IBL bake state (active/enabled/baked) and the Radiance HDR source
    /// the baker attempted. `active == 0` is an honest answer: the renderer is
    /// using its single-ambient fallback.
    ENGINE_HOST_OP_GET_ENVIRONMENT_STATE = 95,
    /// v1.44 additive Dispatch: arg0 = enabled (0/1). Toggles the baked IBL on
    /// the production renderer; enabling never fabricates a bake, so a host
    /// without a valid IBL keeps the ambient fallback and reports active=0.
    ENGINE_HOST_OP_SET_ENVIRONMENT_ENABLED = 96,
    /// v1.47 additive Fetch-only: the sorted, newline-separated, unique bone
    /// names of every visible SkinningComponent (UTF-8, no trailing newline).
    /// Returns 0 bytes when the scene has no skinned bone, so the picker can
    /// stay empty instead of inventing entries.
    ENGINE_HOST_OP_GET_SKINNING_BONES = 97,
    /// v1.47 additive Dispatch: strArg = bone name. Filters overlay bit 12 to
    /// that bone's influence; null/empty restores the v1.46 max-influence view.
    /// A name the visible skeletons do not own draws nothing for that mesh.
    ENGINE_HOST_OP_SET_WEIGHT_BONE = 98,
    /// v1.48 additive Dispatch: strArg = Radiance .hdr path. Rebakes the
    /// production IBL from that source; the attempted path and the resulting
    /// baked/active flags are reported by GET_ENVIRONMENT_STATE. An empty
    /// path is rejected; a missing/unreadable file still succeeds as a
    /// dispatch (baked=0) so the UI can show the honest fallback state.
    ENGINE_HOST_OP_SET_ENVIRONMENT_SOURCE = 99,
    /// v1.49 additive Fetch-only: strArg = committed Material asset path.
    /// Renders the preview sphere (256x256) with that material's binding and
    /// returns the frame packet (header + bottom-up RGBA). A path that does
    /// not resolve to a bindable Material asset fails instead of returning a
    /// fabricated image.
    ENGINE_HOST_OP_GET_MATERIAL_PREVIEW = 100,
    /// v1.50 additive Dispatch: strArg = decimal scene entity id. Bakes the
    /// LightProbeComponent on that entity into a six-face GPU capture.
    /// Fails when the entity has no enabled LightProbeComponent.
    ENGINE_HOST_OP_BAKE_LIGHT_PROBE = 101,
    /// v1.50 additive Fetch-only: LightProbeStateV1 (24B) for the entity in
    /// strArg (decimal scene entity id). baked=0 with enabled=0/range=0 when
    /// the entity owns no probe; the capture itself is not read back.
    ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE = 102,
    /// v1.51 additive Dispatch: (re)builds the flat navmesh grid from the
    /// edit scene's mesh bounds. Fails when the scene has no mesh bounds.
    ENGINE_HOST_OP_BAKE_NAVMESH = 103,
    /// v1.51 additive Dispatch: floatArg = [fromXYZ, toXYZ] (6 finite
    /// floats). Runs BFS on the baked grid and stores the last path;
    /// unreachable queries store an empty path (still a dispatch success).
    ENGINE_HOST_OP_FIND_NAVMESH_PATH = 104,
    /// v1.51 additive Fetch-only: last path as [u32 count][u32 reserved]
    /// followed by count XYZ float triples (bottom-up packet order n/a).
    ENGINE_HOST_OP_GET_NAVMESH_PATH = 105,
    /// v1.51 additive Fetch-only: NavMeshStateV1 (24B) bake summary.
    ENGINE_HOST_OP_GET_NAVMESH_STATE = 106,
    /// v1.52 additive Dispatch: strArg = absolute Lua script path. Runs the
    /// script in a fresh sandboxed Lua state with the editor_* recording
    /// bindings; recorded ops are returned by GET_EDITOR_SCRIPT_RESULT for
    /// the managed editor to apply as one transaction. A script error is a
    /// dispatch failure and records nothing.
    ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT = 107,
    /// v1.52 additive Fetch-only: UTF-8 JSON of the last execution result
    /// ({ok, ops[], error}) from EXECUTE_EDITOR_SCRIPT. Additive chunk mode:
    /// when strArg != nullptr, arg0 is a byte offset and Fetch copies
    /// min(capacity, total - offset) bytes while returning total bytes (up to
    /// 4 MiB); strArg == nullptr keeps the legacy full-buffer contract.
    ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT = 108,
    /// v1.53 additive Dispatch: arg0 = 0/1 toggles production shadow
    /// mapping (single-cascade depth pass from the fixed production light
    /// direction). Honest no-op state when no GL mapper came up.
    ENGINE_HOST_OP_SET_SHADOW_ENABLED = 109,
    /// v1.53 additive Fetch-only: ShadowStateV1 (24B) shadow summary.
    ENGINE_HOST_OP_GET_SHADOW_STATE = 110,
    /// v1.54 additive Dispatch: strArg = decimal native scene entity id,
    /// floatArg = local TRS (position xyz, euler degrees xyz, scale xyz).
    /// Ephemeral gizmo-drag override re-applied to the edit scene before
    /// every presented frame until cleared; bypasses the ack-gated
    /// scene-projection patch cadence so the gizmo tracks the pointer.
    ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE = 111,
    /// v1.54 additive Dispatch: drops all transform overrides; the acked
    /// projection patch state becomes authoritative again.
    ENGINE_HOST_OP_CLEAR_TRANSFORM_OVERRIDES = 112,
    /// v1.55 additive Fetch-only: OpCapabilitiesV1 (40B) word mask of the
    /// ops this host actually implements (bit n = op n), so a host built
    /// with the same ABI but a trimmed op set can be probed instead of
    /// trusting the static version tiers alone.
    ENGINE_HOST_OP_GET_OP_CAPABILITIES = 113,
    /// v1.56 additive Dispatch: arg0 = 0/1 enables edit-mode animation
    /// scrubbing; floatArg[0] = scrub time in seconds (finite, >= 0).
    /// While enabled the host re-seeks every edit-scene SkinningComponent
    /// to that local time before each presented frame.
    ENGINE_HOST_OP_SET_ANIMATION_SCRUB = 114,
    /// v1.56 additive Fetch-only: AnimationScrubStateV1 (24B) scrub state.
    ENGINE_HOST_OP_GET_ANIMATION_SCRUB_STATE = 115,
    /// v1.57 additive Dispatch: floatArg[0] = filmic exposure for the
    /// Rendered view mode (finite, [0.05, 16]); other modes ignore it.
    ENGINE_HOST_OP_SET_RENDER_EXPOSURE = 116,
    /// v1.58 additive Dispatch: edit-mode animation transport.
    /// arg0 = playing (0/1), arg1 = loop (0/1), floatArg[0] = speed
    /// (finite, (0, 10]). Playing also enables the op-114 scrub lock so
    /// the advancing time is applied to edit-scene skinning poses.
    ENGINE_HOST_OP_SET_ANIMATION_TRANSPORT = 117,
    /// v1.58 additive Fetch-only: AnimationTransportStateV1 (32B).
    ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE = 118,
    /// v1.59 additive Fetch-only: per-entity clip list packet
    /// (AnimationClipsHeaderV1 + up to 64 AnimationClipEntryV1).
    /// strArg = decimal scene entity id.
    ENGINE_HOST_OP_GET_ANIMATION_CLIPS = 119,
    /// v1.59 additive Dispatch: arg0 = clip index; strArg = decimal
    /// scene entity id. Activates that clip on the entity's
    /// SkinningComponent and re-evaluates the pose.
    ENGINE_HOST_OP_SET_ANIMATION_CLIP = 120,
    /// v1.60 additive Dispatch: strArg = JSON
    /// {"entity":<sceneEntityId>,"moves":[[index,x,y,z],...]} applied
    /// all-or-nothing to the entity's runtime mesh (session-scoped;
    /// never written to the asset file).
    ENGINE_HOST_OP_SET_MESH_VERTEX_POSITIONS = 121,
    /// v1.61 additive Dispatch: JSON {"entity":id,"faces":[...]}.
    ENGINE_HOST_OP_DELETE_MESH_FACES = 122,
    /// v1.61 additive Dispatch: JSON {"entity":id,"vertices":[...]}.
    ENGINE_HOST_OP_DELETE_MESH_VERTICES = 123,
    /// v1.61 additive Dispatch: JSON {"entity":id,"faces":[...],
    /// "offset":[x,y,z]}.
    ENGINE_HOST_OP_EXTRUDE_MESH_FACES = 124,
    /// v1.62 additive Dispatch: strArg = decimal scene entity id.
    ENGINE_HOST_OP_SAVE_MESH_ASSET = 125,
    /// v1.63 additive Dispatch: JSON {"entity":id,"positions":[...],
    /// "normals":[...],"uvs":[...],"indices":[...]}.
    ENGINE_HOST_OP_REPLACE_MESH_GEOMETRY = 126,
    /// v1.64 additive Dispatch: JSON {"entity":id,"edges":[[a,b],...]}.
    ENGINE_HOST_OP_SPLIT_MESH_EDGES = 127,
    /// v1.65 additive Dispatch: arg0 = enabled (0 clears, 1 sets). strArg =
    /// UTF-8 JSON {"pivot":[x,y,z]?,"activeId":int?,"segments":[{"from":[...],
    /// "to":[...],"color":[r,g,b,a]?,"id":int?}]}. Presentation-only; drawn
    /// by the native depth-aware screen gizmo at pivot with pixel-constant
    /// normalized handle coordinates.
    ENGINE_HOST_OP_SET_CUSTOM_GIZMO = 128,
    ENGINE_HOST_OP_COUNT = 129
};

/// HRC-3 P2：presentation frame packet 的容量常量（编译期，非 ABI 结构）。
/// header = width(4) + height(4) + frame_id(8) = 16 字节；像素 = w * h * 4。
/// 这是**最小/初始**容量（bootstrap 尺寸 800x600）；运行时容量按实际 FBO 尺寸算（P1.3）。
#define ENGINE_HOST_FRAME_PACKET_HEADER_BYTES 16

/// v1.49: fixed material-preview target size and its packet capacity
/// (header + 256*256 RGBA). Compile-time constants, not ABI structures.
#define ENGINE_HOST_MATERIAL_PREVIEW_SIZE 256
#define ENGINE_HOST_MATERIAL_PREVIEW_PACKET_BYTES \
    (ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + \
     ENGINE_HOST_MATERIAL_PREVIEW_SIZE * ENGINE_HOST_MATERIAL_PREVIEW_SIZE * 4)

/// Slice E：容量按**最大尺寸**计算，调用方一次分配、逐帧复用。
/// 单帧实际字节数 = `16 + w*h*4`，其中 w/h 来自 header（<= 最大尺寸）。
#define ENGINE_HOST_FRAME_PACKET_MAX_BYTES \
    (ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + \
     ENGINE_HOST_PRESENTATION_MAX_WIDTH * ENGINE_HOST_PRESENTATION_MAX_HEIGHT * 4)

/// 兼容别名。v1.5 起它的语义是**最大容量**，不再是"默认帧的大小"。
#define ENGINE_HOST_FRAME_PACKET_BYTES ENGINE_HOST_FRAME_PACKET_MAX_BYTES

/// 单帧（给定 w/h）所需的字节数。仅用于调用方自检容量，不做协商。
#define ENGINE_HOST_FRAME_PACKET_BYTES_FOR(w, h) \
    (ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + (w) * (h) * 4)

/// 需要 GL context 的 op：只能在 PumpOneFrame 的 current-context 窗口内执行。
enum {
    ENGINE_HOST_GL_OP_NONE = 0,
    ENGINE_HOST_GL_OP_ASSIGN_SPRITE = 1
};

enum {
    ENGINE_HOST_STATE_CREATED = 0,
    ENGINE_HOST_STATE_BOOTSTRAPPING = 1,
    ENGINE_HOST_STATE_READY = 2,
    ENGINE_HOST_STATE_STOPPED = 3,
    ENGINE_HOST_STATE_FAULTED = 4,
    ENGINE_HOST_STATE_DISPOSED = 5
};

/// HRC-3 D3：`PickResultPacket` 字节数（编译期常量，非 ABI 结构）。
/// struct_size(4) + status(4) + frame_id(8) + request_id(8) + entity_id(4) + entity_index(4) = 32
#define ENGINE_HOST_PICK_RESULT_PACKET_BYTES 32

/// v1.4：`entity_index` 的"无法解析"哨兵（实体在结果产生时已不在场景快照中）。
/// 选 0xFFFFFFFF 而不是 0：0 是**合法的**场景索引（第一个实体），
/// 用它当哨兵会让"第一个实体"与"无法解析"混同。
#define ENGINE_HOST_PICK_INDEX_NONE 0xFFFFFFFFu

/// HRC-3 D3：pick 结果状态（**packet 内部**枚举，与 RuntimeResult.status 是两套东西）。
///
/// `NoHit` 与 `OutsideViewport` **必须**结构化区分：前者是"查询有效、该像素无实体"
/// （正常结果，sentinel -1），后者是"查询无效"（坐标越界，已显式拒绝，永不 clamp）。
/// 合并二者就等于把 D3-C6 已经拆开的东西重新糊在一起。
enum {
    ENGINE_HOST_PICK_HIT = 0,               ///< entity_id >= 1（D3-C2 有效区间）
    ENGINE_HOST_PICK_NO_HIT = 1,           ///< 正常未命中（sentinel -1），**不是失败**
    ENGINE_HOST_PICK_OUTSIDE_VIEWPORT = 2, ///< 越界：查询无效，已显式拒绝
    ENGINE_HOST_PICK_INVALID_COORDINATE = 3,///< 坐标非有限值
    ENGINE_HOST_PICK_NOT_READY = 4,        ///< 无 pick 纹理 / 非 owner thread / 无 context
    ENGINE_HOST_PICK_FAULT = 5             ///< host faulted / teardown 中
};

/// v1.23 Region Pick: submit through existing PICK Dispatch with arg0 = 1 and
/// floatArg = [x0, y0, x1, y1] in framebuffer top-left canonical pixels.
#define ENGINE_HOST_PICK_ARG_REGION 1
/// v1.33 additive PICK modes; same op, same result fetch, same busy slot.
#define ENGINE_HOST_PICK_ARG_CIRCLE 2
#define ENGINE_HOST_PICK_ARG_POLYGON 3
/// Upper bound for the polygon outline; longer outlines are rejected instead of
/// silently truncated (a truncated lasso would select the wrong region).
#define ENGINE_HOST_PICK_MAX_POLYGON_POINTS 256
/// v1.33 multi-viewport camera slots. Slot 1 is the live editor camera; slots
/// 2..4 are independent snapshots for quad-view/preview work. Values outside
/// 1..ENGINE_HOST_VIEWPORT_SLOT_COUNT are rejected.
#define ENGINE_HOST_VIEWPORT_SLOT_COUNT 4
/// v1.34 additive viewport layout. Layout 0 = single full-frame view; layout 1
/// = 2x2 quad view. Pane 1 is top-left, 2 top-right, 3 bottom-left, 4
/// bottom-right. `active_slot` (1..4) selects the pane that receives live
/// camera navigation input; when layout is 0 it selects the rendered camera.
/// v1.40 adds layout 2 (two columns: pane 1 left, pane 2 right) and layout 3
/// (two rows: pane 1 top, pane 2 bottom). Those layouts use camera slots 1..2,
/// so active_slot must stay in 1..2; the vertical split ratio drives layout 2
/// and the horizontal ratio drives layout 3.
#define ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE 0
#define ENGINE_HOST_VIEWPORT_LAYOUT_QUAD 1
#define ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS 2
#define ENGINE_HOST_VIEWPORT_LAYOUT_ROWS 3
#define ENGINE_HOST_REGION_PICK_HEADER_BYTES 64
#define ENGINE_HOST_REGION_PICK_ENTITY_BYTES 8
#define ENGINE_HOST_REGION_PICK_MAX_ENTITIES 4096
#define ENGINE_HOST_REGION_PICK_PACKET_BYTES(n) \
    (ENGINE_HOST_REGION_PICK_HEADER_BYTES + \
     (n) * ENGINE_HOST_REGION_PICK_ENTITY_BYTES)

enum {
    ENGINE_HOST_REGION_PICK_COMPLETED = 0,
    ENGINE_HOST_REGION_PICK_STALE = 1,
    ENGINE_HOST_REGION_PICK_FAILED = 2,
    ENGINE_HOST_REGION_PICK_OVERFLOW = 3
};

#pragma pack(push, 1)
typedef struct RegionPickResultHeader {
    uint32_t struct_size;      ///< 64
    uint32_t version;          ///< 1
    uint64_t request_sequence;
    uint64_t viewport_id;
    uint64_t frame_id;
    uint64_t surface_generation;
    uint64_t scene_generation;
    uint32_t status;           ///< ENGINE_HOST_REGION_PICK_*
    uint32_t total_count;
    uint32_t written_count;    ///< 0 when capacity is only the header
    uint32_t reserved;
} RegionPickResultHeader;

typedef struct RegionPickEntity {
    uint64_t entity_id;        ///< stable Scene Entity ID
} RegionPickEntity;
#pragma pack(pop)

static_assert(sizeof(RegionPickResultHeader) == 64, "RegionPickResultHeader");
static_assert(offsetof(RegionPickResultHeader, struct_size) == 0, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, version) == 4, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, request_sequence) == 8, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, viewport_id) == 16, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, frame_id) == 24, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, surface_generation) == 32, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, scene_generation) == 40, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, status) == 48, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, total_count) == 52, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, written_count) == 56, "frozen offset");
static_assert(offsetof(RegionPickResultHeader, reserved) == 60, "frozen offset");
static_assert(sizeof(RegionPickEntity) == 8, "RegionPickEntity");
static_assert(offsetof(RegionPickEntity, entity_id) == 0, "frozen offset");
#pragma pack(push, 1)
/// HRC-3 D3：typed pick 结果。
///
/// 只搬**一个像素**的 readback —— ID 表面**不**跨 ABI 传输（与 P2 的 1,920,016B
/// 像素包形成对比，这是刻意的容量纪律）。
///
/// `frame_id` **必带**：D3-C4 要求 pick 结果可证明属于哪一帧，且不依赖调用方去读
/// `RuntimeResult.frame_id`，使 frame 绑定无法被忘记。
/// `request_id` 回显 `Dispatch` 侧的 `operation_id`；这是**唯一**的配对依据。
///
/// v1.4：`entity_index` 取代了原先的 `reserved`（布局不变，仍 32B、offset 28）。
///   - `entity_id` 是 **`GameObject::ID`**（进程级 assign-once）；
///   - `entity_index` 是**产生该结果时**该实体在 <c>Scene::GetObjects()</c> 中的下标，
///     也就是所有 editor op 使用的 `entityIndex`。
///
/// 为什么不能由调用方用 `entity_id - 1` 推导：两者是不同的身份空间。
/// 删除/重排实体后索引整体前移而 ID 不变，推导会**静默**选中邻居实体
/// （`tests/test_pick` 的 `Identity*` 用例与 `--prodpick` 的 P8b 把它做成了永久断言）。
///
/// `entity_index` 只在 `status == ENGINE_HOST_PICK_HIT` 时有意义；
/// 解析失败（实体已不在场景快照中）写 `ENGINE_HOST_PICK_INDEX_NONE`，
/// 此时**不得**猜测索引，且不得改变 UI 选中。
typedef struct PickResultPacket {
    uint32_t struct_size;   ///< 必须 == sizeof(PickResultPacket) == 32
    int32_t status;         ///< ENGINE_HOST_PICK_* 之一
    uint64_t frame_id;      ///< 产生该结果的那一帧（必填）
    uint64_t request_id;    ///< 回显 Dispatch 的 operation_id
    uint32_t entity_id;     ///< 仅 status == HIT 时有效，且 >= 1
    uint32_t entity_index;  ///< 仅 HIT 时有效；无法解析时为 ENGINE_HOST_PICK_INDEX_NONE
} PickResultPacket;

/// v1.32 additive: CPU ray hit point and surface normal for the cursor.
/// Fixed 64B; existing pick packet and ops are unchanged.
typedef struct ViewportPickDetailV1 {
    uint32_t struct_size;   ///< sizeof == 64
    uint32_t version;       ///< 1
    uint64_t frame_id;
    uint64_t entity_id;     ///< native scene id when valid != 0
    float hit_x, hit_y, hit_z;
    float normal_x, normal_y, normal_z;
    float distance;
    uint32_t valid;         ///< 1 when a triangle was hit
    uint32_t reserved0;
    uint32_t reserved1;
} ViewportPickDetailV1;
static_assert(sizeof(ViewportPickDetailV1) == 64, "viewport pick detail size");
static_assert(offsetof(ViewportPickDetailV1, hit_x) == 24, "pick detail layout");
static_assert(offsetof(ViewportPickDetailV1, normal_x) == 36, "pick detail layout");
static_assert(offsetof(ViewportPickDetailV1, valid) == 52, "pick detail layout");

/// v1.32 additive: snap targets for the hit triangle (nearest vertex/edge) and
/// face center. Fixed 128B; the pick-detail struct is unchanged.
typedef struct ViewportSnapDetailV1 {
    uint32_t struct_size;   ///< sizeof == 128
    uint32_t version;       ///< 1
    uint64_t frame_id;
    uint64_t entity_id;
    float hit_x, hit_y, hit_z;
    float normal_x, normal_y, normal_z;
    float vertex_x, vertex_y, vertex_z;
    float edge_ax, edge_ay, edge_az;
    float edge_bx, edge_by, edge_bz;
    float face_x, face_y, face_z;
    float distance;
    uint32_t snap_kind;     ///< 1 vertex, 2 edge, 3 face
    uint32_t valid;
    /// World-space normal of the nearest vertex (v1.32 additive within the
    /// reserved tail; the struct size is unchanged at 128B).
    float vertex_normal_x, vertex_normal_y, vertex_normal_z;
    uint32_t reserved[2];
} ViewportSnapDetailV1;
static_assert(sizeof(ViewportSnapDetailV1) == 128, "viewport snap detail size");
static_assert(offsetof(ViewportSnapDetailV1, vertex_x) == 48, "snap detail layout");
static_assert(offsetof(ViewportSnapDetailV1, edge_ax) == 60, "snap detail layout");
static_assert(offsetof(ViewportSnapDetailV1, face_x) == 84, "snap detail layout");
static_assert(offsetof(ViewportSnapDetailV1, vertex_normal_x) == 108,
              "snap detail layout");
static_assert(offsetof(ViewportSnapDetailV1, snap_kind) == 100,
              "snap detail layout");
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct RuntimeResult {
    uint32_t struct_size;
    uint32_t abi_version;
    int32_t status;
    int32_t stage;
    uint64_t operation_id;
    uint64_t frame_id;
    uint64_t generation;
    uint64_t owner_thread_id;
    int32_t state_before;
    int32_t state_after;
    int32_t error_code;
    uint32_t diagnostic_length;
    uint32_t diagnostic_truncated;
    float raw_dt_seconds;
    float effective_dt_seconds;
} RuntimeResult;

#pragma pack(pop)

/// v1.27 frame metadata. All generations/revisions describe the exact frame
/// returned by GET_PRESENTATION_FRAME; stale results can be rejected managed-side.
#pragma pack(push, 1)
typedef struct RenderFrameMetadataV1 {
    uint32_t struct_size;          ///< sizeof == 64
    uint32_t version;              ///< 1
    uint64_t frame_id;
    uint64_t document_revision;
    uint64_t projection_generation;
    uint64_t scene_generation;
    uint64_t surface_generation;
    uint32_t viewport_id;
    uint32_t draw_calls;
    uint32_t entity_count;
    uint32_t reserved;
} RenderFrameMetadataV1;

/// v1.43 per-frame submission counters. Indexed TriangleList draws only, which
/// matches the in-engine performance window; sprite/primitive batches keep
/// their draw call but do not contribute vertices/triangles here.
typedef struct RenderStatsV1 {
    uint32_t struct_size;          ///< sizeof == 32
    uint32_t version;              ///< 1
    uint32_t draw_calls;
    uint32_t triangles;
    uint32_t vertices;
    uint32_t entity_count;
    uint32_t reserved[2];
} RenderStatsV1;

/// v1.44 additive: real production IBL state. `active` means the renderer is
/// currently sampling a baked irradiance/prefilter/BRDF set; `enabled` is the
/// authored toggle; `baked` records whether a bake ever succeeded. `source_path`
/// is the Radiance .hdr the baker attempted (NUL-terminated, empty before the
/// production 3D path initializes). None of the values is synthesized: a host
/// without GL/IBL reports active=0, baked=0 and keeps the ambient fallback.
typedef struct EnvironmentStateV1 {
    uint32_t struct_size;          ///< sizeof == 160
    uint32_t version;              ///< 1
    uint32_t active;               ///< 1 when the renderer samples baked IBL
    uint32_t enabled;              ///< authored toggle
    uint32_t baked;                ///< 1 when a bake succeeded
    uint32_t reserved;             ///< 0
    char     source_path[128];     ///< attempted Radiance .hdr path
    uint32_t reserved2[2];         ///< 0
} EnvironmentStateV1;

/// v1.50 additive: per-entity light probe state. `baked` means a six-face
/// capture exists on the GPU for that entity; `enabled`/`range` mirror the
/// LightProbeComponent (all zero when the entity owns no probe).
typedef struct LightProbeStateV1 {
    uint32_t struct_size;          ///< sizeof == 24
    uint32_t version;              ///< 1
    uint32_t baked;                ///< 1 when a capture exists
    uint32_t enabled;              ///< authored probe toggle
    float    range;                ///< influence radius (world units)
    uint32_t reserved;             ///< 0
} LightProbeStateV1;

/// v1.51 additive: navmesh bake summary. `built` is 1 only after a
/// successful BAKE_NAVMESH in this session; counts describe the flat grid.
typedef struct NavMeshStateV1 {
    uint32_t struct_size;          ///< sizeof == 24
    uint32_t version;              ///< 1
    uint32_t built;                ///< 1 when a grid exists
    uint32_t walkable_cells;       ///< walkable cell count
    uint32_t path_points;          ///< points in the last stored path
    uint32_t reserved;             ///< 0
} NavMeshStateV1;

/// v1.53 additive: production shadow-mapping summary. `valid` is 1 only
/// when the GL depth mapper initialized; `enabled` mirrors the toggle.
typedef struct ShadowStateV1 {
    uint32_t struct_size;          ///< sizeof == 24
    uint32_t version;              ///< 1
    uint32_t enabled;              ///< authored shadow toggle
    uint32_t valid;                ///< 1 when a depth mapper exists
    uint32_t map_size;             ///< shadow map edge in pixels (0 if none)
    uint32_t reserved;             ///< 0
} ShadowStateV1;

/// v1.55 additive: implemented-op bitmask. Bit n (word n/64, bit n%64) is
/// set exactly when IsKnownOp(n) holds on this host build.
typedef struct OpCapabilitiesV1 {
    uint32_t struct_size;          ///< sizeof == 40
    uint32_t version;              ///< 1
    uint64_t words[4];             ///< 256 op bits
} OpCapabilitiesV1;

/// v1.56 additive: edit-mode animation scrub summary. `duration_seconds`
/// is the longest timeline duration attached in the edit scene (0 none).
typedef struct AnimationScrubStateV1 {
    uint32_t struct_size;          ///< sizeof == 24
    uint32_t version;              ///< 1
    uint32_t enabled;              ///< authored scrub toggle
    uint32_t reserved;             ///< 0
    float    time_seconds;         ///< current scrub time
    float    duration_seconds;     ///< longest attached clip duration
} AnimationScrubStateV1;

/// v1.58 additive: edit-mode animation transport state. `time_seconds`
/// mirrors the op-115 scrub time; `duration_seconds` is the longest
/// attached clip duration in the edit scene (0 = nothing to play).
typedef struct AnimationTransportStateV1 {
    uint32_t struct_size;          ///< sizeof == 32
    uint32_t version;              ///< 1
    uint32_t playing;              ///< transport advancing
    uint32_t loop;                 ///< wrap at duration instead of stopping
    float    speed;                ///< time-scale multiplier
    float    time_seconds;         ///< current transport/scrub time
    float    duration_seconds;     ///< longest attached clip duration
    uint32_t reserved;             ///< 0
} AnimationTransportStateV1;

/// v1.59 additive: per-entity animation clip list packet header,
/// followed by `count` AnimationClipEntryV1 records (56B each).
/// `active_index` is the clip currently attached to the entity's
/// SkinningComponent, or 0xFFFFFFFF when none is attached.
typedef struct AnimationClipsHeaderV1 {
    uint32_t struct_size;          ///< sizeof == 16
    uint32_t version;              ///< 1
    uint32_t count;                ///< entries following this header
    uint32_t active_index;         ///< active clip index or ~0u
} AnimationClipsHeaderV1;

typedef struct AnimationClipEntryV1 {
    char     name[48];             ///< NUL-terminated clip name (truncated)
    float    duration_seconds;
    uint32_t reserved;             ///< 0
} AnimationClipEntryV1;

typedef struct SceneProjectionStateV1 {
    uint32_t struct_size;          ///< sizeof == 40
    uint32_t version;              ///< 1
    uint64_t applied_revision;
    uint64_t projection_generation;
    uint64_t scene_generation;
    uint32_t entity_count;
    uint32_t reserved;
} SceneProjectionStateV1;

/// v1.29: runtime camera binding for the Game View surface. Fixed 48B.
typedef struct RuntimeGameCameraStateV1 {
    uint32_t struct_size;          ///< sizeof == 48
    uint32_t version;              ///< 1
    uint32_t has_runtime_camera;   ///< 1 when an enabled scene Camera was found
    uint32_t is_fallback;          ///< 1 when the editor camera is used
    uint64_t active_camera_id;     ///< stable scene entity id, 0 when fallback
    uint64_t scene_generation;     ///< generation this binding was resolved on
    uint32_t reserved[4];
} RuntimeGameCameraStateV1;

/// v1.29: native-authoritative transport observation. Fixed 32B.
typedef struct TransportStateV1 {
    uint32_t struct_size;          ///< sizeof == 32
    uint32_t version;              ///< 1
    uint32_t state;                ///< 0 Stopped, 1 Playing, 2 Paused
    uint32_t play_count;           ///< successful Play transitions
    uint32_t stop_count;           ///< successful Stop transitions
    uint32_t pause_count;          ///< successful Pause transitions
    uint32_t step_count;           ///< accepted Step frames
    uint32_t generation;           ///< monotonic observation generation
} TransportStateV1;

/// v1.30 additive: native presentation surface observation. Fixed 64B.
typedef struct PresentationSurfaceStateV1 {
    uint32_t struct_size;          ///< sizeof == 64
    uint32_t version;              ///< 1
    uint32_t backend;              ///< 0 none, 2 D3D12
    uint32_t available;            ///< 1 when a surface is attached and healthy
    uint64_t hwnd;                 ///< native window handle, 0 when detached
    uint32_t width;                ///< physical pixels
    uint32_t height;               ///< physical pixels
    uint32_t buffer_count;         ///< swap chain buffer count
    uint32_t surface_generation;   ///< increments on attach/detach/resize
    uint64_t frame_count;          ///< successful D3D12 presents
    uint32_t back_buffer_index;    ///< last presented back buffer
    uint32_t present_status;       ///< 0 ok, 1 unsupported, 2 device lost
    uint32_t device_lost;          ///< 1 when device removal was detected
    uint32_t reserved[1];
} PresentationSurfaceStateV1;

/// v1.33 additive: GPU shared-texture negotiation. Fixed 64B.
///
/// v1.41: `available == 1` means the native host created a D3D11 keyed-mutex
/// texture, registered it through WGL_NV_DX_interop2, and exported the legacy
/// global shared handle; the managed presenter imports it with
/// `OpenSharedResource` and takes key 1 / releases key 0. `status == 1`
/// explicitly means "interop unsupported" and the presenter must keep consuming
/// RGBA readback frames. `frame_id == 0` means the texture is created but no
/// frame has been published yet, so there is nothing to present.
typedef struct PresentationSharedTextureV1 {
    uint32_t struct_size;          ///< sizeof == 64
    uint32_t version;              ///< 1
    uint32_t backend;              ///< 0 none, 2 D3D12, 3 GL via D3D11/WGL interop
    uint32_t available;            ///< 1 when a shared handle is exportable
    uint64_t handle;               ///< legacy global share handle, 0 when unavailable
    uint32_t width;                ///< texture width in physical pixels
    uint32_t height;               ///< texture height in physical pixels
    uint32_t format;               ///< 0 RGBA8, 1 BGRA8
    uint32_t generation;           ///< increments when the target changes
    uint64_t frame_id;             ///< frame bound to the handle, 0 if none
    uint32_t status;               ///< 0 ok, 1 interop unsupported, 2 device lost
    uint32_t reserved[3];
} PresentationSharedTextureV1;
#pragma pack(pop)

static_assert(sizeof(RenderFrameMetadataV1) == 64,
              "RenderFrameMetadataV1 must remain 64B");
static_assert(offsetof(RenderFrameMetadataV1, frame_id) == 8,
              "RenderFrameMetadataV1 frozen offset");
static_assert(offsetof(RenderFrameMetadataV1, document_revision) == 16,
              "RenderFrameMetadataV1 frozen offset");
static_assert(offsetof(RenderFrameMetadataV1, draw_calls) == 52,
              "RenderFrameMetadataV1 frozen offset");
static_assert(sizeof(RenderStatsV1) == 32,
              "RenderStatsV1 must remain 32B");
static_assert(offsetof(RenderStatsV1, draw_calls) == 8,
              "RenderStatsV1 frozen offset");
static_assert(offsetof(RenderStatsV1, triangles) == 12,
              "RenderStatsV1 frozen offset");
static_assert(offsetof(RenderStatsV1, vertices) == 16,
              "RenderStatsV1 frozen offset");
static_assert(offsetof(RenderStatsV1, entity_count) == 20,
              "RenderStatsV1 frozen offset");
static_assert(sizeof(EnvironmentStateV1) == 160,
              "EnvironmentStateV1 must be 160B");
static_assert(offsetof(EnvironmentStateV1, source_path) == 24,
              "EnvironmentStateV1 frozen offset");
static_assert(sizeof(SceneProjectionStateV1) == 40,
              "SceneProjectionStateV1 must remain 40B");
static_assert(offsetof(SceneProjectionStateV1, applied_revision) == 8,
              "SceneProjectionStateV1 frozen offset");
static_assert(sizeof(RuntimeGameCameraStateV1) == 48,
              "RuntimeGameCameraStateV1 must be 48B");
static_assert(sizeof(TransportStateV1) == 32,
              "TransportStateV1 must be 32B");
static_assert(sizeof(PresentationSurfaceStateV1) == 64,
              "PresentationSurfaceStateV1 must be 64B");
static_assert(sizeof(PresentationSharedTextureV1) == 64,
              "PresentationSharedTextureV1 must be 64B");
static_assert(offsetof(PresentationSharedTextureV1, handle) == 16,
              "PresentationSharedTextureV1 frozen offset");
static_assert(offsetof(PresentationSharedTextureV1, frame_id) == 40,
              "PresentationSharedTextureV1 frozen offset");
static_assert(offsetof(SceneProjectionStateV1, entity_count) == 32,
              "SceneProjectionStateV1 frozen offset");

// ════════════════════════════════════════════════════════════════
// T-6-B：Engine 日志通道（ABI v1.9）
//
// 独立于 `EV_*` 事件与 `EngineHost_Fetch` op 空间：日志只走
// `EngineHost_PollEngineLogs`。记录使用**自然对齐**（8 字节），
// **不得**使用 `#pragma pack(1)`；布局由下方 static_assert 冻结。
// ════════════════════════════════════════════════════════════════

#define ENGINE_HOST_LOG_CATEGORY_BYTES 64
#define ENGINE_HOST_LOG_SOURCE_BYTES 256
#define ENGINE_HOST_LOG_MESSAGE_BYTES 2048
#define ENGINE_HOST_LOG_RECORD_BYTES 2392
#define ENGINE_HOST_LOG_STACK_BYTES 4096
#define ENGINE_HOST_LOG_RECORD_V2_BYTES 6520
#define ENGINE_HOST_LOG_POLL_BATCH 32
#define ENGINE_HOST_LOG_POLL_BUFFER_BYTES \
    (ENGINE_HOST_LOG_RECORD_BYTES * ENGINE_HOST_LOG_POLL_BATCH)
#define ENGINE_HOST_LOG_POLL_BUFFER_V2_BYTES \
    (ENGINE_HOST_LOG_RECORD_V2_BYTES * ENGINE_HOST_LOG_POLL_BATCH)

/// `EngineLogRecordV1.flags` 位；其他位 v1 保留，必须为 0。
#define ENGINE_HOST_LOG_FLAG_CATEGORY_TRUNCATED 0x01u
#define ENGINE_HOST_LOG_FLAG_SOURCE_TRUNCATED 0x02u
#define ENGINE_HOST_LOG_FLAG_MESSAGE_TRUNCATED 0x04u
#define ENGINE_HOST_LOG_FLAG_STACK_TRUNCATED 0x08u

/// 单条 Engine 日志记录（自然对齐，UTF-8）。
///
/// - `sequence` 从 1 开始单调递增，是消费顺序的**权威标识**；0 只作
///   `afterSequence` sentinel，不作为记录序号；
/// - 长度字段是**实际有效字节数**，不含 NUL；未使用空间填零，不要求 NUL；
/// - 超长字段在 UTF-8 codepoint 边界截断并在 `flags` 置位。
typedef struct EngineLogRecordV1 {
    uint64_t sequence;       ///< offset 0
    int64_t  timestampUtcUs; ///< offset 8；源端 Unix epoch UTC 微秒
    uint8_t  level;          ///< offset 16；0 Trace .. 5 Critical
    uint8_t  flags;          ///< offset 17；ENGINE_HOST_LOG_FLAG_*
    uint16_t categoryLength; ///< offset 18
    uint16_t sourceLength;   ///< offset 20
    uint16_t messageLength;  ///< offset 22
    char     category[ENGINE_HOST_LOG_CATEGORY_BYTES]; ///< offset 24
    char     source[ENGINE_HOST_LOG_SOURCE_BYTES];     ///< offset 88
    char     message[ENGINE_HOST_LOG_MESSAGE_BYTES];   ///< offset 344
} EngineLogRecordV1;         ///< size 2392, alignof 8

/// v1.31 additive log record. The first 2392 bytes are byte-for-byte the V1
/// record; frame/thread/context and a bounded stack follow at natural alignment.
typedef struct EngineLogRecordV2 {
    uint64_t sequence;       ///< offset 0
    int64_t  timestampUtcUs; ///< offset 8
    uint8_t  level;          ///< offset 16
    uint8_t  flags;          ///< offset 17, includes STACK_TRUNCATED
    uint16_t categoryLength; ///< offset 18
    uint16_t sourceLength;   ///< offset 20
    uint16_t messageLength;  ///< offset 22
    char     category[ENGINE_HOST_LOG_CATEGORY_BYTES]; ///< offset 24
    char     source[ENGINE_HOST_LOG_SOURCE_BYTES];     ///< offset 88
    char     message[ENGINE_HOST_LOG_MESSAGE_BYTES];   ///< offset 344
    uint64_t frameId;        ///< offset 2392
    uint64_t threadId;       ///< offset 2400
    uint64_t contextId;      ///< offset 2408
    uint32_t stackLength;    ///< offset 2416
    uint32_t reserved;       ///< offset 2420, must be 0
    char     stack[ENGINE_HOST_LOG_STACK_BYTES];       ///< offset 2424
} EngineLogRecordV2;         ///< size 6520, alignof 8

/// `EngineHost_PollEngineLogs` 的输出统计（自然对齐）。
///
/// - `structSize` 由 native 填写 `sizeof(EngineLogPollStatsV1)`，managed 必须校验；
/// - `nextSequence` 为本次返回最后一条的 sequence；无记录时回显 `afterSequence`；
/// - `oldestSequence` / `newestSequence` 为 ring 当前可读范围；空 ring 均为 0；
/// - `droppedTotal` 为进程生命周期累计值，poll 不清零。
typedef struct EngineLogPollStatsV1 {
    uint32_t structSize;      ///< offset 0
    uint32_t recordCount;     ///< offset 4；本次 0..32
    uint64_t nextSequence;    ///< offset 8
    uint64_t droppedTotal;    ///< offset 16
    uint64_t oldestSequence;  ///< offset 24
    uint64_t newestSequence;  ///< offset 32
} EngineLogPollStatsV1;       ///< size 40, alignof 8

#if defined(__cplusplus)
static_assert(sizeof(EngineLogRecordV1) == ENGINE_HOST_LOG_RECORD_BYTES,
              "T-6-B A-10: EngineLogRecordV1 must be 2392B");
static_assert(alignof(EngineLogRecordV1) == 8,
              "T-6-B A-10: EngineLogRecordV1 must use natural 8-byte alignment");
static_assert(offsetof(EngineLogRecordV1, sequence) == 0, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, timestampUtcUs) == 8, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, level) == 16, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, flags) == 17, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, categoryLength) == 18, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, sourceLength) == 20, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, messageLength) == 22, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, category) == 24, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, source) == 88, "frozen offset");
static_assert(offsetof(EngineLogRecordV1, message) == 344, "frozen offset");

static_assert(sizeof(EngineLogRecordV2) == ENGINE_HOST_LOG_RECORD_V2_BYTES,
              "v1.31: EngineLogRecordV2 must be 6520B");
static_assert(alignof(EngineLogRecordV2) == 8,
              "v1.31: EngineLogRecordV2 must use natural 8-byte alignment");
static_assert(offsetof(EngineLogRecordV2, frameId) == 2392, "frozen v1.31 offset");
static_assert(offsetof(EngineLogRecordV2, threadId) == 2400, "frozen v1.31 offset");
static_assert(offsetof(EngineLogRecordV2, contextId) == 2408, "frozen v1.31 offset");
static_assert(offsetof(EngineLogRecordV2, stackLength) == 2416, "frozen v1.31 offset");
static_assert(offsetof(EngineLogRecordV2, reserved) == 2420, "frozen v1.31 offset");
static_assert(offsetof(EngineLogRecordV2, stack) == 2424, "frozen v1.31 offset");

static_assert(sizeof(EngineLogPollStatsV1) == 40,
              "T-6-B A-10: EngineLogPollStatsV1 must be 40B");
static_assert(alignof(EngineLogPollStatsV1) == 8, "natural 8-byte alignment");
static_assert(offsetof(EngineLogPollStatsV1, structSize) == 0, "frozen offset");
static_assert(offsetof(EngineLogPollStatsV1, recordCount) == 4, "frozen offset");
static_assert(offsetof(EngineLogPollStatsV1, nextSequence) == 8, "frozen offset");
static_assert(offsetof(EngineLogPollStatsV1, droppedTotal) == 16, "frozen offset");
static_assert(offsetof(EngineLogPollStatsV1, oldestSequence) == 24, "frozen offset");
static_assert(offsetof(EngineLogPollStatsV1, newestSequence) == 32, "frozen offset");
#endif

typedef void (*EngineHostEventCallback)(int32_t eventType,
                                        uint64_t generation,
                                        const char* payload,
                                        void* userData);

EDITOR_BRIDGE_API int32_t EngineHost_GetApiVersion(void);
EDITOR_BRIDGE_API int32_t EngineHost_GetEditorCameraState(
    EngineHostHandle h, EditorCameraState* out);
EDITOR_BRIDGE_API int32_t EngineHost_SetEditorCameraState(
    EngineHostHandle h, const EditorCameraState* state);
/// v1.33 additive: per-viewport camera slots (1..4). Slot 1 aliases the live
/// editor camera (same validation/apply path as Set/GetEditorCameraState);
/// slots 2..4 store independent snapshots for quad-view/preview work. Returns
/// -1 for an out-of-range slot, a null state, or an invalid struct_size.
EDITOR_BRIDGE_API int32_t EngineHost_SetViewportCameraState(
    EngineHostHandle h, uint32_t viewport_id, const EditorCameraState* state);
EDITOR_BRIDGE_API int32_t EngineHost_GetViewportCameraState(
    EngineHostHandle h, uint32_t viewport_id, EditorCameraState* out);
/// v1.34 additive: viewport layout + active pane. `layout` must be
/// ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE, _QUAD, or (v1.40) _COLUMNS/_ROWS.
/// `active_slot` must be 1..4 for quad and single, 1..2 for the two-pane
/// layouts. Out-of-range values are rejected (-1) instead of clamped. The
/// layout is presentation state only: it changes how the next frame renders,
/// never the scene document. Get writes both outputs and returns 0.
EDITOR_BRIDGE_API int32_t EngineHost_SetViewportLayout(
    EngineHostHandle h, int32_t layout, int32_t active_slot);
EDITOR_BRIDGE_API int32_t EngineHost_GetViewportLayout(
    EngineHostHandle h, int32_t* out_layout, int32_t* out_active_slot);
/// v1.35 additive: asymmetric quad split. Both ratios are fractions of the
/// presentation width/height and must stay inside 0.1..0.9; values outside
/// that range or non-finite numbers are rejected (-1) instead of clamped.
/// Pane picking, camera rays, scissor rectangles and separators all use the
/// same rounded split pixels, so "what is drawn" and "what is clicked" agree.
EDITOR_BRIDGE_API int32_t EngineHost_SetViewportSplit(
    EngineHostHandle h, float split_x, float split_y);
EDITOR_BRIDGE_API int32_t EngineHost_GetViewportSplit(
    EngineHostHandle h, float* out_split_x, float* out_split_y);
/// v1.32 additive: ray-cast the current presentation scene at a framebuffer
/// pixel. Returns 0 and writes a 64B detail; `valid == 0` means no triangle.
EDITOR_BRIDGE_API int32_t EngineHost_GetViewportPickDetail(
    EngineHostHandle h, float x, float y, ViewportPickDetailV1* out);
/// v1.32 additive: nearest vertex/edge/face snap targets for the hit triangle.
EDITOR_BRIDGE_API int32_t EngineHost_GetViewportSnapDetail(
    EngineHostHandle h, float x, float y, ViewportSnapDetailV1* out);
EDITOR_BRIDGE_API EngineHostHandle EngineHost_Create(RuntimeResult* result);
EDITOR_BRIDGE_API int32_t EngineHost_OpenProject(EngineHostHandle h,
                                                  const char* manifestPath,
                                                  const char* scenePath,
                                                  RuntimeResult* result);
/// M1-A 规范入口：显式 ProjectRoot（绝对、存在）。既有 legacy 导出的语义不变，
/// 两者共用同一会话打开实现（Rooted 不做 CWD 回退）。
EDITOR_BRIDGE_API int32_t EngineHost_OpenProjectRooted(EngineHostHandle h,
                                                       const char* projectRoot,
                                                       const char* manifestPath,
                                                       const char* scenePath,
                                                       RuntimeResult* result);
EDITOR_BRIDGE_API int32_t EngineHost_Play(EngineHostHandle h,
                                          int32_t assetIndex,
                                          RuntimeResult* result);
EDITOR_BRIDGE_API int32_t EngineHost_Reload(EngineHostHandle h,
                                            RuntimeResult* result);
EDITOR_BRIDGE_API int32_t EngineHost_Stop(EngineHostHandle h,
                                          RuntimeResult* result);
EDITOR_BRIDGE_API int32_t EngineHost_PumpOneFrame(EngineHostHandle h,
                                                  float requestedDtSeconds,
                                                  RuntimeResult* result);
// P5-F1: Renderer path selection (additive)
EDITOR_BRIDGE_API void EngineHost_SetProductionUseRenderGraph(EngineHostHandle h,
                                                              int32_t enabled);
EDITOR_BRIDGE_API int32_t EngineHost_GetProductionUseRenderGraph(EngineHostHandle h);
EDITOR_BRIDGE_API int32_t EngineHost_CloseProject(EngineHostHandle h,
                                                   RuntimeResult* result);
EDITOR_BRIDGE_API int32_t EngineHost_Shutdown(EngineHostHandle h,
                                               RuntimeResult* result);
EDITOR_BRIDGE_API void EngineHost_Destroy(EngineHostHandle h);
EDITOR_BRIDGE_API int32_t EngineHost_GetLastFrameResult(EngineHostHandle h,
                                                        RuntimeResult* result);
EDITOR_BRIDGE_API int32_t EngineHost_SetEventCallback(
    EngineHostHandle h, EngineHostEventCallback callback, void* userData);
EDITOR_BRIDGE_API int32_t EngineHost_GetLastDiagnostic(EngineHostHandle h,
                                                       char* out,
                                                       int32_t cap);
EDITOR_BRIDGE_API int32_t EngineHost_GetGraphicsState(EngineHostHandle h,
                                                       int32_t* ready,
                                                       int32_t* current);
EDITOR_BRIDGE_API int32_t EngineHost_GetGraphicsCounters(EngineHostHandle h,
                                                          uint64_t* makeCurrent,
                                                          uint64_t* uncurrent);
EDITOR_BRIDGE_API int32_t EngineHost_GetGlobalProofState(
    EngineHostHandle h,
    int32_t* applicationPresent,
    int32_t* timeInitialized,
    int32_t* sceneInitialized,
    int32_t* jobSystemPresent,
    int32_t* resourceManagerPresent,
    int32_t* fileWatcherPresent);
EDITOR_BRIDGE_API int32_t EngineHost_GetSessionProofState(
    EngineHostHandle h,
    EditorSessionRuntimeStats* stats);
EDITOR_BRIDGE_API int32_t EngineHost_GetRuntimeProofState(
    EngineHostHandle h,
    int32_t* applicationReady,
    int32_t* fboReady,
    int32_t* sessionAttached,
    int32_t* readbackVerified,
    uint32_t* fboId,
    uint32_t* fboWidth,
    uint32_t* fboHeight,
    uint64_t* frameCount,
    uint64_t* tickCount);
EDITOR_BRIDGE_API int32_t EngineHost_GetTeardownState(
    EngineHostHandle h,
    int32_t* emergencyRequested,
    int32_t* emergencyCompleted,
    int32_t* graphicsTeardownAttempted,
    int32_t* graphicsTeardownSucceeded,
    int32_t* lifecycleTimedOut);
EDITOR_BRIDGE_API int32_t EngineHost_GetGlfwLifetimeState(int32_t* users,
                                                          int32_t* initCount,
                                                          int32_t* terminateCount);

/// A7 op-dispatch seam。无输出缓冲的 session 操作。
/// 返回值语义：SESSION op = op 自身的标量结果（失败为负）；
/// GL op = pending edit id（>0），且 result.status 置为
/// ENGINE_HOST_STATUS_EDIT_ACCEPTED —— 仅表示“已受理”，不表示已执行。
EDITOR_BRIDGE_API int32_t EngineHost_Dispatch(EngineHostHandle h,
                                              int32_t op,
                                              int32_t arg0,
                                              int32_t arg1,
                                              const char* strArg,
                                              const char* strArg2,
                                              const char* strArg3,
                                              const float* floatArg,
                                              RuntimeResult* result);

/// A7 op-dispatch seam。带输出缓冲的 session 查询。
/// outBuffer 语义按 op 固定：UTF-8 字符串（cap 含 NUL）或 float3（cap >= 12）。
///
/// VP4-C4 additive mode (no op/export/version change):
///   EngineHost_Fetch(GET_PRESENTATION_FRAME, arg0=1, strArg="x,y,w,h")
///   returns w*h float32 depth samples from the presentation FBO, row-major
///   top-left, region capped at 512x512. arg0=0 keeps the existing frame
///   packet semantics.
EDITOR_BRIDGE_API int32_t EngineHost_Fetch(EngineHostHandle h,
                                           int32_t op,
                                           int32_t arg0,
                                           const char* strArg,
                                           const char* strArg2,
                                           const char* strArg3,
                                           uint8_t* outBuffer,
                                           int32_t capacity,
                                           RuntimeResult* result);

/// A7 pending-edit completion seam。非阻塞。
/// 返回 0 = 已完成（result 填最终 status/diagnostic）；
/// 返回 1 = 仍在队列中；返回 -1 = 未知 edit id。
EDITOR_BRIDGE_API int32_t EngineHost_PollPendingEdit(EngineHostHandle h,
                                                      int64_t editId,
                                                      RuntimeResult* result);

/// A7 pending-edit proof：受理数 / 已执行 / 失败 / 最近一次执行时 context 是否 current /
/// 最近一次执行的 frameId。用于证明 GL 依赖 edit 只在 frame 内执行。
EDITOR_BRIDGE_API int32_t EngineHost_GetPendingEditProofState(
    EngineHostHandle h,
    int32_t* accepted,
    int32_t* executed,
    int32_t* failed,
    int32_t* lastExecutedWithContextCurrent,
    uint64_t* lastExecutedFrameId);

// ════════════════════════════════════════════════════════════════
// T-6-B：Engine 日志轮询（ABI v1.9，独立导出；不新增 Fetch op）
// ════════════════════════════════════════════════════════════════

/// 从进程级 LogRing 批量读取 Engine 日志。
///
/// 语义（契约 A-7/A-8/A-10）：
///   - `afterSequence == 0`：从 ring 当前最旧可读记录开始；否则只返回
///     `sequence > afterSequence` 的记录；
///   - `afterSequence` 早于 `oldestSequence` 时从最旧可读记录开始，缺口通过
///     `stats.droppedTotal` / `stats.oldestSequence` 暴露，不伪造缺失行；
///   - `capacity` 必须 >= `ENGINE_HOST_LOG_POLL_BUFFER_BYTES`（32 * 2392），
///     不足返回错误；`outBuffer` 按 `EngineLogRecordV1[32]` 解释（需 8 字节对齐）；
///   - **返回值 = 本次写入的记录数（0..32）**，0 表示当前无记录、不是错误；
///     `< 0` 表示参数/句柄/状态错误（此时 `result.status != SUCCESS`）；
///   - `stats` 与 `result` 必填；成功时 `result.status = ENGINE_HOST_STATUS_SUCCESS`；
///   - 不经过 runtime command queue，不调用 `PumpOneFrame`，不改变 generation，
///     不要求工程已打开；
///   - host 未创建/已销毁/已 Shutdown 时返回错误，不得访问已释放内存。
EDITOR_BRIDGE_API int32_t EngineHost_PollEngineLogs(
    EngineHostHandle h,
    uint64_t afterSequence,
    uint8_t* outBuffer,
    int32_t capacity,
    EngineLogPollStatsV1* stats,
    RuntimeResult* result);

/// v1.31 additive drain. `outBuffer` is `EngineLogRecordV2[32]` and must be at
/// least `ENGINE_HOST_LOG_POLL_BUFFER_V2_BYTES`; stats semantics are identical
/// to `EngineHost_PollEngineLogs`. The V1 export remains available and copies
/// the 2392-byte prefix of each record for older managed clients.
EDITOR_BRIDGE_API int32_t EngineHost_PollEngineLogsV2(
    EngineHostHandle h,
    uint64_t afterSequence,
    uint8_t* outBuffer,
    int32_t capacity,
    EngineLogPollStatsV1* stats,
    RuntimeResult* result);
