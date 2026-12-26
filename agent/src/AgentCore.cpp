#include "AgentCore.h"

#include <utility>

namespace engine_agent {

AgentSession::AgentSession(uint32_t permissionMask,
                           uint32_t maxEntitiesPerTransaction,
                           uint32_t maxStepMilliseconds,
                           std::string actorTag)
    : m_PermissionMask(permissionMask),
      m_MaxEntitiesPerTransaction(maxEntitiesPerTransaction),
      m_MaxStepMilliseconds(maxStepMilliseconds),
      m_ActorTag(std::move(actorTag)) {}

uint64_t AgentSession::RecordAudit(const char* action, int32_t status) {
    AgentAuditRecord record;
    record.sequence = m_NextAuditSequence++;
    record.status = status;
    record.permissionMask = m_PermissionMask;
    record.actorTag = m_ActorTag;
    record.action = action ? action : "";
    m_Audit.push_back(std::move(record));
    while (m_Audit.size() > kAgentAuditCapacity) m_Audit.pop_front();
    return m_Audit.back().sequence;
}

void AgentSession::SetError(int32_t status, const char* message) {
    m_LastError.status = status;
    m_LastError.auditSequence =
        m_Audit.empty() ? 0 : m_Audit.back().sequence;
    m_LastError.actorTag = m_ActorTag;
    m_LastError.message = message ? message : "";
}

int32_t AgentSession::CreateEntity(const char* name, uint64_t& outRaw) {
    outRaw = 0;
    std::string resolvedName;
    if (name && name[0] != '\0') {
        const std::string requested(name);
        if (requested.size() > kAgentMaxEntityNameLength) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        resolvedName = requested;
    } else {
        resolvedName = "Entity_" + std::to_string(m_NextEntitySerial++);
    }
    uint64_t raw = 0;
    if (!m_EntityHandles.Create(raw)) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    m_EntityNames.emplace(raw, std::move(resolvedName));
    outRaw = raw;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::DestroyEntity(uint64_t raw) {
    if (!m_EntityHandles.Validate(raw)) {
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    }
    if (!m_EntityHandles.Release(raw)) {
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    }
    m_EntityNames.erase(raw);
    return ENGINE_AGENT_OK;
}

}  // namespace engine_agent
