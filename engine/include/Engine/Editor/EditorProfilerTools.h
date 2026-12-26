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
