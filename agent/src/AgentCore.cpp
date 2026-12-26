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
      m_ActorTag(std::move(actorTag)),
      m_Budget(maxEntitiesPerTransaction, maxStepMilliseconds) {
    RegisterBuiltInAgentCatalog(m_SchemaCatalog, m_ActionRegistry);
}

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

int32_t AgentSession::CheckPermission(uint32_t requiredMask) const {
    if (!ValidateAgentPermissionMask(requiredMask) ||
        !ValidateAgentPermissionMask(m_PermissionMask)) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    if (requiredMask == 0) return ENGINE_AGENT_OK;
    return HasAgentPermission(m_PermissionMask, requiredMask)
               ? ENGINE_AGENT_OK
               : ENGINE_AGENT_ERR_PERMISSION_DENIED;
}

int32_t AgentSession::SetProjectRoot(const char* absoluteRoot) {
    if (!absoluteRoot || absoluteRoot[0] == '\0')
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    Engine::Content::ProjectRoot root;
    Engine::Content::PathError error = Engine::Content::PathError::None;
    std::string diagnostic;
    if (!Engine::Content::ProjectRoot::Create(absoluteRoot, &root, &error,
                                              &diagnostic)) {
        return ENGINE_AGENT_ERR_PATH_REJECTED;
    }
    m_ProjectRoot = std::move(root);
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::ValidatePath(const char* path,
                                   std::string& outResolved) const {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_FILE_IO)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (!path) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (path[0] == '\0') return ENGINE_AGENT_ERR_PATH_REJECTED;
    if (!m_ProjectRoot.has_value()) return ENGINE_AGENT_ERR_PATH_REJECTED;
    const Engine::Content::PathResolution resolved =
        m_ProjectRoot->ResolveAny(path);
    if (!resolved.ok) return ENGINE_AGENT_ERR_PATH_REJECTED;
    outResolved = resolved.path;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::BeginTransaction() {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Budget.BeginTransaction()) return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::CommitTransaction() {
    uint32_t modified = 0;
    if (!m_Budget.CommitTransaction(modified)) return ENGINE_AGENT_ERR_NOT_FOUND;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::CancelTransaction() {
    if (!m_Budget.CancelTransaction()) return ENGINE_AGENT_ERR_NOT_FOUND;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::RecordEntityModifications(uint32_t count) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Budget.IsTransactionActive()) return ENGINE_AGENT_ERR_NOT_FOUND;
    if (!m_Budget.RecordModifiedEntities(count))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::RecordStepMilliseconds(uint32_t milliseconds) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Budget.RecordStepMilliseconds(milliseconds))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::ConfigureStepper(uint64_t seed, float fixedDt) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Stepper.Configure(seed, fixedDt))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::StepFrames(uint32_t frames) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Stepper.IsConfigured()) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (frames == 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (frames > m_Stepper.MaxFramesPerCall())
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    if (!m_Stepper.AdvanceFrames(frames))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::CreateEntity(const char* name, uint64_t& outRaw) {
    outRaw = 0;
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted && !m_Budget.CanModifyEntities(1))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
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
    if (budgeted && !m_Budget.RecordModifiedEntities(1)) {
        // Roll back the slot if the budget changed between check and commit.
        (void)m_EntityHandles.Release(raw);
        m_EntityNames.erase(raw);
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    outRaw = raw;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::DestroyEntity(uint64_t raw) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_EntityHandles.Validate(raw)) {
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    }
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted && !m_Budget.CanModifyEntities(1))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    if (!m_EntityHandles.Release(raw)) {
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    }
    m_EntityNames.erase(raw);
    if (budgeted) (void)m_Budget.RecordModifiedEntities(1);
    return ENGINE_AGENT_OK;
}

}  // namespace engine_agent
