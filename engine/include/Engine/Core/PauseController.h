#pragma once

/**
 * @file PauseController.h
 * @brief Engine-level pause authority.
 *
 * Pause is expressed as a set of independent reasons rather than a single
 * boolean. A menu, the console, a debugger or lost focus can all request a
 * pause; simulation resumes only when the last reason is cleared. Rendering
 * and UI continue while the simulation clock is paused.
 */

#include "Engine/Types.h"

namespace Engine {

    enum class PauseReason : uint32 {
        None      = 0u,
        Menu      = 1u << 0,
        Console   = 1u << 1,
        Debugger  = 1u << 2,
        FocusLoss = 1u << 3,
        Script    = 1u << 4,
        TimeScale = 1u << 5,
        Physics   = 1u << 6, // console phys_pause (simulation dispatch gate)
    };

    constexpr uint32 PauseReasonBit(PauseReason reason) {
        return static_cast<uint32>(reason);
    }

    class PauseController {
    public:
        PauseController() = default;

        void SetReason(PauseReason reason, bool active) {
            const uint32 bit = PauseReasonBit(reason);
            if (bit == 0u) return;
            if (active) {
                m_Reasons |= bit;
            } else {
                m_Reasons &= ~bit;
            }
        }

        void Clear(PauseReason reason) { SetReason(reason, false); }

        void ClearAll() { m_Reasons = 0u; }

        bool HasReason(PauseReason reason) const {
            const uint32 bit = PauseReasonBit(reason);
            return bit != 0u && (m_Reasons & bit) != 0u;
        }

        bool IsPaused() const { return m_Reasons != 0u; }

        uint32 GetReasons() const { return m_Reasons; }

    private:
        uint32 m_Reasons = 0u;
    };

} // namespace Engine
