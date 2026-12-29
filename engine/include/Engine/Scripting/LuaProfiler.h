#pragma once

/**
 * @file LuaProfiler.h
 * @brief Value types for the deterministic Lua script profiler (U2.4).
 */

#include <cstdint>
#include <string>
#include <vector>

namespace Engine { namespace Scripting {

    struct LuaProfileEntry {
        std::string function;
        std::string source;
        int lineDefined = 0;
        uint64_t calls = 0;
        uint64_t selfInstructions = 0;
        uint64_t totalInstructions = 0;
        uint64_t selfNanos = 0;
        uint64_t totalNanos = 0;
    };

    struct LuaProfileSnapshot {
        uint64_t elapsedNanos = 0;
        uint64_t totalInstructions = 0;
        uint64_t totalCalls = 0;
        uint64_t sampleInterval = 0;
        std::vector<LuaProfileEntry> entries;
    };

}} // namespace Engine::Scripting
