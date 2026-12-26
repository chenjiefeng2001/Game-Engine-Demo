#pragma once

/**
 * @file capi.h
 * @brief EngineAgentCore 稳定 C ABI（AI-0 / 9.440）
 *
 * 设计纪律（与 EditorBridge 一致，且独立版本化）：
 *   - 只暴露 POD 结构、固定宽度整数与不透明会话句柄，不泄漏 C++/STL 类型
 *   - 每个跨边界入口都由 RuntimeGuard 捕获异常并转成稳定错误码
 *   - 输入结构含 struct_size，必须与当前 ABI 完全相等，否则失败关闭
 *   - 强类型 64 位句柄把 kind/generation/index 编进值里；失效或类型错配的
 *     句柄由内核注册表拒绝
 *   - 所有变更入口记录 ActorTag 审计条目；ActorTag 属于会话创建描述
 *
 * 该头同时可被 C 与 C++ 包含（tests/test_agent/abi_c_compat.c 验证 C 编译）。
 */

#include <stddef.h>
#include <stdint.h>

#if defined(__cplusplus)
#define ENGINE_AGENT_EXTERN extern "C"
#else
#define ENGINE_AGENT_EXTERN
#endif

#if defined(_WIN32) && defined(ENGINE_AGENT_EXPORTS)
#define ENGINE_AGENT_API ENGINE_AGENT_EXTERN __declspec(dllexport)
#else
#define ENGINE_AGENT_API ENGINE_AGENT_EXTERN
#endif

#define ENGINE_AGENT_ABI_VERSION_MAJOR 1
#define ENGINE_AGENT_ABI_VERSION_MINOR 11
#define ENGINE_AGENT_ABI_VERSION \
    ((ENGINE_AGENT_ABI_VERSION_MAJOR << 16) | ENGINE_AGENT_ABI_VERSION_MINOR)

#define ENGINE_AGENT_ACTOR_TAG_CAP 64
#define ENGINE_AGENT_ACTION_NAME_CAP 64
#define ENGINE_AGENT_SCHEMA_NAME_CAP 64
#define ENGINE_AGENT_PRECONDITION_CAP 128
#define ENGINE_AGENT_DESCRIPTION_CAP 256
#define ENGINE_AGENT_ERROR_MESSAGE_CAP 256

/* 稳定错误码（0 成功，负值失败关闭）。数值只追加、不复用。 */
enum {
    ENGINE_AGENT_OK = 0,
    ENGINE_AGENT_ERR_INVALID_ARGUMENT = -1,
    ENGINE_AGENT_ERR_INVALID_STRUCT_SIZE = -2,
    ENGINE_AGENT_ERR_INVALID_HANDLE = -3,
    ENGINE_AGENT_ERR_NOT_FOUND = -4,
    ENGINE_AGENT_ERR_PERMISSION_DENIED = -5,
    ENGINE_AGENT_ERR_BUDGET_EXCEEDED = -6,
    ENGINE_AGENT_ERR_PREEMPTED = -7,
    ENGINE_AGENT_ERR_PATH_REJECTED = -8,
    ENGINE_AGENT_ERR_NOT_SUPPORTED = -9,
    ENGINE_AGENT_ERR_RUNTIME_EXCEPTION = -10,
    ENGINE_AGENT_ERR_REPLAY_MISMATCH = -11,
    ENGINE_AGENT_ERR_INVALID_STATE = -12
};

/* 权限域位掩码（9.441 起强制执行，9.440 固化 ABI 常量与校验）。 */
enum {
    ENGINE_AGENT_PERMISSION_READ_ONLY = 1u << 0,
    ENGINE_AGENT_PERMISSION_SCENE_AUTHORING = 1u << 1,
    ENGINE_AGENT_PERMISSION_ASSET_PIPELINE = 1u << 2,
    ENGINE_AGENT_PERMISSION_SHADER_COMPILE = 1u << 3,
    ENGINE_AGENT_PERMISSION_RUNTIME_PLAY = 1u << 4,
    ENGINE_AGENT_PERMISSION_FILE_IO = 1u << 5,
    ENGINE_AGENT_PERMISSION_ALL =
        ENGINE_AGENT_PERMISSION_READ_ONLY |
        ENGINE_AGENT_PERMISSION_SCENE_AUTHORING |
        ENGINE_AGENT_PERMISSION_ASSET_PIPELINE |
        ENGINE_AGENT_PERMISSION_SHADER_COMPILE |
        ENGINE_AGENT_PERMISSION_RUNTIME_PLAY |
        ENGINE_AGENT_PERMISSION_FILE_IO
};

/* 强类型句柄的 kind 标签（编码进 64 位值的高 8 位）。 */
enum {
    ENGINE_AGENT_HANDLE_KIND_NONE = 0,
    ENGINE_AGENT_HANDLE_KIND_ENTITY = 1,
    ENGINE_AGENT_HANDLE_KIND_ASSET = 2,
    ENGINE_AGENT_HANDLE_KIND_NODE = 3,
    ENGINE_AGENT_HANDLE_KIND_BONE = 4,
    ENGINE_AGENT_HANDLE_KIND_TRACK = 5
};

typedef void* EngineAgentSessionHandle;

typedef struct EngineAgentEntityHandle {
    uint64_t value;
} EngineAgentEntityHandle;

typedef struct EngineAgentAssetHandle {
    uint64_t value;
} EngineAgentAssetHandle;

typedef struct EngineAgentNodeHandle {
    uint64_t value;
} EngineAgentNodeHandle;

typedef struct EngineAgentBoneHandle {
    uint64_t value;
} EngineAgentBoneHandle;

typedef struct EngineAgentTrackHandle {
    uint64_t value;
} EngineAgentTrackHandle;

typedef struct EngineAgentCreateDesc {
    uint32_t struct_size;
    uint32_t permission_mask;
    uint32_t max_entities_per_transaction;
    uint32_t max_step_milliseconds;
    char actor_tag[ENGINE_AGENT_ACTOR_TAG_CAP];
} EngineAgentCreateDesc;

typedef struct EngineAgentErrorInfo {
    uint32_t struct_size;
    int32_t status;
    uint64_t audit_sequence;
    char actor_tag[ENGINE_AGENT_ACTOR_TAG_CAP];
    char message[ENGINE_AGENT_ERROR_MESSAGE_CAP];
} EngineAgentErrorInfo;

typedef struct EngineAgentAuditEntry {
    uint64_t sequence;
    int32_t status;
    uint32_t permission_mask;
    char actor_tag[ENGINE_AGENT_ACTOR_TAG_CAP];
    char action[ENGINE_AGENT_ACTION_NAME_CAP];
} EngineAgentAuditEntry;

typedef struct EngineAgentBudgetInfo {
    uint32_t struct_size;
    int32_t transaction_active;
    uint32_t modified_entities;
    uint32_t max_entities_per_transaction;
    uint32_t last_step_milliseconds;
    uint32_t max_step_milliseconds;
    uint32_t step_violations;
} EngineAgentBudgetInfo;

typedef struct EngineAgentSchemaInfo {
    uint32_t struct_size;
    int32_t field_count;
    char name[ENGINE_AGENT_SCHEMA_NAME_CAP];
} EngineAgentSchemaInfo;

typedef struct EngineAgentFieldInfo {
    uint32_t struct_size;
    uint8_t type;
    uint8_t has_range;
    uint8_t required;
    uint8_t reserved;
    double min_value;
    double max_value;
    char name[ENGINE_AGENT_SCHEMA_NAME_CAP];
} EngineAgentFieldInfo;

typedef struct EngineAgentActionInfo {
    uint32_t struct_size;
    uint32_t permission_mask;
    uint32_t side_effects;
    uint32_t reserved;
    char name[ENGINE_AGENT_ACTION_NAME_CAP];
    char precondition[ENGINE_AGENT_PRECONDITION_CAP];
    char description[ENGINE_AGENT_DESCRIPTION_CAP];
} EngineAgentActionInfo;

typedef struct EngineAgentStepInfo {
    uint32_t struct_size;
    int32_t configured;
    uint32_t max_frames_per_call;
    uint32_t reserved;
    uint64_t seed;
    uint64_t frame_index;
    uint64_t state_hash;
    double elapsed_seconds;
    float fixed_dt;
    uint32_t reserved2;
} EngineAgentStepInfo;

typedef struct EngineAgentBranchInfo {
    uint32_t struct_size;
    uint32_t depth;
    uint32_t max_depth;
    uint32_t reserved;
    uint64_t modifications;
} EngineAgentBranchInfo;

typedef struct EngineAgentDiffInfo {
    uint32_t struct_size;
    uint32_t entity_count;
    uint32_t property_count;
    uint32_t log_count;
    uint32_t pass_count;
    uint32_t reserved;
    double cpu_total_ms;
    double gpu_total_ms;
} EngineAgentDiffInfo;

typedef struct EngineAgentEntityDiffInfo {
    uint32_t struct_size;
    uint8_t kind;
    uint8_t reserved[3];
    uint64_t handle;
    char name[ENGINE_AGENT_SCHEMA_NAME_CAP];
} EngineAgentEntityDiffInfo;

typedef struct EngineAgentPropertyDiffInfo {
    uint32_t struct_size;
    uint32_t reserved;
    uint64_t handle;
    char entity_name[ENGINE_AGENT_SCHEMA_NAME_CAP];
    char property[ENGINE_AGENT_SCHEMA_NAME_CAP];
    char before_value[ENGINE_AGENT_PRECONDITION_CAP];
    char after_value[ENGINE_AGENT_PRECONDITION_CAP];
} EngineAgentPropertyDiffInfo;

typedef struct EngineAgentLogDiffInfo {
    uint32_t struct_size;
    uint32_t level;
    uint64_t sequence;
    char category[ENGINE_AGENT_SCHEMA_NAME_CAP];
    char message[ENGINE_AGENT_DESCRIPTION_CAP];
} EngineAgentLogDiffInfo;

typedef struct EngineAgentPassTimingInfo {
    uint32_t struct_size;
    uint32_t is_gpu;
    double milliseconds;
    char pass_name[ENGINE_AGENT_SCHEMA_NAME_CAP];
} EngineAgentPassTimingInfo;

typedef struct EngineAgentTransform {
    float position[3];
    float rotation[3];
    float scale[3];
} EngineAgentTransform;

typedef struct EngineAgentBatchCreateDesc {
    char name[ENGINE_AGENT_SCHEMA_NAME_CAP];
    EngineAgentTransform transform;
} EngineAgentBatchCreateDesc;

typedef struct EngineAgentBatchTransformItem {
    uint64_t handle;
    EngineAgentTransform transform;
} EngineAgentBatchTransformItem;

typedef struct EngineAgentBatchPropertyItem {
    uint64_t handle;
    char key[ENGINE_AGENT_SCHEMA_NAME_CAP];
    char value[ENGINE_AGENT_PRECONDITION_CAP];
} EngineAgentBatchPropertyItem;

typedef struct EngineAgentInputEventDesc {
    int32_t code;
    float value;
    uint8_t device;
    uint8_t action;
    uint8_t reserved[2];
} EngineAgentInputEventDesc;

typedef struct EngineAgentPieInfo {
    uint32_t struct_size;
    int32_t state;
    uint32_t step_requested;
    uint32_t reserved;
    uint64_t frame_index;
    uint64_t play_count;
    uint64_t stop_count;
    uint64_t input_pending;
    uint64_t input_consumed;
} EngineAgentPieInfo;

/* ── 生命周期与自省 ────────────────────────────────────────────── */

ENGINE_AGENT_API int32_t EngineAgent_GetAbiVersion(void);

/** 填充默认创建描述（struct_size / 权限 / 预算 / "agent:default"）。 */
ENGINE_AGENT_API int32_t EngineAgent_InitCreateDesc(EngineAgentCreateDesc* out);

/** 创建 Agent 会话；描述非法、struct_size 不匹配或内存不足返回 NULL。 */
ENGINE_AGENT_API EngineAgentSessionHandle EngineAgent_Create(
    const EngineAgentCreateDesc* desc);

/** 销毁会话并释放其句柄；NULL 或已失效句柄为空操作。 */
ENGINE_AGENT_API void EngineAgent_Destroy(EngineAgentSessionHandle session);

/** 读取最近一次失败信息（输出结构 struct_size 由函数填充）。 */
ENGINE_AGENT_API int32_t EngineAgent_GetLastError(
    EngineAgentSessionHandle session, EngineAgentErrorInfo* out);

/** 读取会话 ActorTag（UTF-8，截断安全；cap 必须 > 0）。 */
ENGINE_AGENT_API int32_t EngineAgent_GetActorTag(
    EngineAgentSessionHandle session, char* out, int32_t cap);

/* ── 强类型句柄 / 实体槽位（9.440 最小闭环） ────────────────────── */

/** 创建实体槽位并返回强类型句柄；失败返回 value==0 的非法句柄。 */
ENGINE_AGENT_API EngineAgentEntityHandle EngineAgent_CreateEntity(
    EngineAgentSessionHandle session, const char* name);

/** 销毁仍然存活的实体句柄；重复销毁/类型错配/过期代号失败关闭。 */
ENGINE_AGENT_API int32_t EngineAgent_DestroyEntity(
    EngineAgentSessionHandle session, EngineAgentEntityHandle entity);

/** 返回 1=存活，0=句柄失效/过期/类型错配，负值=会话句柄非法。 */
ENGINE_AGENT_API int32_t EngineAgent_IsEntityHandleValid(
    EngineAgentSessionHandle session, EngineAgentEntityHandle entity);

/** 当前存活实体数量；会话非法返回负值。 */
ENGINE_AGENT_API int32_t EngineAgent_GetEntityCount(
    EngineAgentSessionHandle session);

/* ── ActorTag 审计 ─────────────────────────────────────────────── */

ENGINE_AGENT_API int32_t EngineAgent_GetAuditCount(
    EngineAgentSessionHandle session);

ENGINE_AGENT_API int32_t EngineAgent_GetAuditEntry(
    EngineAgentSessionHandle session, int32_t index,
    EngineAgentAuditEntry* out);

/* ── 权限域 / 预算 / 路径沙箱 / 人类抢占（9.441） ─────────────── */

/** 检查会话是否具备 required_mask 的全部权限位（返回 OK/DENIED）。 */
ENGINE_AGENT_API int32_t EngineAgent_CheckPermission(
    EngineAgentSessionHandle session, uint32_t required_mask);

ENGINE_AGENT_API int32_t EngineAgent_GetPermissionMask(
    EngineAgentSessionHandle session, uint32_t* out_mask);

/** 配置会话的显式项目根（绝对、已存在目录）；无效根失败关闭。 */
ENGINE_AGENT_API int32_t EngineAgent_SetProjectRoot(
    EngineAgentSessionHandle session, const char* absolute_root);

/** 校验路径是否位于项目根沙箱内；需要 FILE_IO 权限；输出根内绝对路径。 */
ENGINE_AGENT_API int32_t EngineAgent_ValidatePath(
    EngineAgentSessionHandle session, const char* path, char* out,
    int32_t cap);

/** 事务预算：开始/提交/取消 + 记录实体修改数 + 记录步进耗时(ms)。 */
ENGINE_AGENT_API int32_t EngineAgent_BeginTransaction(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_CommitTransaction(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_CancelTransaction(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_RecordEntityModifications(
    EngineAgentSessionHandle session, uint32_t count);
ENGINE_AGENT_API int32_t EngineAgent_RecordStepTime(
    EngineAgentSessionHandle session, uint32_t milliseconds);
ENGINE_AGENT_API int32_t EngineAgent_GetBudgetInfo(
    EngineAgentSessionHandle session, EngineAgentBudgetInfo* out);

/** 人类抢占：Notify 置位后 Agent 变更入口返回 PREEMPTED，直到 Clear。 */
ENGINE_AGENT_API int32_t EngineAgent_NotifyHumanInput(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_ClearPreemption(
    EngineAgentSessionHandle session);
/** 返回 1=已被人类抢占，0=未抢占，负值=会话句柄非法。 */
ENGINE_AGENT_API int32_t EngineAgent_IsPreempted(
    EngineAgentSessionHandle session);

/* ── 自描述 SchemaCatalog / ActionRegistry 查询（9.442） ────────── */

ENGINE_AGENT_API int32_t EngineAgent_GetSchemaCount(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_GetSchemaInfo(
    EngineAgentSessionHandle session, int32_t schema_index,
    EngineAgentSchemaInfo* out);
ENGINE_AGENT_API int32_t EngineAgent_GetSchemaFieldInfo(
    EngineAgentSessionHandle session, int32_t schema_index,
    int32_t field_index, EngineAgentFieldInfo* out);

ENGINE_AGENT_API int32_t EngineAgent_GetActionCount(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_GetActionInfo(
    EngineAgentSessionHandle session, int32_t action_index,
    EngineAgentActionInfo* out);

/* ── 确定性 Headless 步进控制器（9.443） ──────────────────────── */

/** 配置固定种子/固定 dt(0 < dt <= 1)；需要 RUNTIME_PLAY 权限。 */
ENGINE_AGENT_API int32_t EngineAgent_ConfigureStepper(
    EngineAgentSessionHandle session, uint64_t seed, float fixed_dt);
/** 确定性推进 frames 帧（>0 且不超过 max_frames_per_call）。 */
ENGINE_AGENT_API int32_t EngineAgent_StepFrames(
    EngineAgentSessionHandle session, uint32_t frames);
ENGINE_AGENT_API int32_t EngineAgent_GetStepperInfo(
    EngineAgentSessionHandle session, EngineAgentStepInfo* out);

/* ── 投机分支沙箱（9.444） ────────────────────────────────────── */

/** 建立当前会话状态快照（支持嵌套，最多 8 层）；需要 SCENE_AUTHORING。 */
ENGINE_AGENT_API int32_t EngineAgent_ForkBranch(
    EngineAgentSessionHandle session);
/** 提交最内层分支：保留工作态并向 UndoManager 压入单条撤销项。 */
ENGINE_AGENT_API int32_t EngineAgent_CommitBranch(
    EngineAgentSessionHandle session);
/** 回滚最内层分支：恢复快照并丢弃该层（抢占期间也允许清理）。 */
ENGINE_AGENT_API int32_t EngineAgent_RollbackBranch(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_GetBranchInfo(
    EngineAgentSessionHandle session, EngineAgentBranchInfo* out);

/* ── 变更 Diff / 诊断聚合（9.445） ─────────────────────────────── */

ENGINE_AGENT_API int32_t EngineAgent_ClearDiffSummary(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_GetDiffInfo(
    EngineAgentSessionHandle session, EngineAgentDiffInfo* out);
ENGINE_AGENT_API int32_t EngineAgent_GetDiffEntityInfo(
    EngineAgentSessionHandle session, int32_t index,
    EngineAgentEntityDiffInfo* out);
ENGINE_AGENT_API int32_t EngineAgent_GetDiffPropertyInfo(
    EngineAgentSessionHandle session, int32_t index,
    EngineAgentPropertyDiffInfo* out);
ENGINE_AGENT_API int32_t EngineAgent_GetDiffLogInfo(
    EngineAgentSessionHandle session, int32_t index,
    EngineAgentLogDiffInfo* out);
ENGINE_AGENT_API int32_t EngineAgent_GetDiffPassTimingInfo(
    EngineAgentSessionHandle session, int32_t index,
    EngineAgentPassTimingInfo* out);
/** 记录 CPU/GPU pass 耗时（is_gpu 必须为 0 或 1；ms 有限且非负）。 */
ENGINE_AGENT_API int32_t EngineAgent_RecordPassTiming(
    EngineAgentSessionHandle session, const char* pass_name, int32_t is_gpu,
    double milliseconds);

/* ── Agent Trace 录制与确定性回放（9.446） ─────────────────────── */

ENGINE_AGENT_API int32_t EngineAgent_GetTraceCount(
    EngineAgentSessionHandle session);
/** 导出 JSONL Trace；缓冲区不足/空指针失败关闭（返回 INVALID_ARGUMENT）。 */
ENGINE_AGENT_API int32_t EngineAgent_ExportTraceJsonl(
    EngineAgentSessionHandle session, char* out, int32_t cap);
/** 离线重放 JSONL Trace 中的确定性步进记录并校验每个 state_hash。 */
ENGINE_AGENT_API int32_t EngineAgent_ReplayStepperTraceJsonl(
    const char* jsonl, uint64_t* out_final_hash);

/* ── 向量化批量原语（9.451） ──────────────────────────────────── */

ENGINE_AGENT_API int32_t EngineAgent_BatchCreateEntities(
    EngineAgentSessionHandle session,
    const EngineAgentBatchCreateDesc* items, uint32_t count,
    EngineAgentEntityHandle* out_handles);
ENGINE_AGENT_API int32_t EngineAgent_BatchSetTransforms(
    EngineAgentSessionHandle session,
    const EngineAgentBatchTransformItem* items, uint32_t count);
ENGINE_AGENT_API int32_t EngineAgent_BatchSetProperties(
    EngineAgentSessionHandle session,
    const EngineAgentBatchPropertyItem* items, uint32_t count);
ENGINE_AGENT_API int32_t EngineAgent_BatchAlignEntities(
    EngineAgentSessionHandle session, const uint64_t* handles, uint32_t count,
    int32_t axis, float target_value);
ENGINE_AGENT_API int32_t EngineAgent_BatchScatterEntities(
    EngineAgentSessionHandle session, const uint64_t* handles, uint32_t count,
    const float origin[3], const float spacing[3], int32_t columns);
ENGINE_AGENT_API int32_t EngineAgent_GetEntityTransform(
    EngineAgentSessionHandle session, EngineAgentEntityHandle entity,
    EngineAgentTransform* out);
/** 读取实体属性；输出缓冲区不足以容纳完整值+NUL 时失败关闭（INVALID_ARGUMENT）。 */
ENGINE_AGENT_API int32_t EngineAgent_GetEntityProperty(
    EngineAgentSessionHandle session, EngineAgentEntityHandle entity,
    const char* key, char* out, int32_t cap);

/* ── PIE 权威控制与模拟输入注入（9.452） ──────────────────────── */

ENGINE_AGENT_API int32_t EngineAgent_PiePlay(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_PiePause(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_PieStep(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_PieStop(
    EngineAgentSessionHandle session);
ENGINE_AGENT_API int32_t EngineAgent_PieInjectInput(
    EngineAgentSessionHandle session,
    const EngineAgentInputEventDesc* events, uint32_t count);
ENGINE_AGENT_API int32_t EngineAgent_GetPieInfo(
    EngineAgentSessionHandle session, EngineAgentPieInfo* out);

/* ── 空间/健康 Oracle 无状态 C ABI（AI-6.1 / ABI v1.9）────────────
 * 与 9.447/9.448 纯 C++ Oracle 完全同语义；输出数组支持两段式调用：
 *   - out == NULL 且 capacity == 0：仅查询数量写入 *out_count 并返回 OK
 *   - out != NULL 且 capacity 足够：写入结果并设置 *out_count
 *   - 容量不足、指针非法、count 超过上限或输入无效：失败关闭，不改任何输出
 */
#define ENGINE_AGENT_SPATIAL_MAX_ENTITIES 100000u
#define ENGINE_AGENT_SPATIAL_MAX_PAIR_ENTITIES 1024u
#define ENGINE_AGENT_HEALTH_MAX_ENTITIES 100000u
#define ENGINE_AGENT_HEALTH_MAX_SHADER_ERRORS 100000u
#define ENGINE_AGENT_HEALTH_NAME_CAP 128u
#define ENGINE_AGENT_HEALTH_MESSAGE_CAP 256u
#define ENGINE_AGENT_HEALTH_SUBJECT_CAP 64u
#define ENGINE_AGENT_HEALTH_DETAIL_CAP 256u
#define ENGINE_AGENT_HEALTH_ACTION_CAP 64u

enum {
    ENGINE_AGENT_RELATIVE_DISJOINT = 0,
    ENGINE_AGENT_RELATIVE_INSIDE = 1,
    ENGINE_AGENT_RELATIVE_OVERLAPPING = 2,
    ENGINE_AGENT_RELATIVE_ABOVE = 3,
    ENGINE_AGENT_RELATIVE_BELOW = 4,
    ENGINE_AGENT_RELATIVE_LEFT = 5,
    ENGINE_AGENT_RELATIVE_RIGHT = 6,
    ENGINE_AGENT_RELATIVE_IN_FRONT = 7,
    ENGINE_AGENT_RELATIVE_BEHIND = 8
};

enum {
    ENGINE_AGENT_HEALTH_SEVERITY_INFO = 0,
    ENGINE_AGENT_HEALTH_SEVERITY_WARNING = 1,
    ENGINE_AGENT_HEALTH_SEVERITY_ERROR = 2
};

enum {
    ENGINE_AGENT_HEALTH_ISSUE_MISSING_ASSET_GUID = 1,
    ENGINE_AGENT_HEALTH_ISSUE_BROKEN_ASSET_REFERENCE = 2,
    ENGINE_AGENT_HEALTH_ISSUE_ZERO_WEIGHT_VERTEX = 3,
    ENGINE_AGENT_HEALTH_ISSUE_NON_NORMALIZED_WEIGHT = 4,
    ENGINE_AGENT_HEALTH_ISSUE_UV_OVERLAP = 5,
    ENGINE_AGENT_HEALTH_ISSUE_UV_STRETCH = 6,
    ENGINE_AGENT_HEALTH_ISSUE_FLIPPED_NORMAL = 7,
    ENGINE_AGENT_HEALTH_ISSUE_NON_MANIFOLD_EDGE = 8,
    ENGINE_AGENT_HEALTH_ISSUE_SHADER_COMPILE_ERROR = 9,
    ENGINE_AGENT_HEALTH_ISSUE_LARGE_SCALE = 10,
    ENGINE_AGENT_HEALTH_ISSUE_INVALID_SCALE = 11
};

typedef struct EngineAgentVec3 {
    float x;
    float y;
    float z;
} EngineAgentVec3;

typedef struct EngineAgentAabb {
    EngineAgentVec3 min;
    EngineAgentVec3 max;
} EngineAgentAabb;

typedef struct EngineAgentSpatialEntity {
    uint64_t id;
    EngineAgentAabb bounds;
} EngineAgentSpatialEntity;

typedef struct EngineAgentRaycastHit {
    uint64_t id;
    float distance;
    EngineAgentVec3 point;
    EngineAgentVec3 normal;
    uint32_t reserved;
} EngineAgentRaycastHit;

typedef struct EngineAgentAabbPair {
    uint64_t a;
    uint64_t b;
} EngineAgentAabbPair;

typedef struct EngineAgentAabbPenetration {
    uint64_t a;
    uint64_t b;
    EngineAgentVec3 normal;
    float depth;
} EngineAgentAabbPenetration;

typedef struct EngineAgentSpatialOcclusion {
    uint32_t struct_size;
    uint32_t occluded;
    uint64_t occluder_id;
    float distance;
    uint32_t reserved[3];
} EngineAgentSpatialOcclusion;

ENGINE_AGENT_API int32_t EngineAgent_SpatialRaycast(
    const EngineAgentVec3* origin, const EngineAgentVec3* direction,
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    float max_distance, EngineAgentRaycastHit* out_hits, uint32_t capacity,
    uint32_t* out_count);

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindAabbOverlaps(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    EngineAgentAabbPair* out_pairs, uint32_t capacity, uint32_t* out_count);

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindAabbPenetrations(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    EngineAgentAabbPenetration* out_penetrations, uint32_t capacity,
    uint32_t* out_count);

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindFloatingEntities(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    float ground_y, float tolerance, uint64_t* out_ids, uint32_t capacity,
    uint32_t* out_count);

ENGINE_AGENT_API int32_t EngineAgent_SpatialIsSupported(
    const EngineAgentAabb* box, uint64_t self_id,
    const EngineAgentSpatialEntity* others, uint32_t other_count,
    float ground_y, float tolerance, int32_t* out_supported);

ENGINE_AGENT_API int32_t EngineAgent_SpatialClassifyRelation(
    const EngineAgentAabb* subject, const EngineAgentAabb* reference,
    const EngineAgentVec3* view_forward, uint8_t* out_relation);

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindAabbsInFrustum(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    const float column_major_view_projection[16], uint64_t* out_ids,
    uint32_t capacity, uint32_t* out_count);

ENGINE_AGENT_API int32_t EngineAgent_SpatialQueryOcclusion(
    const EngineAgentVec3* observer, const EngineAgentAabb* target,
    const EngineAgentSpatialEntity* occluders, uint32_t occluder_count,
    EngineAgentSpatialOcclusion* out_occlusion);

typedef struct EngineAgentHealthEntity {
    uint64_t entity_id;
    char name[ENGINE_AGENT_HEALTH_NAME_CAP];
    float scale[3];
    uint32_t missing_asset_refs;
    uint32_t broken_asset_refs;
    uint32_t zero_weight_vertices;
    uint32_t non_normalized_weight_vertices;
    uint32_t uv_overlap_count;
    float uv_max_stretch;
    uint32_t flipped_normals;
    uint32_t non_manifold_edges;
    uint32_t reserved;
} EngineAgentHealthEntity;

typedef struct EngineAgentHealthShaderError {
    int32_t node_id;
    uint32_t reserved;
    char message[ENGINE_AGENT_HEALTH_MESSAGE_CAP];
} EngineAgentHealthShaderError;

typedef struct EngineAgentHealthIssueDesc {
    uint64_t entity_id;
    uint8_t severity;
    uint8_t code;
    uint16_t reserved;
    char subject[ENGINE_AGENT_HEALTH_SUBJECT_CAP];
    char detail[ENGINE_AGENT_HEALTH_DETAIL_CAP];
    char suggested_action_id[ENGINE_AGENT_HEALTH_ACTION_CAP];
    uint32_t reserved2;
} EngineAgentHealthIssueDesc;

ENGINE_AGENT_API int32_t EngineAgent_HealthCollectIssues(
    const EngineAgentHealthEntity* entities, uint32_t entity_count,
    const EngineAgentHealthShaderError* shader_errors,
    uint32_t shader_error_count, float scale_min, float scale_max,
    float max_uv_stretch, EngineAgentHealthIssueDesc* out_issues,
    uint32_t capacity, uint32_t* out_count);

/* ── 零拷贝帧观测 C ABI（AI-6.2 / ABI v1.10）────────────────────
 * 与 AgentFrameObserver 同语义：调用方拥有源缓冲，输出通道视图只携带
 * 地址（uint64）、尺寸与字节步长，不复制像素；ROI/降采样通过步长表达。
 * 观察器句柄为不透明指针，内部 live-set 校验拒绝空/已销毁/伪造句柄。
 */
#define ENGINE_AGENT_FRAME_MAX_DIMENSION 16384u
#define ENGINE_AGENT_FRAME_MAX_DOWNSAMPLE 64u

enum {
    ENGINE_AGENT_FRAME_CHANNEL_COLOR = 1u << 0,
    ENGINE_AGENT_FRAME_CHANNEL_DEPTH = 1u << 1,
    ENGINE_AGENT_FRAME_CHANNEL_OBJECT_ID = 1u << 2,
    ENGINE_AGENT_FRAME_CHANNEL_NORMAL = 1u << 3,
    ENGINE_AGENT_FRAME_CHANNEL_VELOCITY = 1u << 4,
    ENGINE_AGENT_FRAME_CHANNEL_ALL = (1u << 5) - 1u
};

typedef void* EngineAgentFrameObserverHandle;

typedef struct EngineAgentFrameSurface {
    uint64_t data;
    uint32_t width;
    uint32_t height;
    uint64_t row_pitch_bytes; /* 0 = tightly packed width * elementBytes */
} EngineAgentFrameSurface;

typedef struct EngineAgentFrameSource {
    uint64_t frame_id;
    uint32_t width;
    uint32_t height;
    EngineAgentFrameSurface color;
    EngineAgentFrameSurface depth;
    EngineAgentFrameSurface object_id;
    EngineAgentFrameSurface normal;
    EngineAgentFrameSurface velocity;
} EngineAgentFrameSource;

typedef struct EngineAgentFrameChannelView {
    uint32_t channel;
    uint32_t element_bytes;
    uint64_t data;
    uint32_t width;
    uint32_t height;
    uint64_t row_stride_bytes;
    uint64_t pixel_stride_bytes;
    uint32_t valid;
    uint32_t reserved;
} EngineAgentFrameChannelView;

typedef struct EngineAgentFrameObservation {
    uint32_t struct_size;
    uint32_t requested_mask;
    uint32_t full_width;
    uint32_t full_height;
    uint32_t roi_x;
    uint32_t roi_y;
    uint32_t roi_width;
    uint32_t roi_height;
    uint32_t downsample;
    uint32_t complete;
    uint64_t frame_id;
    EngineAgentFrameChannelView channels[5];
} EngineAgentFrameObservation;

ENGINE_AGENT_API EngineAgentFrameObserverHandle
EngineAgent_CreateFrameObserver(void);
ENGINE_AGENT_API void EngineAgent_DestroyFrameObserver(
    EngineAgentFrameObserverHandle observer);

/** 观测一帧；失败关闭且不修改 out_observation。 */
ENGINE_AGENT_API int32_t EngineAgent_FrameObserverObserve(
    EngineAgentFrameObserverHandle observer,
    const EngineAgentFrameSource* source, uint32_t requested_mask,
    uint32_t roi_x, uint32_t roi_y, uint32_t roi_width,
    uint32_t roi_height, uint32_t downsample,
    EngineAgentFrameObservation* out_observation);

ENGINE_AGENT_API int32_t EngineAgent_GetFrameObserverCount(
    EngineAgentFrameObserverHandle observer, uint64_t* out_count);
ENGINE_AGENT_API int32_t EngineAgent_ResetFrameObserver(
    EngineAgentFrameObserverHandle observer);

/* ── 领域适配器核心 C ABI（AI-6.3b / ABI v1.11）──────────────────
 * 覆盖 UV / 材质图 / 动画 / 绑定 / 雕刻 / 程序化网格适配器核心流程。
 * 句柄为不透明指针，live-set + magic 校验拒绝空/悬空/类型错配句柄。
 */
#define ENGINE_AGENT_DOMAIN_MAX_VERTICES 100000u
#define ENGINE_AGENT_MATERIAL_ISSUE_CODE_CAP 64u
#define ENGINE_AGENT_MATERIAL_ISSUE_MESSAGE_CAP 256u

enum {
    ENGINE_AGENT_UV_PROJECTION_BOX = 0,
    ENGINE_AGENT_UV_PROJECTION_PLANAR_X = 1,
    ENGINE_AGENT_UV_PROJECTION_PLANAR_Y = 2,
    ENGINE_AGENT_UV_PROJECTION_PLANAR_Z = 3,
    ENGINE_AGENT_UV_PROJECTION_CYLINDRICAL_X = 4,
    ENGINE_AGENT_UV_PROJECTION_CYLINDRICAL_Y = 5,
    ENGINE_AGENT_UV_PROJECTION_CYLINDRICAL_Z = 6,
    ENGINE_AGENT_UV_PROJECTION_SPHERICAL_X = 7,
    ENGINE_AGENT_UV_PROJECTION_SPHERICAL_Y = 8,
    ENGINE_AGENT_UV_PROJECTION_SPHERICAL_Z = 9
};

enum {
    ENGINE_AGENT_ANIMATION_PROPERTY_FLOAT = 0,
    ENGINE_AGENT_ANIMATION_PROPERTY_VEC2 = 1,
    ENGINE_AGENT_ANIMATION_PROPERTY_VEC3 = 2,
    ENGINE_AGENT_ANIMATION_PROPERTY_VEC4 = 3
};

enum {
    ENGINE_AGENT_SCULPT_BRUSH_DRAW = 0,
    ENGINE_AGENT_SCULPT_BRUSH_INFLATE = 1,
    ENGINE_AGENT_SCULPT_BRUSH_SMOOTH = 2,
    ENGINE_AGENT_SCULPT_BRUSH_PINCH = 3,
    ENGINE_AGENT_SCULPT_BRUSH_FLATTEN = 4,
    ENGINE_AGENT_SCULPT_BRUSH_GRAB = 5,
    ENGINE_AGENT_SCULPT_BRUSH_CLAY = 6,
    ENGINE_AGENT_SCULPT_BRUSH_SCRAPE = 7,
    ENGINE_AGENT_SCULPT_BRUSH_MASK = 8,
    ENGINE_AGENT_SCULPT_BRUSH_CREASE = 9
};

enum {
    ENGINE_AGENT_MESH_PRIMITIVE_CUBE = 0,
    ENGINE_AGENT_MESH_PRIMITIVE_SPHERE = 1,
    ENGINE_AGENT_MESH_PRIMITIVE_PLANE = 2,
    ENGINE_AGENT_MESH_PRIMITIVE_CYLINDER = 3
};

typedef struct EngineAgentUvMetrics {
    uint32_t degenerate_faces;
    uint32_t overlapping_faces;
    float max_area_distortion;
    float max_angle_distortion_degrees;
    float max_overlap_fraction;
} EngineAgentUvMetrics;

typedef struct EngineAgentMaterialIssue {
    uint32_t severity;
    uint32_t node_id;
    uint32_t link_id;
    uint32_t reserved;
    char code[ENGINE_AGENT_MATERIAL_ISSUE_CODE_CAP];
    char message[ENGINE_AGENT_MATERIAL_ISSUE_MESSAGE_CAP];
} EngineAgentMaterialIssue;

typedef struct EngineAgentAnimationPose {
    EngineAgentVec3 position;
    EngineAgentVec3 rotation;
    EngineAgentVec3 scale;
    uint32_t has_position;
    uint32_t has_rotation;
    uint32_t has_scale;
    uint32_t reserved;
} EngineAgentAnimationPose;

typedef struct EngineAgentSculptBrush {
    int32_t type;
    float radius;
    float strength;
    float falloff;
    uint32_t mirror_mask;
    EngineAgentVec3 center;
    EngineAgentVec3 grab_delta;
    EngineAgentVec3 flatten_normal;
} EngineAgentSculptBrush;

typedef struct EngineAgentSculptVertex {
    EngineAgentVec3 position;
    EngineAgentVec3 normal;
    float mask;
    uint32_t locked;
} EngineAgentSculptVertex;

typedef struct EngineAgentDomainMeshStats {
    uint32_t struct_size;
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint32_t reserved;
    float surface_area;
    float signed_volume;
    EngineAgentVec3 bounds_min;
    EngineAgentVec3 bounds_max;
    uint32_t is_closed_manifold;
    uint32_t reserved2;
} EngineAgentDomainMeshStats;

typedef void* EngineAgentUvHandle;
typedef void* EngineAgentMaterialGraphHandle;
typedef void* EngineAgentAnimationHandle;
typedef void* EngineAgentRigHandle;
typedef void* EngineAgentSculptHandle;
typedef void* EngineAgentDomainMeshHandle;

ENGINE_AGENT_API EngineAgentUvHandle EngineAgent_UvCreate(
    const EngineAgentVec3* positions, uint32_t vertex_count,
    const uint32_t* indices, uint32_t index_count, const float* uvs);
ENGINE_AGENT_API void EngineAgent_UvDestroy(EngineAgentUvHandle handle);
ENGINE_AGENT_API int32_t EngineAgent_UvAnalyze(
    EngineAgentUvHandle handle, EngineAgentUvMetrics* out);
ENGINE_AGENT_API int32_t EngineAgent_UvRepair(
    EngineAgentUvHandle handle, int32_t projection, float padding,
    float max_area_distortion, float max_angle_distortion_degrees,
    float max_overlap_fraction, EngineAgentUvMetrics* out_metrics);
ENGINE_AGENT_API int32_t EngineAgent_UvGetUvs(
    EngineAgentUvHandle handle, float* out_uvs, uint32_t capacity_vertices,
    uint32_t* out_count);

ENGINE_AGENT_API EngineAgentMaterialGraphHandle
EngineAgent_MaterialGraphCreate(void);
ENGINE_AGENT_API void EngineAgent_MaterialGraphDestroy(
    EngineAgentMaterialGraphHandle handle);
ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphAddNode(
    EngineAgentMaterialGraphHandle handle, const char* kind,
    const char* name, float x, float y, uint32_t* out_node_id);
ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphAddLink(
    EngineAgentMaterialGraphHandle handle, uint32_t from_node,
    uint32_t from_output, uint32_t to_node, uint32_t to_input,
    uint32_t* out_link_id);
ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphSetNodeValues(
    EngineAgentMaterialGraphHandle handle, uint32_t node_id,
    const float values[4]);
ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphSetTexturePath(
    EngineAgentMaterialGraphHandle handle, uint32_t node_id,
    const char* path);
ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphCompile(
    EngineAgentMaterialGraphHandle handle, int32_t* out_compiled,
    char* out_glsl, int32_t glsl_cap, EngineAgentMaterialIssue* out_issues,
    uint32_t issue_capacity, uint32_t* out_issue_count);
ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphAutoRepairCompile(
    EngineAgentMaterialGraphHandle handle, int32_t max_iterations,
    int32_t* out_compiled, char* out_glsl, int32_t glsl_cap,
    EngineAgentMaterialIssue* out_issues, uint32_t issue_capacity,
    uint32_t* out_issue_count);

ENGINE_AGENT_API EngineAgentAnimationHandle
EngineAgent_AnimationCreate(void);
ENGINE_AGENT_API void EngineAgent_AnimationDestroy(
    EngineAgentAnimationHandle handle);
ENGINE_AGENT_API int32_t EngineAgent_AnimationAddTrack(
    EngineAgentAnimationHandle handle, const char* name,
    int32_t property_type, const char* target_path, const char* property,
    uint32_t* out_track_id);
ENGINE_AGENT_API int32_t EngineAgent_AnimationAddKeyframe(
    EngineAgentAnimationHandle handle, uint32_t track_id, float time,
    const float values[4], uint32_t* out_keyframe_id);
ENGINE_AGENT_API int32_t EngineAgent_AnimationSamplePose(
    EngineAgentAnimationHandle handle, const char* target_path, float time,
    EngineAgentAnimationPose* out_pose);
ENGINE_AGENT_API int32_t EngineAgent_AnimationRetime(
    EngineAgentAnimationHandle handle, float scale, float offset);

ENGINE_AGENT_API EngineAgentRigHandle EngineAgent_RigCreate(void);
ENGINE_AGENT_API void EngineAgent_RigDestroy(EngineAgentRigHandle handle);
ENGINE_AGENT_API int32_t EngineAgent_RigAddBone(
    EngineAgentRigHandle handle, const char* name, uint32_t parent_bone_id,
    const EngineAgentVec3* translation, const EngineAgentVec3* rotation,
    const EngineAgentVec3* scale, uint32_t* out_bone_id);
ENGINE_AGENT_API int32_t EngineAgent_RigSetVertexPositions(
    EngineAgentRigHandle handle, const EngineAgentVec3* positions,
    uint32_t count);
ENGINE_AGENT_API int32_t EngineAgent_RigAutoBind(
    EngineAgentRigHandle handle, uint32_t max_influences);
ENGINE_AGENT_API int32_t EngineAgent_RigSetBoneLocalPose(
    EngineAgentRigHandle handle, uint32_t bone_id,
    const EngineAgentVec3* translation, const EngineAgentVec3* rotation,
    const EngineAgentVec3* scale);
ENGINE_AGENT_API int32_t EngineAgent_RigResetPoseToBind(
    EngineAgentRigHandle handle);
ENGINE_AGENT_API int32_t EngineAgent_RigDeformVertices(
    EngineAgentRigHandle handle, EngineAgentVec3* out_positions,
    uint32_t capacity, uint32_t* out_count);

ENGINE_AGENT_API EngineAgentSculptHandle EngineAgent_SculptCreateFromMesh(
    const EngineAgentVec3* positions, const EngineAgentVec3* normals,
    uint32_t vertex_count, const uint32_t* indices, uint32_t index_count,
    const char* name);
ENGINE_AGENT_API void EngineAgent_SculptDestroy(
    EngineAgentSculptHandle handle);
ENGINE_AGENT_API int32_t EngineAgent_SculptApplyBrush(
    EngineAgentSculptHandle handle, const EngineAgentSculptBrush* brush);
ENGINE_AGENT_API int32_t EngineAgent_SculptSubdivide(
    EngineAgentSculptHandle handle, int32_t iterations);
ENGINE_AGENT_API int32_t EngineAgent_SculptSymmetrize(
    EngineAgentSculptHandle handle, int32_t axis, int32_t keep_positive,
    float epsilon);
ENGINE_AGENT_API int32_t EngineAgent_SculptSetLocked(
    EngineAgentSculptHandle handle, const uint32_t* indices, uint32_t count,
    int32_t locked);
ENGINE_AGENT_API int32_t EngineAgent_SculptPaintMask(
    EngineAgentSculptHandle handle, const EngineAgentVec3* center,
    float radius, float value);
ENGINE_AGENT_API int32_t EngineAgent_SculptGetCounts(
    EngineAgentSculptHandle handle, uint32_t* out_vertices,
    uint32_t* out_triangles);
ENGINE_AGENT_API int32_t EngineAgent_SculptExportVertices(
    EngineAgentSculptHandle handle, EngineAgentSculptVertex* out_vertices,
    uint32_t capacity, uint32_t* out_count);
ENGINE_AGENT_API int32_t EngineAgent_SculptExportIndices(
    EngineAgentSculptHandle handle, uint32_t* out_indices,
    uint32_t capacity, uint32_t* out_count);

ENGINE_AGENT_API EngineAgentDomainMeshHandle EngineAgent_MeshCreate(void);
ENGINE_AGENT_API void EngineAgent_MeshDestroy(
    EngineAgentDomainMeshHandle handle);
ENGINE_AGENT_API int32_t EngineAgent_MeshCreatePrimitive(
    EngineAgentDomainMeshHandle handle, int32_t primitive, float a, float b,
    int32_t segments);
ENGINE_AGENT_API int32_t EngineAgent_MeshAnalyze(
    EngineAgentDomainMeshHandle handle, EngineAgentDomainMeshStats* out);
ENGINE_AGENT_API int32_t EngineAgent_MeshCenterToOrigin(
    EngineAgentDomainMeshHandle handle, EngineAgentVec3* out_center);
ENGINE_AGENT_API int32_t EngineAgent_MeshBakeTransform(
    EngineAgentDomainMeshHandle handle, const float matrix[16]);
ENGINE_AGENT_API int32_t EngineAgent_MeshSubdivideFaces(
    EngineAgentDomainMeshHandle handle, const uint32_t* faces,
    uint32_t count);
ENGINE_AGENT_API int32_t EngineAgent_MeshSymmetrize(
    EngineAgentDomainMeshHandle handle, int32_t axis, int32_t keep_positive,
    float epsilon);
ENGINE_AGENT_API int32_t EngineAgent_MeshGetCounts(
    EngineAgentDomainMeshHandle handle, uint32_t* out_vertices,
    uint32_t* out_triangles);
ENGINE_AGENT_API int32_t EngineAgent_MeshExportPositions(
    EngineAgentDomainMeshHandle handle, EngineAgentVec3* out_positions,
    uint32_t capacity, uint32_t* out_count);
ENGINE_AGENT_API int32_t EngineAgent_MeshExportIndices(
    EngineAgentDomainMeshHandle handle, uint32_t* out_indices,
    uint32_t capacity, uint32_t* out_count);
