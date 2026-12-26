#include "Engine/Editor/ProfilerPanel.h"
#include "Engine/Core/Log.h"
#include "Engine/Debug/ProfilerCore.h"
#include "Engine/Editor/EditorProfilerTools.h"
#include "Engine/Editor/IconsFontAwesome6.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>

namespace Engine {

    ProfilerPanel::ProfilerPanel() = default;

    void ProfilerPanel::SelectModule(int index) {
        m_SelectedModule = ClampEditorProfilerModuleIndex(index, kModuleCount);
    }

    void ProfilerPanel::DrawLiveFrameHeader(Debug::ProfilerCore& profiler) {
        const Debug::FrameSample* frame = profiler.GetLastFrame();
        if (!frame) {
            ImGui::TextDisabled("No frame samples recorded yet...");
            return;
        }

        const EditorProfilerFrameVerdict verdict =
            ClassifyEditorProfilerFrameVerdict(frame->frameTimeMs);
        ImVec4 color(0.7f, 0.7f, 0.7f, 1.0f);
        switch (verdict) {
            case EditorProfilerFrameVerdict::Good:
                color = ImVec4(0.45f, 0.9f, 0.45f, 1.0f);
                break;
            case EditorProfilerFrameVerdict::Warning:
                color = ImVec4(0.95f, 0.85f, 0.35f, 1.0f);
                break;
            case EditorProfilerFrameVerdict::OverBudget:
                color = ImVec4(0.95f, 0.4f, 0.4f, 1.0f);
                break;
            case EditorProfilerFrameVerdict::Unknown:
                break;
        }

        ImGui::TextColored(color, "#%llu  %.2f ms  (%s)",
                           static_cast<unsigned long long>(frame->frameIndex),
                           frame->frameTimeMs,
                           EditorProfilerFrameVerdictLabel(verdict));
        ImGui::SameLine();
        const double fps = (std::isfinite(frame->frameTimeMs) &&
                            frame->frameTimeMs > 0.0)
                               ? 1000.0 / frame->frameTimeMs
                               : 0.0;
        ImGui::TextDisabled("| %.1f FPS", fps);
        ImGui::SameLine();
        ImGui::Text("| CPU %.2f ms | GPU %.2f ms", frame->cpuTotalMs,
                    frame->gpuTotalMs);
        ImGui::SameLine();
        ImGui::Text("| Draws %u | Scopes %zu", frame->totalDrawCalls,
                    frame->cpuSamples.size());
    }

    void ProfilerPanel::DrawModuleTabs() {
        static const char* const kModules[ProfilerPanel::kModuleCount] = {
            "CPU", "GPU", "Memory", "Physics"};

        for (int i = 0; i < ProfilerPanel::kModuleCount; ++i) {
            const bool selected = (i == m_SelectedModule);
            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImVec4(0.26f, 0.45f, 0.70f, 1.0f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                      ImVec4(0.30f, 0.50f, 0.75f, 1.0f));
            }
            if (ImGui::Button(kModules[i])) SelectModule(i);
            if (selected) ImGui::PopStyleColor(2);
            if (i + 1 < ProfilerPanel::kModuleCount) ImGui::SameLine();
        }
    }

    void ProfilerPanel::DrawFlameGraph(Debug::ProfilerCore& profiler) {
        const EditorProfilerFlameGraph graph =
            BuildEditorProfilerFlameGraph(profiler.GetRecentFrames(120));
        if (graph.nodes.empty()) {
            ImGui::TextDisabled("No CPU scopes recorded...");
            return;
        }

        ImGui::Text("CPU Flame Graph (%u frames / %u scopes / %u rows)",
                    graph.frameCount, graph.sampleCount, graph.maxDepth + 1);

        const double rootTotalMs =
            graph.rootTotalMs > 0.0 ? graph.rootTotalMs : 1.0;
        constexpr float kRowHeight = 22.0f;

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float canvasWidth = ImGui::GetContentRegionAvail().x;
        const float canvasHeight =
            static_cast<float>(graph.maxDepth + 1) * kRowHeight;
        ImGui::InvisibleButton("##flameCanvas",
                               ImVec2(canvasWidth, canvasHeight));
        dl->AddRectFilled(origin,
                          ImVec2(origin.x + canvasWidth,
                                 origin.y + canvasHeight),
                          IM_COL32(20, 20, 25, 255));
        dl->AddRect(origin,
                    ImVec2(origin.x + canvasWidth, origin.y + canvasHeight),
                    IM_COL32(60, 60, 70, 255));

        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        std::vector<float> rowCursor(
            static_cast<size_t>(graph.maxDepth) + 1, 0.0f);

        for (const EditorProfilerFlameNode& node : graph.nodes) {
            const float width = (std::max)(
                1.0f, static_cast<float>(node.totalMs / rootTotalMs) *
                          canvasWidth);
            const float y =
                origin.y + static_cast<float>(node.depth) * kRowHeight;
            float& x = rowCursor[node.depth];
            const ImVec2 a(origin.x + x, y + 2.0f);
            const ImVec2 b(origin.x + x + width - 2.0f, y + kRowHeight - 2.0f);
            x += width;
            if (b.x <= a.x) continue;

            const int shade = static_cast<int>(node.depth) * 16;
            const ImU32 fill = IM_COL32(
                (std::min)(60 + shade, 160), (std::min)(110 + shade, 190),
                (std::max)(190 - shade, 90), 220);
            dl->AddRectFilled(a, b, fill, 2.0f);
            dl->AddRect(a, b, IM_COL32(15, 15, 20, 200), 2.0f);
            if (b.x - a.x > 48.0f) {
                dl->AddText(ImVec2(a.x + 4.0f, a.y + 3.0f),
                            IM_COL32(235, 235, 240, 255), node.name.c_str());
            }

            if (hovered && mouse.x >= a.x && mouse.x < b.x &&
                mouse.y >= a.y && mouse.y < b.y) {
                ImGui::BeginTooltip();
                ImGui::Text("%s", node.name.c_str());
                ImGui::Text("Depth: %u | Occurrences: %u", node.depth,
                            node.occurrences);
                ImGui::Text("Total: %.2f ms | Max: %.2f ms", node.totalMs,
                            node.maxMs);
                ImGui::EndTooltip();
            }
        }
    }

    void ProfilerPanel::OnImGui(Debug::ProfilerCore& profiler) {
        if (!m_Visible) return;

        ImGui::SetNextWindowSize(ImVec2(600, 400), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(ImVec2(320, 200), ImVec2(FLT_MAX, FLT_MAX));
        ImGui::Begin("Profiler", &m_Visible);

        // ── 实时帧头信息（来自 ProfilerCore 的最后一帧） ──
        DrawLiveFrameHeader(profiler);
        ImGui::Separator();

        // ── 模块页（CPU / GPU / Memory / Physics） ──
        DrawModuleTabs();
        ImGui::Separator();

        // ── 聚合统计（始终显示） ──
        auto stats = profiler.GetAggregatedStats(60);
        DrawAggregatedStats(stats);

        ImGui::Separator();

        // ── 选定模块详细视图 ──
        switch (m_SelectedModule) {
            case 0: DrawCPUTimeline(profiler); break;
            case 1: DrawGPUTimeline(profiler); break;
            case 2: DrawMemoryChart(profiler); break;
            case 3: DrawPhysicsView(profiler); break;
            default: break;
        }

        // ── 帧捕获控件 ──
        DrawCaptureControls(profiler);

        ImGui::End();
    }

    void ProfilerPanel::DrawAggregatedStats(const Debug::ProfilerCore::AggregatedStats& stats) {
        ImGui::Columns(3, "##ProfilerStats", false);

        ImGui::TextColored(ImVec4(0.6f, 1.0f, 0.6f, 1.0f), "Frame Time");
        ImGui::Text("Avg: %.1f ms", stats.avgFrameTimeMs);
        ImGui::Text("Min: %.1f ms  Max: %.1f ms", stats.minFrameTimeMs, stats.maxFrameTimeMs);

        ImGui::NextColumn();
        ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "CPU/GPU");
        ImGui::Text("CPU: %.1f ms", stats.avgCPUms);
        ImGui::Text("GPU: %.1f ms", stats.avgGPUms);

        ImGui::NextColumn();
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.6f, 1.0f), "Draw Calls");
        ImGui::Text("Avg: %.0f", stats.avgDrawCalls);
        ImGui::Text("Total: %u", stats.totalDrawCalls);

        ImGui::Columns(1);
    }

    void ProfilerPanel::DrawCPUTimeline(Debug::ProfilerCore& profiler) {
        ImGui::Text("CPU Timeline (last 120 frames)");
        ImGui::SameLine();
        ImGui::Checkbox("Flame Graph", &m_ShowFlameGraph);
        ImGui::Separator();
        DrawTimelineGraph(profiler.GetRecentFrames(120), false, "##cpuTimeline");

        if (!m_ShowFlameGraph) return;
        ImGui::Separator();
        DrawFlameGraph(profiler);
    }

    void ProfilerPanel::DrawGPUTimeline(Debug::ProfilerCore& profiler) {
        ImGui::Text("GPU Timeline (last 120 frames)");
        ImGui::Separator();
        DrawTimelineGraph(profiler.GetRecentFrames(120), true, "##gpuTimeline");

        ImGui::Separator();
        ImGui::Text("GPU Passes (last 60 frames)");
        auto frames = profiler.GetRecentFrames(60);
        const auto summary = BuildEditorProfilerGpuSummary(frames);
        if (summary.passSamples == 0) {
            ImGui::TextDisabled("No GPU pass samples recorded...");
            return;
        }
        ImGui::Text("Passes: %u | Total: %.2f ms | Draws: %u | Verts: %u | Tris: %u | Shader Switches: %u",
                    summary.passSamples, summary.totalMs, summary.totalDrawCalls,
                    summary.totalVertexCount, summary.totalTriangleCount,
                    summary.totalShaderSwitches);
        ImGui::BeginChild("##GpuPassScroll", ImVec2(0, 180), true,
                          ImGuiWindowFlags_HorizontalScrollbar);
        if (ImGui::BeginTable("##GpuPassTable", 8,
                              ImGuiTableFlags_Borders |
                                  ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Pass");
            ImGui::TableSetupColumn("Samples");
            ImGui::TableSetupColumn("Total ms");
            ImGui::TableSetupColumn("Max ms");
            ImGui::TableSetupColumn("Draws");
            ImGui::TableSetupColumn("Verts");
            ImGui::TableSetupColumn("Tris");
            ImGui::TableSetupColumn("Switches");
            ImGui::TableHeadersRow();
            for (const auto& pass : summary.passes) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(pass.passName.c_str());
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%u", pass.samples);
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%.2f", pass.totalMs);
                ImGui::TableSetColumnIndex(3);
                ImGui::Text("%.2f", pass.maxMs);
                ImGui::TableSetColumnIndex(4);
                ImGui::Text("%u", pass.drawCalls);
                ImGui::TableSetColumnIndex(5);
                ImGui::Text("%u", pass.vertexCount);
                ImGui::TableSetColumnIndex(6);
                ImGui::Text("%u", pass.triangleCount);
                ImGui::TableSetColumnIndex(7);
                ImGui::Text("%u", pass.shaderSwitches);
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
    }

    void ProfilerPanel::DrawTimelineGraph(
        const std::vector<const Debug::FrameSample*>& frames, bool gpuView,
        const char* invisibleButtonId) {
        if (frames.empty()) {
            ImGui::TextDisabled("No data yet...");
            return;
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
        const float canvasWidth = ImGui::GetContentRegionAvail().x;
        const float canvasHeight = 120.0f;
        const ImVec2 canvasSize(canvasWidth, canvasHeight);

        ImGui::InvisibleButton(invisibleButtonId, canvasSize);
        const ImRect canvasRect(
            canvasPos, ImVec2(canvasPos.x + canvasWidth, canvasPos.y + canvasHeight));
        dl->AddRectFilled(canvasRect.Min, canvasRect.Max, IM_COL32(20, 20, 25, 255));
        dl->AddRect(canvasRect.Min, canvasRect.Max, IM_COL32(60, 60, 70, 255));

        constexpr double maxTime = 33.0;
        const float thresholdY16 =
            canvasPos.y + canvasHeight * (1.0f - 16.0f / 33.0f);
        const float thresholdY33 = canvasPos.y;
        dl->AddLine(ImVec2(canvasPos.x, thresholdY16),
                    ImVec2(canvasPos.x + canvasWidth, thresholdY16),
                    IM_COL32(0, 200, 0, 100));
        dl->AddLine(ImVec2(canvasPos.x, thresholdY33),
                    ImVec2(canvasPos.x + canvasWidth, thresholdY33),
                    IM_COL32(200, 200, 0, 100));

        const float barWidth =
            canvasWidth / (std::max)(static_cast<float>(frames.size()), 1.0f);
        for (size_t i = 0; i < frames.size(); ++i) {
            const Debug::FrameSample* frame = frames[i];
            if (!frame) continue;
            double metric = gpuView ? frame->gpuTotalMs : frame->frameTimeMs;
            if (!std::isfinite(metric) || metric < 0.0) metric = 0.0;
            metric = (std::min)(metric, maxTime);
            const float h = static_cast<float>(metric / maxTime) * canvasHeight;
            const float x = canvasPos.x + static_cast<float>(i) * barWidth;
            const float y = canvasPos.y + canvasHeight - h;

            ImU32 color;
            if (metric < 16.0) color = IM_COL32(50, 200, 80, 200);
            else if (metric < 33.0) color = IM_COL32(200, 180, 50, 200);
            else color = IM_COL32(200, 50, 50, 200);
            dl->AddRectFilled(ImVec2(x, y),
                              ImVec2(x + barWidth, canvasPos.y + canvasHeight),
                              color);

            if (!gpuView) {
                double cpuMetric = frame->cpuTotalMs;
                if (!std::isfinite(cpuMetric) || cpuMetric < 0.0) cpuMetric = 0.0;
                cpuMetric = (std::min)(cpuMetric, maxTime);
                const float cpuH =
                    static_cast<float>(cpuMetric / maxTime) * canvasHeight;
                dl->AddRectFilled(
                    ImVec2(x, canvasPos.y + canvasHeight - cpuH),
                    ImVec2(x + barWidth * 0.5f, canvasPos.y + canvasHeight),
                    IM_COL32(100, 150, 255, 180));
            }
        }

        ImGui::SetCursorScreenPos(
            ImVec2(canvasPos.x, canvasPos.y + canvasHeight + 8));

        if (ImGui::IsItemHovered()) {
            const float localX = ImGui::GetIO().MousePos.x - canvasPos.x;
            const int index = PickEditorProfilerFrameIndex(
                localX, canvasWidth, frames.size());
            if (index >= 0) {
                const Debug::FrameSample* frame =
                    frames[static_cast<size_t>(index)];
                if (frame) {
                    ImGui::BeginTooltip();
                    ImGui::Text("Frame #%llu",
                                static_cast<unsigned long long>(frame->frameIndex));
                    ImGui::Text("Frame: %.2f ms (CPU %.2f / GPU %.2f)",
                                frame->frameTimeMs, frame->cpuTotalMs,
                                frame->gpuTotalMs);
                    ImGui::Text("Draw Calls: %u | GPU Passes: %zu",
                                frame->totalDrawCalls,
                                frame->gpuSamples.size());
                    ImGui::EndTooltip();
                }
            }
        }

        if (gpuView) {
            ImGui::TextColored(ImVec4(0.4f, 0.6f, 1.0f, 1), "GPU");
        } else {
            ImGui::TextColored(ImVec4(0.4f, 0.6f, 1.0f, 1), "CPU");
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.2f, 0.8f, 0.3f, 1), "Frame");
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(Hover to inspect)");
    }

    void ProfilerPanel::DrawPhysicsView(Debug::ProfilerCore& profiler) {
        auto frames = profiler.GetRecentFrames(120);
        const auto summary = SummarizeEditorProfilerPhysics(frames);
        if (summary.frameCount == 0) {
            ImGui::TextDisabled("No physics data...");
            return;
        }

        ImGui::Text("Physics Timeline (last %u frames)", summary.frameCount);
        ImGui::Separator();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
        const float canvasWidth = ImGui::GetContentRegionAvail().x;
        const float canvasHeight = 100.0f;
        ImGui::InvisibleButton("##physicsTimeline",
                               ImVec2(canvasWidth, canvasHeight));
        const ImRect canvasRect(
            canvasPos, ImVec2(canvasPos.x + canvasWidth, canvasPos.y + canvasHeight));
        dl->AddRectFilled(canvasRect.Min, canvasRect.Max, IM_COL32(20, 20, 25, 255));
        dl->AddRect(canvasRect.Min, canvasRect.Max, IM_COL32(60, 60, 70, 255));

        constexpr double maxStepMs = 16.0;
        const float threshold8 =
            canvasPos.y + canvasHeight * (1.0f - 8.0f / 16.0f);
        dl->AddLine(ImVec2(canvasPos.x, threshold8),
                    ImVec2(canvasPos.x + canvasWidth, threshold8),
                    IM_COL32(200, 200, 0, 100));
        const float barWidth =
            canvasWidth / (std::max)(static_cast<float>(frames.size()), 1.0f);
        for (size_t i = 0; i < frames.size(); ++i) {
            const Debug::FrameSample* frame = frames[i];
            if (!frame) continue;
            double step = frame->physicsSample.stepTimeMs;
            if (!std::isfinite(step) || step < 0.0) step = 0.0;
            step = (std::min)(step, maxStepMs);
            const float h = static_cast<float>(step / maxStepMs) * canvasHeight;
            const float x = canvasPos.x + static_cast<float>(i) * barWidth;
            const float y = canvasPos.y + canvasHeight - h;
            ImU32 color;
            if (step < 8.0) color = IM_COL32(50, 200, 80, 200);
            else if (step < 16.0) color = IM_COL32(200, 180, 50, 200);
            else color = IM_COL32(200, 50, 50, 200);
            dl->AddRectFilled(ImVec2(x, y),
                              ImVec2(x + barWidth, canvasPos.y + canvasHeight),
                              color);
        }
        ImGui::SetCursorScreenPos(
            ImVec2(canvasPos.x, canvasPos.y + canvasHeight + 8));

        if (ImGui::IsItemHovered()) {
            const float localX = ImGui::GetIO().MousePos.x - canvasPos.x;
            const int index = PickEditorProfilerFrameIndex(
                localX, canvasWidth, frames.size());
            if (index >= 0) {
                const Debug::FrameSample* frame =
                    frames[static_cast<size_t>(index)];
                if (frame) {
                    const auto& physics = frame->physicsSample;
                    ImGui::BeginTooltip();
                    ImGui::Text("Frame #%llu",
                                static_cast<unsigned long long>(frame->frameIndex));
                    ImGui::Text("Step: %.2f ms | Bodies: %u",
                                physics.stepTimeMs, physics.activeBodies);
                    ImGui::Text("Collision Tests: %u | Contacts: %u",
                                physics.collisionTests, physics.contacts);
                    ImGui::EndTooltip();
                }
            }
        }
        ImGui::TextDisabled("(Hover to inspect step time)");

        ImGui::Separator();
        ImGui::Text("Latest: Bodies %u | Step %.2f ms | Collision Tests %u | Contacts %u",
                    summary.latestActiveBodies, summary.latestStepMs,
                    summary.latestCollisionTests, summary.latestContacts);
        ImGui::Text("Window: Avg %.2f ms | Min %.2f ms | Max %.2f ms | Peak Bodies %u",
                    summary.avgStepMs, summary.minStepMs, summary.maxStepMs,
                    summary.peakActiveBodies);
        ImGui::Text("Totals: Collision Tests %llu | Contacts %llu",
                    static_cast<unsigned long long>(summary.totalCollisionTests),
                    static_cast<unsigned long long>(summary.totalContacts));
    }

    void ProfilerPanel::DrawMemoryChart(Debug::ProfilerCore& profiler) {
        const auto* frame = profiler.GetLastFrame();
        if (!frame) {
            ImGui::TextDisabled("No memory data...");
            return;
        }

        const auto& mem = frame->memorySample;

        // 内存分布圆环图（简化水平堆叠条）
        ImGui::Text("Memory Distribution");
        float totalBytes = static_cast<float>(mem.textureVRAMBytes + mem.bufferVRAMBytes + mem.usedHeapBytes);
        if (totalBytes > 0) {
            float texFrac = mem.textureVRAMBytes / totalBytes;
            float bufFrac = mem.bufferVRAMBytes / totalBytes;
            float heapFrac = mem.usedHeapBytes / totalBytes;

            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 pos = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x;
            float h = 24.0f;

            dl->AddRectFilled(pos, ImVec2(pos.x + w * texFrac, pos.y + h), IM_COL32(50, 150, 200, 200));
            dl->AddRectFilled(ImVec2(pos.x + w * texFrac, pos.y),
                             ImVec2(pos.x + w * (texFrac + bufFrac), pos.y + h),
                             IM_COL32(200, 100, 50, 200));
            dl->AddRectFilled(ImVec2(pos.x + w * (texFrac + bufFrac), pos.y),
                             ImVec2(pos.x + w, pos.y + h),
                             IM_COL32(100, 200, 100, 200));
            dl->AddRect(pos, ImVec2(pos.x + w, pos.y + h), IM_COL32(128, 128, 128, 128));

            ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h + 4));
            ImGui::Text("Textures: %.1f MB", mem.textureVRAMBytes / (1024.0 * 1024.0));
            ImGui::SameLine();
            ImGui::Text("Buffers: %.1f MB", mem.bufferVRAMBytes / (1024.0 * 1024.0));
            ImGui::SameLine();
            ImGui::Text("Heap: %.1f MB", mem.usedHeapBytes / (1024.0 * 1024.0));
        }

        // 资源计数
        ImGui::Separator();
        ImGui::Text("Texture Count: %u | Mesh Count: %u | Audio Clips: %u",
                     mem.textureCount, mem.meshCount, mem.audioClipCount);

        // 快照对比
        if (mem.diff.deltaBytes != 0) {
            ImGui::TextColored(mem.diff.deltaBytes > 0 ? ImVec4(1, 0.5f, 0.5f, 1) : ImVec4(0.5f, 1, 0.5f, 1),
                               "Delta: %+.1f KB (%u allocs / %u deallocs)",
                               mem.diff.deltaBytes / 1024.0,
                               mem.diff.allocationCount, mem.diff.deallocationCount);
        }
    }

    void ProfilerPanel::DrawCaptureControls(Debug::ProfilerCore& profiler) {
        ImGui::Separator();
        ImGui::Text("Frame Capture");

        if (profiler.IsCapturing()) {
            if (ImGui::Button("Stop Capture", ImVec2(120, 0))) {
                profiler.StopCapture();
            }
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1, 0.3f, 0.3f, 1), "RECORDING...");
        } else {
            if (ImGui::Button("Start Capture", ImVec2(120, 0))) {
                profiler.StartCapture();
            }
            ImGui::SameLine();
            if (ImGui::Button("Export Stats", ImVec2(100, 0))) {
                if (profiler.ExportCaptureToJSON("profiler_capture.json")) {
                    Log::Info("[Profiler] capture exported to profiler_capture.json ({} frames)",
                              profiler.GetCapture().frames.size());
                } else {
                    Log::Warn("[Profiler] capture export failed");
                }
            }
        }

        // 显示捕获结果
        const auto& capture = profiler.GetCapture();
        if (!capture.isCapturing && !capture.frames.empty()) {
            ImGui::Text("Captured %zu frames", capture.frames.size());
            if (ImGui::Button("Clear Capture")) {
                const_cast<Debug::FrameCapture&>(capture).frames.clear();
            }
        }
    }

} // namespace Engine