#include <gtest/gtest.h>

#include "engine_agent/AgentHandles.h"
#include "engine_agent/AgentPolicy.h"
#include "engine_agent/capi.h"

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <type_traits>

extern "C" {
int engine_agent_c_abi_error_info_size(void);
int engine_agent_c_abi_create_desc_size(void);
int engine_agent_c_abi_entity_handle_size(void);
int engine_agent_c_abi_call_version(void);
}

namespace {

using namespace engine_agent;

static_assert(std::is_standard_layout_v<EngineAgentCreateDesc>);
static_assert(std::is_standard_layout_v<EngineAgentErrorInfo>);
static_assert(std::is_standard_layout_v<EngineAgentAuditEntry>);
static_assert(std::is_standard_layout_v<EngineAgentBudgetInfo>);
static_assert(std::is_trivially_copyable_v<EngineAgentCreateDesc>);
static_assert(std::is_trivially_copyable_v<EngineAgentErrorInfo>);
static_assert(std::is_trivially_copyable_v<EngineAgentAuditEntry>);
static_assert(std::is_trivially_copyable_v<EngineAgentBudgetInfo>);
static_assert(sizeof(EngineAgentBudgetInfo) == 28, "frozen ABI layout");
static_assert(offsetof(EngineAgentBudgetInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentBudgetInfo, transaction_active) == 4);
static_assert(offsetof(EngineAgentBudgetInfo, modified_entities) == 8);
static_assert(offsetof(EngineAgentBudgetInfo, max_entities_per_transaction) == 12);
static_assert(offsetof(EngineAgentBudgetInfo, last_step_milliseconds) == 16);
static_assert(offsetof(EngineAgentBudgetInfo, max_step_milliseconds) == 20);
static_assert(offsetof(EngineAgentBudgetInfo, step_violations) == 24);

static_assert(sizeof(EngineAgentEntityHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentAssetHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentNodeHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentBoneHandle) == 8, "typed handle is 64-bit");
static_assert(sizeof(EngineAgentTrackHandle) == 8, "typed handle is 64-bit");

static_assert(sizeof(EngineAgentCreateDesc) == 80, "frozen ABI layout");
static_assert(offsetof(EngineAgentCreateDesc, struct_size) == 0);
static_assert(offsetof(EngineAgentCreateDesc, permission_mask) == 4);
static_assert(offsetof(EngineAgentCreateDesc, max_entities_per_transaction) == 8);
static_assert(offsetof(EngineAgentCreateDesc, max_step_milliseconds) == 12);
static_assert(offsetof(EngineAgentCreateDesc, actor_tag) == 16);

static_assert(sizeof(EngineAgentErrorInfo) == 336, "frozen ABI layout");
static_assert(offsetof(EngineAgentErrorInfo, struct_size) == 0);
static_assert(offsetof(EngineAgentErrorInfo, status) == 4);
static_assert(offsetof(EngineAgentErrorInfo, audit_sequence) == 8);
static_assert(offsetof(EngineAgentErrorInfo, actor_tag) == 16);
static_assert(offsetof(EngineAgentErrorInfo, message) == 80);

static_assert(sizeof(EngineAgentAuditEntry) == 144, "frozen ABI layout");
static_assert(offsetof(EngineAgentAuditEntry, sequence) == 0);
static_assert(offsetof(EngineAgentAuditEntry, status) == 8);
static_assert(offsetof(EngineAgentAuditEntry, permission_mask) == 12);
static_assert(offsetof(EngineAgentAuditEntry, actor_tag) == 16);
static_assert(offsetof(EngineAgentAuditEntry, action) == 80);

TEST(EngineAgentAbi, VersionLayoutAndCreateDescFailClosed) {
    EXPECT_EQ(EngineAgent_GetAbiVersion(), ENGINE_AGENT_ABI_VERSION);
    EXPECT_EQ(EngineAgent_GetAbiVersion(), (1 << 16) | 1);
    EXPECT_EQ(engine_agent_c_abi_error_info_size(), 336);
    EXPECT_EQ(engine_agent_c_abi_create_desc_size(), 80);
    EXPECT_EQ(engine_agent_c_abi_entity_handle_size(), 8);
    EXPECT_EQ(engine_agent_c_abi_call_version(), ENGINE_AGENT_ABI_VERSION);

    EXPECT_EQ(EngineAgent_InitCreateDesc(nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    EXPECT_EQ(desc.struct_size, sizeof(EngineAgentCreateDesc));
    EXPECT_EQ(desc.permission_mask,
              static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_READ_ONLY |
                                    ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
    EXPECT_EQ(desc.max_entities_per_transaction, 1024u);
    EXPECT_EQ(desc.max_step_milliseconds, 16u);
    EXPECT_STREQ(desc.actor_tag, "agent:default");

    // 创建描述失败关闭：空指针、错误 struct_size、未知权限位、零预算、
    // 无终止符/控制字符 ActorTag 均返回 NULL。
    EXPECT_EQ(EngineAgent_Create(nullptr), nullptr);
    EngineAgentCreateDesc bad = desc;
    bad.struct_size = sizeof(EngineAgentCreateDesc) - 1;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.permission_mask = 0x80000000u;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_entities_per_transaction = 0;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_entities_per_transaction = 1000001;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_step_milliseconds = 0;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.max_step_milliseconds = 60001;
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    std::memset(bad.actor_tag, 'A', sizeof(bad.actor_tag));
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);
    bad = desc;
    bad.actor_tag[0] = '\n';
    EXPECT_EQ(EngineAgent_Create(&bad), nullptr);

    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);
    char tag[ENGINE_AGENT_ACTOR_TAG_CAP]{};
    EXPECT_EQ(EngineAgent_GetActorTag(session, tag, sizeof(tag)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(tag, "agent:default");
    EXPECT_EQ(EngineAgent_GetActorTag(session, nullptr, 16),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_GetActorTag(session, tag, 0),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EngineAgent_Destroy(session);
}

TEST(EngineAgentHandles, EncodingAndRegistryFailClosed) {
    const uint64_t raw = EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY, 7, 42);
    const DecodedAgentHandle decoded = DecodeAgentHandle(raw);
    EXPECT_TRUE(decoded.valid);
    EXPECT_EQ(decoded.kind, ENGINE_AGENT_HANDLE_KIND_ENTITY);
    EXPECT_EQ(decoded.generation, 7u);
    EXPECT_EQ(decoded.index, 42u);

    AgentEntityHandle entity(raw);
    EXPECT_TRUE(entity.HasValidEncoding());
    EXPECT_EQ(entity.Value(), raw);
    EXPECT_TRUE(entity == AgentEntityHandle(raw));
    EXPECT_TRUE(entity != AgentEntityHandle());

    // 类型错配、零值、零代号、非法 kind 都不被强类型句柄接受。
    EXPECT_FALSE(AgentAssetHandle(raw).HasValidEncoding());
    EXPECT_FALSE(AgentEntityHandle().HasValidEncoding());
    EXPECT_FALSE(AgentEntityHandle(0).HasValidEncoding());
    EXPECT_FALSE(AgentEntityHandle(EncodeAgentHandle(
                     ENGINE_AGENT_HANDLE_KIND_ENTITY, 0, 1))
                     .HasValidEncoding());
    EXPECT_FALSE(DecodeAgentHandle(EncodeAgentHandle(0, 1, 0)).valid);
    EXPECT_FALSE(DecodeAgentHandle(EncodeAgentHandle(6, 1, 0)).valid);
    EXPECT_TRUE(DecodeAgentHandle(EncodeAgentHandle(
                    ENGINE_AGENT_HANDLE_KIND_TRACK, 1, 0))
                    .valid);

    AgentHandleRegistry registry(ENGINE_AGENT_HANDLE_KIND_ENTITY, 2);
    uint64_t first = 0;
    ASSERT_TRUE(registry.Create(first));
    EXPECT_TRUE(registry.Validate(first));
    EXPECT_EQ(registry.LiveCount(), 1u);
    EXPECT_FALSE(registry.Validate(0));
    EXPECT_FALSE(registry.Validate(
        EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ASSET, 1, 0)));

    uint64_t second = 0;
    ASSERT_TRUE(registry.Create(second));
    EXPECT_NE(first, second);
    uint64_t overflow = 0;
    EXPECT_FALSE(registry.Create(overflow));
    EXPECT_EQ(overflow, 0u);
    EXPECT_EQ(registry.LiveCount(), 2u);

    // 回收后复用槽位，代号递增；旧句柄失效、重复释放失败关闭。
    ASSERT_TRUE(registry.Release(first));
    EXPECT_FALSE(registry.Validate(first));
    EXPECT_FALSE(registry.Release(first));
    EXPECT_EQ(registry.LiveCount(), 1u);
    uint64_t reused = 0;
    ASSERT_TRUE(registry.Create(reused));
    const DecodedAgentHandle d1 = DecodeAgentHandle(first);
    const DecodedAgentHandle d2 = DecodeAgentHandle(reused);
    EXPECT_EQ(d1.index, d2.index);
    EXPECT_NE(d1.generation, d2.generation);
    EXPECT_TRUE(registry.Validate(reused));
    EXPECT_FALSE(registry.Validate(first));
    EXPECT_FALSE(registry.Release(
        EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY,
                          d2.generation, 99)));
    ASSERT_TRUE(registry.Release(second));
    ASSERT_TRUE(registry.Release(reused));
    EXPECT_EQ(registry.LiveCount(), 0u);
}

TEST(EngineAgentCapi, SessionEntitiesAuditAndErrorInfo) {
    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    std::memset(desc.actor_tag, 0, sizeof(desc.actor_tag));
    std::strcpy(desc.actor_tag, "agent:tester");
    desc.permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY |
                           ENGINE_AGENT_PERMISSION_SCENE_AUTHORING;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    char tag[ENGINE_AGENT_ACTOR_TAG_CAP]{};
    ASSERT_EQ(EngineAgent_GetActorTag(session, tag, sizeof(tag)),
              ENGINE_AGENT_OK);
    EXPECT_STREQ(tag, "agent:tester");

    EXPECT_EQ(EngineAgent_GetEntityCount(session), 0);
    const EngineAgentEntityHandle autoNamed =
        EngineAgent_CreateEntity(session, nullptr);
    EXPECT_NE(autoNamed.value, 0u);
    const EngineAgentEntityHandle emptyNamed =
        EngineAgent_CreateEntity(session, "");
    EXPECT_NE(emptyNamed.value, 0u);
    const EngineAgentEntityHandle named =
        EngineAgent_CreateEntity(session, "Hero");
    EXPECT_NE(named.value, 0u);
    EXPECT_NE(named.value, autoNamed.value);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 3);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, named), 1);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, EngineAgentEntityHandle{0}), 0);

    // 名称超长拒绝但不影响已有实体。
    char longName[300];
    std::memset(longName, 'x', sizeof(longName) - 1);
    longName[sizeof(longName) - 1] = '\0';
    EXPECT_EQ(EngineAgent_CreateEntity(session, longName).value, 0u);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 3);

    // 销毁、重复销毁与过期句柄。
    EXPECT_EQ(EngineAgent_DestroyEntity(session, named), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, named), 0);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 2);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, named),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    const EngineAgentEntityHandle reused =
        EngineAgent_CreateEntity(session, "Hero2");
    ASSERT_NE(reused.value, 0u);
    EXPECT_EQ(EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY, 1, 0),
              EncodeAgentHandle(ENGINE_AGENT_HANDLE_KIND_ENTITY, 1, 0));
    // 复用槽位后旧句柄仍然失效（代号递增）。
    EXPECT_NE(DecodeAgentHandle(reused.value).generation,
              DecodeAgentHandle(named.value).generation);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, named), 0);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, reused), 1);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), 3);

    // 审计：每个变更入口记录 ActorTag / 权限 / 状态 / 递增序号。
    const int32_t auditCount = EngineAgent_GetAuditCount(session);
    ASSERT_GT(auditCount, 0);
    uint64_t lastSequence = 0;
    uint64_t lastFailureSequence = 0;
    bool sawFailedDestroy = false;
    for (int32_t i = 0; i < auditCount; ++i) {
        EngineAgentAuditEntry entry{};
        ASSERT_EQ(EngineAgent_GetAuditEntry(session, i, &entry),
                  ENGINE_AGENT_OK);
        EXPECT_STREQ(entry.actor_tag, "agent:tester");
        EXPECT_EQ(entry.permission_mask,
                  static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_READ_ONLY |
                                        ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
        EXPECT_GT(entry.sequence, lastSequence);
        lastSequence = entry.sequence;
        if (entry.status != ENGINE_AGENT_OK)
            lastFailureSequence = entry.sequence;
        if (std::string(entry.action) == "destroy_entity" &&
            entry.status == ENGINE_AGENT_ERR_INVALID_HANDLE) {
            sawFailedDestroy = true;
        }
    }
    EXPECT_TRUE(sawFailedDestroy);
    EXPECT_GT(lastFailureSequence, 0u);
    EngineAgentAuditEntry outOfRange{};
    EXPECT_EQ(EngineAgent_GetAuditEntry(session, -1, &outOfRange),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetAuditEntry(session, auditCount, &outOfRange),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_GetAuditEntry(session, 0, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    EngineAgentErrorInfo error{};
    EXPECT_EQ(EngineAgent_GetLastError(session, &error), ENGINE_AGENT_OK);
    EXPECT_EQ(error.struct_size, sizeof(EngineAgentErrorInfo));
    EXPECT_EQ(error.status, ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_STREQ(error.actor_tag, "agent:tester");
    EXPECT_EQ(error.audit_sequence, lastFailureSequence);

    // 销毁会话后所有句柄入口失败关闭，不崩溃。
    EngineAgent_Destroy(session);
    EngineAgent_Destroy(session);
    EngineAgent_Destroy(nullptr);
    EXPECT_EQ(EngineAgent_GetEntityCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetActorTag(session, tag, sizeof(tag)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, reused),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_CreateEntity(session, "x").value, 0u);
    EXPECT_EQ(EngineAgent_GetAuditCount(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(session, &error),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(nullptr, &error),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetLastError(nullptr, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
}

TEST(EngineAgentPolicy, PermissionBudgetAndPreemptionFailClosed) {
    EXPECT_TRUE(ValidateAgentPermissionMask(0));
    EXPECT_TRUE(ValidateAgentPermissionMask(ENGINE_AGENT_PERMISSION_ALL));
    EXPECT_FALSE(ValidateAgentPermissionMask(1u << 6));
    EXPECT_FALSE(ValidateAgentPermissionMask(0x80000000u));

    EXPECT_TRUE(HasAgentPermission(ENGINE_AGENT_PERMISSION_READ_ONLY,
                                   ENGINE_AGENT_PERMISSION_READ_ONLY));
    EXPECT_FALSE(HasAgentPermission(ENGINE_AGENT_PERMISSION_READ_ONLY,
                                    ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
    EXPECT_TRUE(HasAgentPermission(
        ENGINE_AGENT_PERMISSION_READ_ONLY |
            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING,
        ENGINE_AGENT_PERMISSION_SCENE_AUTHORING));
    EXPECT_FALSE(HasAgentPermission(0x80000000u, 0));

    AgentActionBudget budget;
    EXPECT_EQ(budget.MaxEntitiesPerTransaction(), 1024u);
    EXPECT_EQ(budget.MaxStepMilliseconds(), 16u);
    EXPECT_FALSE(budget.Configure(0, 16));
    EXPECT_FALSE(budget.Configure(10, 0));
    EXPECT_FALSE(budget.Configure(1000001, 16));
    EXPECT_FALSE(budget.Configure(10, 60001));
    ASSERT_TRUE(budget.Configure(10, 5));
    EXPECT_FALSE(budget.IsTransactionActive());
    uint32_t modified = 0;
    EXPECT_FALSE(budget.CommitTransaction(modified));
    EXPECT_FALSE(budget.CancelTransaction());
    EXPECT_FALSE(budget.RecordModifiedEntities(1));
    EXPECT_TRUE(budget.BeginTransaction());
    EXPECT_FALSE(budget.BeginTransaction());
    EXPECT_TRUE(budget.IsTransactionActive());
    EXPECT_TRUE(budget.CanModifyEntities(10));
    EXPECT_TRUE(budget.RecordModifiedEntities(4));
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 4u);
    EXPECT_TRUE(budget.CanModifyEntities(6));
    EXPECT_FALSE(budget.CanModifyEntities(7));
    EXPECT_FALSE(budget.RecordModifiedEntities(7));
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 4u);
    EXPECT_TRUE(budget.RecordModifiedEntities(0));
    EXPECT_TRUE(budget.RecordModifiedEntities(6));
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 10u);
    EXPECT_FALSE(budget.RecordModifiedEntities(1));
    EXPECT_TRUE(budget.CommitTransaction(modified));
    EXPECT_EQ(modified, 10u);
    EXPECT_FALSE(budget.IsTransactionActive());
    EXPECT_EQ(budget.ModifiedEntitiesInTransaction(), 0u);
    EXPECT_FALSE(budget.CommitTransaction(modified));
    EXPECT_TRUE(budget.BeginTransaction());
    EXPECT_TRUE(budget.CancelTransaction());
    EXPECT_FALSE(budget.IsTransactionActive());

    EXPECT_TRUE(budget.RecordStepMilliseconds(5));
    EXPECT_EQ(budget.LastStepMilliseconds(), 5u);
    EXPECT_FALSE(budget.RecordStepMilliseconds(6));
    EXPECT_EQ(budget.LastStepMilliseconds(), 6u);
    EXPECT_EQ(budget.StepViolationCount(), 1u);
    EXPECT_TRUE(budget.RecordStepMilliseconds(0));
    EXPECT_EQ(budget.StepViolationCount(), 1u);

    AgentPreemptionGate gate;
    EXPECT_FALSE(gate.IsPreempted());
    EXPECT_TRUE(gate.RequestPreempt());
    EXPECT_TRUE(gate.IsPreempted());
    EXPECT_FALSE(gate.RequestPreempt());
    EXPECT_TRUE(gate.Clear());
    EXPECT_FALSE(gate.IsPreempted());
    EXPECT_FALSE(gate.Clear());
}

TEST(EngineAgentCapi, PermissionsPathBudgetAndPreemption) {
    namespace fs = std::filesystem;
    const fs::path root =
        fs::temp_directory_path() / "engine_agent_policy_root_tests";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "assets", ec);
    const std::string rootPath = root.string();

    EngineAgentCreateDesc desc{};
    ASSERT_EQ(EngineAgent_InitCreateDesc(&desc), ENGINE_AGENT_OK);
    desc.permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY;
    EngineAgentSessionHandle readOnly = EngineAgent_Create(&desc);
    ASSERT_NE(readOnly, nullptr);
    uint32_t mask = 0;
    ASSERT_EQ(EngineAgent_GetPermissionMask(readOnly, &mask), ENGINE_AGENT_OK);
    EXPECT_EQ(mask, static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_READ_ONLY));
    EXPECT_EQ(EngineAgent_GetPermissionMask(readOnly, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_CheckPermission(
                  readOnly, ENGINE_AGENT_PERMISSION_READ_ONLY),
              ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_CheckPermission(
                  readOnly, ENGINE_AGENT_PERMISSION_SCENE_AUTHORING),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_CheckPermission(readOnly, 0x80000000u),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_CreateEntity(readOnly, "Nope").value, 0u);
    EXPECT_EQ(EngineAgent_GetEntityCount(readOnly), 0);
    EXPECT_EQ(EngineAgent_SetProjectRoot(readOnly, rootPath.c_str()),
              ENGINE_AGENT_OK);
    char pathOut[1024]{};
    EXPECT_EQ(EngineAgent_ValidatePath(readOnly, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_BeginTransaction(readOnly),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EXPECT_EQ(EngineAgent_RecordStepTime(readOnly, 1),
              ENGINE_AGENT_ERR_PERMISSION_DENIED);
    EngineAgent_Destroy(readOnly);

    desc.permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY |
                           ENGINE_AGENT_PERMISSION_SCENE_AUTHORING |
                           ENGINE_AGENT_PERMISSION_FILE_IO |
                           ENGINE_AGENT_PERMISSION_RUNTIME_PLAY;
    desc.max_entities_per_transaction = 3;
    desc.max_step_milliseconds = 10;
    EngineAgentSessionHandle session = EngineAgent_Create(&desc);
    ASSERT_NE(session, nullptr);

    // 路径沙箱：显式项目根 + 根内相对/绝对路径，越界失败关闭。
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, ""),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    const std::string missingRoot =
        (fs::temp_directory_path() / "engine_agent_missing_root_xyz").string();
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, missingRoot.c_str()),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    ASSERT_EQ(EngineAgent_SetProjectRoot(session, rootPath.c_str()),
              ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_OK);
    EXPECT_TRUE(fs::path(pathOut).is_absolute());
    EXPECT_EQ(EngineAgent_ValidatePath(session, "../escape.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    const std::string outside =
        (fs::temp_directory_path() / "engine_agent_outside.txt").string();
    EXPECT_EQ(EngineAgent_ValidatePath(session, outside.c_str(), pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "", pathOut, sizeof(pathOut)),
              ENGINE_AGENT_ERR_PATH_REJECTED);
    EXPECT_EQ(EngineAgent_ValidatePath(session, nullptr, pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut, 4),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", nullptr,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);

    // 事务预算：实体修改上限 3、步进耗时上限 10ms。
    EngineAgentBudgetInfo info{};
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.struct_size, sizeof(EngineAgentBudgetInfo));
    EXPECT_EQ(info.transaction_active, 0);
    EXPECT_EQ(info.modified_entities, 0u);
    EXPECT_EQ(info.max_entities_per_transaction, 3u);
    EXPECT_EQ(info.max_step_milliseconds, 10u);
    EXPECT_EQ(EngineAgent_GetBudgetInfo(session, nullptr),
              ENGINE_AGENT_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(EngineAgent_CommitTransaction(session),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_CancelTransaction(session),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_RecordEntityModifications(session, 1),
              ENGINE_AGENT_ERR_NOT_FOUND);
    EXPECT_EQ(EngineAgent_RecordStepTime(session, 10), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_RecordStepTime(session, 11),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.last_step_milliseconds, 11u);
    EXPECT_EQ(info.step_violations, 1u);

    ASSERT_EQ(EngineAgent_BeginTransaction(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_BeginTransaction(session),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.transaction_active, 1);
    EXPECT_EQ(EngineAgent_RecordEntityModifications(session, 2),
              ENGINE_AGENT_OK);
    const EngineAgentEntityHandle txEntity =
        EngineAgent_CreateEntity(session, "TxEntity");
    ASSERT_NE(txEntity.value, 0u);  // 第三次修改占满预算
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.modified_entities, 3u);
    EXPECT_EQ(EngineAgent_CreateEntity(session, "OverBudget").value, 0u);
    EXPECT_EQ(EngineAgent_RecordEntityModifications(session, 1),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, txEntity),
              ENGINE_AGENT_ERR_BUDGET_EXCEEDED);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, txEntity), 1);
    EXPECT_EQ(EngineAgent_CommitTransaction(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.transaction_active, 0);
    EXPECT_EQ(info.modified_entities, 0u);
    EXPECT_EQ(EngineAgent_CommitTransaction(session),
              ENGINE_AGENT_ERR_NOT_FOUND);

    ASSERT_EQ(EngineAgent_BeginTransaction(session), ENGINE_AGENT_OK);
    const EngineAgentEntityHandle canceled =
        EngineAgent_CreateEntity(session, "CanceledBudget");
    ASSERT_NE(canceled.value, 0u);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.modified_entities, 1u);
    EXPECT_EQ(EngineAgent_CancelTransaction(session), ENGINE_AGENT_OK);
    ASSERT_EQ(EngineAgent_GetBudgetInfo(session, &info), ENGINE_AGENT_OK);
    EXPECT_EQ(info.transaction_active, 0);
    EXPECT_EQ(info.modified_entities, 0u);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, canceled), 1);

    // 人类优先抢占：抢占期间全部变更入口返回 PREEMPTED 且不改状态。
    const int32_t countBefore = EngineAgent_GetEntityCount(session);
    ASSERT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsPreempted(session), 1);
    EXPECT_EQ(EngineAgent_CreateEntity(session, "Preempted").value, 0u);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, txEntity),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_BeginTransaction(session),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_RecordStepTime(session, 1),
              ENGINE_AGENT_ERR_PREEMPTED);
    EXPECT_EQ(EngineAgent_GetEntityCount(session), countBefore);
    EXPECT_EQ(EngineAgent_IsEntityHandleValid(session, txEntity), 1);
    EXPECT_EQ(EngineAgent_NotifyHumanInput(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsPreempted(session), 1);
    EXPECT_EQ(EngineAgent_ClearPreemption(session), ENGINE_AGENT_OK);
    EXPECT_EQ(EngineAgent_IsPreempted(session), 0);
    EXPECT_EQ(EngineAgent_DestroyEntity(session, txEntity), ENGINE_AGENT_OK);

    EngineAgentErrorInfo error{};
    ASSERT_EQ(EngineAgent_GetLastError(session, &error), ENGINE_AGENT_OK);
    EXPECT_NE(error.status, ENGINE_AGENT_OK);

    EngineAgent_Destroy(session);
    EXPECT_EQ(EngineAgent_CheckPermission(
                  session, ENGINE_AGENT_PERMISSION_READ_ONLY),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_SetProjectRoot(session, rootPath.c_str()),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_BeginTransaction(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_NotifyHumanInput(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_IsPreempted(session),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_GetBudgetInfo(session, &info),
              ENGINE_AGENT_ERR_INVALID_HANDLE);
    EXPECT_EQ(EngineAgent_ValidatePath(session, "assets/a.txt", pathOut,
                                       sizeof(pathOut)),
              ENGINE_AGENT_ERR_INVALID_HANDLE);

    fs::remove_all(root, ec);
}

}  // namespace
