#pragma once

/**
 * @file EditorAnimationEditorTools.h
 * @brief Pure state-machine / playback helpers for AnimationEditorPanel (9.595).
 *
 * The animation editor previously exposed two dead "+ Bool" / "+ Float"
 * buttons in its state-machine sidebar, never ticked its playback clock
 * (UpdatePlayback had zero callers, so Play froze the playhead), and deleted
 * state nodes without repairing transition endpoints.  Those behaviours are
 * easier to reason about — and to regression-test — when the graph and clock
 * arithmetic live here without any ImGui dependency.
 *
 * Fail-closed rules:
 *   - parameters always get a unique, non-empty name; invalid types are rejected
 *   - transitions reject self edges, out-of-range endpoints, non-finite or
 *     negative blend durations, and duplicate edges
 *   - node deletion erases incident transitions and shifts the remaining
 *     endpoints so no transition can dangle or point at the wrong node
 *   - playback advance ignores non-finite / non-positive inputs and never
 *     leaves a non-looping clip past its duration
 */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Engine {
namespace Animation {

    // ============================================================
    // State-machine parameters (Bool / Float)
    // ============================================================

    enum class AnimParameterType : uint8_t {
        Bool,
        Float
    };

    struct AnimStateMachineParameter {
        std::string name;
        AnimParameterType type = AnimParameterType::Bool;
        bool boolValue = false;
        float floatValue = 0.0f;
    };

    inline const char* AnimParameterTypeName(AnimParameterType type) {
        return type == AnimParameterType::Float ? "Float" : "Bool";
    }

    inline bool IsValidAnimParameterType(AnimParameterType type) {
        return type == AnimParameterType::Bool || type == AnimParameterType::Float;
    }

    /// Coerces non-finite float parameter values to @p fallback.
    inline float SanitizeAnimParameterFloat(float value, float fallback = 0.0f) {
        return std::isfinite(value) ? value : fallback;
    }

    /// Trims surrounding whitespace; empty names fall back to "Param".
    inline std::string NormalizeAnimParameterBaseName(const std::string& candidate) {
        size_t begin = 0;
        while (begin < candidate.size() &&
               (candidate[begin] == ' ' || candidate[begin] == '\t')) {
            ++begin;
        }
        size_t end = candidate.size();
        while (end > begin &&
               (candidate[end - 1] == ' ' || candidate[end - 1] == '\t')) {
            --end;
        }
        if (end <= begin) return "Param";
        return candidate.substr(begin, end - begin);
    }

    /**
     * Returns @p base (normalized) or a suffixed variant such as "Bool_1"
     * that does not collide with any existing parameter name.
     */
    inline std::string MakeUniqueAnimParameterName(
        const std::string& base,
        const std::vector<AnimStateMachineParameter>& existing) {
        const std::string normalized = NormalizeAnimParameterBaseName(base);
        auto nameTaken = [&existing](const std::string& candidate) {
            for (const auto& p : existing) {
                if (p.name == candidate) return true;
            }
            return false;
        };
        if (!nameTaken(normalized)) return normalized;
        for (size_t suffix = 1;; ++suffix) {
            std::string candidate = normalized + "_" + std::to_string(suffix);
            if (!nameTaken(candidate)) return candidate;
        }
    }

    /// Creates a Bool or Float parameter with a unique name; returns its index or -1.
    inline int AddAnimStateMachineParameter(
        std::vector<AnimStateMachineParameter>& parameters,
        AnimParameterType type) {
        if (!IsValidAnimParameterType(type)) return -1;
        AnimStateMachineParameter param;
        param.type = type;
        param.name = MakeUniqueAnimParameterName(AnimParameterTypeName(type), parameters);
        param.boolValue = false;
        param.floatValue = 0.0f;
        parameters.push_back(std::move(param));
        return static_cast<int>(parameters.size()) - 1;
    }

    /// Removes the parameter at @p index; out-of-range indices fail closed.
    inline bool RemoveAnimStateMachineParameter(
        std::vector<AnimStateMachineParameter>& parameters,
        int index) {
        if (index < 0 || index >= static_cast<int>(parameters.size())) return false;
        parameters.erase(parameters.begin() + index);
        return true;
    }

    /// Iteration-only lookup; returns -1 when the name is empty or unknown.
    inline int FindAnimStateMachineParameter(
        const std::vector<AnimStateMachineParameter>& parameters,
        const std::string& name) {
        if (name.empty()) return -1;
        for (size_t i = 0; i < parameters.size(); ++i) {
            if (parameters[i].name == name) return static_cast<int>(i);
        }
        return -1;
    }

    // ============================================================
    // State-machine transitions and node deletion
    // ============================================================

    struct AnimStateMachineTransition {
        uint32_t fromNodeId = 0;
        uint32_t toNodeId = 0;
        float blendDuration = 0.1f;
        std::string conditionDesc;
    };

    /**
     * Adds an edge between two valid, distinct nodes. Duplicate edges in the
     * same direction are rejected so repeated pin drops cannot stack identical
     * transitions; blend durations must be finite and non-negative.
     */
    inline bool AddAnimStateMachineTransition(
        std::vector<AnimStateMachineTransition>& transitions,
        int fromNode,
        int toNode,
        size_t nodeCount,
        float blendDuration = 0.15f) {
        if (fromNode < 0 || toNode < 0) return false;
        const size_t from = static_cast<size_t>(fromNode);
        const size_t to = static_cast<size_t>(toNode);
        if (from >= nodeCount || to >= nodeCount || from == to) return false;
        if (!std::isfinite(blendDuration) || blendDuration < 0.0f) return false;
        for (const auto& t : transitions) {
            if (t.fromNodeId == from && t.toNodeId == to) return false;
        }
        AnimStateMachineTransition added;
        added.fromNodeId = static_cast<uint32_t>(from);
        added.toNodeId = static_cast<uint32_t>(to);
        added.blendDuration = blendDuration;
        transitions.push_back(std::move(added));
        return true;
    }

    /**
     * Removes node @p removedIndex from a graph with @p nodeCount nodes.
     *
     * Callers erase their node storage themselves after this returns true.
     * Incident transitions are removed; every surviving endpoint greater than
     * the removed index is decremented so it keeps pointing at the same node.
     */
    inline bool RemoveAnimStateMachineNode(
        size_t& nodeCount,
        std::vector<AnimStateMachineTransition>& transitions,
        size_t removedIndex) {
        if (removedIndex >= nodeCount) return false;

        transitions.erase(
            std::remove_if(transitions.begin(), transitions.end(),
                           [removedIndex](const AnimStateMachineTransition& t) {
                               return t.fromNodeId == removedIndex ||
                                      t.toNodeId == removedIndex;
                           }),
            transitions.end());

        for (auto& t : transitions) {
            if (t.fromNodeId > removedIndex) --t.fromNodeId;
            if (t.toNodeId > removedIndex) --t.toNodeId;
        }

        --nodeCount;
        return true;
    }

    /**
     * Recomputes a selected node index after removing @p removedIndex.
     * Returns -1 if the selected node itself was removed.
     */
    inline int RemapAnimStateMachineSelectionAfterErase(int selectedIndex,
                                                        int removedIndex) {
        if (selectedIndex < 0 || removedIndex < 0) return selectedIndex;
        if (selectedIndex == removedIndex) return -1;
        if (selectedIndex > removedIndex) return selectedIndex - 1;
        return selectedIndex;
    }

    // ============================================================
    // Playback clock
    // ============================================================

    struct AnimPlaybackAdvanceResult {
        float playhead = 0.0f;
        bool playing = false;
    };

    /**
     * Advances a clip playhead by @p dt * @p speed.
     *
     * - Stopped clips stay untouched.
     * - Invalid inputs (non-finite values, non-positive duration/speed/dt) fail
     *   closed and leave the playhead untouched.
     * - Looping clips wrap into [0, duration); non-looping clips stop exactly
     *   at duration with playing == false.
     */
    inline AnimPlaybackAdvanceResult AdvanceAnimPlayback(
        float playhead,
        float duration,
        float speed,
        bool looping,
        float dt,
        bool playing = true) {
        if (!playing) return {playhead, false};
        if (!std::isfinite(playhead) || !std::isfinite(duration) ||
            !std::isfinite(speed) || !std::isfinite(dt)) {
            return {playhead, playing};
        }
        if (duration <= 0.0f || speed <= 0.0f || dt <= 0.0f) {
            return {playhead, playing};
        }

        const double durationD = static_cast<double>(duration);
        const double next =
            static_cast<double>(playhead) +
            static_cast<double>(dt) * static_cast<double>(speed);
        if (!std::isfinite(next)) return {playhead, playing};

        if (looping) {
            double wrapped = std::fmod(next, durationD);
            if (wrapped < 0.0) wrapped += durationD;
            return {static_cast<float>(wrapped), true};
        }
        if (next >= durationD) return {duration, false};
        if (next < 0.0) return {0.0f, true};
        return {static_cast<float>(next), true};
    }

}  // namespace Animation
}  // namespace Engine
