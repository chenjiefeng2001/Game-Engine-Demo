#pragma once

/**
 * @file AgentCore.h
 * @brief Internal session core for EngineAgentCore (AI-0 / 9.440).
 */

#include "engine_agent/AgentHandles.h"

#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>

namespace engine_agent {

inline constexpr size_t kAgentAuditCapacity = 256;
inline constexpr size_t kAgentMaxEntityNameLength = 255;

struct AgentAuditRecord {
    uint64_t sequence = 0;
    int32_t status = ENGINE_AGENT_OK;
    uint32_t permissionMask = 0;
    std::string actorTag;
    std::string action;
};

struct AgentErrorRecord {
    int32_t status = ENGINE_AGENT_OK;
    uint64_t auditSequence = 0;
    std::string actorTag;
    std::string message;
};

class AgentSession {
public:
    AgentSession(uint32_t permissionMask,
                 uint32_t maxEntitiesPerTransaction,
                 uint32_t maxStepMilliseconds,
                 std::string actorTag);

    const std::string& ActorTag() const { return m_ActorTag; }
    uint32_t PermissionMask() const { return m_PermissionMask; }
    uint32_t MaxEntitiesPerTransaction() const {
        return m_MaxEntitiesPerTransaction;
    }
    uint32_t MaxStepMilliseconds() const { return m_MaxStepMilliseconds; }

    uint64_t RecordAudit(const char* action, int32_t status);
    void SetError(int32_t status, const char* message);

    const AgentErrorRecord& LastError() const { return m_LastError; }
    const std::deque<AgentAuditRecord>& Audits() const { return m_Audit; }

    int32_t CreateEntity(const char* name, uint64_t& outRaw);
    int32_t DestroyEntity(uint64_t raw);
    bool IsEntityValid(uint64_t raw) const {
        return m_EntityHandles.Validate(raw);
    }
    int32_t EntityCount() const {
        return static_cast<int32_t>(m_EntityHandles.LiveCount());
    }

private:
    uint32_t m_PermissionMask = 0;
    uint32_t m_MaxEntitiesPerTransaction = 0;
    uint32_t m_MaxStepMilliseconds = 0;
    std::string m_ActorTag;

    AgentHandleRegistry m_EntityHandles{ENGINE_AGENT_HANDLE_KIND_ENTITY,
                                         1048576};
    std::unordered_map<uint64_t, std::string> m_EntityNames;
    uint64_t m_NextEntitySerial = 1;

    std::deque<AgentAuditRecord> m_Audit;
    uint64_t m_NextAuditSequence = 1;
    AgentErrorRecord m_LastError;
};

}  // namespace engine_agent
