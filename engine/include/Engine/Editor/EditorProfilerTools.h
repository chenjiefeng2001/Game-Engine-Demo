#pragma once

/**
 * @file EditorProfilerTools.h
 * @brief Pure aggregation, summarization and timeline hit-testing helpers for
 *        the Profiler panel (9.581).
 */

#include "Engine/Debug/ProfilerCore.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine {

    struct EditorProfilerGpuPass {
        std::string passName;
        uint32 samples = 0;
        double totalMs = 0.0;
        double maxMs = 0.0;
        uint32 drawCalls = 0;
        uint32 vertexCount = 0;
        uint32 triangleCount = 0;
        uint32 shaderSwitches = 0;
    };

    struct EditorProfilerGpuSummary {
        std::vector<EditorProfilerGpuPass> passes;
        uint32 frameCount = 0;
        uint32 passSamples = 0;
        double totalMs = 0.0;
        uint32 totalDrawCalls = 0;
        uint32 totalVertexCount = 0;
        uint32 totalTriangleCount = 0;
        uint32 totalShaderSwitches = 0;
    };

    namespace EditorProfilerToolsDetail {
        inline double SanitizeMs(double value) {
            if (!std::isfinite(value) || value < 0.0) return 0.0;
            return value;
        }
    } // namespace EditorProfilerToolsDetail

    /// Aggregates GPU pass samples across @p frames by pass name. Null frames
    /// and samples with empty pass names are ignored; negative/non-finite
    /// elapsed times are clamped to zero. Rows are sorted by total time
    /// descending, then pass name ascending for deterministic presentation.
    inline EditorProfilerGpuSummary BuildEditorProfilerGpuSummary(
        const std::vector<const Debug::FrameSample*>& frames) {
        EditorProfilerGpuSummary summary;
        std::unordered_map<std::string, size_t> indexByName;

        for (const Debug::FrameSample* frame : frames) {
            if (!frame) continue;
            ++summary.frameCount;
            for (const Debug::GPUSample& sample : frame->gpuSamples) {
                if (sample.passName.empty()) continue;
                auto found = indexByName.find(sample.passName);
                if (found == indexByName.end()) {
                    const size_t index = summary.passes.size();
                    EditorProfilerGpuPass pass;
                    pass.passName = sample.passName;
                    summary.passes.push_back(std::move(pass));
                    found = indexByName.emplace(sample.passName, index).first;
                }
                EditorProfilerGpuPass& pass = summary.passes[found->second];
                const double elapsed =
                    EditorProfilerToolsDetail::SanitizeMs(sample.elapsedMs);
                ++pass.samples;
                pass.totalMs += elapsed;
                pass.maxMs = (std::max)(pass.maxMs, elapsed);
                pass.drawCalls += sample.drawCalls;
                pass.vertexCount += sample.vertexCount;
                pass.triangleCount += sample.triangleCount;
                pass.shaderSwitches += sample.shaderSwitches;
            }
        }

        std::sort(summary.passes.begin(), summary.passes.end(),
                  [](const EditorProfilerGpuPass& a,
                     const EditorProfilerGpuPass& b) {
                      if (a.totalMs != b.totalMs)
                          return a.totalMs > b.totalMs;
                      return a.passName < b.passName;
                  });

        summary.passSamples =
            static_cast<uint32>(summary.passes.size());
        for (const EditorProfilerGpuPass& pass : summary.passes) {
            summary.totalMs += pass.totalMs;
            summary.totalDrawCalls += pass.drawCalls;
            summary.totalVertexCount += pass.vertexCount;
            summary.totalTriangleCount += pass.triangleCount;
            summary.totalShaderSwitches += pass.shaderSwitches;
        }
        return summary;
    }

    struct EditorProfilerPhysicsSummary {
        uint32 frameCount = 0;
        double latestStepMs = 0.0;
        double avgStepMs = 0.0;
        double minStepMs = 0.0;
        double maxStepMs = 0.0;
        uint32 latestActiveBodies = 0;
        uint32 peakActiveBodies = 0;
        uint32 latestCollisionTests = 0;
        uint32 latestContacts = 0;
        uint64 totalCollisionTests = 0;
        uint64 totalContacts = 0;
    };

    /// Summarizes physics samples across @p frames. Null frames are ignored;
    /// negative/non-finite step times are clamped to zero. "Latest" fields
    /// come from the last non-null frame in the input order.
    inline EditorProfilerPhysicsSummary SummarizeEditorProfilerPhysics(
        const std::vector<const Debug::FrameSample*>& frames) {
        EditorProfilerPhysicsSummary summary;
        double stepSum = 0.0;
        double minStep = (std::numeric_limits<double>::max)();
        double maxStep = 0.0;

        for (const Debug::FrameSample* frame : frames) {
            if (!frame) continue;
            if (summary.frameCount == 0) {
                minStep = 0.0;
            }
            ++summary.frameCount;
            const Debug::PhysicsSample& sample = frame->physicsSample;
            const double step =
                EditorProfilerToolsDetail::SanitizeMs(sample.stepTimeMs);
            stepSum += step;
            if (summary.frameCount == 1) {
                minStep = step;
                maxStep = step;
            } else {
                minStep = (std::min)(minStep, step);
                maxStep = (std::max)(maxStep, step);
            }
            summary.latestStepMs = step;
            summary.latestActiveBodies = sample.activeBodies;
            summary.latestCollisionTests = sample.collisionTests;
            summary.latestContacts = sample.contacts;
            summary.peakActiveBodies =
                (std::max)(summary.peakActiveBodies, sample.activeBodies);
            summary.totalCollisionTests +=
                static_cast<uint64>(sample.collisionTests);
            summary.totalContacts += static_cast<uint64>(sample.contacts);
        }

        if (summary.frameCount > 0) {
            summary.avgStepMs =
                stepSum / static_cast<double>(summary.frameCount);
            summary.minStepMs = minStep;
            summary.maxStepMs = maxStep;
        }
        return summary;
    }

    // ============================================================
    // 帧预算判定（9.593）
    // ============================================================
    enum class EditorProfilerFrameVerdict { Unknown, Good, Warning, OverBudget };

    /// True when @p goodMs / @p warningMs form a usable 60/30 fps budget pair.
    inline bool IsValidEditorProfilerBudgetRange(double goodMs, double warningMs) {
        return std::isfinite(goodMs) && std::isfinite(warningMs) &&
               goodMs > 0.0 && warningMs > goodMs;
    }

    /// Classifies @p frameTimeMs against the budget pair. Non-finite or
    /// negative frame times and inverted budget ranges yield Unknown (never
    /// "Good"), so a broken sample can not masquerade as a healthy frame.
    inline EditorProfilerFrameVerdict ClassifyEditorProfilerFrameVerdict(
        double frameTimeMs, double goodMs = 16.67, double warningMs = 33.33) {
        if (!std::isfinite(frameTimeMs) || frameTimeMs < 0.0)
            return EditorProfilerFrameVerdict::Unknown;
        if (!IsValidEditorProfilerBudgetRange(goodMs, warningMs))
            return EditorProfilerFrameVerdict::Unknown;
        if (frameTimeMs <= goodMs) return EditorProfilerFrameVerdict::Good;
        if (frameTimeMs <= warningMs) return EditorProfilerFrameVerdict::Warning;
        return EditorProfilerFrameVerdict::OverBudget;
    }

    inline const char* EditorProfilerFrameVerdictLabel(
        EditorProfilerFrameVerdict verdict) {
        switch (verdict) {
            case EditorProfilerFrameVerdict::Good: return "On Budget";
            case EditorProfilerFrameVerdict::Warning: return "Below 60 FPS";
            case EditorProfilerFrameVerdict::OverBudget: return "Below 30 FPS";
            case EditorProfilerFrameVerdict::Unknown: return "Unknown";
        }
        return "Unknown";
    }

    /// Clamps a requested profiler module index into [0, moduleCount-1].
    /// Non-positive module counts collapse to 0.
    inline int ClampEditorProfilerModuleIndex(int requested, int moduleCount) {
        if (moduleCount <= 1 || requested <= 0) return 0;
        if (requested >= moduleCount) return moduleCount - 1;
        return requested;
    }

    // ============================================================
    // CPU 火焰图聚合（9.593）
    // ============================================================
    struct EditorProfilerFlameNode {
        std::string name;
        uint32 depth = 0;
        uint32 occurrences = 0;
        double totalMs = 0.0;
        double maxMs = 0.0;
    };

    struct EditorProfilerFlameGraph {
        std::vector<EditorProfilerFlameNode> nodes;
        uint32 frameCount = 0;
        uint32 sampleCount = 0;
        /// Deepest row index present; 0 with an empty node list.
        uint32 maxDepth = 0;
        /// Sum of every depth-0 scope, i.e. the width of the root row.
        double rootTotalMs = 0.0;
    };

    /// Aggregates CPU scopes across @p frames by (name, depth). Null frames and
    /// unnamed scopes are skipped; negative/non-finite elapsed times clamp to
    /// zero. Depths at or beyond @p maxDepth fold into the deepest row so a
    /// pathological hierarchy can not overflow the canvas; @p maxDepth == 0 is
    /// normalized to a single row. Rows sort by depth ascending, then total
    /// time descending, then name ascending for deterministic presentation.
    inline EditorProfilerFlameGraph BuildEditorProfilerFlameGraph(
        const std::vector<const Debug::FrameSample*>& frames,
        uint32 maxDepth = 8) {
        EditorProfilerFlameGraph graph;
        if (maxDepth == 0) maxDepth = 1;

        std::unordered_map<std::string, size_t> indexByScope;
        for (const Debug::FrameSample* frame : frames) {
            if (!frame) continue;
            ++graph.frameCount;
            for (const Debug::CPUSample& sample : frame->cpuSamples) {
                if (sample.name.empty()) continue;
                const uint32 depth =
                    sample.depth >= maxDepth ? maxDepth - 1 : sample.depth;
                std::string key = sample.name;
                key.push_back('\x1f');
                key += std::to_string(depth);
                auto found = indexByScope.find(key);
                if (found == indexByScope.end()) {
                    EditorProfilerFlameNode node;
                    node.name = sample.name;
                    node.depth = depth;
                    graph.nodes.push_back(std::move(node));
                    found = indexByScope
                                .emplace(std::move(key), graph.nodes.size() - 1)
                                .first;
                }
                EditorProfilerFlameNode& node = graph.nodes[found->second];
                const double elapsed =
                    EditorProfilerToolsDetail::SanitizeMs(sample.elapsedMs);
                ++node.occurrences;
                node.totalMs += elapsed;
                node.maxMs = (std::max)(node.maxMs, elapsed);
                if (depth == 0) graph.rootTotalMs += elapsed;
                ++graph.sampleCount;
            }
        }

        std::sort(graph.nodes.begin(), graph.nodes.end(),
                  [](const EditorProfilerFlameNode& a,
                     const EditorProfilerFlameNode& b) {
                      if (a.depth != b.depth) return a.depth < b.depth;
                      if (a.totalMs != b.totalMs) return a.totalMs > b.totalMs;
                      return a.name < b.name;
                  });
        for (const EditorProfilerFlameNode& node : graph.nodes)
            graph.maxDepth = (std::max)(graph.maxDepth, node.depth);
        return graph;
    }

    /// Maps a horizontal cursor position inside a timeline canvas to a frame
    /// index. Returns -1 for empty timelines, invalid canvas width, cursor
    /// positions outside [0, width) or non-finite input.
    inline int PickEditorProfilerFrameIndex(float localX, float canvasWidth,
                                            size_t frameCount) {
        if (frameCount == 0 || !std::isfinite(localX) ||
            !std::isfinite(canvasWidth) || canvasWidth <= 0.0f)
            return -1;
        if (localX < 0.0f || localX >= canvasWidth) return -1;
        const double ratio =
            static_cast<double>(localX) / static_cast<double>(canvasWidth);
        size_t index = static_cast<size_t>(ratio * frameCount);
        if (index >= frameCount) index = frameCount - 1;
        return static_cast<int>(index);
    }

} // namespace Engine
