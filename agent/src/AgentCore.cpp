#include "AgentCore.h"

#include "Engine/Core/Log.h"
#include "Engine/Core/LogRing.h"
#include "Engine/Editor/UndoSystem.h"

#include <memory>
#include <unordered_set>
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
    if (m_Pie.IsPaused()) {
        if (!m_Pie.IsStepRequested()) return ENGINE_AGENT_ERR_INVALID_STATE;
        if (frames != 1) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    if (!stepper.AdvanceFrames(frames))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    if (m_Pie.IsPlaying()) {
        (void)m_Pie.AdvanceFrames(frames);
    } else if (m_Pie.IsPaused()) {
        (void)m_Pie.AdvanceFrame();
    }
    CaptureLogRingWarnings();
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::PiePlay() {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (m_Branch.IsActive() || !m_Pie.IsStopped())
        return ENGINE_AGENT_ERR_INVALID_STATE;
    auto snapshot =
        std::make_shared<AgentBranchableState>(m_Branch.Working());
    if (!m_Pie.Play()) return ENGINE_AGENT_ERR_INVALID_STATE;
    m_PieEditSnapshot = std::move(snapshot);
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::PiePause() {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Pie.TogglePause()) return ENGINE_AGENT_ERR_INVALID_STATE;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::PieStep() {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!m_Pie.RequestStep()) return ENGINE_AGENT_ERR_INVALID_STATE;
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::PieStop() {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Pie.IsStopped()) return ENGINE_AGENT_OK;
    (void)m_Pie.Stop();
    if (m_PieEditSnapshot) {
        m_Branch.Working() = std::move(*m_PieEditSnapshot);
        m_PieEditSnapshot.reset();
    }
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::PieInjectInput(const AgentInputEvent& event) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_RUNTIME_PLAY)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (!ValidateAgentInputEvent(event))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (!m_Pie.EnqueueInput(event)) return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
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
    state.entityTransforms.emplace(raw, AgentBatchTransform{});
    if (budgeted && !m_Budget.RecordModifiedEntities(1)) {
        // Roll back the slot if the budget changed between check and commit.
        (void)state.entityHandles.Release(raw);
        state.entityNames.erase(raw);
        state.entityTransforms.erase(raw);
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
    state.entityTransforms.erase(raw);
    state.entityProperties.erase(raw);
    if (budgeted) (void)m_Budget.RecordModifiedEntities(1);
    (void)AddAgentEntityDiff(state.diff, raw, destroyedName,
                             AgentEntityChangeKind::Destroyed);
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

namespace {
constexpr uint32_t kAgentBatchMaxItems = 100000;

bool ValidateUniqueLiveHandles(const AgentBranchableState& state,
                               const std::vector<uint64_t>& handles,
                               size_t& outCount) {
    outCount = handles.size();
    if (handles.empty() || handles.size() > kAgentBatchMaxItems)
        return false;
    std::unordered_set<uint64_t> seen;
    seen.reserve(handles.size());
    for (uint64_t raw : handles) {
        if (!state.entityHandles.Validate(raw)) return false;
        if (!seen.insert(raw).second) return false;
    }
    return true;
}
}  // namespace

int32_t AgentSession::BatchCreateEntities(
    const std::vector<AgentBatchCreateItem>& items,
    std::vector<uint64_t>& outRawHandles) {
    outRawHandles.clear();
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (items.empty() || items.size() > kAgentBatchMaxItems)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentBranchableState& state = m_Branch.Working();
    for (const AgentBatchCreateItem& item : items) {
        if (item.name.size() > kAgentMaxEntityNameLength)
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        if (!IsValidAgentBatchTransform(item.transform))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    const size_t count = items.size();
    if (state.entityHandles.LiveCount() + count >
        state.entityHandles.MaxSlots()) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted && !m_Budget.CanModifyEntities(
                        static_cast<uint32_t>(count))) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }

    std::vector<uint64_t> created;
    created.reserve(count);
    auto rollback = [&]() {
        for (uint64_t raw : created) {
            (void)state.entityHandles.Release(raw);
            state.entityNames.erase(raw);
            state.entityTransforms.erase(raw);
            state.entityProperties.erase(raw);
        }
    };
    for (const AgentBatchCreateItem& item : items) {
        uint64_t raw = 0;
        if (!state.entityHandles.Create(raw)) {
            rollback();
            return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
        }
        created.push_back(raw);
        std::string name = item.name;
        if (name.empty()) {
            name = "Entity_" + std::to_string(state.nextEntitySerial++);
        }
        state.entityNames.emplace(raw, name);
        state.entityTransforms.emplace(raw, item.transform);
    }
    if (budgeted &&
        !m_Budget.RecordModifiedEntities(static_cast<uint32_t>(count))) {
        rollback();
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    for (size_t i = 0; i < created.size(); ++i) {
        (void)AddAgentEntityDiff(state.diff, created[i],
                                 state.entityNames[created[i]],
                                 AgentEntityChangeKind::Created);
    }
    m_Branch.NoteModification();
    outRawHandles = std::move(created);
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::BatchSetTransforms(
    const std::vector<AgentBatchTransformUpdate>& updates) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (updates.empty() || updates.size() > kAgentBatchMaxItems)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentBranchableState& state = m_Branch.Working();
    std::unordered_set<uint64_t> seen;
    seen.reserve(updates.size());
    for (const AgentBatchTransformUpdate& update : updates) {
        if (!state.entityHandles.Validate(update.handle) ||
            !seen.insert(update.handle).second) {
            return ENGINE_AGENT_ERR_INVALID_HANDLE;
        }
        if (!IsValidAgentBatchTransform(update.transform))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted && !m_Budget.CanModifyEntities(
                        static_cast<uint32_t>(updates.size()))) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    if (budgeted &&
        !m_Budget.RecordModifiedEntities(
            static_cast<uint32_t>(updates.size()))) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    for (const AgentBatchTransformUpdate& update : updates) {
        state.entityTransforms[update.handle] = update.transform;
    }
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::BatchSetProperties(
    const std::vector<AgentBatchPropertyUpdate>& updates) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    if (updates.empty() || updates.size() > kAgentBatchMaxItems)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    AgentBranchableState& state = m_Branch.Working();
    std::unordered_set<std::string> seenPairs;
    std::unordered_set<uint64_t> uniqueEntities;
    seenPairs.reserve(updates.size());
    for (const AgentBatchPropertyUpdate& update : updates) {
        if (!state.entityHandles.Validate(update.handle))
            return ENGINE_AGENT_ERR_INVALID_HANDLE;
        if (update.key.empty() ||
            update.key.size() > kAgentBatchPropertyKeyMaxLength ||
            update.value.size() > kAgentBatchPropertyValueMaxLength) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        std::string pair = std::to_string(update.handle);
        pair.push_back('\0');
        pair += update.key;
        if (!seenPairs.insert(std::move(pair)).second)
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        uniqueEntities.insert(update.handle);
    }
    const uint32_t entityCount =
        static_cast<uint32_t>(uniqueEntities.size());
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted && !m_Budget.CanModifyEntities(entityCount))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    if (budgeted && !m_Budget.RecordModifiedEntities(entityCount))
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    for (const AgentBatchPropertyUpdate& update : updates) {
        state.entityProperties[update.handle][update.key] = update.value;
    }
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::BatchAlignEntities(
    const std::vector<uint64_t>& rawHandles, int32_t axis,
    float targetValue) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    AgentBranchableState& state = m_Branch.Working();
    size_t count = 0;
    if (!ValidateUniqueLiveHandles(state, rawHandles, count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (axis < 0 || axis > 2 || !std::isfinite(targetValue))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted &&
        !m_Budget.CanModifyEntities(static_cast<uint32_t>(count))) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    if (budgeted &&
        !m_Budget.RecordModifiedEntities(static_cast<uint32_t>(count))) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    for (uint64_t raw : rawHandles) {
        AgentBatchTransform& transform = state.entityTransforms[raw];
        if (axis == 0) transform.position.x = targetValue;
        else if (axis == 1) transform.position.y = targetValue;
        else transform.position.z = targetValue;
    }
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::BatchScatterEntities(
    const std::vector<uint64_t>& rawHandles, const Vec3& origin,
    const Vec3& spacing, int32_t columns) {
    if (!HasAgentPermission(m_PermissionMask,
                            ENGINE_AGENT_PERMISSION_SCENE_AUTHORING)) {
        return ENGINE_AGENT_ERR_PERMISSION_DENIED;
    }
    if (m_Preemption.IsPreempted()) return ENGINE_AGENT_ERR_PREEMPTED;
    AgentBranchableState& state = m_Branch.Working();
    size_t count = 0;
    if (!ValidateUniqueLiveHandles(state, rawHandles, count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (!engine_agent::IsFiniteVec3(origin) ||
        !engine_agent::IsFiniteVec3(spacing) || columns <= 0)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    const bool budgeted = m_Budget.IsTransactionActive();
    if (budgeted &&
        !m_Budget.CanModifyEntities(static_cast<uint32_t>(count))) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    if (budgeted &&
        !m_Budget.RecordModifiedEntities(static_cast<uint32_t>(count))) {
        return ENGINE_AGENT_ERR_BUDGET_EXCEEDED;
    }
    for (size_t i = 0; i < rawHandles.size(); ++i) {
        AgentBatchTransform& transform =
            state.entityTransforms[rawHandles[i]];
        transform.position = ComputeAgentScatterPosition(
            static_cast<uint32_t>(i), origin, spacing, columns);
    }
    m_Branch.NoteModification();
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::GetEntityTransform(
    uint64_t raw, AgentBatchTransform& outTransform) const {
    const AgentBranchableState& state = m_Branch.Working();
    if (!state.entityHandles.Validate(raw))
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    const auto it = state.entityTransforms.find(raw);
    outTransform = it != state.entityTransforms.end()
                       ? it->second
                       : AgentBatchTransform{};
    return ENGINE_AGENT_OK;
}

int32_t AgentSession::GetEntityProperty(uint64_t raw, const char* key,
                                        std::string& outValue) const {
    const AgentBranchableState& state = m_Branch.Working();
    if (!state.entityHandles.Validate(raw))
        return ENGINE_AGENT_ERR_INVALID_HANDLE;
    if (!key || key[0] == '\0')
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    const auto entityIt = state.entityProperties.find(raw);
    if (entityIt == state.entityProperties.end())
        return ENGINE_AGENT_ERR_NOT_FOUND;
    const auto valueIt = entityIt->second.find(key);
    if (valueIt == entityIt->second.end()) return ENGINE_AGENT_ERR_NOT_FOUND;
    outValue = valueIt->second;
    return ENGINE_AGENT_OK;
}

}  // namespace engine_agent
