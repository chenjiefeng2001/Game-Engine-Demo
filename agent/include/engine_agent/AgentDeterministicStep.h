#pragma once

/**
 * @file AgentDeterministicStep.h
 * @brief Deterministic headless stepping core (AI-1 / 9.443).
 *
 * Decouples simulation time from VSync/wall-clock: callers configure a fixed
 * dt and explicit 64-bit seed, then step N frames.  A private SplitMix64 RNG
 * stream is injected into each step callback, and a rolling FNV-style state
 * hash captures frame index, RNG state and optional callback-supplied payload
 * hash so two runs can be compared bit-for-bit.
 */

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>

namespace engine_agent {

inline uint64_t MixAgentHash(uint64_t hash, uint64_t value) {
    hash ^= value + 0x9E3779B97F4A7C15ull + (hash << 6) + (hash >> 2);
    return hash;
}

class AgentDeterministicRng {
public:
    explicit AgentDeterministicRng(uint64_t seed = 0) { Reseed(seed); }

    void Reseed(uint64_t seed) { m_State = seed; }

    uint64_t State() const { return m_State; }

    uint64_t NextU64() {
        m_State += 0x9E3779B97F4A7C15ull;
        uint64_t z = m_State;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    uint32_t NextU32() { return static_cast<uint32_t>(NextU64() >> 32); }

    /** Uniform value in [0, 1). */
    double NextUnit() {
        return static_cast<double>(NextU64() >> 11) * (1.0 / 9007199254740992.0);
    }

private:
    uint64_t m_State = 0;
};

class AgentDeterministicStepController {
public:
    using StepFunction =
        std::function<bool(float fixedDt, AgentDeterministicRng& rng)>;
    using PayloadHashFunction = std::function<uint64_t()>;

    bool Configure(uint64_t seed, float fixedDt,
                   uint32_t maxFramesPerCall = 1000000) {
        if (!std::isfinite(fixedDt) || fixedDt <= 0.0f || fixedDt > 1.0f)
            return false;
        if (maxFramesPerCall == 0) return false;
        m_Seed = seed;
        m_FixedDt = fixedDt;
        m_MaxFramesPerCall = maxFramesPerCall;
        m_FrameIndex = 0;
        m_ElapsedSeconds = 0.0;
        m_Rng.Reseed(seed);
        m_StateHash = MixAgentHash(0xC0FFEE1234567890ull, seed);
        m_Configured = true;
        return true;
    }

    bool IsConfigured() const { return m_Configured; }
    uint64_t Seed() const { return m_Seed; }
    float FixedDt() const { return m_FixedDt; }
    uint32_t MaxFramesPerCall() const { return m_MaxFramesPerCall; }
    uint64_t FrameIndex() const { return m_FrameIndex; }
    double ElapsedSeconds() const { return m_ElapsedSeconds; }
    uint64_t StateHash() const { return m_StateHash; }
    uint64_t RngState() const { return m_Rng.State(); }

    bool StepFrames(uint32_t frames, const StepFunction& step,
                    const PayloadHashFunction& payloadHash = {}) {
        if (!m_Configured || frames == 0 || frames > m_MaxFramesPerCall)
            return false;
        if (!step) return false;
        for (uint32_t i = 0; i < frames; ++i) {
            if (!step(m_FixedDt, m_Rng)) return false;
            ++m_FrameIndex;
            m_ElapsedSeconds += static_cast<double>(m_FixedDt);
            m_StateHash = MixAgentHash(m_StateHash, m_FrameIndex);
            m_StateHash = MixAgentHash(m_StateHash, m_Rng.State());
            if (payloadHash) {
                m_StateHash =
                    MixAgentHash(m_StateHash, payloadHash());
            }
        }
        return true;
    }

    /** Advances the deterministic clock/RNG without a bound scene callback. */
    bool AdvanceFrames(uint32_t frames) {
        return StepFrames(frames, [](float, AgentDeterministicRng&) {
            return true;
        });
    }

private:
    bool m_Configured = false;
    uint64_t m_Seed = 0;
    float m_FixedDt = 0.0f;
    uint32_t m_MaxFramesPerCall = 0;
    uint64_t m_FrameIndex = 0;
    double m_ElapsedSeconds = 0.0;
    uint64_t m_StateHash = 0;
    AgentDeterministicRng m_Rng;
};

}  // namespace engine_agent
