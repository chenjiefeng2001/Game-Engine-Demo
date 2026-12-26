#pragma once

/**
 * @file AgentCore.h
 * @brief Internal session core for EngineAgentCore (AI-0 / 9.440).
 */

#include "engine_agent/AgentHandles.h"
#include "engine_agent/AgentPolicy.h"
#include "engine_agent/AgentSchema.h"
#include "engine_agent/AgentDeterministicStep.h"
#include "engine_agent/AgentBranchSandbox.h"
#include "engine_agent/AgentDiffSummary.h"
#include "engine_agent/AgentTrace.h"
#include "engine_agent/AgentBatchTools.h"
#include "engine_agent/AgentPieControl.h"
#include "Engine/Core/Content/ProjectPaths.h"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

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

/// Branchable agent session state (snapshotted by AgentSpeculativeBranchSandbox).
struct AgentBranchableState {
    AgentHandleRegistry entityHandles{ENGINE_AGENT_HANDLE_KIND_ENTITY, 1048576};
    std::unordered_map<uint64_t, std::string> entityNames;
    std::unordered_map<uint64_t, AgentBatchTransform> entityTransforms;
    std::unordered_map<uint64_t, std::map<std::string, std::string>>
        entityProperties;
    uint64_t nextEntitySerial = 1;
    AgentDeterministicStepController stepper;
    AgentDiffSummary diff;
    uint64_t lastLogSequence = 0;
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

    int32_t CheckPermission(uint32_t requiredMask) const;
    int32_t SetProjectRoot(const char* absoluteRoot);
    int32_t ValidatePath(const char* path, std::string& outResolved) const;

    bool IsPreempted() const { return m_Preemption.IsPreempted(); }
    void NoteHumanInput() { (void)m_Preemption.RequestPreempt(); }
    void ClearPreemption() { (void)m_Preemption.Clear(); }

    int32_t BeginTransaction();
    int32_t CommitTransaction();
    int32_t CancelTransaction();
    int32_t RecordEntityModifications(uint32_t count);
    int32_t RecordStepMilliseconds(uint32_t milliseconds);
    const AgentActionBudget& Budget() const { return m_Budget; }

    const AgentSchemaCatalog& Schemas() const { return m_SchemaCatalog; }
    const AgentActionRegistry& Actions() const { return m_ActionRegistry; }

    int32_t ConfigureStepper(uint64_t seed, float fixedDt);
    int32_t StepFrames(uint32_t frames);
    const AgentDeterministicStepController& Stepper() const {
        return m_Branch.Working().stepper;
    }

    int32_t ForkBranch();
    int32_t CommitBranch();
    int32_t RollbackBranch();
    const AgentSpeculativeBranchSandbox<AgentBranchableState>& Branch() const {
        return m_Branch;
    }

    const std::vector<AgentTraceRecord>& Trace() const { return m_Trace; }

    const AgentDiffSummary& Diff() const { return m_Branch.Working().diff; }
    void ClearDiffSummary() { m_Branch.Working().diff = AgentDiffSummary{}; }
    int32_t RecordPassTiming(const char* passName, bool gpu,
                             double milliseconds);
    void CaptureLogRingWarnings();

    int32_t CreateEntity(const char* name, uint64_t& outRaw);
    int32_t DestroyEntity(uint64_t raw);

    int32_t BatchCreateEntities(const std::vector<AgentBatchCreateItem>& items,
                                std::vector<uint64_t>& outRawHandles);
    int32_t BatchSetTransforms(
        const std::vector<AgentBatchTransformUpdate>& updates);
    int32_t BatchSetProperties(
        const std::vector<AgentBatchPropertyUpdate>& updates);
    int32_t BatchAlignEntities(const std::vector<uint64_t>& rawHandles,
                               int32_t axis, float targetValue);
    int32_t BatchScatterEntities(const std::vector<uint64_t>& rawHandles,
                                 const Vec3& origin, const Vec3& spacing,
                                 int32_t columns);
    int32_t GetEntityTransform(uint64_t raw,
                               AgentBatchTransform& outTransform) const;
    int32_t GetEntityProperty(uint64_t raw, const char* key,
                              std::string& outValue) const;

    int32_t PiePlay();
    int32_t PiePause();
    int32_t PieStep();
    int32_t PieStop();
    int32_t PieInjectInput(const AgentInputEvent& event);
    const AgentPieController& Pie() const { return m_Pie; }
    bool IsEntityValid(uint64_t raw) const {
        return m_Branch.Working().entityHandles.Validate(raw);
    }
    int32_t EntityCount() const {
        return static_cast<int32_t>(
            m_Branch.Working().entityHandles.LiveCount());
    }

private:
    uint32_t m_PermissionMask = 0;
    uint32_t m_MaxEntitiesPerTransaction = 0;
    uint32_t m_MaxStepMilliseconds = 0;
    std::string m_ActorTag;
    AgentActionBudget m_Budget;
    AgentPreemptionGate m_Preemption;
    std::optional<Engine::Content::ProjectRoot> m_ProjectRoot;
    AgentSchemaCatalog m_SchemaCatalog;
    AgentActionRegistry m_ActionRegistry;

    AgentSpeculativeBranchSandbox<AgentBranchableState> m_Branch;
    AgentPieController m_Pie;
    std::shared_ptr<AgentBranchableState> m_PieEditSnapshot;

    std::deque<AgentAuditRecord> m_Audit;
    uint64_t m_NextAuditSequence = 1;
    std::vector<AgentTraceRecord> m_Trace;
    uint64_t m_NextTraceSequence = 1;
    AgentErrorRecord m_LastError;
};

}  // namespace engine_agent
