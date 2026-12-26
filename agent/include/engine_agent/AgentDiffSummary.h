#pragma once

/**
 * @file AgentDiffSummary.h
 * @brief Structured diff / diagnostic aggregation for agent actions (9.445).
 *
 * A summary records:
 *   - entity lifecycle diffs (Created / Destroyed / Modified)
 *   - precise property diffs (before/after, no-op rejected)
 *   - captured warning/error log records (levels 3..5, matching LogRing)
 *   - CPU/GPU pass timings with finite non-negative milliseconds
 *
 * All append helpers validate and fail closed without mutating the summary.
 */

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace engine_agent {

enum class AgentEntityChangeKind : uint8_t {
    Created = 1,
    Destroyed = 2,
    Modified = 3
};

struct AgentEntityDiff {
    uint64_t handle = 0;
    std::string name;
    AgentEntityChangeKind kind = AgentEntityChangeKind::Created;
};

struct AgentPropertyDiff {
    uint64_t handle = 0;
    std::string entityName;
    std::string property;
    std::string before;
    std::string after;
};

struct AgentLogDiff {
    uint8_t level = 0;
    uint64_t sequence = 0;
    std::string category;
    std::string message;
};

enum class AgentPassKind : uint8_t {
    Cpu = 0,
    Gpu = 1
};

struct AgentPassTiming {
    std::string passName;
    AgentPassKind kind = AgentPassKind::Cpu;
    double milliseconds = 0.0;
};

inline constexpr uint8_t kAgentMinCapturedLogLevel = 3;  // Warning
inline constexpr uint8_t kAgentMaxLogLevel = 5;          // Critical
inline constexpr size_t kAgentDiffNameMaxLength = 63;
inline constexpr size_t kAgentDiffPropertyMaxLength = 63;
inline constexpr size_t kAgentDiffValueMaxLength = 127;
inline constexpr size_t kAgentDiffLogCategoryMaxLength = 63;
inline constexpr size_t kAgentDiffLogMessageMaxLength = 255;

inline bool IsAgentLogSeverityCaptured(uint8_t level) {
    return level >= kAgentMinCapturedLogLevel && level <= kAgentMaxLogLevel;
}

struct AgentDiffSummary {
    std::vector<AgentEntityDiff> entities;
    std::vector<AgentPropertyDiff> properties;
    std::vector<AgentLogDiff> logs;
    std::vector<AgentPassTiming> passes;

    bool Empty() const {
        return entities.empty() && properties.empty() && logs.empty() &&
               passes.empty();
    }

    size_t ChangeCount() const {
        return entities.size() + properties.size() + logs.size() +
               passes.size();
    }

    double CpuTotalMs() const {
        double total = 0.0;
        for (const AgentPassTiming& pass : passes) {
            if (pass.kind == AgentPassKind::Cpu) total += pass.milliseconds;
        }
        return total;
    }

    double GpuTotalMs() const {
        double total = 0.0;
        for (const AgentPassTiming& pass : passes) {
            if (pass.kind == AgentPassKind::Gpu) total += pass.milliseconds;
        }
        return total;
    }
};

inline bool AddAgentEntityDiff(AgentDiffSummary& summary, uint64_t handle,
                               const std::string& name,
                               AgentEntityChangeKind kind) {
    if (handle == 0) return false;
    if (name.size() > kAgentDiffNameMaxLength) return false;
    if (kind != AgentEntityChangeKind::Created &&
        kind != AgentEntityChangeKind::Destroyed &&
        kind != AgentEntityChangeKind::Modified) {
        return false;
    }
    AgentEntityDiff diff;
    diff.handle = handle;
    diff.name = name;
    diff.kind = kind;
    summary.entities.push_back(std::move(diff));
    return true;
}

inline bool AddAgentPropertyDiff(AgentDiffSummary& summary, uint64_t handle,
                                 const std::string& entityName,
                                 const std::string& property,
                                 const std::string& before,
                                 const std::string& after) {
    if (handle == 0) return false;
    if (property.empty() ||
        property.size() > kAgentDiffPropertyMaxLength) {
        return false;
    }
    if (before == after) return false;
    if (entityName.size() > kAgentDiffNameMaxLength ||
        before.size() > kAgentDiffValueMaxLength ||
        after.size() > kAgentDiffValueMaxLength) {
        return false;
    }
    AgentPropertyDiff diff;
    diff.handle = handle;
    diff.entityName = entityName;
    diff.property = property;
    diff.before = before;
    diff.after = after;
    summary.properties.push_back(std::move(diff));
    return true;
}

inline bool AddAgentLogDiff(AgentDiffSummary& summary, uint8_t level,
                            uint64_t sequence, const std::string& category,
                            const std::string& message) {
    if (!IsAgentLogSeverityCaptured(level)) return false;
    if (category.size() > kAgentDiffLogCategoryMaxLength ||
        message.size() > kAgentDiffLogMessageMaxLength ||
        message.empty()) {
        return false;
    }
    AgentLogDiff log;
    log.level = level;
    log.sequence = sequence;
    log.category = category;
    log.message = message;
    summary.logs.push_back(std::move(log));
    return true;
}

inline bool AddAgentPassTiming(AgentDiffSummary& summary,
                               const std::string& passName,
                               AgentPassKind kind, double milliseconds) {
    if (passName.empty() || passName.size() > kAgentDiffNameMaxLength)
        return false;
    if (!std::isfinite(milliseconds) || milliseconds < 0.0) return false;
    if (kind != AgentPassKind::Cpu && kind != AgentPassKind::Gpu)
        return false;
    AgentPassTiming timing;
    timing.passName = passName;
    timing.kind = kind;
    timing.milliseconds = milliseconds;
    summary.passes.push_back(std::move(timing));
    return true;
}

}  // namespace engine_agent
