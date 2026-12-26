#pragma once

/**
 * @file AgentHandles.h
 * @brief 64 位强类型句柄编码与代际注册表（AI-0 / 9.440）。
 *
 * 句柄布局（高到低）：
 *   [63:56] kind      1..5（ENTITY/ASSET/NODE/BONE/TRACK）
 *   [55:32] generation 24 位，1..0xFFFFFF；0 保留为非法；回收时递增跳过 0
 *   [31:0]  index     注册表槽位下标（32 位）
 *
 * 注册表失败关闭：kind 错配、过期代号、重复释放、越界槽位都返回 false，
 * 不命中任何存活槽位。
 */

#include "engine_agent/capi.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace engine_agent {

inline constexpr uint64_t kHandleKindShift = 56;
inline constexpr uint64_t kHandleGenerationShift = 32;
inline constexpr uint64_t kHandleGenerationMask = 0xFFFFFFull;
inline constexpr uint64_t kHandleIndexMask = 0xFFFFFFFFull;

struct DecodedAgentHandle {
    bool valid = false;
    uint8_t kind = ENGINE_AGENT_HANDLE_KIND_NONE;
    uint32_t generation = 0;
    uint32_t index = 0;
};

inline uint64_t EncodeAgentHandle(uint8_t kind, uint32_t generation,
                                  uint32_t index) {
    return (static_cast<uint64_t>(kind) << kHandleKindShift) |
           ((static_cast<uint64_t>(generation) & kHandleGenerationMask)
            << kHandleGenerationShift) |
           (static_cast<uint64_t>(index) & kHandleIndexMask);
}

inline DecodedAgentHandle DecodeAgentHandle(uint64_t raw) {
    DecodedAgentHandle decoded;
    decoded.kind = static_cast<uint8_t>((raw >> kHandleKindShift) & 0xFFull);
    decoded.generation =
        static_cast<uint32_t>((raw >> kHandleGenerationShift) &
                              kHandleGenerationMask);
    decoded.index = static_cast<uint32_t>(raw & kHandleIndexMask);
    decoded.valid =
        decoded.kind >= ENGINE_AGENT_HANDLE_KIND_ENTITY &&
        decoded.kind <= ENGINE_AGENT_HANDLE_KIND_TRACK &&
        decoded.generation != 0;
    return decoded;
}

template <uint8_t Kind>
class AgentTypedHandle {
public:
    constexpr AgentTypedHandle() = default;
    explicit constexpr AgentTypedHandle(uint64_t raw) : m_Value(raw) {}

    static constexpr uint8_t KindTag() { return Kind; }

    constexpr uint64_t Value() const { return m_Value; }
    constexpr bool IsNull() const { return m_Value == 0; }

    /** 只检查值编码的 kind/generation 合法性；存活检查需要注册表。 */
    constexpr bool HasValidEncoding() const {
        if constexpr (Kind == ENGINE_AGENT_HANDLE_KIND_NONE) {
            return false;
        } else {
            if (m_Value == 0) return false;
            const uint8_t kind =
                static_cast<uint8_t>((m_Value >> kHandleKindShift) & 0xFFull);
            const uint32_t gen = static_cast<uint32_t>(
                (m_Value >> kHandleGenerationShift) & kHandleGenerationMask);
            return kind == Kind && gen != 0;
        }
    }

    constexpr bool operator==(const AgentTypedHandle& other) const {
        return m_Value == other.m_Value;
    }
    constexpr bool operator!=(const AgentTypedHandle& other) const {
        return m_Value != other.m_Value;
    }

private:
    uint64_t m_Value = 0;
};

using AgentEntityHandle = AgentTypedHandle<ENGINE_AGENT_HANDLE_KIND_ENTITY>;
using AgentAssetHandle = AgentTypedHandle<ENGINE_AGENT_HANDLE_KIND_ASSET>;
using AgentNodeHandle = AgentTypedHandle<ENGINE_AGENT_HANDLE_KIND_NODE>;
using AgentBoneHandle = AgentTypedHandle<ENGINE_AGENT_HANDLE_KIND_BONE>;
using AgentTrackHandle = AgentTypedHandle<ENGINE_AGENT_HANDLE_KIND_TRACK>;

class AgentHandleRegistry {
public:
    explicit AgentHandleRegistry(uint8_t kind, size_t maxSlots = 1048576)
        : m_Kind(kind), m_MaxSlots(maxSlots == 0 ? 1 : maxSlots) {}

    uint8_t Kind() const { return m_Kind; }
    size_t MaxSlots() const { return m_MaxSlots; }
    size_t LiveCount() const { return m_LiveCount; }

    bool Create(uint64_t& outRaw) {
        if (m_Kind < ENGINE_AGENT_HANDLE_KIND_ENTITY ||
            m_Kind > ENGINE_AGENT_HANDLE_KIND_TRACK) {
            return false;
        }
        uint32_t index = 0;
        if (!m_Free.empty()) {
            index = m_Free.back();
            m_Free.pop_back();
        } else {
            if (m_Slots.size() >= m_MaxSlots) return false;
            if (m_Slots.size() >= kHandleIndexMask) return false;
            index = static_cast<uint32_t>(m_Slots.size());
            m_Slots.push_back(Slot{});
        }
        Slot& slot = m_Slots[index];
        if (slot.alive) return false;
        slot.generation = NextGeneration(slot.generation);
        slot.alive = true;
        ++m_LiveCount;
        outRaw = EncodeAgentHandle(m_Kind, slot.generation, index);
        return true;
    }

    bool Release(uint64_t raw) {
        const DecodedAgentHandle decoded = DecodeAgentHandle(raw);
        if (!MatchesSlot(decoded)) return false;
        Slot& slot = m_Slots[decoded.index];
        slot.alive = false;
        --m_LiveCount;
        m_Free.push_back(decoded.index);
        return true;
    }

    bool Validate(uint64_t raw) const {
        return MatchesSlot(DecodeAgentHandle(raw));
    }

private:
    struct Slot {
        uint32_t generation = 0;
        bool alive = false;
    };

    bool MatchesSlot(const DecodedAgentHandle& decoded) const {
        if (!decoded.valid || decoded.kind != m_Kind) return false;
        if (decoded.index >= m_Slots.size()) return false;
        const Slot& slot = m_Slots[decoded.index];
        return slot.alive && slot.generation == decoded.generation;
    }

    static uint32_t NextGeneration(uint32_t generation) {
        uint32_t next = (generation + 1u) & 0xFFFFFFu;
        if (next == 0) next = 1;
        return next;
    }

    uint8_t m_Kind;
    size_t m_MaxSlots;
    size_t m_LiveCount = 0;
    std::vector<Slot> m_Slots;
    std::vector<uint32_t> m_Free;
};

}  // namespace engine_agent
