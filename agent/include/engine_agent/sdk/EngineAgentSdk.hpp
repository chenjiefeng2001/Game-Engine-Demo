#pragma once

/**
 * @file EngineAgentSdk.hpp
 * @brief C++20 header-only SDK over the EngineAgent C ABI (AI-5 / 9.458).
 *
 * Pure header-only, standard-library-only wrapper:
 *   - Result<T>/Status explicit error handling with ABI error text
 *   - RAII Session (move-only) with full ABI method coverage
 *   - strong typed handles (Entity/Asset/Node/Bone/Track) wrapping POD handles
 *   - RAII BranchScope: fork on construct, rollback on scope exit unless
 *     Commit() succeeds, explicit Rollback() supported
 *   - std::span batch / buffer APIs with ABI count caps enforced early
 *
 * Compile with C++20. No link dependency beyond the EngineAgent C ABI.
 */

#include "engine_agent/capi.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine_agent::sdk {

inline constexpr uint32_t kMaxBatchItems = 100000u;
inline constexpr uint32_t kMaxPieInputEvents = 4096u;
inline constexpr uint32_t kMaxSpatialEntities =
    ENGINE_AGENT_SPATIAL_MAX_ENTITIES;
inline constexpr uint32_t kMaxSpatialPairEntities =
    ENGINE_AGENT_SPATIAL_MAX_PAIR_ENTITIES;
inline constexpr uint32_t kMaxHealthEntities =
    ENGINE_AGENT_HEALTH_MAX_ENTITIES;
inline constexpr uint32_t kMaxHealthShaderErrors =
    ENGINE_AGENT_HEALTH_MAX_SHADER_ERRORS;

inline const char* DefaultErrorText(int32_t code) noexcept {
    switch (code) {
        case ENGINE_AGENT_OK: return "ok";
        case ENGINE_AGENT_ERR_INVALID_ARGUMENT: return "invalid argument";
        case ENGINE_AGENT_ERR_INVALID_STRUCT_SIZE: return "invalid struct size";
        case ENGINE_AGENT_ERR_INVALID_HANDLE: return "invalid handle";
        case ENGINE_AGENT_ERR_NOT_FOUND: return "not found";
        case ENGINE_AGENT_ERR_PERMISSION_DENIED: return "permission denied";
        case ENGINE_AGENT_ERR_BUDGET_EXCEEDED: return "budget exceeded";
        case ENGINE_AGENT_ERR_PREEMPTED: return "preempted by human input";
        case ENGINE_AGENT_ERR_PATH_REJECTED: return "path rejected";
        case ENGINE_AGENT_ERR_NOT_SUPPORTED: return "not supported";
        case ENGINE_AGENT_ERR_RUNTIME_EXCEPTION: return "runtime exception";
        case ENGINE_AGENT_ERR_REPLAY_MISMATCH: return "replay mismatch";
        case ENGINE_AGENT_ERR_INVALID_STATE: return "invalid state";
        default: return "unknown error";
    }
}

class Status {
public:
    Status() = default;

    static Status Success() { return Status(); }

    static Status Failure(int32_t code, std::string message = {}) {
        Status status;
        status.m_Code = code;
        status.m_Message = message.empty() && code != ENGINE_AGENT_OK
                               ? std::string(DefaultErrorText(code))
                               : std::move(message);
        return status;
    }

    bool ok() const noexcept { return m_Code == ENGINE_AGENT_OK; }
    explicit operator bool() const noexcept { return ok(); }
    int32_t code() const noexcept { return m_Code; }
    const std::string& message() const noexcept { return m_Message; }

private:
    int32_t m_Code = ENGINE_AGENT_OK;
    std::string m_Message;
};

inline Status MakeStatusFromHandle(EngineAgentSessionHandle handle,
                                   int32_t code) {
    if (code == ENGINE_AGENT_OK) return Status::Success();
    std::string message = DefaultErrorText(code);
    if (handle != nullptr) {
        EngineAgentErrorInfo info{};
        if (EngineAgent_GetLastError(handle, &info) == ENGINE_AGENT_OK &&
            info.status == code && info.message[0] != '\0') {
            message = info.message;
        }
    }
    return Status::Failure(code, std::move(message));
}

template <typename T>
class Result {
public:
    Result() = default;

    static Result Success(T value) {
        Result result;
        result.m_Value.emplace(std::move(value));
        return result;
    }

    static Result Failure(int32_t code, std::string message = {}) {
        Result result;
        result.m_Code = code;
        result.m_Message = message.empty() && code != ENGINE_AGENT_OK
                               ? std::string(DefaultErrorText(code))
                               : std::move(message);
        return result;
    }

    bool ok() const noexcept { return m_Value.has_value(); }
    explicit operator bool() const noexcept { return ok(); }
    int32_t code() const noexcept { return ok() ? ENGINE_AGENT_OK : m_Code; }
    const std::string& message() const noexcept { return m_Message; }
    Status error() const { return Status::Failure(code(), m_Message); }

    T& value() & { return *m_Value; }
    const T& value() const & { return *m_Value; }
    T&& value() && { return std::move(*m_Value); }
    T* operator->() { return &*m_Value; }
    const T* operator->() const { return &*m_Value; }
    T& operator*() & { return *m_Value; }
    const T& operator*() const & { return *m_Value; }

private:
    std::optional<T> m_Value;
    int32_t m_Code = ENGINE_AGENT_OK;
    std::string m_Message;
};

// ── Strong typed handles ────────────────────────────────────────────────

template <typename RawHandle, uint32_t KindValue>
class TypedHandle {
public:
    constexpr TypedHandle() = default;
    constexpr explicit TypedHandle(RawHandle raw) noexcept : m_Raw(raw) {}
    constexpr explicit TypedHandle(uint64_t value) noexcept : m_Raw{value} {}

    constexpr bool Valid() const noexcept { return m_Raw.value != 0u; }
    constexpr explicit operator bool() const noexcept { return Valid(); }
    constexpr uint64_t Value() const noexcept { return m_Raw.value; }
    constexpr const RawHandle& Raw() const noexcept { return m_Raw; }
    static constexpr uint32_t Kind() noexcept { return KindValue; }

    friend constexpr bool operator==(const TypedHandle& left,
                                     const TypedHandle& right) noexcept {
        return left.m_Raw.value == right.m_Raw.value;
    }

private:
    RawHandle m_Raw{};
};

using EntityHandle = TypedHandle<EngineAgentEntityHandle,
                                 ENGINE_AGENT_HANDLE_KIND_ENTITY>;
using AssetHandle = TypedHandle<EngineAgentAssetHandle,
                                ENGINE_AGENT_HANDLE_KIND_ASSET>;
using NodeHandle = TypedHandle<EngineAgentNodeHandle,
                               ENGINE_AGENT_HANDLE_KIND_NODE>;
using BoneHandle = TypedHandle<EngineAgentBoneHandle,
                               ENGINE_AGENT_HANDLE_KIND_BONE>;
using TrackHandle = TypedHandle<EngineAgentTrackHandle,
                                ENGINE_AGENT_HANDLE_KIND_TRACK>;

// ── RAII branch scope ───────────────────────────────────────────────────

class BranchScope {
public:
    explicit BranchScope(EngineAgentSessionHandle handle) : m_Handle(handle) {
        const int32_t code = EngineAgent_ForkBranch(m_Handle);
        if (code == ENGINE_AGENT_OK) {
            m_Forked = true;
        } else {
            m_Error = MakeStatusFromHandle(m_Handle, code);
        }
    }

    BranchScope(const BranchScope&) = delete;
    BranchScope& operator=(const BranchScope&) = delete;

    BranchScope(BranchScope&& other) noexcept
        : m_Handle(std::exchange(other.m_Handle, nullptr)),
          m_Forked(std::exchange(other.m_Forked, false)),
          m_Finished(std::exchange(other.m_Finished, false)),
          m_Error(std::move(other.m_Error)) {}

    BranchScope& operator=(BranchScope&&) = delete;

    ~BranchScope() {
        if (m_Forked && !m_Finished && m_Handle != nullptr)
            (void)EngineAgent_RollbackBranch(m_Handle);
    }

    bool Active() const noexcept { return m_Forked && !m_Finished; }
    const Status& Error() const noexcept { return m_Error; }

    Status Commit() {
        if (!Active()) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_STATE,
                                   "branch scope is not active");
        }
        const int32_t code = EngineAgent_CommitBranch(m_Handle);
        if (code != ENGINE_AGENT_OK)
            return MakeStatusFromHandle(m_Handle, code);
        m_Finished = true;
        return Status::Success();
    }

    Status Rollback() {
        if (!Active()) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_STATE,
                                   "branch scope is not active");
        }
        const int32_t code = EngineAgent_RollbackBranch(m_Handle);
        if (code != ENGINE_AGENT_OK)
            return MakeStatusFromHandle(m_Handle, code);
        m_Finished = true;
        return Status::Success();
    }

private:
    EngineAgentSessionHandle m_Handle = nullptr;
    bool m_Forked = false;
    bool m_Finished = false;
    Status m_Error;
};

// ── Session ─────────────────────────────────────────────────────────────

struct SessionOptions {
    uint32_t permissionMask = ENGINE_AGENT_PERMISSION_READ_ONLY |
                              ENGINE_AGENT_PERMISSION_SCENE_AUTHORING;
    uint32_t maxEntitiesPerTransaction = 1024u;
    uint32_t maxStepMilliseconds = 16u;
    std::string_view actorTag = "agent:default";
};

class Session {
public:
    Session() = default;
    explicit Session(EngineAgentSessionHandle handle) : m_Handle(handle) {}

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    Session(Session&& other) noexcept
        : m_Handle(std::exchange(other.m_Handle, nullptr)) {}

    Session& operator=(Session&& other) noexcept {
        if (this != &other) {
            Reset();
            m_Handle = std::exchange(other.m_Handle, nullptr);
        }
        return *this;
    }

    ~Session() { Reset(); }

    static Result<Session> Create(const SessionOptions& options = {}) {
        if (options.actorTag.empty() ||
            options.actorTag.size() >= ENGINE_AGENT_ACTOR_TAG_CAP) {
            return Result<Session>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "actor tag must be non-empty and shorter than 64 bytes");
        }
        if (options.actorTag.find('\0') != std::string_view::npos) {
            return Result<Session>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "actor tag contains embedded NUL");
        }
        if ((options.permissionMask & ~ENGINE_AGENT_PERMISSION_ALL) != 0u) {
            return Result<Session>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "permission mask contains unknown bits");
        }
        EngineAgentCreateDesc desc{};
        desc.struct_size = static_cast<uint32_t>(sizeof(desc));
        desc.permission_mask = options.permissionMask;
        desc.max_entities_per_transaction =
            options.maxEntitiesPerTransaction;
        desc.max_step_milliseconds = options.maxStepMilliseconds;
        std::memcpy(desc.actor_tag, options.actorTag.data(),
                    options.actorTag.size());
        EngineAgentSessionHandle handle = EngineAgent_Create(&desc);
        if (handle == nullptr) {
            return Result<Session>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "session creation rejected (permissions, limits, or actor tag)");
        }
        return Result<Session>::Success(Session(handle));
    }

    bool Valid() const noexcept { return m_Handle != nullptr; }
    explicit operator bool() const noexcept { return Valid(); }
    EngineAgentSessionHandle Native() const noexcept { return m_Handle; }

    void Reset() noexcept {
        if (m_Handle != nullptr) {
            EngineAgent_Destroy(m_Handle);
            m_Handle = nullptr;
        }
    }

    static int32_t AbiVersion() noexcept { return EngineAgent_GetAbiVersion(); }

    Result<std::string> ActorTag() const {
        int32_t cap = 128;
        for (int attempt = 0; attempt < 8; ++attempt) {
            std::string buffer(static_cast<size_t>(cap), '\0');
            const int32_t code =
                EngineAgent_GetActorTag(m_Handle, buffer.data(), cap);
            if (code == ENGINE_AGENT_OK) {
                buffer.resize(std::strlen(buffer.c_str()));
                return Result<std::string>::Success(std::move(buffer));
            }
            if (code != ENGINE_AGENT_ERR_INVALID_ARGUMENT)
                return Failure<std::string>(code);
            cap *= 2;
        }
        return Result<std::string>::Failure(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                            "actor tag buffer too small");
    }

    Status LastError() const {
        EngineAgentErrorInfo info{};
        const int32_t code = EngineAgent_GetLastError(m_Handle, &info);
        if (code != ENGINE_AGENT_OK)
            return MakeStatusFromHandle(m_Handle, code);
        return Status::Failure(info.status, info.message);
    }

    // ── Entities ────────────────────────────────────────────────────────

    Result<EntityHandle> CreateEntity(std::string_view name) const {
        if (name.find('\0') != std::string_view::npos) {
            return Result<EntityHandle>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "entity name contains embedded NUL");
        }
        const std::string owned(name);
        const EngineAgentEntityHandle raw =
            EngineAgent_CreateEntity(m_Handle, owned.c_str());
        if (raw.value == 0u) {
            EngineAgentErrorInfo info{};
            const int32_t code = EngineAgent_GetLastError(m_Handle, &info);
            if (code == ENGINE_AGENT_OK && info.status != ENGINE_AGENT_OK) {
                return Result<EntityHandle>::Failure(
                    info.status,
                    info.message[0] != '\0' ? info.message
                                            : DefaultErrorText(info.status));
            }
            return Result<EntityHandle>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "entity creation failed");
        }
        return Result<EntityHandle>::Success(EntityHandle(raw));
    }

    Status DestroyEntity(EntityHandle entity) const {
        return Wrap(EngineAgent_DestroyEntity(m_Handle, entity.Raw()));
    }

    Result<bool> IsEntityHandleValid(EntityHandle entity) const {
        return BoolCall(EngineAgent_IsEntityHandleValid(m_Handle,
                                                        entity.Raw()));
    }

    Result<int32_t> EntityCount() const {
        return CountCall(EngineAgent_GetEntityCount(m_Handle));
    }

    // ── Audit ───────────────────────────────────────────────────────────

    Result<int32_t> AuditCount() const {
        return CountCall(EngineAgent_GetAuditCount(m_Handle));
    }

    Result<EngineAgentAuditEntry> AuditEntry(int32_t index) const {
        EngineAgentAuditEntry entry{};
        const int32_t code =
            EngineAgent_GetAuditEntry(m_Handle, index, &entry);
        if (code != ENGINE_AGENT_OK) {
            const Status status = MakeStatusFromHandle(m_Handle, code);
            return Result<EngineAgentAuditEntry>::Failure(status.code(),
                                                          status.message());
        }
        return Result<EngineAgentAuditEntry>::Success(entry);
    }

    // ── Permissions / path sandbox / budget / preemption ────────────────

    Status CheckPermission(uint32_t requiredMask) const {
        return Wrap(EngineAgent_CheckPermission(m_Handle, requiredMask));
    }

    Result<uint32_t> PermissionMask() const {
        uint32_t mask = 0;
        const int32_t code =
            EngineAgent_GetPermissionMask(m_Handle, &mask);
        if (code != ENGINE_AGENT_OK) return Failure<uint32_t>(code);
        return Result<uint32_t>::Success(mask);
    }

    Status SetProjectRoot(std::string_view absoluteRoot) const {
        if (absoluteRoot.find('\0') != std::string_view::npos) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "project root contains embedded NUL");
        }
        const std::string owned(absoluteRoot);
        return Wrap(EngineAgent_SetProjectRoot(m_Handle, owned.c_str()));
    }

    Status ValidatePathInto(std::string_view path,
                            std::span<char> out) const {
        if (out.empty() || out.size() > 0x7FFFFFFFu) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "output buffer invalid");
        }
        const std::string owned(path);
        return Wrap(EngineAgent_ValidatePath(
            m_Handle, owned.c_str(), out.data(),
            static_cast<int32_t>(out.size())));
    }

    Result<std::string> ValidatePath(std::string_view path) const {
        return ReadDynamicString(
            [&](char* out, int32_t cap) {
                const std::string owned(path);
                return EngineAgent_ValidatePath(m_Handle, owned.c_str(), out,
                                                cap);
            },
            512);
    }

    Status BeginTransaction() const {
        return Wrap(EngineAgent_BeginTransaction(m_Handle));
    }
    Status CommitTransaction() const {
        return Wrap(EngineAgent_CommitTransaction(m_Handle));
    }
    Status CancelTransaction() const {
        return Wrap(EngineAgent_CancelTransaction(m_Handle));
    }
    Status RecordEntityModifications(uint32_t count) const {
        return Wrap(
            EngineAgent_RecordEntityModifications(m_Handle, count));
    }
    Status RecordStepTime(uint32_t milliseconds) const {
        return Wrap(EngineAgent_RecordStepTime(m_Handle, milliseconds));
    }
    Result<EngineAgentBudgetInfo> BudgetInfo() const {
        return ReadInfo<EngineAgentBudgetInfo>(
            [](EngineAgentSessionHandle handle, EngineAgentBudgetInfo* out) {
                return EngineAgent_GetBudgetInfo(handle, out);
            });
    }

    Status NotifyHumanInput() const {
        return Wrap(EngineAgent_NotifyHumanInput(m_Handle));
    }
    Status ClearPreemption() const {
        return Wrap(EngineAgent_ClearPreemption(m_Handle));
    }
    Result<bool> IsPreempted() const {
        return BoolCall(EngineAgent_IsPreempted(m_Handle));
    }

    // ── Introspection ───────────────────────────────────────────────────

    Result<int32_t> SchemaCount() const {
        return CountCall(EngineAgent_GetSchemaCount(m_Handle));
    }
    Result<EngineAgentSchemaInfo> SchemaInfo(int32_t index) const {
        return ReadInfo<EngineAgentSchemaInfo>(
            [index](EngineAgentSessionHandle handle,
                    EngineAgentSchemaInfo* out) {
                return EngineAgent_GetSchemaInfo(handle, index, out);
            });
    }
    Result<EngineAgentFieldInfo> SchemaFieldInfo(int32_t schemaIndex,
                                                 int32_t fieldIndex) const {
        return ReadInfo<EngineAgentFieldInfo>(
            [schemaIndex, fieldIndex](EngineAgentSessionHandle handle,
                                      EngineAgentFieldInfo* out) {
                return EngineAgent_GetSchemaFieldInfo(handle, schemaIndex,
                                                      fieldIndex, out);
            });
    }
    Result<int32_t> ActionCount() const {
        return CountCall(EngineAgent_GetActionCount(m_Handle));
    }
    Result<EngineAgentActionInfo> ActionInfo(int32_t index) const {
        return ReadInfo<EngineAgentActionInfo>(
            [index](EngineAgentSessionHandle handle,
                    EngineAgentActionInfo* out) {
                return EngineAgent_GetActionInfo(handle, index, out);
            });
    }

    // ── Deterministic stepper ───────────────────────────────────────────

    Status ConfigureStepper(uint64_t seed, float fixedDt) const {
        return Wrap(EngineAgent_ConfigureStepper(m_Handle, seed, fixedDt));
    }
    Status StepFrames(uint32_t frames) const {
        return Wrap(EngineAgent_StepFrames(m_Handle, frames));
    }
    Result<EngineAgentStepInfo> StepperInfo() const {
        return ReadInfo<EngineAgentStepInfo>(
            [](EngineAgentSessionHandle handle, EngineAgentStepInfo* out) {
                return EngineAgent_GetStepperInfo(handle, out);
            });
    }

    // ── Branching ───────────────────────────────────────────────────────

    Status ForkBranch() const {
        return Wrap(EngineAgent_ForkBranch(m_Handle));
    }
    Status CommitBranch() const {
        return Wrap(EngineAgent_CommitBranch(m_Handle));
    }
    Status RollbackBranch() const {
        return Wrap(EngineAgent_RollbackBranch(m_Handle));
    }
    Result<EngineAgentBranchInfo> BranchInfo() const {
        return ReadInfo<EngineAgentBranchInfo>(
            [](EngineAgentSessionHandle handle, EngineAgentBranchInfo* out) {
                return EngineAgent_GetBranchInfo(handle, out);
            });
    }
    Result<BranchScope> Branch() const {
        BranchScope scope(m_Handle);
        if (!scope.Active()) {
            const Status status = scope.Error();
            return Result<BranchScope>::Failure(status.code(),
                                                status.message());
        }
        return Result<BranchScope>::Success(std::move(scope));
    }

    // ── Diff summary ────────────────────────────────────────────────────

    Status ClearDiffSummary() const {
        return Wrap(EngineAgent_ClearDiffSummary(m_Handle));
    }
    Result<EngineAgentDiffInfo> DiffInfo() const {
        return ReadInfo<EngineAgentDiffInfo>(
            [](EngineAgentSessionHandle handle, EngineAgentDiffInfo* out) {
                return EngineAgent_GetDiffInfo(handle, out);
            });
    }
    Result<EngineAgentEntityDiffInfo> DiffEntityInfo(int32_t index) const {
        return ReadInfo<EngineAgentEntityDiffInfo>(
            [index](EngineAgentSessionHandle handle,
                    EngineAgentEntityDiffInfo* out) {
                return EngineAgent_GetDiffEntityInfo(handle, index, out);
            });
    }
    Result<EngineAgentPropertyDiffInfo> DiffPropertyInfo(
        int32_t index) const {
        return ReadInfo<EngineAgentPropertyDiffInfo>(
            [index](EngineAgentSessionHandle handle,
                    EngineAgentPropertyDiffInfo* out) {
                return EngineAgent_GetDiffPropertyInfo(handle, index, out);
            });
    }
    Result<EngineAgentLogDiffInfo> DiffLogInfo(int32_t index) const {
        return ReadInfo<EngineAgentLogDiffInfo>(
            [index](EngineAgentSessionHandle handle,
                    EngineAgentLogDiffInfo* out) {
                return EngineAgent_GetDiffLogInfo(handle, index, out);
            });
    }
    Result<EngineAgentPassTimingInfo> DiffPassTimingInfo(
        int32_t index) const {
        return ReadInfo<EngineAgentPassTimingInfo>(
            [index](EngineAgentSessionHandle handle,
                    EngineAgentPassTimingInfo* out) {
                return EngineAgent_GetDiffPassTimingInfo(handle, index, out);
            });
    }
    Status RecordPassTiming(std::string_view passName, bool isGpu,
                            double milliseconds) const {
        if (passName.find('\0') != std::string_view::npos) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "pass name contains embedded NUL");
        }
        const std::string owned(passName);
        return Wrap(EngineAgent_RecordPassTiming(
            m_Handle, owned.c_str(), isGpu ? 1 : 0, milliseconds));
    }

    // ── Trace ───────────────────────────────────────────────────────────

    Result<int32_t> TraceCount() const {
        return CountCall(EngineAgent_GetTraceCount(m_Handle));
    }
    Status ExportTraceJsonlInto(std::span<char> out) const {
        if (out.empty() || out.size() > 0x7FFFFFFFu) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "output buffer invalid");
        }
        return Wrap(EngineAgent_ExportTraceJsonl(
            m_Handle, out.data(), static_cast<int32_t>(out.size())));
    }
    Result<std::string> ExportTraceJsonl() const {
        return ReadDynamicString(
            [this](char* out, int32_t cap) {
                return EngineAgent_ExportTraceJsonl(m_Handle, out, cap);
            },
            4096);
    }
    static Result<uint64_t> ReplayStepperTraceJsonl(
        std::string_view jsonl) {
        if (jsonl.find('\0') != std::string_view::npos) {
            return Result<uint64_t>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "trace JSONL contains embedded NUL");
        }
        const std::string owned(jsonl);
        uint64_t hash = 0;
        const int32_t code = EngineAgent_ReplayStepperTraceJsonl(
            owned.c_str(), &hash);
        if (code != ENGINE_AGENT_OK)
            return Result<uint64_t>::Failure(code,
                                             DefaultErrorText(code));
        return Result<uint64_t>::Success(hash);
    }

    // ── Batch primitives (std::span) ────────────────────────────────────

    Result<std::vector<EntityHandle>> BatchCreateEntities(
        std::span<const EngineAgentBatchCreateDesc> items) const {
        if (items.empty() || items.size() > kMaxBatchItems) {
            return Result<std::vector<EntityHandle>>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "batch count must be in [1, 100000]");
        }
        std::vector<EngineAgentEntityHandle> raw(items.size());
        const int32_t code = EngineAgent_BatchCreateEntities(
            m_Handle, items.data(), static_cast<uint32_t>(items.size()),
            raw.data());
        if (code != ENGINE_AGENT_OK)
            return Failure<std::vector<EntityHandle>>(code);
        std::vector<EntityHandle> handles;
        handles.reserve(raw.size());
        for (const EngineAgentEntityHandle& handle : raw)
            handles.emplace_back(handle);
        return Result<std::vector<EntityHandle>>::Success(
            std::move(handles));
    }

    Status BatchSetTransforms(
        std::span<const EngineAgentBatchTransformItem> items) const {
        if (items.empty() || items.size() > kMaxBatchItems) {
            return Status::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "batch count must be in [1, 100000]");
        }
        return Wrap(EngineAgent_BatchSetTransforms(
            m_Handle, items.data(), static_cast<uint32_t>(items.size())));
    }

    Status BatchSetProperties(
        std::span<const EngineAgentBatchPropertyItem> items) const {
        if (items.empty() || items.size() > kMaxBatchItems) {
            return Status::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "batch count must be in [1, 100000]");
        }
        return Wrap(EngineAgent_BatchSetProperties(
            m_Handle, items.data(), static_cast<uint32_t>(items.size())));
    }

    Status BatchAlignEntities(std::span<const EntityHandle> handles,
                              int32_t axis, float targetValue) const {
        if (handles.empty() || handles.size() > kMaxBatchItems) {
            return Status::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "batch count must be in [1, 100000]");
        }
        const std::vector<uint64_t> values = ToRawHandles(handles);
        return Wrap(EngineAgent_BatchAlignEntities(
            m_Handle, values.data(), static_cast<uint32_t>(values.size()),
            axis, targetValue));
    }

    Status BatchScatterEntities(std::span<const EntityHandle> handles,
                                const std::array<float, 3>& origin,
                                const std::array<float, 3>& spacing,
                                int32_t columns) const {
        if (handles.empty() || handles.size() > kMaxBatchItems) {
            return Status::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "batch count must be in [1, 100000]");
        }
        const std::vector<uint64_t> values = ToRawHandles(handles);
        return Wrap(EngineAgent_BatchScatterEntities(
            m_Handle, values.data(), static_cast<uint32_t>(values.size()),
            origin.data(), spacing.data(), columns));
    }

    Result<EngineAgentTransform> EntityTransform(
        EntityHandle entity) const {
        EngineAgentTransform transform{};
        const int32_t code = EngineAgent_GetEntityTransform(
            m_Handle, entity.Raw(), &transform);
        if (code != ENGINE_AGENT_OK)
            return Failure<EngineAgentTransform>(code);
        return Result<EngineAgentTransform>::Success(transform);
    }

    Status EntityPropertyInto(EntityHandle entity, std::string_view key,
                              std::span<char> out) const {
        if (out.empty() || out.size() > 0x7FFFFFFFu ||
            key.find('\0') != std::string_view::npos) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "invalid property query");
        }
        const std::string ownedKey(key);
        return Wrap(EngineAgent_GetEntityProperty(
            m_Handle, entity.Raw(), ownedKey.c_str(), out.data(),
            static_cast<int32_t>(out.size())));
    }

    Result<std::string> EntityProperty(EntityHandle entity,
                                       std::string_view key) const {
        if (key.find('\0') != std::string_view::npos) {
            return Result<std::string>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "property key contains embedded NUL");
        }
        const std::string ownedKey(key);
        return ReadDynamicString(
            [&](char* out, int32_t cap) {
                return EngineAgent_GetEntityProperty(
                    m_Handle, entity.Raw(), ownedKey.c_str(), out, cap);
            },
            256);
    }

    // ── PIE ─────────────────────────────────────────────────────────────

    Status PiePlay() const { return Wrap(EngineAgent_PiePlay(m_Handle)); }
    Status PiePause() const { return Wrap(EngineAgent_PiePause(m_Handle)); }
    Status PieStep() const { return Wrap(EngineAgent_PieStep(m_Handle)); }
    Status PieStop() const { return Wrap(EngineAgent_PieStop(m_Handle)); }
    Status PieInjectInput(
        std::span<const EngineAgentInputEventDesc> events) const {
        if (events.empty()) {
            return Status::Failure(ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                                   "input batch is empty");
        }
        if (events.size() > kMaxPieInputEvents) {
            return Status::Failure(
                ENGINE_AGENT_ERR_BUDGET_EXCEEDED,
                "input batch exceeds PIE queue capacity (4096)");
        }
        return Wrap(EngineAgent_PieInjectInput(
            m_Handle, events.data(), static_cast<uint32_t>(events.size())));
    }
    Result<EngineAgentPieInfo> PieInfo() const {
        return ReadInfo<EngineAgentPieInfo>(
            [](EngineAgentSessionHandle handle, EngineAgentPieInfo* out) {
                return EngineAgent_GetPieInfo(handle, out);
            });
    }

private:
    template <typename T>
    Result<T> Failure(int32_t code) const {
        const Status status = MakeStatusFromHandle(m_Handle, code);
        return Result<T>::Failure(status.code(), status.message());
    }

    Status Wrap(int32_t code) const {
        if (code == ENGINE_AGENT_OK) return Status::Success();
        return MakeStatusFromHandle(m_Handle, code);
    }

    template <typename T>
    Result<T> Failure(const Status& status) const {
        return Result<T>::Failure(status.code(), status.message());
    }

    Result<int32_t> CountCall(int32_t code) const {
        if (code < 0) return Failure<int32_t>(code);
        return Result<int32_t>::Success(code);
    }

    Result<bool> BoolCall(int32_t code) const {
        if (code < 0) return Failure<bool>(code);
        return Result<bool>::Success(code != 0);
    }

    template <typename T, typename Fn>
    Result<T> ReadInfo(Fn&& fn) const {
        T info{};
        info.struct_size = static_cast<uint32_t>(sizeof(T));
        const int32_t code = fn(m_Handle, &info);
        if (code != ENGINE_AGENT_OK) return Failure<T>(code);
        return Result<T>::Success(info);
    }

    template <typename Fn>
    Result<std::string> ReadDynamicString(Fn&& fn,
                                          int32_t initialCap) const {
        int32_t cap = initialCap > 0 ? initialCap : 256;
        for (int attempt = 0; attempt < 16; ++attempt) {
            std::string buffer(static_cast<size_t>(cap), '\0');
            const int32_t code = fn(buffer.data(), cap);
            if (code == ENGINE_AGENT_OK) {
                buffer.resize(std::strlen(buffer.c_str()));
                return Result<std::string>::Success(std::move(buffer));
            }
            if (code != ENGINE_AGENT_ERR_INVALID_ARGUMENT)
                return Failure<std::string>(code);
            if (cap >= 64 * 1024 * 1024)
                break;
            cap *= 2;
        }
        return Result<std::string>::Failure(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            "output buffer too small for SDK string result");
    }

    static std::vector<uint64_t> ToRawHandles(
        std::span<const EntityHandle> handles) {
        std::vector<uint64_t> values;
        values.reserve(handles.size());
        for (const EntityHandle& handle : handles)
            values.push_back(handle.Value());
        return values;
    }

    EngineAgentSessionHandle m_Handle = nullptr;
};

// ── Stateless spatial / health oracle SDK (AI-6.1 / ABI v1.9) ───────────

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Aabb {
    Vec3 min{};
    Vec3 max{};
};

struct SpatialEntity {
    uint64_t id = 0;
    Aabb bounds;
};

struct RaycastHit {
    uint64_t id = 0;
    float distance = 0.0f;
    Vec3 point{};
    Vec3 normal{};
};

struct AabbPair {
    uint64_t a = 0;
    uint64_t b = 0;
};

struct AabbPenetration {
    uint64_t a = 0;
    uint64_t b = 0;
    Vec3 normal{};
    float depth = 0.0f;
};

struct SpatialOcclusion {
    bool occluded = false;
    uint64_t occluderId = 0;
    float distance = 0.0f;
};

enum class RelativeRelation : uint8_t {
    Disjoint = ENGINE_AGENT_RELATIVE_DISJOINT,
    Inside = ENGINE_AGENT_RELATIVE_INSIDE,
    Overlapping = ENGINE_AGENT_RELATIVE_OVERLAPPING,
    Above = ENGINE_AGENT_RELATIVE_ABOVE,
    Below = ENGINE_AGENT_RELATIVE_BELOW,
    Left = ENGINE_AGENT_RELATIVE_LEFT,
    Right = ENGINE_AGENT_RELATIVE_RIGHT,
    InFront = ENGINE_AGENT_RELATIVE_IN_FRONT,
    Behind = ENGINE_AGENT_RELATIVE_BEHIND
};

enum class HealthSeverity : uint8_t {
    Info = ENGINE_AGENT_HEALTH_SEVERITY_INFO,
    Warning = ENGINE_AGENT_HEALTH_SEVERITY_WARNING,
    Error = ENGINE_AGENT_HEALTH_SEVERITY_ERROR
};

enum class HealthIssueCode : uint8_t {
    MissingAssetGuid = ENGINE_AGENT_HEALTH_ISSUE_MISSING_ASSET_GUID,
    BrokenAssetReference = ENGINE_AGENT_HEALTH_ISSUE_BROKEN_ASSET_REFERENCE,
    ZeroWeightVertex = ENGINE_AGENT_HEALTH_ISSUE_ZERO_WEIGHT_VERTEX,
    NonNormalizedWeight = ENGINE_AGENT_HEALTH_ISSUE_NON_NORMALIZED_WEIGHT,
    UvOverlap = ENGINE_AGENT_HEALTH_ISSUE_UV_OVERLAP,
    UvStretch = ENGINE_AGENT_HEALTH_ISSUE_UV_STRETCH,
    FlippedNormal = ENGINE_AGENT_HEALTH_ISSUE_FLIPPED_NORMAL,
    NonManifoldEdge = ENGINE_AGENT_HEALTH_ISSUE_NON_MANIFOLD_EDGE,
    ShaderCompileError = ENGINE_AGENT_HEALTH_ISSUE_SHADER_COMPILE_ERROR,
    LargeScale = ENGINE_AGENT_HEALTH_ISSUE_LARGE_SCALE,
    InvalidScale = ENGINE_AGENT_HEALTH_ISSUE_INVALID_SCALE
};

struct HealthEntity {
    uint64_t entityId = 0;
    std::string name;
    Vec3 scale{1.0f, 1.0f, 1.0f};
    uint32_t missingAssetRefs = 0;
    uint32_t brokenAssetRefs = 0;
    uint32_t zeroWeightVertices = 0;
    uint32_t nonNormalizedWeightVertices = 0;
    uint32_t uvOverlapCount = 0;
    float uvMaxStretch = 1.0f;
    uint32_t flippedNormals = 0;
    uint32_t nonManifoldEdges = 0;
};

struct HealthShaderError {
    int32_t nodeId = 0;
    std::string message;
};

struct HealthIssue {
    uint64_t entityId = 0;
    HealthSeverity severity = HealthSeverity::Info;
    HealthIssueCode code = HealthIssueCode::MissingAssetGuid;
    std::string subject;
    std::string detail;
    std::string suggestedActionId;
};

namespace sdk_oracle_detail {

inline Status MakeOracleStatus(int32_t code) {
    if (code == ENGINE_AGENT_OK) return Status::Success();
    return Status::Failure(code, DefaultErrorText(code));
}

inline EngineAgentVec3 ToNative(const Vec3& value) {
    return EngineAgentVec3{value.x, value.y, value.z};
}

inline EngineAgentAabb ToNative(const Aabb& value) {
    return EngineAgentAabb{ToNative(value.min), ToNative(value.max)};
}

inline bool ConvertEntities(std::span<const SpatialEntity> entities,
                            uint32_t maxCount,
                            std::vector<EngineAgentSpatialEntity>& out,
                            Result<std::vector<EngineAgentSpatialEntity>>& err) {
    (void)err;
    if (entities.size() > maxCount) return false;
    out.clear();
    out.reserve(entities.size());
    for (const SpatialEntity& entity : entities) {
        out.push_back(EngineAgentSpatialEntity{entity.id,
                                               ToNative(entity.bounds)});
    }
    return true;
}

template <typename NativeT, typename QueryFn>
Result<std::vector<NativeT>> QueryArray(QueryFn&& query) {
    uint32_t count = 0;
    int32_t code = query(nullptr, 0u, &count);
    if (code != ENGINE_AGENT_OK) {
        const Status status = MakeOracleStatus(code);
        return Result<std::vector<NativeT>>::Failure(status.code(),
                                                     status.message());
    }
    std::vector<NativeT> result(count);
    if (count == 0) {
        return Result<std::vector<NativeT>>::Success(std::move(result));
    }
    uint32_t written = 0;
    code = query(result.data(), count, &written);
    if (code != ENGINE_AGENT_OK) {
        const Status status = MakeOracleStatus(code);
        return Result<std::vector<NativeT>>::Failure(status.code(),
                                                     status.message());
    }
    if (written != count) {
        return Result<std::vector<NativeT>>::Failure(
            ENGINE_AGENT_ERR_INVALID_ARGUMENT,
            "oracle result count changed between count and fill queries");
    }
    return Result<std::vector<NativeT>>::Success(std::move(result));
}

inline bool WriteFixedField(char* dest, size_t capacity,
                            const std::string& value, bool requireNonEmpty) {
    if (requireNonEmpty && value.empty()) return false;
    if (value.size() >= capacity) return false;
    if (value.find('\0') != std::string::npos) return false;
    std::memset(dest, 0, capacity);
    if (!value.empty()) std::memcpy(dest, value.data(), value.size());
    return true;
}

}  // namespace sdk_oracle_detail

class SpatialOracle {
public:
    static Result<std::vector<RaycastHit>> Raycast(
        const Vec3& origin, const Vec3& direction,
        std::span<const SpatialEntity> entities, float maxDistance) {
        const uint32_t count = static_cast<uint32_t>(entities.size());
        if (entities.size() > kMaxSpatialEntities) {
            return Result<std::vector<RaycastHit>>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "spatial entity count exceeds limit");
        }
        std::vector<EngineAgentSpatialEntity> converted;
        Result<std::vector<EngineAgentSpatialEntity>> ignored;
        sdk_oracle_detail::ConvertEntities(entities, kMaxSpatialEntities,
                                           converted, ignored);
        const EngineAgentVec3 nativeOrigin = sdk_oracle_detail::ToNative(origin);
        const EngineAgentVec3 nativeDirection =
            sdk_oracle_detail::ToNative(direction);
        auto raw = sdk_oracle_detail::QueryArray<EngineAgentRaycastHit>(
            [&](EngineAgentRaycastHit* out, uint32_t capacity,
                uint32_t* outCount) {
                return EngineAgent_SpatialRaycast(
                    &nativeOrigin, &nativeDirection, converted.data(), count,
                    maxDistance, out, capacity, outCount);
            });
        if (!raw.ok()) return Result<std::vector<RaycastHit>>::Failure(
            raw.code(), raw.message());
        std::vector<RaycastHit> result;
        result.reserve(raw.value().size());
        for (const EngineAgentRaycastHit& hit : raw.value()) {
            result.push_back(RaycastHit{
                hit.id, hit.distance,
                Vec3{hit.point.x, hit.point.y, hit.point.z},
                Vec3{hit.normal.x, hit.normal.y, hit.normal.z}});
        }
        return Result<std::vector<RaycastHit>>::Success(std::move(result));
    }

    static Result<std::vector<AabbPair>> FindAabbOverlaps(
        std::span<const SpatialEntity> entities) {
        if (entities.size() > kMaxSpatialPairEntities) {
            return Result<std::vector<AabbPair>>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "pairwise spatial entity count exceeds limit");
        }
        std::vector<EngineAgentSpatialEntity> converted;
        Result<std::vector<EngineAgentSpatialEntity>> ignored;
        sdk_oracle_detail::ConvertEntities(entities, kMaxSpatialPairEntities,
                                           converted, ignored);
        const uint32_t count = static_cast<uint32_t>(converted.size());
        auto raw = sdk_oracle_detail::QueryArray<EngineAgentAabbPair>(
            [&](EngineAgentAabbPair* out, uint32_t capacity,
                uint32_t* outCount) {
                return EngineAgent_SpatialFindAabbOverlaps(
                    converted.data(), count, out, capacity, outCount);
            });
        if (!raw.ok())
            return Result<std::vector<AabbPair>>::Failure(raw.code(),
                                                           raw.message());
        std::vector<AabbPair> result;
        result.reserve(raw.value().size());
        for (const EngineAgentAabbPair& pair : raw.value())
            result.push_back(AabbPair{pair.a, pair.b});
        return Result<std::vector<AabbPair>>::Success(std::move(result));
    }

    static Result<std::vector<AabbPenetration>> FindAabbPenetrations(
        std::span<const SpatialEntity> entities) {
        if (entities.size() > kMaxSpatialPairEntities) {
            return Result<std::vector<AabbPenetration>>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "pairwise spatial entity count exceeds limit");
        }
        std::vector<EngineAgentSpatialEntity> converted;
        Result<std::vector<EngineAgentSpatialEntity>> ignored;
        sdk_oracle_detail::ConvertEntities(entities, kMaxSpatialPairEntities,
                                           converted, ignored);
        const uint32_t count = static_cast<uint32_t>(converted.size());
        auto raw =
            sdk_oracle_detail::QueryArray<EngineAgentAabbPenetration>(
                [&](EngineAgentAabbPenetration* out, uint32_t capacity,
                    uint32_t* outCount) {
                    return EngineAgent_SpatialFindAabbPenetrations(
                        converted.data(), count, out, capacity, outCount);
                });
        if (!raw.ok())
            return Result<std::vector<AabbPenetration>>::Failure(
                raw.code(), raw.message());
        std::vector<AabbPenetration> result;
        result.reserve(raw.value().size());
        for (const EngineAgentAabbPenetration& item : raw.value()) {
            result.push_back(AabbPenetration{
                item.a, item.b,
                Vec3{item.normal.x, item.normal.y, item.normal.z},
                item.depth});
        }
        return Result<std::vector<AabbPenetration>>::Success(std::move(result));
    }

    static Result<std::vector<uint64_t>> FindFloatingEntities(
        std::span<const SpatialEntity> entities, float groundY,
        float tolerance) {
        if (entities.size() > kMaxSpatialEntities) {
            return Result<std::vector<uint64_t>>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "spatial entity count exceeds limit");
        }
        std::vector<EngineAgentSpatialEntity> converted;
        Result<std::vector<EngineAgentSpatialEntity>> ignored;
        sdk_oracle_detail::ConvertEntities(entities, kMaxSpatialEntities,
                                           converted, ignored);
        const uint32_t count = static_cast<uint32_t>(converted.size());
        return sdk_oracle_detail::QueryArray<uint64_t>(
            [&](uint64_t* out, uint32_t capacity, uint32_t* outCount) {
                return EngineAgent_SpatialFindFloatingEntities(
                    converted.data(), count, groundY, tolerance, out,
                    capacity, outCount);
            });
    }

    static Result<bool> IsSupported(
        const Aabb& box, uint64_t selfId,
        std::span<const SpatialEntity> others, float groundY,
        float tolerance) {
        if (others.size() > kMaxSpatialEntities) {
            return Result<bool>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "spatial entity count exceeds limit");
        }
        std::vector<EngineAgentSpatialEntity> converted;
        Result<std::vector<EngineAgentSpatialEntity>> ignored;
        sdk_oracle_detail::ConvertEntities(others, kMaxSpatialEntities,
                                           converted, ignored);
        const EngineAgentAabb nativeBox = sdk_oracle_detail::ToNative(box);
        int32_t supported = 0;
        const int32_t code = EngineAgent_SpatialIsSupported(
            &nativeBox, selfId, converted.data(),
            static_cast<uint32_t>(converted.size()), groundY, tolerance,
            &supported);
        if (code != ENGINE_AGENT_OK) {
            const Status status = sdk_oracle_detail::MakeOracleStatus(code);
            return Result<bool>::Failure(status.code(), status.message());
        }
        return Result<bool>::Success(supported != 0);
    }

    static Result<RelativeRelation> ClassifyRelation(
        const Aabb& subject, const Aabb& reference,
        const Vec3& viewForward) {
        const EngineAgentAabb nativeSubject =
            sdk_oracle_detail::ToNative(subject);
        const EngineAgentAabb nativeReference =
            sdk_oracle_detail::ToNative(reference);
        const EngineAgentVec3 nativeForward =
            sdk_oracle_detail::ToNative(viewForward);
        uint8_t relation = 0;
        const int32_t code = EngineAgent_SpatialClassifyRelation(
            &nativeSubject, &nativeReference, &nativeForward, &relation);
        if (code != ENGINE_AGENT_OK) {
            const Status status = sdk_oracle_detail::MakeOracleStatus(code);
            return Result<RelativeRelation>::Failure(status.code(),
                                                     status.message());
        }
        return Result<RelativeRelation>::Success(
            static_cast<RelativeRelation>(relation));
    }

    static Result<std::vector<uint64_t>> FindAabbsInFrustum(
        std::span<const SpatialEntity> entities,
        const std::array<float, 16>& columnMajorViewProjection) {
        if (entities.size() > kMaxSpatialEntities) {
            return Result<std::vector<uint64_t>>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "spatial entity count exceeds limit");
        }
        std::vector<EngineAgentSpatialEntity> converted;
        Result<std::vector<EngineAgentSpatialEntity>> ignored;
        sdk_oracle_detail::ConvertEntities(entities, kMaxSpatialEntities,
                                           converted, ignored);
        const uint32_t count = static_cast<uint32_t>(converted.size());
        return sdk_oracle_detail::QueryArray<uint64_t>(
            [&](uint64_t* out, uint32_t capacity, uint32_t* outCount) {
                return EngineAgent_SpatialFindAabbsInFrustum(
                    converted.data(), count,
                    columnMajorViewProjection.data(), out, capacity,
                    outCount);
            });
    }

    static Result<SpatialOcclusion> QueryOcclusion(
        const Vec3& observer, const Aabb& target,
        std::span<const SpatialEntity> occluders) {
        if (occluders.size() > kMaxSpatialEntities) {
            return Result<SpatialOcclusion>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "spatial entity count exceeds limit");
        }
        std::vector<EngineAgentSpatialEntity> converted;
        Result<std::vector<EngineAgentSpatialEntity>> ignored;
        sdk_oracle_detail::ConvertEntities(occluders, kMaxSpatialEntities,
                                           converted, ignored);
        const EngineAgentVec3 nativeObserver =
            sdk_oracle_detail::ToNative(observer);
        const EngineAgentAabb nativeTarget =
            sdk_oracle_detail::ToNative(target);
        EngineAgentSpatialOcclusion native{};
        native.struct_size = static_cast<uint32_t>(sizeof(native));
        const int32_t code = EngineAgent_SpatialQueryOcclusion(
            &nativeObserver, &nativeTarget, converted.data(),
            static_cast<uint32_t>(converted.size()), &native);
        if (code != ENGINE_AGENT_OK) {
            const Status status = sdk_oracle_detail::MakeOracleStatus(code);
            return Result<SpatialOcclusion>::Failure(status.code(),
                                                     status.message());
        }
        return Result<SpatialOcclusion>::Success(SpatialOcclusion{
            native.occluded != 0, native.occluder_id, native.distance});
    }
};

class HealthOracle {
public:
    static Result<std::vector<HealthIssue>> CollectIssues(
        std::span<const HealthEntity> entities,
        std::span<const HealthShaderError> shaderErrors,
        float scaleMin = 0.001f, float scaleMax = 100.0f,
        float maxUvStretch = 3.0f) {
        if (entities.size() > kMaxHealthEntities ||
            shaderErrors.size() > kMaxHealthShaderErrors) {
            return Result<std::vector<HealthIssue>>::Failure(
                ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                "health query input count exceeds limit");
        }
        std::vector<EngineAgentHealthEntity> nativeEntities(entities.size());
        for (size_t i = 0; i < entities.size(); ++i) {
            const HealthEntity& source = entities[i];
            EngineAgentHealthEntity& dest = nativeEntities[i];
            dest.entity_id = source.entityId;
            if (!sdk_oracle_detail::WriteFixedField(
                    dest.name, sizeof(dest.name), source.name, false)) {
                return Result<std::vector<HealthIssue>>::Failure(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "health entity name is too long or contains NUL");
            }
            dest.scale[0] = source.scale.x;
            dest.scale[1] = source.scale.y;
            dest.scale[2] = source.scale.z;
            dest.missing_asset_refs = source.missingAssetRefs;
            dest.broken_asset_refs = source.brokenAssetRefs;
            dest.zero_weight_vertices = source.zeroWeightVertices;
            dest.non_normalized_weight_vertices =
                source.nonNormalizedWeightVertices;
            dest.uv_overlap_count = source.uvOverlapCount;
            dest.uv_max_stretch = source.uvMaxStretch;
            dest.flipped_normals = source.flippedNormals;
            dest.non_manifold_edges = source.nonManifoldEdges;
        }
        std::vector<EngineAgentHealthShaderError> nativeErrors(
            shaderErrors.size());
        for (size_t i = 0; i < shaderErrors.size(); ++i) {
            const HealthShaderError& source = shaderErrors[i];
            EngineAgentHealthShaderError& dest = nativeErrors[i];
            dest.node_id = source.nodeId;
            if (!sdk_oracle_detail::WriteFixedField(
                    dest.message, sizeof(dest.message), source.message,
                    true)) {
                return Result<std::vector<HealthIssue>>::Failure(
                    ENGINE_AGENT_ERR_INVALID_ARGUMENT,
                    "shader error message is empty, too long, or contains NUL");
            }
        }
        const uint32_t entityCount =
            static_cast<uint32_t>(nativeEntities.size());
        const uint32_t errorCount = static_cast<uint32_t>(nativeErrors.size());
        auto raw = sdk_oracle_detail::QueryArray<EngineAgentHealthIssueDesc>(
            [&](EngineAgentHealthIssueDesc* out, uint32_t capacity,
                uint32_t* outCount) {
                return EngineAgent_HealthCollectIssues(
                    nativeEntities.data(), entityCount, nativeErrors.data(),
                    errorCount, scaleMin, scaleMax, maxUvStretch, out,
                    capacity, outCount);
            });
        if (!raw.ok())
            return Result<std::vector<HealthIssue>>::Failure(raw.code(),
                                                             raw.message());
        std::vector<HealthIssue> result;
        result.reserve(raw.value().size());
        for (const EngineAgentHealthIssueDesc& item : raw.value()) {
            HealthIssue issue;
            issue.entityId = item.entity_id;
            issue.severity = static_cast<HealthSeverity>(item.severity);
            issue.code = static_cast<HealthIssueCode>(item.code);
            issue.subject = item.subject;
            issue.detail = item.detail;
            issue.suggestedActionId = item.suggested_action_id;
            result.push_back(std::move(issue));
        }
        return Result<std::vector<HealthIssue>>::Success(std::move(result));
    }
};

}  // namespace engine_agent::sdk
