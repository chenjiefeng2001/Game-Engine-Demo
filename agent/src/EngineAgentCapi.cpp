#include "engine_agent/capi.h"

#include "AgentCore.h"

#include <cmath>
#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_set>
#include <utility>

namespace {

using engine_agent::AgentActionBudget;
using engine_agent::AgentActionDescriptor;
using engine_agent::AgentAuditRecord;
using engine_agent::AgentBatchCreateItem;
using engine_agent::AgentBatchPropertyUpdate;
using engine_agent::AgentBatchTransform;
using engine_agent::AgentBatchTransformUpdate;
using engine_agent::AgentComponentSchema;
using engine_agent::AgentDiffSummary;
using engine_agent::AgentSchemaField;
using engine_agent::AgentSession;

std::mutex g_SessionMutex;
std::unordered_set<AgentSession*> g_LiveSessions;
constexpr uint32_t kAgentCapiMaxBatchItems = 100000;

AgentSession* FindSession(EngineAgentSessionHandle handle) {
    if (!handle) return nullptr;
    auto* session = static_cast<AgentSession*>(handle);
    std::lock_guard<std::mutex> lock(g_SessionMutex);
    auto it = g_LiveSessions.find(session);
    return it == g_LiveSessions.end() ? nullptr : *it;
}

template <size_t N>
void CopyFixedString(char (&dest)[N], const std::string& source) {
    const size_t count = source.size() < N - 1 ? source.size() : N - 1;
    if (count > 0) std::memcpy(dest, source.data(), count);
    dest[count] = '\0';
}

template <size_t N>
void CopyFixedCString(char (&dest)[N], const char* source) {
    if (!source) {
        dest[0] = '\0';
        return;
    }
    size_t count = 0;
    while (count < N - 1 && source[count] != '\0') ++count;
    if (count > 0) std::memcpy(dest, source, count);
    dest[count] = '\0';
}

bool CopyOutCString(const std::string& source, char* out, int32_t cap) {
    if (!out || cap <= 0) return false;
    const size_t maxChars = static_cast<size_t>(cap - 1);
    const size_t count = source.size() < maxChars ? source.size() : maxChars;
    if (count > 0) std::memcpy(out, source.data(), count);
    out[count] = '\0';
    return true;
}

bool BoundedCStringLength(const char* text, size_t cap, size_t& outLen) {
    if (!text) return false;
    for (size_t i = 0; i < cap; ++i) {
        if (text[i] == '\0') {
            outLen = i;
            return true;
        }
    }
    return false;
}

bool ParseActorTag(const char (&tag)[ENGINE_AGENT_ACTOR_TAG_CAP],
                   std::string& outTag) {
    size_t length = 0;
    if (!BoundedCStringLength(tag, ENGINE_AGENT_ACTOR_TAG_CAP, length))
        return false;
    if (length == 0) {
        outTag = "agent:unknown";
        return true;
    }
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = static_cast<unsigned char>(tag[i]);
        if (c < 0x20 || c == 0x7F) return false;
    }
    outTag.assign(tag, length);
    return true;
}

const char* DefaultMessageFor(int32_t status) {
    switch (status) {
        case ENGINE_AGENT_ERR_INVALID_ARGUMENT: return "invalid argument";
        case ENGINE_AGENT_ERR_INVALID_STRUCT_SIZE: return "invalid struct_size";
        case ENGINE_AGENT_ERR_INVALID_HANDLE: return "invalid or stale handle";
        case ENGINE_AGENT_ERR_NOT_FOUND: return "not found";
        case ENGINE_AGENT_ERR_PERMISSION_DENIED: return "permission denied";
        case ENGINE_AGENT_ERR_BUDGET_EXCEEDED: return "action budget exceeded";
        case ENGINE_AGENT_ERR_PREEMPTED: return "preempted by human input";
        case ENGINE_AGENT_ERR_PATH_REJECTED: return "path rejected by sandbox";
        case ENGINE_AGENT_ERR_NOT_SUPPORTED: return "not supported";
        case ENGINE_AGENT_ERR_RUNTIME_EXCEPTION:
            return "native runtime exception";
        case ENGINE_AGENT_ERR_REPLAY_MISMATCH:
            return "deterministic replay mismatch";
        case ENGINE_AGENT_ERR_INVALID_STATE:
            return "invalid PIE state for operation";
        default: return "operation rejected";
    }
}

template <typename Function>
int32_t GuardWithAudit(AgentSession* session, const char* action,
                       Function&& function) noexcept {
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const int32_t status = function(session);
        session->RecordAudit(action, status);
        if (status != ENGINE_AGENT_OK) {
            session->SetError(status, DefaultMessageFor(status));
        }
        return status;
    } catch (const std::exception& exception) {
        session->RecordAudit(action, ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          exception.what());
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    } catch (...) {
        session->RecordAudit(action, ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          "unknown native exception");
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

}  // namespace

ENGINE_AGENT_API int32_t EngineAgent_GetAbiVersion(void) {
    return ENGINE_AGENT_ABI_VERSION;
}

ENGINE_AGENT_API int32_t EngineAgent_InitCreateDesc(
    EngineAgentCreateDesc* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->permission_mask = ENGINE_AGENT_PERMISSION_READ_ONLY |
                               ENGINE_AGENT_PERMISSION_SCENE_AUTHORING;
        out->max_entities_per_transaction = 1024;
        out->max_step_milliseconds = 16;
        CopyFixedCString(out->actor_tag, "agent:default");
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API EngineAgentSessionHandle EngineAgent_Create(
    const EngineAgentCreateDesc* desc) {
    if (!desc) return nullptr;
    try {
        if (desc->struct_size != sizeof(EngineAgentCreateDesc)) return nullptr;
        if ((desc->permission_mask & ~ENGINE_AGENT_PERMISSION_ALL) != 0)
            return nullptr;
        if (desc->max_entities_per_transaction == 0 ||
            desc->max_entities_per_transaction > 1000000) {
            return nullptr;
        }
        if (desc->max_step_milliseconds == 0 ||
            desc->max_step_milliseconds > 60000) {
            return nullptr;
        }
        std::string actorTag;
        if (!ParseActorTag(desc->actor_tag, actorTag)) return nullptr;
        auto session = std::unique_ptr<AgentSession>(new (std::nothrow)
            AgentSession(desc->permission_mask,
                         desc->max_entities_per_transaction,
                         desc->max_step_milliseconds, std::move(actorTag)));
        if (!session) return nullptr;
        AgentSession* raw = session.get();
        {
            std::lock_guard<std::mutex> lock(g_SessionMutex);
            g_LiveSessions.insert(raw);
        }
        session.release();
        return raw;
    } catch (...) {
        return nullptr;
    }
}

ENGINE_AGENT_API void EngineAgent_Destroy(EngineAgentSessionHandle handle) {
    if (!handle) return;
    try {
        auto* session = static_cast<AgentSession*>(handle);
        bool found = false;
        {
            std::lock_guard<std::mutex> lock(g_SessionMutex);
            found = g_LiveSessions.erase(session) > 0;
        }
        if (found) delete session;
    } catch (...) {
        // Destroy is noexcept across the C boundary.
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetLastError(
    EngineAgentSessionHandle handle, EngineAgentErrorInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        AgentSession* session = FindSession(handle);
        if (!session) {
            out->status = ENGINE_AGENT_ERR_INVALID_HANDLE;
            return ENGINE_AGENT_ERR_INVALID_HANDLE;
        }
        const auto& error = session->LastError();
        out->status = error.status;
        out->audit_sequence = error.auditSequence;
        CopyFixedString(out->actor_tag, error.actorTag);
        CopyFixedString(out->message, error.message);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetActorTag(
    EngineAgentSessionHandle handle, char* out, int32_t cap) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    if (!out || cap <= 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        if (!CopyOutCString(session->ActorTag(), out, cap))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API EngineAgentEntityHandle EngineAgent_CreateEntity(
    EngineAgentSessionHandle handle, const char* name) {
    AgentSession* session = FindSession(handle);
    if (!session) return EngineAgentEntityHandle{0};
    try {
        uint64_t raw = 0;
        const int32_t status = session->CreateEntity(name, raw);
        session->RecordAudit("create_entity", status);
        if (status != ENGINE_AGENT_OK) {
            session->SetError(status, DefaultMessageFor(status));
            return EngineAgentEntityHandle{0};
        }
        return EngineAgentEntityHandle{raw};
    } catch (const std::exception& exception) {
        session->RecordAudit("create_entity",
                             ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          exception.what());
        return EngineAgentEntityHandle{0};
    } catch (...) {
        session->RecordAudit("create_entity",
                             ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          "unknown native exception");
        return EngineAgentEntityHandle{0};
    }
}

ENGINE_AGENT_API int32_t EngineAgent_DestroyEntity(
    EngineAgentSessionHandle handle, EngineAgentEntityHandle entity) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const int32_t status = session->DestroyEntity(entity.value);
        session->RecordAudit("destroy_entity", status);
        if (status != ENGINE_AGENT_OK) {
            session->SetError(status, DefaultMessageFor(status));
        }
        return status;
    } catch (const std::exception& exception) {
        session->RecordAudit("destroy_entity",
                             ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          exception.what());
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    } catch (...) {
        session->RecordAudit("destroy_entity",
                             ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          "unknown native exception");
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_IsEntityHandleValid(
    EngineAgentSessionHandle handle, EngineAgentEntityHandle entity) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        return session->IsEntityValid(entity.value) ? 1 : 0;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetEntityCount(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        return session->EntityCount();
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetAuditCount(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        return static_cast<int32_t>(session->Audits().size());
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetAuditEntry(
    EngineAgentSessionHandle handle, int32_t index,
    EngineAgentAuditEntry* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const auto& audits = session->Audits();
        if (index < 0 || static_cast<size_t>(index) >= audits.size())
            return ENGINE_AGENT_ERR_NOT_FOUND;
        const AgentAuditRecord& record = audits[static_cast<size_t>(index)];
        std::memset(out, 0, sizeof(*out));
        out->sequence = record.sequence;
        out->status = record.status;
        out->permission_mask = record.permissionMask;
        CopyFixedString(out->actor_tag, record.actorTag);
        CopyFixedString(out->action, record.action);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_CheckPermission(
    EngineAgentSessionHandle handle, uint32_t required_mask) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "check_permission",
                          [required_mask](AgentSession* s) {
                              return s->CheckPermission(required_mask);
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_GetPermissionMask(
    EngineAgentSessionHandle handle, uint32_t* out_mask) {
    if (!out_mask) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    *out_mask = session->PermissionMask();
    return ENGINE_AGENT_OK;
}

ENGINE_AGENT_API int32_t EngineAgent_SetProjectRoot(
    EngineAgentSessionHandle handle, const char* absolute_root) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "set_project_root",
                          [absolute_root](AgentSession* s) {
                              return s->SetProjectRoot(absolute_root);
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_ValidatePath(
    EngineAgentSessionHandle handle, const char* path, char* out,
    int32_t cap) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        std::string resolved;
        int32_t status = session->ValidatePath(path, resolved);
        if (status == ENGINE_AGENT_OK) {
            if (!out || cap <= 0 ||
                resolved.size() >= static_cast<size_t>(cap)) {
                status = ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            } else {
                std::memcpy(out, resolved.data(), resolved.size());
                out[resolved.size()] = '\0';
            }
        }
        session->RecordAudit("validate_path", status);
        if (status != ENGINE_AGENT_OK) {
            session->SetError(status, DefaultMessageFor(status));
        }
        return status;
    } catch (const std::exception& exception) {
        session->RecordAudit("validate_path",
                             ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          exception.what());
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    } catch (...) {
        session->RecordAudit("validate_path",
                             ENGINE_AGENT_ERR_RUNTIME_EXCEPTION);
        session->SetError(ENGINE_AGENT_ERR_RUNTIME_EXCEPTION,
                          "unknown native exception");
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_BeginTransaction(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "begin_transaction",
                          [](AgentSession* s) {
                              return s->BeginTransaction();
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_CommitTransaction(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "commit_transaction",
                          [](AgentSession* s) {
                              return s->CommitTransaction();
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_CancelTransaction(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "cancel_transaction",
                          [](AgentSession* s) {
                              return s->CancelTransaction();
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_RecordEntityModifications(
    EngineAgentSessionHandle handle, uint32_t count) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "record_entity_modifications",
                          [count](AgentSession* s) {
                              return s->RecordEntityModifications(count);
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_RecordStepTime(
    EngineAgentSessionHandle handle, uint32_t milliseconds) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "record_step_time",
                          [milliseconds](AgentSession* s) {
                              return s->RecordStepMilliseconds(milliseconds);
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_GetBudgetInfo(
    EngineAgentSessionHandle handle, EngineAgentBudgetInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        std::memset(out, 0, sizeof(*out));
        const AgentActionBudget& budget = session->Budget();
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->transaction_active = budget.IsTransactionActive() ? 1 : 0;
        out->modified_entities = budget.ModifiedEntitiesInTransaction();
        out->max_entities_per_transaction =
            budget.MaxEntitiesPerTransaction();
        out->last_step_milliseconds = budget.LastStepMilliseconds();
        out->max_step_milliseconds = budget.MaxStepMilliseconds();
        out->step_violations = budget.StepViolationCount();
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_NotifyHumanInput(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "human_preempt",
                          [](AgentSession* s) -> int32_t {
                              s->NoteHumanInput();
                              return ENGINE_AGENT_OK;
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_ClearPreemption(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "clear_preemption",
                          [](AgentSession* s) -> int32_t {
                              s->ClearPreemption();
                              return ENGINE_AGENT_OK;
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_IsPreempted(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        return session->IsPreempted() ? 1 : 0;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetSchemaCount(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        return static_cast<int32_t>(session->Schemas().ComponentCount());
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetSchemaInfo(
    EngineAgentSessionHandle handle, int32_t schema_index,
    EngineAgentSchemaInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const auto& catalog = session->Schemas();
        if (schema_index < 0 ||
            static_cast<size_t>(schema_index) >= catalog.ComponentCount()) {
            return ENGINE_AGENT_ERR_NOT_FOUND;
        }
        const AgentComponentSchema* schema =
            catalog.GetComponent(static_cast<size_t>(schema_index));
        if (!schema) return ENGINE_AGENT_ERR_NOT_FOUND;
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->field_count = static_cast<int32_t>(schema->fields.size());
        CopyFixedString(out->name, schema->name);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetSchemaFieldInfo(
    EngineAgentSessionHandle handle, int32_t schema_index,
    int32_t field_index, EngineAgentFieldInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const auto& catalog = session->Schemas();
        if (schema_index < 0 ||
            static_cast<size_t>(schema_index) >= catalog.ComponentCount()) {
            return ENGINE_AGENT_ERR_NOT_FOUND;
        }
        const AgentComponentSchema* schema =
            catalog.GetComponent(static_cast<size_t>(schema_index));
        if (!schema || field_index < 0 ||
            static_cast<size_t>(field_index) >= schema->fields.size()) {
            return ENGINE_AGENT_ERR_NOT_FOUND;
        }
        const AgentSchemaField& field =
            schema->fields[static_cast<size_t>(field_index)];
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->type = static_cast<uint8_t>(field.type);
        out->has_range = field.hasRange ? 1 : 0;
        out->required = field.required ? 1 : 0;
        out->reserved = 0;
        out->min_value = field.minValue;
        out->max_value = field.maxValue;
        CopyFixedString(out->name, field.name);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetActionCount(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        return static_cast<int32_t>(session->Actions().ActionCount());
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetActionInfo(
    EngineAgentSessionHandle handle, int32_t action_index,
    EngineAgentActionInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const auto& registry = session->Actions();
        if (action_index < 0 ||
            static_cast<size_t>(action_index) >= registry.ActionCount()) {
            return ENGINE_AGENT_ERR_NOT_FOUND;
        }
        const AgentActionDescriptor* action =
            registry.GetAction(static_cast<size_t>(action_index));
        if (!action) return ENGINE_AGENT_ERR_NOT_FOUND;
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->permission_mask = action->permissionMask;
        out->side_effects = action->sideEffects;
        out->reserved = 0;
        CopyFixedString(out->name, action->name);
        CopyFixedString(out->precondition, action->precondition);
        CopyFixedString(out->description, action->description);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_ConfigureStepper(
    EngineAgentSessionHandle handle, uint64_t seed, float fixed_dt) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "configure_stepper",
                          [seed, fixed_dt](AgentSession* s) {
                              return s->ConfigureStepper(seed, fixed_dt);
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_StepFrames(
    EngineAgentSessionHandle handle, uint32_t frames) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "step_frames",
                          [frames](AgentSession* s) {
                              return s->StepFrames(frames);
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_GetStepperInfo(
    EngineAgentSessionHandle handle, EngineAgentStepInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        std::memset(out, 0, sizeof(*out));
        const auto& stepper = session->Stepper();
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->configured = stepper.IsConfigured() ? 1 : 0;
        out->max_frames_per_call = stepper.MaxFramesPerCall();
        out->reserved = 0;
        out->seed = stepper.Seed();
        out->frame_index = stepper.FrameIndex();
        out->state_hash = stepper.StateHash();
        out->elapsed_seconds = stepper.ElapsedSeconds();
        out->fixed_dt = stepper.FixedDt();
        out->reserved2 = 0;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_ForkBranch(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "fork_branch", [](AgentSession* s) {
        return s->ForkBranch();
    });
}

ENGINE_AGENT_API int32_t EngineAgent_CommitBranch(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "commit_branch", [](AgentSession* s) {
        return s->CommitBranch();
    });
}

ENGINE_AGENT_API int32_t EngineAgent_RollbackBranch(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "rollback_branch", [](AgentSession* s) {
        return s->RollbackBranch();
    });
}

ENGINE_AGENT_API int32_t EngineAgent_GetBranchInfo(
    EngineAgentSessionHandle handle, EngineAgentBranchInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        std::memset(out, 0, sizeof(*out));
        const auto& branch = session->Branch();
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->depth = static_cast<uint32_t>(branch.Depth());
        out->max_depth = static_cast<uint32_t>(branch.MaxDepth());
        out->reserved = 0;
        out->modifications = branch.Modifications();
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_ClearDiffSummary(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "clear_diff_summary",
                          [](AgentSession* s) -> int32_t {
                              s->ClearDiffSummary();
                              return ENGINE_AGENT_OK;
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_GetDiffInfo(
    EngineAgentSessionHandle handle, EngineAgentDiffInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const AgentDiffSummary& diff = session->Diff();
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->entity_count = static_cast<uint32_t>(diff.entities.size());
        out->property_count = static_cast<uint32_t>(diff.properties.size());
        out->log_count = static_cast<uint32_t>(diff.logs.size());
        out->pass_count = static_cast<uint32_t>(diff.passes.size());
        out->reserved = 0;
        out->cpu_total_ms = diff.CpuTotalMs();
        out->gpu_total_ms = diff.GpuTotalMs();
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetDiffEntityInfo(
    EngineAgentSessionHandle handle, int32_t index,
    EngineAgentEntityDiffInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const AgentDiffSummary& diff = session->Diff();
        if (index < 0 || static_cast<size_t>(index) >= diff.entities.size())
            return ENGINE_AGENT_ERR_NOT_FOUND;
        const auto& entry = diff.entities[static_cast<size_t>(index)];
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->kind = static_cast<uint8_t>(entry.kind);
        out->handle = entry.handle;
        CopyFixedString(out->name, entry.name);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetDiffPropertyInfo(
    EngineAgentSessionHandle handle, int32_t index,
    EngineAgentPropertyDiffInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const AgentDiffSummary& diff = session->Diff();
        if (index < 0 ||
            static_cast<size_t>(index) >= diff.properties.size())
            return ENGINE_AGENT_ERR_NOT_FOUND;
        const auto& entry = diff.properties[static_cast<size_t>(index)];
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->reserved = 0;
        out->handle = entry.handle;
        CopyFixedString(out->entity_name, entry.entityName);
        CopyFixedString(out->property, entry.property);
        CopyFixedString(out->before_value, entry.before);
        CopyFixedString(out->after_value, entry.after);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetDiffLogInfo(
    EngineAgentSessionHandle handle, int32_t index,
    EngineAgentLogDiffInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const AgentDiffSummary& diff = session->Diff();
        if (index < 0 || static_cast<size_t>(index) >= diff.logs.size())
            return ENGINE_AGENT_ERR_NOT_FOUND;
        const auto& entry = diff.logs[static_cast<size_t>(index)];
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->level = entry.level;
        out->sequence = entry.sequence;
        CopyFixedString(out->category, entry.category);
        CopyFixedString(out->message, entry.message);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetDiffPassTimingInfo(
    EngineAgentSessionHandle handle, int32_t index,
    EngineAgentPassTimingInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const AgentDiffSummary& diff = session->Diff();
        if (index < 0 || static_cast<size_t>(index) >= diff.passes.size())
            return ENGINE_AGENT_ERR_NOT_FOUND;
        const auto& entry = diff.passes[static_cast<size_t>(index)];
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->is_gpu = entry.kind == engine_agent::AgentPassKind::Gpu ? 1u : 0u;
        out->milliseconds = entry.milliseconds;
        CopyFixedString(out->pass_name, entry.passName);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_RecordPassTiming(
    EngineAgentSessionHandle handle, const char* pass_name, int32_t is_gpu,
    double milliseconds) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    return GuardWithAudit(session, "record_pass_timing",
                          [pass_name, is_gpu, milliseconds](AgentSession* s) -> int32_t {
                              if (is_gpu != 0 && is_gpu != 1)
                                  return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
                              return s->RecordPassTiming(
                                  pass_name, is_gpu == 1, milliseconds);
                          });
}

ENGINE_AGENT_API int32_t EngineAgent_GetTraceCount(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        return static_cast<int32_t>(session->Trace().size());
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_ExportTraceJsonl(
    EngineAgentSessionHandle handle, char* out, int32_t cap) {
    if (!out || cap <= 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        std::string jsonl;
        if (!engine_agent::SerializeAgentTraceToJsonl(session->Trace(), jsonl))
            return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
        if (jsonl.size() + 1 > static_cast<size_t>(cap))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        std::memcpy(out, jsonl.data(), jsonl.size());
        out[jsonl.size()] = '\0';
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_ReplayStepperTraceJsonl(
    const char* jsonl, uint64_t* out_final_hash) {
    if (!jsonl || !out_final_hash) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::vector<engine_agent::AgentTraceRecord> records;
        if (!engine_agent::ParseAgentTraceFromJsonl(jsonl, records))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        uint64_t finalHash = 0;
        if (!engine_agent::ReplayAgentStepperTrace(records, finalHash))
            return ENGINE_AGENT_ERR_REPLAY_MISMATCH;
        *out_final_hash = finalHash;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

namespace {
AgentBatchTransform FromCAgentTransform(const EngineAgentTransform& in) {
    AgentBatchTransform out;
    out.position = Engine::Vec3(in.position[0], in.position[1], in.position[2]);
    out.rotation = Engine::Vec3(in.rotation[0], in.rotation[1], in.rotation[2]);
    out.scale = Engine::Vec3(in.scale[0], in.scale[1], in.scale[2]);
    return out;
}

EngineAgentTransform ToCAgentTransform(const AgentBatchTransform& in) {
    EngineAgentTransform out{};
    out.position[0] = in.position.x;
    out.position[1] = in.position.y;
    out.position[2] = in.position.z;
    out.rotation[0] = in.rotation.x;
    out.rotation[1] = in.rotation.y;
    out.rotation[2] = in.rotation.z;
    out.scale[0] = in.scale.x;
    out.scale[1] = in.scale.y;
    out.scale[2] = in.scale.z;
    return out;
}
}  // namespace

ENGINE_AGENT_API int32_t EngineAgent_BatchCreateEntities(
    EngineAgentSessionHandle handle, const EngineAgentBatchCreateDesc* items,
    uint32_t count, EngineAgentEntityHandle* out_handles) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    return GuardWithAudit(
        session, "batch_create_entities",
        [items, count, out_handles](AgentSession* s) -> int32_t {
            if (!items || count == 0 || count > kAgentCapiMaxBatchItems ||
                !out_handles) {
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            }
            std::vector<AgentBatchCreateItem> converted;
            converted.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                size_t nameLen = 0;
                if (!BoundedCStringLength(items[i].name,
                                          ENGINE_AGENT_SCHEMA_NAME_CAP,
                                          nameLen)) {
                    return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
                }
                AgentBatchCreateItem item;
                item.name.assign(items[i].name, nameLen);
                item.transform = FromCAgentTransform(items[i].transform);
                converted.push_back(std::move(item));
            }
            std::vector<uint64_t> created;
            const int32_t status = s->BatchCreateEntities(converted, created);
            if (status != ENGINE_AGENT_OK) return status;
            for (size_t i = 0; i < created.size(); ++i)
                out_handles[i].value = created[i];
            return ENGINE_AGENT_OK;
        });
}

ENGINE_AGENT_API int32_t EngineAgent_BatchSetTransforms(
    EngineAgentSessionHandle handle,
    const EngineAgentBatchTransformItem* items, uint32_t count) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    return GuardWithAudit(
        session, "batch_set_transforms",
        [items, count](AgentSession* s) -> int32_t {
            if (!items || count == 0 || count > kAgentCapiMaxBatchItems)
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            std::vector<AgentBatchTransformUpdate> updates;
            updates.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                AgentBatchTransformUpdate update;
                update.handle = items[i].handle;
                update.transform = FromCAgentTransform(items[i].transform);
                updates.push_back(update);
            }
            return s->BatchSetTransforms(updates);
        });
}

ENGINE_AGENT_API int32_t EngineAgent_BatchSetProperties(
    EngineAgentSessionHandle handle,
    const EngineAgentBatchPropertyItem* items, uint32_t count) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    return GuardWithAudit(
        session, "batch_set_properties",
        [items, count](AgentSession* s) -> int32_t {
            if (!items || count == 0 || count > kAgentCapiMaxBatchItems)
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            std::vector<AgentBatchPropertyUpdate> updates;
            updates.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                size_t keyLen = 0;
                size_t valueLen = 0;
                if (!BoundedCStringLength(items[i].key,
                                          ENGINE_AGENT_SCHEMA_NAME_CAP,
                                          keyLen) ||
                    !BoundedCStringLength(items[i].value,
                                          ENGINE_AGENT_PRECONDITION_CAP,
                                          valueLen)) {
                    return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
                }
                AgentBatchPropertyUpdate update;
                update.handle = items[i].handle;
                update.key.assign(items[i].key, keyLen);
                update.value.assign(items[i].value, valueLen);
                updates.push_back(std::move(update));
            }
            return s->BatchSetProperties(updates);
        });
}

ENGINE_AGENT_API int32_t EngineAgent_BatchAlignEntities(
    EngineAgentSessionHandle handle, const uint64_t* handles, uint32_t count,
    int32_t axis, float target_value) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    return GuardWithAudit(
        session, "batch_align_entities",
        [handles, count, axis, target_value](AgentSession* s) -> int32_t {
            if (!handles || count == 0 || count > kAgentCapiMaxBatchItems)
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            std::vector<uint64_t> values(handles, handles + count);
            return s->BatchAlignEntities(values, axis, target_value);
        });
}

ENGINE_AGENT_API int32_t EngineAgent_BatchScatterEntities(
    EngineAgentSessionHandle handle, const uint64_t* handles, uint32_t count,
    const float origin[3], const float spacing[3], int32_t columns) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    return GuardWithAudit(
        session, "batch_scatter_entities",
        [handles, count, origin, spacing, columns](AgentSession* s) -> int32_t {
            if (!handles || count == 0 || count > kAgentCapiMaxBatchItems ||
                !origin || !spacing) {
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            }
            std::vector<uint64_t> values(handles, handles + count);
            return s->BatchScatterEntities(
                values, Engine::Vec3(origin[0], origin[1], origin[2]),
                Engine::Vec3(spacing[0], spacing[1], spacing[2]), columns);
        });
}

ENGINE_AGENT_API int32_t EngineAgent_GetEntityTransform(
    EngineAgentSessionHandle handle, EngineAgentEntityHandle entity,
    EngineAgentTransform* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        AgentBatchTransform transform;
        const int32_t status =
            session->GetEntityTransform(entity.value, transform);
        if (status != ENGINE_AGENT_OK) return status;
        *out = ToCAgentTransform(transform);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetEntityProperty(
    EngineAgentSessionHandle handle, EngineAgentEntityHandle entity,
    const char* key, char* out, int32_t cap) {
    if (!out || cap <= 0 || !key)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        std::string value;
        const int32_t status = session->GetEntityProperty(entity.value, key,
                                                          value);
        if (status != ENGINE_AGENT_OK) return status;
        if (value.size() + 1 > static_cast<size_t>(cap) ||
            !CopyOutCString(value, out, cap)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_PiePlay(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "pie_play", [](AgentSession* s) {
        return s->PiePlay();
    });
}

ENGINE_AGENT_API int32_t EngineAgent_PiePause(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "pie_pause", [](AgentSession* s) {
        return s->PiePause();
    });
}

ENGINE_AGENT_API int32_t EngineAgent_PieStep(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "pie_step", [](AgentSession* s) {
        return s->PieStep();
    });
}

ENGINE_AGENT_API int32_t EngineAgent_PieStop(
    EngineAgentSessionHandle handle) {
    AgentSession* session = FindSession(handle);
    return GuardWithAudit(session, "pie_stop", [](AgentSession* s) {
        return s->PieStop();
    });
}

ENGINE_AGENT_API int32_t EngineAgent_PieInjectInput(
    EngineAgentSessionHandle handle, const EngineAgentInputEventDesc* events,
    uint32_t count) {
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    return GuardWithAudit(
        session, "pie_inject_input",
        [events, count](AgentSession* s) -> int32_t {
            if (!events || count == 0)
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            if (count > engine_agent::kAgentPieInputQueueCapacity)
                return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
            std::vector<engine_agent::AgentInputEvent> converted;
            converted.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                const EngineAgentInputEventDesc& desc = events[i];
                engine_agent::AgentInputEvent event;
                event.code = desc.code;
                event.value = desc.value;
                event.device =
                    static_cast<engine_agent::AgentInputDevice>(desc.device);
                event.action =
                    static_cast<engine_agent::AgentInputAction>(desc.action);
                if (!engine_agent::ValidateAgentInputEvent(event))
                    return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
                converted.push_back(event);
            }
            const int32_t perm =
                s->CheckPermission(ENGINE_AGENT_PERMISSION_RUNTIME_PLAY);
            if (perm != ENGINE_AGENT_OK) return perm;
            if (s->IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
            if (s->Pie().PendingInputCount() + count >
                engine_agent::kAgentPieInputQueueCapacity) {
                return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
            }
            for (const auto& event : converted) {
                const int32_t status = s->PieInjectInput(event);
                if (status != ENGINE_AGENT_OK) return status;
            }
            return ENGINE_AGENT_OK;
        });
}

ENGINE_AGENT_API int32_t EngineAgent_GetPieInfo(
    EngineAgentSessionHandle handle, EngineAgentPieInfo* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentSession* session = FindSession(handle);
    if (!session) return ENGINE_AGENT_ERR_INVALID_HANDLE;
    try {
        const engine_agent::AgentPieController& pie = session->Pie();
        std::memset(out, 0, sizeof(*out));
        out->struct_size = static_cast<uint32_t>(sizeof(*out));
        out->state = static_cast<int32_t>(pie.State());
        out->step_requested = pie.IsStepRequested() ? 1u : 0u;
        out->reserved = 0;
        out->frame_index = pie.FrameIndex();
        out->play_count = pie.PlayCount();
        out->stop_count = pie.StopCount();
        out->input_pending = pie.PendingInputCount();
        out->input_consumed = pie.ConsumedInputCount();
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

/* ── Spatial / health oracle C ABI (AI-6.1 / ABI v1.9) ─────────────── */

#include "engine_agent/AgentSpatialOracle.h"
#include "engine_agent/AgentHealthOracle.h"

namespace {

using engine_agent::AgentAabb;
using engine_agent::AgentAabbPair;
using engine_agent::AgentAabbPenetration;
using engine_agent::AgentHealthEntity;
using engine_agent::AgentHealthIssue;
using engine_agent::AgentHealthQuery;
using engine_agent::AgentHealthShaderError;
using engine_agent::AgentRaycastHit;
using engine_agent::AgentSpatialEntity;

Engine::Vec3 ToOracleVec3(const EngineAgentVec3& value) {
    return Engine::Vec3(value.x, value.y, value.z);
}

EngineAgentVec3 FromOracleVec3(const Engine::Vec3& value) {
    return EngineAgentVec3{value.x, value.y, value.z};
}

AgentAabb ToOracleAabb(const EngineAgentAabb& value) {
    AgentAabb box;
    box.min = ToOracleVec3(value.min);
    box.max = ToOracleVec3(value.max);
    return box;
}

bool ValidateSpatialEntityArray(const EngineAgentSpatialEntity* entities,
                                uint32_t count, uint32_t maxCount) {
    if (count > maxCount) return false;
    if (count > 0 && !entities) return false;
    return true;
}

bool CollectSpatialEntities(const EngineAgentSpatialEntity* entities,
                            uint32_t count, uint32_t maxCount,
                            std::vector<AgentSpatialEntity>& out) {
    if (!ValidateSpatialEntityArray(entities, count, maxCount)) return false;
    out.clear();
    out.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        AgentSpatialEntity entity;
        entity.id = entities[i].id;
        entity.bounds = ToOracleAabb(entities[i].bounds);
        out.push_back(entity);
    }
    return true;
}

bool ValidateOracleArrayOutput(const void* out, uint32_t capacity,
                               const uint32_t* outCount) {
    if (!outCount) return false;
    if (!out && capacity != 0) return false;
    return true;
}

template <typename T>
int32_t WriteOracleArray(const std::vector<T>& result, T* out,
                         uint32_t capacity, uint32_t* outCount) {
    if (!outCount) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (!out && capacity != 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (out && result.size() > capacity)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (out && !result.empty()) {
        std::memcpy(out, result.data(), result.size() * sizeof(T));
    }
    *outCount = static_cast<uint32_t>(result.size());
    return ENGINE_AGENT_OK;
}

bool ReadBoundedFixedCString(const char* data, size_t capacity,
                             std::string& out) {
    if (!data || capacity == 0) return false;
    const char* end = static_cast<const char*>(std::memchr(data, '\0', capacity));
    if (!end) return false;
    out.assign(data, static_cast<size_t>(end - data));
    return true;
}

bool WriteBoundedFixedCString(char* dest, size_t capacity,
                              const std::string& source) {
    if (!dest || capacity == 0 || source.size() >= capacity) return false;
    std::memset(dest, 0, capacity);
    if (!source.empty()) std::memcpy(dest, source.data(), source.size());
    return true;
}

}  // namespace

ENGINE_AGENT_API int32_t EngineAgent_SpatialRaycast(
    const EngineAgentVec3* origin, const EngineAgentVec3* direction,
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    float max_distance, EngineAgentRaycastHit* out_hits, uint32_t capacity,
    uint32_t* out_count) {
    if (!origin || !direction ||
        !ValidateOracleArrayOutput(out_hits, capacity, out_count)) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    try {
        std::vector<AgentSpatialEntity> converted;
        if (!CollectSpatialEntities(entities, entity_count,
                                    ENGINE_AGENT_SPATIAL_MAX_ENTITIES,
                                    converted)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::vector<AgentRaycastHit> hits;
        if (!engine_agent::BatchRaycastAgentAabbs(
                ToOracleVec3(*origin), ToOracleVec3(*direction), converted,
                max_distance, hits)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::vector<EngineAgentRaycastHit> output;
        output.reserve(hits.size());
        for (const AgentRaycastHit& hit : hits) {
            EngineAgentRaycastHit entry{};
            entry.id = hit.id;
            entry.distance = hit.distance;
            entry.point = FromOracleVec3(hit.point);
            entry.normal = FromOracleVec3(hit.normal);
            entry.reserved = 0;
            output.push_back(entry);
        }
        return WriteOracleArray(output, out_hits, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindAabbOverlaps(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    EngineAgentAabbPair* out_pairs, uint32_t capacity, uint32_t* out_count) {
    if (!ValidateOracleArrayOutput(out_pairs, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::vector<AgentSpatialEntity> converted;
        if (!CollectSpatialEntities(entities, entity_count,
                                    ENGINE_AGENT_SPATIAL_MAX_PAIR_ENTITIES,
                                    converted)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::vector<AgentAabbPair> pairs;
        if (!engine_agent::FindAgentAabbOverlaps(converted, pairs))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        std::vector<EngineAgentAabbPair> output;
        output.reserve(pairs.size());
        for (const AgentAabbPair& pair : pairs)
            output.push_back(EngineAgentAabbPair{pair.a, pair.b});
        return WriteOracleArray(output, out_pairs, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindAabbPenetrations(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    EngineAgentAabbPenetration* out_penetrations, uint32_t capacity,
    uint32_t* out_count) {
    if (!ValidateOracleArrayOutput(out_penetrations, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::vector<AgentSpatialEntity> converted;
        if (!CollectSpatialEntities(entities, entity_count,
                                    ENGINE_AGENT_SPATIAL_MAX_PAIR_ENTITIES,
                                    converted)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::vector<AgentAabbPenetration> penetrations;
        if (!engine_agent::FindAgentAabbPenetrations(converted,
                                                     penetrations)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::vector<EngineAgentAabbPenetration> output;
        output.reserve(penetrations.size());
        for (const AgentAabbPenetration& penetration : penetrations) {
            EngineAgentAabbPenetration entry{};
            entry.a = penetration.a;
            entry.b = penetration.b;
            entry.normal = FromOracleVec3(penetration.normal);
            entry.depth = penetration.depth;
            output.push_back(entry);
        }
        return WriteOracleArray(output, out_penetrations, capacity,
                                out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindFloatingEntities(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    float ground_y, float tolerance, uint64_t* out_ids, uint32_t capacity,
    uint32_t* out_count) {
    if (!ValidateOracleArrayOutput(out_ids, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::vector<AgentSpatialEntity> converted;
        if (!CollectSpatialEntities(entities, entity_count,
                                    ENGINE_AGENT_SPATIAL_MAX_ENTITIES,
                                    converted)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::vector<uint64_t> floating;
        if (!engine_agent::FindFloatingAgentAabbs(converted, ground_y,
                                                  tolerance, floating)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        return WriteOracleArray(floating, out_ids, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SpatialIsSupported(
    const EngineAgentAabb* box, uint64_t self_id,
    const EngineAgentSpatialEntity* others, uint32_t other_count,
    float ground_y, float tolerance, int32_t* out_supported) {
    if (!box || !out_supported) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::vector<AgentSpatialEntity> converted;
        if (!CollectSpatialEntities(others, other_count,
                                    ENGINE_AGENT_SPATIAL_MAX_ENTITIES,
                                    converted)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        const AgentAabb boxValue = ToOracleAabb(*box);
        if (!engine_agent::IsValidAgentAabb(boxValue) ||
            !std::isfinite(ground_y) || !std::isfinite(tolerance) ||
            tolerance < 0.0f) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        const bool supported = engine_agent::IsAgentAabbSupported(
            boxValue, self_id, converted, ground_y, tolerance);
        *out_supported = supported ? 1 : 0;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SpatialClassifyRelation(
    const EngineAgentAabb* subject, const EngineAgentAabb* reference,
    const EngineAgentVec3* view_forward, uint8_t* out_relation) {
    if (!subject || !reference || !view_forward || !out_relation)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        engine_agent::AgentRelativeRelation relation =
            engine_agent::AgentRelativeRelation::Disjoint;
        if (!engine_agent::ClassifyAgentRelativeRelation(
                ToOracleAabb(*subject), ToOracleAabb(*reference),
                ToOracleVec3(*view_forward), relation)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        *out_relation = static_cast<uint8_t>(relation);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SpatialFindAabbsInFrustum(
    const EngineAgentSpatialEntity* entities, uint32_t entity_count,
    const float column_major_view_projection[16], uint64_t* out_ids,
    uint32_t capacity, uint32_t* out_count) {
    if (!column_major_view_projection ||
        !ValidateOracleArrayOutput(out_ids, capacity, out_count)) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    try {
        std::vector<AgentSpatialEntity> converted;
        if (!CollectSpatialEntities(entities, entity_count,
                                    ENGINE_AGENT_SPATIAL_MAX_ENTITIES,
                                    converted)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        engine_agent::AgentFrustum frustum;
        if (!engine_agent::BuildAgentFrustumFromViewProjection(
                column_major_view_projection, frustum)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::vector<uint64_t> visible;
        if (!engine_agent::FindAgentAabbsInFrustum(converted, frustum,
                                                   visible)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        return WriteOracleArray(visible, out_ids, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SpatialQueryOcclusion(
    const EngineAgentVec3* observer, const EngineAgentAabb* target,
    const EngineAgentSpatialEntity* occluders, uint32_t occluder_count,
    EngineAgentSpatialOcclusion* out_occlusion) {
    if (!observer || !target || !out_occlusion)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::vector<AgentSpatialEntity> converted;
        if (!CollectSpatialEntities(occluders, occluder_count,
                                    ENGINE_AGENT_SPATIAL_MAX_ENTITIES,
                                    converted)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        bool occluded = false;
        uint64_t occluder_id = 0;
        float distance = 0.0f;
        if (!engine_agent::QueryAgentAabbOcclusion(
                ToOracleVec3(*observer), ToOracleAabb(*target), converted,
                occluded, &occluder_id, &distance)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::memset(out_occlusion, 0, sizeof(*out_occlusion));
        out_occlusion->struct_size =
            static_cast<uint32_t>(sizeof(*out_occlusion));
        out_occlusion->occluded = occluded ? 1u : 0u;
        out_occlusion->occluder_id = occluder_id;
        out_occlusion->distance = distance;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_HealthCollectIssues(
    const EngineAgentHealthEntity* entities, uint32_t entity_count,
    const EngineAgentHealthShaderError* shader_errors,
    uint32_t shader_error_count, float scale_min, float scale_max,
    float max_uv_stretch, EngineAgentHealthIssueDesc* out_issues,
    uint32_t capacity, uint32_t* out_count) {
    if (!ValidateOracleArrayOutput(out_issues, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (entity_count > ENGINE_AGENT_HEALTH_MAX_ENTITIES ||
        shader_error_count > ENGINE_AGENT_HEALTH_MAX_SHADER_ERRORS ||
        (entity_count > 0 && !entities) ||
        (shader_error_count > 0 && !shader_errors)) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    try {
        AgentHealthQuery query;
        query.scaleMin = scale_min;
        query.scaleMax = scale_max;
        query.maxUvStretch = max_uv_stretch;
        query.entities.reserve(entity_count);
        for (uint32_t i = 0; i < entity_count; ++i) {
            const EngineAgentHealthEntity& source = entities[i];
            AgentHealthEntity entity;
            entity.entityId = source.entity_id;
            if (!ReadBoundedFixedCString(source.name, sizeof(source.name),
                                         entity.name) ||
                entity.name.size() >
                    engine_agent::kAgentHealthNameMaxLength) {
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            }
            entity.scale = Engine::Vec3(source.scale[0], source.scale[1],
                                        source.scale[2]);
            entity.missingAssetRefs = source.missing_asset_refs;
            entity.brokenAssetRefs = source.broken_asset_refs;
            entity.zeroWeightVertices = source.zero_weight_vertices;
            entity.nonNormalizedWeightVertices =
                source.non_normalized_weight_vertices;
            entity.uvOverlapCount = source.uv_overlap_count;
            entity.uvMaxStretch = source.uv_max_stretch;
            entity.flippedNormals = source.flipped_normals;
            entity.nonManifoldEdges = source.non_manifold_edges;
            query.entities.push_back(std::move(entity));
        }
        query.shaderErrors.reserve(shader_error_count);
        for (uint32_t i = 0; i < shader_error_count; ++i) {
            const EngineAgentHealthShaderError& source = shader_errors[i];
            AgentHealthShaderError error;
            error.nodeId = source.node_id;
            if (!ReadBoundedFixedCString(source.message,
                                         sizeof(source.message),
                                         error.message) ||
                error.message.empty() ||
                error.message.size() >
                    engine_agent::kAgentHealthDetailMaxLength) {
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            }
            query.shaderErrors.push_back(std::move(error));
        }
        if (!engine_agent::ValidateAgentHealthQuery(query))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        std::vector<AgentHealthIssue> issues;
        if (!engine_agent::CollectAgentHealthIssues(query, issues))
            return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
        std::vector<EngineAgentHealthIssueDesc> output;
        output.reserve(issues.size());
        for (const AgentHealthIssue& issue : issues) {
            EngineAgentHealthIssueDesc entry{};
            entry.entity_id = issue.entityId;
            entry.severity = static_cast<uint8_t>(issue.severity);
            entry.code = static_cast<uint8_t>(issue.code);
            entry.reserved = 0;
            if (!WriteBoundedFixedCString(entry.subject, sizeof(entry.subject),
                                          issue.subject) ||
                !WriteBoundedFixedCString(entry.detail, sizeof(entry.detail),
                                          issue.detail) ||
                !WriteBoundedFixedCString(
                    entry.suggested_action_id,
                    sizeof(entry.suggested_action_id),
                    issue.suggestedActionId)) {
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            }
            entry.reserved2 = 0;
            output.push_back(entry);
        }
        return WriteOracleArray(output, out_issues, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

/* ── Zero-copy frame observation C ABI (AI-6.2 / ABI v1.10) ──────────── */

#include "engine_agent/AgentFrameObservation.h"
#include <limits>

namespace {

std::mutex g_FrameObserverMutex;
std::unordered_set<engine_agent::AgentFrameObserver*> g_LiveFrameObservers;

bool FrameSurfacePitchFits(const EngineAgentFrameSurface& surface) {
    return surface.row_pitch_bytes <=
           static_cast<uint64_t>((std::numeric_limits<size_t>::max)());
}

engine_agent::AgentFrameSurface ToAgentFrameSurface(
    const EngineAgentFrameSurface& source) {
    engine_agent::AgentFrameSurface surface;
    surface.data = source.data == 0
                       ? nullptr
                       : reinterpret_cast<const uint8_t*>(
                             static_cast<uintptr_t>(source.data));
    surface.width = source.width;
    surface.height = source.height;
    surface.rowPitchBytes = static_cast<size_t>(source.row_pitch_bytes);
    return surface;
}

}  // namespace

ENGINE_AGENT_API EngineAgentFrameObserverHandle
EngineAgent_CreateFrameObserver(void) {
    auto* observer =
        new (std::nothrow) engine_agent::AgentFrameObserver();
    if (!observer) return nullptr;
    try {
        std::lock_guard<std::mutex> lock(g_FrameObserverMutex);
        g_LiveFrameObservers.insert(observer);
    } catch (...) {
        delete observer;
        return nullptr;
    }
    return static_cast<EngineAgentFrameObserverHandle>(observer);
}

ENGINE_AGENT_API void EngineAgent_DestroyFrameObserver(
    EngineAgentFrameObserverHandle handle) {
    if (!handle) return;
    auto* observer = static_cast<engine_agent::AgentFrameObserver*>(handle);
    bool owned = false;
    try {
        std::lock_guard<std::mutex> lock(g_FrameObserverMutex);
        auto it = g_LiveFrameObservers.find(observer);
        if (it != g_LiveFrameObservers.end()) {
            g_LiveFrameObservers.erase(it);
            owned = true;
        }
    } catch (...) {
        return;
    }
    if (owned) delete observer;
}

ENGINE_AGENT_API int32_t EngineAgent_FrameObserverObserve(
    EngineAgentFrameObserverHandle handle, const EngineAgentFrameSource* source,
    uint32_t requested_mask, uint32_t roi_x, uint32_t roi_y,
    uint32_t roi_width, uint32_t roi_height, uint32_t downsample,
    EngineAgentFrameObservation* out_observation) {
    if (!source || !out_observation) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_FrameObserverMutex);
        auto* observer =
            static_cast<engine_agent::AgentFrameObserver*>(handle);
        if (!handle || g_LiveFrameObservers.find(observer) ==
                           g_LiveFrameObservers.end()) {
            return ENGINE_AGENT_ERR_INVALID_HANDLE;
        }
        if (!FrameSurfacePitchFits(source->color) ||
            !FrameSurfacePitchFits(source->depth) ||
            !FrameSurfacePitchFits(source->object_id) ||
            !FrameSurfacePitchFits(source->normal) ||
            !FrameSurfacePitchFits(source->velocity)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        engine_agent::AgentFrameSource nativeSource;
        nativeSource.frameId = source->frame_id;
        nativeSource.width = source->width;
        nativeSource.height = source->height;
        nativeSource.color = ToAgentFrameSurface(source->color);
        nativeSource.depth = ToAgentFrameSurface(source->depth);
        nativeSource.objectId = ToAgentFrameSurface(source->object_id);
        nativeSource.normal = ToAgentFrameSurface(source->normal);
        nativeSource.velocity = ToAgentFrameSurface(source->velocity);
        engine_agent::AgentFrameObservation observation{};
        if (!observer->Observe(nativeSource, requested_mask, roi_x, roi_y,
                               roi_width, roi_height, downsample,
                               observation)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        EngineAgentFrameObservation output{};
        output.struct_size = static_cast<uint32_t>(sizeof(output));
        output.requested_mask = observation.requestedMask;
        output.full_width = observation.fullWidth;
        output.full_height = observation.fullHeight;
        output.roi_x = observation.roiX;
        output.roi_y = observation.roiY;
        output.roi_width = observation.roiWidth;
        output.roi_height = observation.roiHeight;
        output.downsample = observation.downsample;
        output.complete = observation.complete ? 1u : 0u;
        output.frame_id = observation.frameId;
        for (uint32_t i = 0; i < engine_agent::kAgentFrameChannelCount; ++i) {
            const engine_agent::AgentFrameChannelView& view =
                observation.channels[i];
            EngineAgentFrameChannelView& target = output.channels[i];
            target.channel = static_cast<uint32_t>(view.channel);
            target.element_bytes = view.elementBytes;
            target.data = static_cast<uint64_t>(
                reinterpret_cast<uintptr_t>(view.data));
            target.width = view.width;
            target.height = view.height;
            target.row_stride_bytes =
                static_cast<uint64_t>(view.rowStrideBytes);
            target.pixel_stride_bytes =
                static_cast<uint64_t>(view.pixelStrideBytes);
            target.valid = view.valid ? 1u : 0u;
            target.reserved = 0u;
        }
        *out_observation = output;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_GetFrameObserverCount(
    EngineAgentFrameObserverHandle handle, uint64_t* out_count) {
    if (!out_count) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_FrameObserverMutex);
        auto* observer =
            static_cast<engine_agent::AgentFrameObserver*>(handle);
        if (!handle || g_LiveFrameObservers.find(observer) ==
                           g_LiveFrameObservers.end()) {
            return ENGINE_AGENT_ERR_INVALID_HANDLE;
        }
        *out_count = observer->ObservedCount();
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_ResetFrameObserver(
    EngineAgentFrameObserverHandle handle) {
    try {
        std::lock_guard<std::mutex> lock(g_FrameObserverMutex);
        auto* observer =
            static_cast<engine_agent::AgentFrameObserver*>(handle);
        if (!handle || g_LiveFrameObservers.find(observer) ==
                           g_LiveFrameObservers.end()) {
            return ENGINE_AGENT_ERR_INVALID_HANDLE;
        }
        observer->Reset();
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}
