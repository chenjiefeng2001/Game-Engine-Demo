#include "AgentCore.h"

#include "Engine/Core/Log.h"
#include "Engine/Core/LogRing.h"
#include "Engine/Editor/UndoSystem.h"

#include <memory>
#include <utility>

namespace engine_agent {

namespace {

/// Single UndoManager command produced by a committed agent branch. Holds
/// weak_ptr so undo/redo after the session is destroyed is a safe no-op.
class AgentBranchCommand final : public Engine::UndoCommand {
public:
    AgentBranchCommand(std::string description,
                       std::weak_ptr<AgentBranchableState> target,
                       AgentBranchableState before, AgentBranchableState after)
        : m_Description(std::move(description)),
          m_Target(std::move(target)),
          m_Before(std::move(before)),
          m_After(std::move(after)) {}

    const char* GetDescription() const override {
        return m_Description.c_str();
    }

    void Execute() override {
        if (auto state = m_Target.lock()) *state = m_After;
    }

    void Undo() override {
        if (auto state = m_Target.lock()) *state = m_Before;
    }

private:
    std::string m_Description;
    std::weak_ptr<AgentBranchableState> m_Target;
    AgentBranchableState m_Before;
    AgentBranchableState m_After;
};

}  // namespace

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

    const AgentDeterministicStepController& stepper =
        m_Branch.Working().stepper;
    AgentTraceRecord trace;
    trace.sequence = m_NextTraceSequence++;
    trace.kind = static_cast<uint8_t>(AgentTraceRecordKind::Action);
    trace.status = status;
    trace.frameIndex = stepper.FrameIndex();
    trace.seed = stepper.Seed();
    trace.fixedDt = stepper.FixedDt();
    trace.stateHash = stepper.StateHash();
    trace.action = action ? action : "";
    trace.actorTag = m_ActorTag;
    trace.detail.clear();
    m_Trace.push_back(std::move(trace));
    if (m_Trace.size() > kAgentTraceMaxRecords) {
        m_Trace.erase(m_Trace.begin());
    }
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
    if (!m_Branch.Working().stepper.Configure(seed, fixedDt))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::StepFrames(uint32_t frames) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    AgentDeterministicStepController& stepper = m_Branch.Working().stepper;
    if (!stepper.IsConfigured()) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (frames == 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (frames > stepper.MaxFramesPerCall())
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    if (!stepper.AdvanceFrames(frames))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    CaptureLogRingWarnings();
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::RecordPassTiming(const char* passName, bool gpu,
                                       double milliseconds) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!passName || passName[0] == '\0')
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentDiffSummary& diff = m_Branch.Working().diff;
    if (!AddAgentPassTiming(diff, passName,
                            gpu ? AgentPassKind::Gpu : AgentPassKind::Cpu,
                            milliseconds)) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    return ENGINE_AGENT_OK;
}

void AgentSession::CaptureLogRingWarnings() {
    std::shared_ptr<Engine::LogRing> ring = Engine::Log::GetLogRing();
    if (!ring) return;
    AgentBranchableState& state = m_Branch.Working();
    Engine::EngineLogRecord records[Engine::kLogPollBatch];
    for (int batch = 0; batch < 4; ++batch) {
        Engine::LogRing::PollStats stats{};
        const size_t count = ring->Poll(state.lastLogSequence, records,
                                        Engine::kLogPollBatch, stats);
        if (count == 0) break;
        for (size_t i = 0; i < count; ++i) {
            const Engine::EngineLogRecord& record = records[i];
            if (record.sequence > state.lastLogSequence)
                state.lastLogSequence = record.sequence;
            if (!IsAgentLogSeverityCaptured(record.level)) continue;
            const std::string category(record.category,
                                       record.categoryLength);
            const std::string message(record.message, record.messageLength);
            (void)AddAgentLogDiff(state.diff, record.level, record.sequence,
                                  category, message);
        }
        if (count < Engine::kLogPollBatch) break;
    }
}

int32_t AgentSession::ForkBranch() {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Branch.Fork()) return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::CommitBranch() {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Branch.IsActive()) return ENGINE_AGENT_ERR_NOT_FOUND;
    const std::string description = "Agent branch commit (" + m_ActorTag + ")";
    const std::weak_ptr<AgentBranchableState> target =
        m_Branch.WorkingPtr();
    const bool committed = m_Branch.Commit(
        [&description, target](AgentBranchableState before,
                               AgentBranchableState after) {
            auto command = std::make_unique<AgentBranchCommand>(
                description, target, std::move(before), std::move(after));
            Engine::UndoManager::Get().GetGlobalStack().PushCommand(
                std::move(command));
        });
    return committed ? ENGINE_AGENT_OK : ENGINE_AGENT_ERR_NOT_FOUND;
}

int32_t AgentSession::RollbackBranch() {
    if (!m_Branch.Rollback()) return ENGINE_AGENT_ERR_NOT_FOUND;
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
    AgentBranchableState& state = m_Branch.Working();
    std::string resolvedName;
    if (name && name[0] != '\0') {
        const std::string requested(name);
        if (requested.size() > kAgentMaxEntityNameLength) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        resolvedName = requested;
    } else {
        resolvedName = "Entity_" + std::to_string(state.nextEntitySerial++);
    }
    uint64_t raw = 0;
    if (!state.entityHandles.Create(raw)) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    state.entityNames.emplace(raw, std::move(resolvedName));
    if (budgeted && !m_Budget.RecordModifiedEntities(1)) {
        // Roll back the slot if the budget changed between check and commit.
        (void)state.entityHandles.Release(raw);
        state.entityNames.erase(raw);
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    (void)AddAgentEntityDiff(state.diff, raw, state.entityNames[raw],
                             AgentEntityChangeKind::Created);
    m_Branch.NoteModification();
    outRaw = raw;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::DestroyEntity(uint64_t raw) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    AgentBranchableState& state = m_Branch.Working();
    if (!state.entityHandles.Validate(raw)) {
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    }
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted && !m_Budget.CanModifyEntities(1))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    const auto nameIt = state.entityNames.find(raw);
    const std::string destroyedName =
        nameIt != state.entityNames.end() ? nameIt->second : std::string();
    if (!state.entityHandles.Release(raw)) {
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    }
    state.entityNames.erase(raw);
    if (budgeted) (void)m_Budget.RecordModifiedEntities(1);
    (void)AddAgentEntityDiff(state.diff, raw, destroyedName,
                             AgentEntityChangeKind::Destroyed);
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

}  // namespace engine_agent
