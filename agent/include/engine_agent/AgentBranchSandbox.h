#pragma once

/**
 * @file AgentBranchSandbox.h
 * @brief Speculative branch sandbox (AI-1 / 9.444).
 *
 * Generic working-state sandbox with nested snapshots:
 *   Fork()     -> pushes a snapshot of the current working state
 *   Commit()   -> invokes the optional undo recorder with (before, after) and
 *                 drops the snapshot (caller records ONE undo command)
 *   Rollback() -> restores the most recent snapshot (move assignment, so
 *                 vector/map internals swap in O(1)) and drops it
 *
 * Working state is held in shared_ptr so external undo commands can hold a
 * weak_ptr to the live state and become safe no-ops after the owner dies.
 * Fail-closed: depth overflow, commit/rollback without a branch, and throwing
 * undo recorders reject without losing the active snapshot.
 */

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace engine_agent {

template <typename State>
class AgentSpeculativeBranchSandbox {
public:
    using UndoRecorder = std::function<void(State before, State after)>;

    explicit AgentSpeculativeBranchSandbox(State initial = {},
                                           size_t maxDepth = 8)
        : m_Working(std::make_shared<State>(std::move(initial))),
          m_MaxDepth(maxDepth == 0 ? 1 : maxDepth) {}

    State& Working() { return *m_Working; }
    const State& Working() const { return *m_Working; }
    std::shared_ptr<State> WorkingPtr() const { return m_Working; }

    size_t Depth() const { return m_Snapshots.size(); }
    size_t MaxDepth() const { return m_MaxDepth; }
    bool IsActive() const { return !m_Snapshots.empty(); }
    uint64_t Modifications() const { return m_Modifications; }
    void NoteModification() {
        if (IsActive()) ++m_Modifications;
    }
    void ResetModifications() { m_Modifications = 0; }

    bool Fork() {
        if (m_Snapshots.size() >= m_MaxDepth) return false;
        m_Snapshots.push_back(std::make_shared<State>(*m_Working));
        m_Modifications = 0;
        return true;
    }

    bool Commit(const UndoRecorder& recordUndo = {}) {
        if (m_Snapshots.empty()) return false;
        const State before = *m_Snapshots.back();
        const State after = *m_Working;
        try {
            if (recordUndo) recordUndo(std::move(before), std::move(after));
        } catch (...) {
            // Keep the snapshot active so the caller can still roll back.
            throw;
        }
        m_Snapshots.pop_back();
        if (m_Snapshots.empty()) m_Modifications = 0;
        return true;
    }

    bool Rollback() {
        if (m_Snapshots.empty()) return false;
        std::shared_ptr<State> snapshot = std::move(m_Snapshots.back());
        m_Snapshots.pop_back();
        *m_Working = std::move(*snapshot);
        if (m_Snapshots.empty()) m_Modifications = 0;
        return true;
    }

private:
    std::shared_ptr<State> m_Working;
    std::vector<std::shared_ptr<State>> m_Snapshots;
    size_t m_MaxDepth;
    uint64_t m_Modifications = 0;
};

}  // namespace engine_agent
