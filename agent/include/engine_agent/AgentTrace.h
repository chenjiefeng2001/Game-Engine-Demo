#pragma once

/**
 * @file AgentTrace.h
 * @brief JSONL agent trace recording and deterministic stepper replay (9.446).
 *
 * Every audited agent action records sequence, status, actor tag, action name
 * and the current deterministic stepper context (seed/fixed dt/frame/state
 * hash). Serialization is strict JSONL; parsing is fail-closed and leaves the
 * output untouched on malformed input. Replay rebuilds the deterministic step
 * controller from the recorded configure/step actions and verifies every
 * recorded state hash.
 */

#include "engine_agent/AgentDeterministicStep.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace engine_agent {

inline constexpr size_t kAgentTraceActionMaxLength = 64;
inline constexpr size_t kAgentTraceActorMaxLength = 64;
inline constexpr size_t kAgentTraceDetailMaxLength = 255;
inline constexpr size_t kAgentTraceMaxRecords = 4096;

enum class AgentTraceRecordKind : uint8_t {
    Action = 1
};

struct AgentTraceRecord {
    uint64_t sequence = 0;
    uint8_t kind = static_cast<uint8_t>(AgentTraceRecordKind::Action);
    int32_t status = 0;
    uint64_t frameIndex = 0;
    uint64_t seed = 0;
    float fixedDt = 0.0f;
    uint64_t stateHash = 0;
    std::string action;
    std::string actorTag;
    std::string detail;
};

inline bool ValidateAgentTraceRecord(const AgentTraceRecord& record) {
    if (record.sequence == 0) return false;
    if (record.kind < 1 || record.kind > 5) return false;
    if (!std::isfinite(record.fixedDt) || record.fixedDt < 0.0f) return false;
    if (record.action.size() > kAgentTraceActionMaxLength ||
        record.actorTag.size() > kAgentTraceActorMaxLength ||
        record.detail.size() > kAgentTraceDetailMaxLength) {
        return false;
    }
    return true;
}

inline nlohmann::json AgentTraceRecordToJson(const AgentTraceRecord& record) {
    nlohmann::json json = nlohmann::json::object();
    json["seq"] = record.sequence;
    json["kind"] = record.kind;
    json["status"] = record.status;
    json["frame_index"] = record.frameIndex;
    json["seed"] = record.seed;
    json["fixed_dt"] = record.fixedDt;
    json["state_hash"] = record.stateHash;
    json["action"] = record.action;
    json["actor_tag"] = record.actorTag;
    json["detail"] = record.detail;
    return json;
}

inline bool SerializeAgentTraceToJsonl(
    const std::vector<AgentTraceRecord>& records, std::string& outJsonl) {
    std::string result;
    uint64_t previousSequence = 0;
    for (const AgentTraceRecord& record : records) {
        if (!ValidateAgentTraceRecord(record)) return false;
        if (record.sequence <= previousSequence) return false;
        previousSequence = record.sequence;
        result += AgentTraceRecordToJson(record).dump();
        result.push_back('\n');
    }
    outJsonl = std::move(result);
    return true;
}

inline bool ParseAgentTraceFromJsonl(const std::string& text,
                                     std::vector<AgentTraceRecord>& out) {
    std::vector<AgentTraceRecord> parsed;
    if (text.empty()) {
        out = std::move(parsed);
        return true;
    }
    std::istringstream stream(text);
    std::string line;
    uint64_t previousSequence = 0;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) return false;
        const nlohmann::json json =
            nlohmann::json::parse(line, nullptr, false);
        if (json.is_discarded() || !json.is_object()) return false;
        auto readU64 = [&json](const char* key, uint64_t& outValue) -> bool {
            const auto it = json.find(key);
            if (it == json.end()) return false;
            if (it->is_number_unsigned()) {
                outValue = it->get<uint64_t>();
                return true;
            }
            if (!it->is_number_integer()) return false;
            const int64_t value = it->get<int64_t>();
            if (value < 0) return false;
            outValue = static_cast<uint64_t>(value);
            return true;
        };
        auto readString = [&json](const char* key,
                                  std::string& outValue) -> bool {
            const auto it = json.find(key);
            if (it == json.end() || !it->is_string()) return false;
            outValue = it->get<std::string>();
            return true;
        };

        AgentTraceRecord record;
        if (!readU64("seq", record.sequence) ||
            record.sequence <= previousSequence) {
            return false;
        }
        previousSequence = record.sequence;
        const auto kindIt = json.find("kind");
        if (kindIt == json.end() || !kindIt->is_number_integer())
            return false;
        const int kind = kindIt->get<int>();
        if (kind < 1 || kind > 5) return false;
        record.kind = static_cast<uint8_t>(kind);
        const auto statusIt = json.find("status");
        if (statusIt == json.end() || !statusIt->is_number_integer())
            return false;
        record.status = statusIt->get<int32_t>();
        if (!readU64("frame_index", record.frameIndex) ||
            !readU64("seed", record.seed) ||
            !readU64("state_hash", record.stateHash)) {
            return false;
        }
        const auto dtIt = json.find("fixed_dt");
        if (dtIt == json.end() || !dtIt->is_number()) return false;
        record.fixedDt = dtIt->get<float>();
        if (!readString("action", record.action) ||
            !readString("actor_tag", record.actorTag) ||
            !readString("detail", record.detail)) {
            return false;
        }
        if (!ValidateAgentTraceRecord(record)) return false;
        parsed.push_back(std::move(record));
    }
    out = std::move(parsed);
    return true;
}

inline bool ReplayAgentStepperTrace(
    const std::vector<AgentTraceRecord>& records, uint64_t& outFinalHash) {
    AgentDeterministicStepController controller;
    bool configured = false;
    bool sawStepper = false;
    uint64_t lastFrame = 0;
    for (const AgentTraceRecord& record : records) {
        if (record.kind != static_cast<uint8_t>(AgentTraceRecordKind::Action))
            continue;
        if (record.status != 0) continue;
        if (record.action == "configure_stepper") {
            if (!controller.Configure(record.seed, record.fixedDt, 1000000))
                return false;
            if (controller.StateHash() != record.stateHash) return false;
            configured = true;
            lastFrame = 0;
            sawStepper = true;
        } else if (record.action == "step_frames") {
            if (!configured) return false;
            if (record.frameIndex < lastFrame) return false;
            const uint64_t delta = record.frameIndex - lastFrame;
            if (delta == 0 || delta > 1000000) return false;
            if (!controller.AdvanceFrames(static_cast<uint32_t>(delta)))
                return false;
            if (controller.StateHash() != record.stateHash) return false;
            lastFrame = record.frameIndex;
            sawStepper = true;
        }
    }
    if (!sawStepper) return false;
    outFinalHash = controller.StateHash();
    return true;
}

}  // namespace engine_agent
