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
#define ENGINE_AGENT_ABI_VERSION_MINOR 0
#define ENGINE_AGENT_ABI_VERSION \
    ((ENGINE_AGENT_ABI_VERSION_MAJOR << 16) | ENGINE_AGENT_ABI_VERSION_MINOR)

#define ENGINE_AGENT_ACTOR_TAG_CAP 64
#define ENGINE_AGENT_ACTION_NAME_CAP 64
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
    ENGINE_AGENT_ERR_RUNTIME_EXCEPTION = -10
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
