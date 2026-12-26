#include "engine_agent/capi.h"

#include "AgentCore.h"

#include <cstring>
#include <exception>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_set>
#include <utility>

namespace {

using engine_agent::AgentAuditRecord;
using engine_agent::AgentSession;

std::mutex g_SessionMutex;
std::unordered_set<AgentSession*> g_LiveSessions;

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
            session->SetError(status, status == ENGINE_AGENT_ERR_INVALID_ARGUMENT
                                          ? "invalid entity name"
                                          : "entity creation rejected");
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
            session->SetError(status, "invalid or stale handle");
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
