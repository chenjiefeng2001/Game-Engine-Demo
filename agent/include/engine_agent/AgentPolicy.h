#pragma once

/**
 * @file AgentPolicy.h
 * @brief Permissions, action budgets and human-preemption gate (AI-0 / 9.441).
 *
 * Pure policy logic shared by EngineAgentCore and unit tests. All methods are
 * fail-closed: invalid configuration or excess usage leaves the previous state
 * intact and returns false / a negative agent status.
 */

#include "engine_agent/capi.h"

#include <atomic>
#include <cstdint>

namespace engine_agent {

inline bool ValidateAgentPermissionMask(uint32_t mask) {
    return (mask & ~static_cast<uint32_t>(ENGINE_AGENT_PERMISSION_ALL)) == 0;
}

inline bool HasAgentPermission(uint32_t grantedMask, uint32_t requiredMask) {
    if (!ValidateAgentPermissionMask(grantedMask) ||
        !ValidateAgentPermissionMask(requiredMask)) {
        return false;
    }
    return (grantedMask & requiredMask) == requiredMask;
}

class AgentActionBudget {
public:
    explicit AgentActionBudget(uint32_t maxEntitiesPerTransaction = 1024,
                               uint32_t maxStepMilliseconds = 16)
        : m_MaxEntities(maxEntitiesPerTransaction),
          m_MaxStepMs(maxStepMilliseconds) {}

    bool Configure(uint32_t maxEntitiesPerTransaction,
                   uint32_t maxStepMilliseconds) {
        if (maxEntitiesPerTransaction == 0 ||
            maxEntitiesPerTransaction > 1000000 ||
            maxStepMilliseconds == 0 || maxStepMilliseconds > 60000) {
            return false;
        }
        m_MaxEntities = maxEntitiesPerTransaction;
        m_MaxStepMs = maxStepMilliseconds;
        return true;
    }

    uint32_t MaxEntitiesPerTransaction() const { return m_MaxEntities; }
    uint32_t MaxStepMilliseconds() const { return m_MaxStepMs; }
    bool IsTransactionActive() const { return m_TransactionActive; }
    uint32_t ModifiedEntitiesInTransaction() const {
        return m_ModifiedEntities;
    }
    uint32_t LastStepMilliseconds() const { return m_LastStepMs; }
    uint32_t StepViolationCount() const { return m_StepViolations; }

    bool BeginTransaction() {
        if (m_TransactionActive) return false;
        m_TransactionActive = true;
        m_ModifiedEntities = 0;
        return true;
    }

    /** Commits the current transaction and returns changed-entity count.
     *  Fails (returns false) when no transaction is active. */
    bool CommitTransaction(uint32_t& outModifiedEntities) {
        if (!m_TransactionActive) return false;
        outModifiedEntities = m_ModifiedEntities;
        m_TransactionActive = false;
        m_ModifiedEntities = 0;
        return true;
    }

    bool CancelTransaction() {
        if (!m_TransactionActive) return false;
        m_TransactionActive = false;
        m_ModifiedEntities = 0;
        return true;
    }

    bool CanModifyEntities(uint32_t count) const {
        if (!m_TransactionActive) return false;
        if (count > m_MaxEntities) return false;
        return m_ModifiedEntities <= m_MaxEntities - count;
    }

    bool RecordModifiedEntities(uint32_t count) {
        if (!CanModifyEntities(count)) return false;
        m_ModifiedEntities += count;
        return true;
    }

    /** Records a step duration; returns false (and increments violations)
     *  when it exceeds the configured maximum. Always records last value. */
    bool RecordStepMilliseconds(uint32_t milliseconds) {
        m_LastStepMs = milliseconds;
        if (milliseconds > m_MaxStepMs) {
            ++m_StepViolations;
            return false;
        }
        return true;
    }

private:
    uint32_t m_MaxEntities;
    uint32_t m_MaxStepMs;
    bool m_TransactionActive = false;
    uint32_t m_ModifiedEntities = 0;
    uint32_t m_LastStepMs = 0;
    uint32_t m_StepViolations = 0;
};

/** Human-first arbitration gate: human input preempts agent mutations until
 *  the host explicitly clears the token. */
class AgentPreemptionGate {
public:
    bool RequestPreempt() { return !m_Preempted.exchange(true); }
    bool Clear() { return m_Preempted.exchange(false); }
    bool IsPreempted() const {
        return m_Preempted.load(std::memory_order_acquire);
    }

private:
    std::atomic<bool> m_Preempted{false};
};

}  // namespace engine_agent
