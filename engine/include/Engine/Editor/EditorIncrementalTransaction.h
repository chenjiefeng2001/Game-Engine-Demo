#pragma once

/**
 * @file EditorIncrementalTransaction.h
 * @brief Sparse incremental undo transactions and preview lifecycle (9.405).
 *
 * Pure logic shared by drag handles, brush strokes, the UV editor, material
 * graphs and the animation timeline. Edits record only the indices they touch
 * (never a full clone of the edited container), stay in a preview state until
 * one atomic commit, and can be cancelled to restore the exact original values.
 */

#include "Engine/Types.h"

#include <cstddef>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine {

    template <typename T>
    class SparseDeltaBuffer;

    /// One touched index with its value before the edit and after the edit.
    template <typename T>
    struct SparseDeltaEntry {
        size_t index = 0;
        T before{};
        T after{};
    };

    /// Immutable single-step change set produced by a committed transaction.
    template <typename T>
    class SparseDelta {
    public:
        bool Empty() const { return m_Entries.empty(); }
        size_t Size() const { return m_Entries.size(); }
        const std::vector<SparseDeltaEntry<T>>& Entries() const {
            return m_Entries;
        }

        /// True when every entry addresses an in-range, unique index of a
        /// container with @p targetSize elements.
        bool ValidFor(size_t targetSize) const {
            std::unordered_map<size_t, bool> seen;
            seen.reserve(m_Entries.size());
            for (const auto& entry : m_Entries) {
                if (entry.index >= targetSize) return false;
                if (!seen.emplace(entry.index, true).second) return false;
            }
            return true;
        }

        /// Restores every entry's @c before value. Fail-closed: validates all
        /// entries before mutating anything.
        bool Revert(std::vector<T>& target) const {
            if (!ValidFor(target.size())) return false;
            for (auto it = m_Entries.rbegin(); it != m_Entries.rend(); ++it)
                target[it->index] = it->before;
            return true;
        }

        /// Re-applies every entry's @c after value. Fail-closed.
        bool Reapply(std::vector<T>& target) const {
            if (!ValidFor(target.size())) return false;
            for (const auto& entry : m_Entries) target[entry.index] = entry.after;
            return true;
        }

    private:
        friend class SparseDeltaBuffer<T>;
        std::vector<SparseDeltaEntry<T>> m_Entries;
    };

    /**
     * Records only the indices written between Begin and Commit/Cancel.
     * Shared by preview transactions; also usable directly for a batch edit.
     */
    template <typename T>
    class SparseDeltaBuffer {
    public:
        /// Starts recording against a container of @p working.size() elements.
        bool Begin(const std::vector<T>& working) {
            if (m_Active) return false;
            m_Original.clear();
            m_OriginalIndex.clear();
            m_Order.clear();
            m_BoundSize = working.size();
            m_Active = true;
            return true;
        }

        bool IsActive() const { return m_Active; }
        size_t TouchedCount() const { return m_Order.size(); }

        /// Writes @p value at @p index, recording the original value the first
        /// time that index is touched. Out-of-range or unbound calls reject
        /// without modifying @p working.
        bool Set(std::vector<T>& working, size_t index, const T& value) {
            if (!m_Active || working.size() != m_BoundSize ||
                index >= m_BoundSize)
                return false;
            if (m_OriginalIndex.find(index) == m_OriginalIndex.end()) {
                m_OriginalIndex.emplace(index, m_Order.size());
                m_Order.push_back(index);
                m_Original.push_back(working[index]);
            }
            working[index] = value;
            return true;
        }

        /// Restores every touched index to its original value and ends the
        /// recording (Esc / drag cancel). Fail-closed on size mismatch.
        bool Cancel(std::vector<T>& working) {
            if (!m_Active || working.size() != m_BoundSize) return false;
            for (size_t i = m_Order.size(); i > 0; --i)
                working[m_Order[i - 1]] = m_Original[i - 1];
            Reset();
            return true;
        }

        /// Finalizes the touched indices into a single sparse delta and ends
        /// the recording. The working container is left as-is (preview becomes
        /// committed). Fails without ending the transaction on invalid state.
        bool Commit(std::vector<T>& working, SparseDelta<T>& outDelta) {
            if (!m_Active || working.size() != m_BoundSize) return false;
            SparseDelta<T> delta;
            delta.m_Entries.reserve(m_Order.size());
            for (size_t i = 0; i < m_Order.size(); ++i) {
                SparseDeltaEntry<T> entry;
                entry.index = m_Order[i];
                entry.before = m_Original[i];
                entry.after = working[entry.index];
                delta.m_Entries.push_back(std::move(entry));
            }
            outDelta = std::move(delta);
            Reset();
            return true;
        }

    private:
        void Reset() {
            m_Original.clear();
            m_OriginalIndex.clear();
            m_Order.clear();
            m_BoundSize = 0;
            m_Active = false;
        }

        bool m_Active = false;
        size_t m_BoundSize = 0;
        std::vector<size_t> m_Order;
        std::vector<T> m_Original;
        std::unordered_map<size_t, size_t> m_OriginalIndex;
    };

    /**
     * Preview -> single atomic Commit / Cancel lifecycle used by drag handles
     * and brush strokes. While previewing, edits mutate @p working directly so
     * the viewport can render them live; Cancel restores the exact original
     * state and Commit emits one sparse delta for the undo history.
     */
    template <typename T>
    class PreviewTransaction {
    public:
        bool Begin(const std::vector<T>& working) {
            if (m_State != State::Idle) return false;
            if (!m_Buffer.Begin(working)) return false;
            m_State = State::Preview;
            return true;
        }

        bool IsPreviewing() const { return m_State == State::Preview; }
        size_t TouchedCount() const { return m_Buffer.TouchedCount(); }
        bool HasChanges() const { return m_Buffer.TouchedCount() > 0; }

        bool Set(std::vector<T>& working, size_t index, const T& value) {
            if (m_State != State::Preview) return false;
            return m_Buffer.Set(working, index, value);
        }

        /// Commits the preview as one sparse delta. Fails (leaving the preview
        /// intact) when not previewing or the container size changed.
        bool Commit(std::vector<T>& working, SparseDelta<T>& outDelta) {
            if (m_State != State::Preview) return false;
            if (!m_Buffer.Commit(working, outDelta)) return false;
            m_State = State::Idle;
            return true;
        }

        /// Cancels the preview, restoring the exact original values.
        bool Cancel(std::vector<T>& working) {
            if (m_State != State::Preview) return false;
            if (!m_Buffer.Cancel(working)) return false;
            m_State = State::Idle;
            return true;
        }

    private:
        enum class State { Idle, Preview };
        State m_State = State::Idle;
        SparseDeltaBuffer<T> m_Buffer;
    };

    /**
     * Bounded linear undo/redo history of sparse deltas. Each committed drag
     * or stroke is one step; oldest steps are dropped beyond @p maxSteps.
     */
    template <typename T>
    class SparseUndoHistory {
    public:
        explicit SparseUndoHistory(size_t maxSteps = 256)
            : m_MaxSteps(maxSteps == 0 ? 1 : maxSteps) {}

        bool Push(SparseDelta<T> delta) {
            if (delta.Empty()) return false;
            m_Redo.clear();
            m_Undo.push_back(std::move(delta));
            if (m_Undo.size() > m_MaxSteps)
                m_Undo.erase(m_Undo.begin(),
                             m_Undo.begin() +
                                 static_cast<std::ptrdiff_t>(m_Undo.size() -
                                                             m_MaxSteps));
            return true;
        }

        bool Undo(std::vector<T>& working) {
            if (m_Undo.empty()) return false;
            if (!m_Undo.back().Revert(working)) return false;
            m_Redo.push_back(std::move(m_Undo.back()));
            m_Undo.pop_back();
            return true;
        }

        bool Redo(std::vector<T>& working) {
            if (m_Redo.empty()) return false;
            if (!m_Redo.back().Reapply(working)) return false;
            m_Undo.push_back(std::move(m_Redo.back()));
            m_Redo.pop_back();
            return true;
        }

        void Clear() {
            m_Undo.clear();
            m_Redo.clear();
        }

        bool CanUndo() const { return !m_Undo.empty(); }
        bool CanRedo() const { return !m_Redo.empty(); }
        size_t UndoCount() const { return m_Undo.size(); }
        size_t RedoCount() const { return m_Redo.size(); }
        size_t MaxSteps() const { return m_MaxSteps; }

    private:
        size_t m_MaxSteps;
        std::vector<SparseDelta<T>> m_Undo;
        std::vector<SparseDelta<T>> m_Redo;
    };

} // namespace Engine
