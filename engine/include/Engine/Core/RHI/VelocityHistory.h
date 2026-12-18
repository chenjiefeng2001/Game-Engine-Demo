#pragma once

/**
 * @file VelocityHistory.h
 * @brief Per-entity previous-model cache for the velocity pass (9.310)
 *
 * Pure logic (no GL) so the lifecycle rules are unit-testable:
 *   - first frame an entity is seen -> prev = curr (zero velocity);
 *   - an entity missing for at least one frame -> prev = curr on return
 *     (hidden -> visible must not streak from the old pose);
 *   - entity IDs are the scene entity IDs (stable across frames);
 *   - entries not seen in the last frame are pruned (bounded memory).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <unordered_map>

namespace Engine {
namespace RHI {

class VelocityHistory {
public:
    /// Marks a frame boundary; call once per velocity pass.
    void BeginFrame() { ++m_Frame; }

    /// Previous model matrix for the entity, updating the cache with
    /// the current one. Returns the current matrix on the first frame
    /// the entity is seen (or after any gap), i.e. zero velocity.
    Mat4 PrevModelFor(uint64 entityId, const Mat4& currentModel) {
        auto it = m_Entries.find(entityId);
        Mat4 previous = currentModel;
        if (it != m_Entries.end() && it->second.lastSeenFrame + 1 == m_Frame) {
            previous = it->second.model;
        }
        Entry& entry = m_Entries[entityId];
        entry.model = currentModel;
        entry.lastSeenFrame = m_Frame;
        return previous;
    }

    /// Drops entities that were not drawn this frame.
    void EndFrame() {
        for (auto it = m_Entries.begin(); it != m_Entries.end();) {
            if (it->second.lastSeenFrame != m_Frame) {
                it = m_Entries.erase(it);
            } else {
                ++it;
            }
        }
    }

    void Reset() {
        m_Entries.clear();
        m_Frame = 0;
    }

    size_t TrackedCount() const noexcept { return m_Entries.size(); }
    uint64 FrameIndex() const noexcept { return m_Frame; }

private:
    struct Entry {
        Mat4 model;
        uint64 lastSeenFrame = 0;
    };
    std::unordered_map<uint64, Entry> m_Entries;
    uint64 m_Frame = 0;
};

} // namespace RHI
} // namespace Engine
