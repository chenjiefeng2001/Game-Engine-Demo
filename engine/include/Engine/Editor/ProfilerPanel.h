#pragma once

/**
 * @file ProfilerPanel.h
 * @brief 工业级性能分析器面板 — 火焰图 + 时间轴 + 多维度监控
 *
 * 功能：
 *   - CPU / GPU / Memory / Physics 多维度时间轴
 *   - 帧捕获（冻结帧供逐帧分析）
 *   - 性能预警标记
 *   - 数据导出
 */

#include "Engine/Types.h"
#include "Engine/Debug/ProfilerCore.h"
#include <string>
#include <vector>

namespace Engine {

    class ProfilerPanel {
    public:
        ProfilerPanel();
        ~ProfilerPanel() = default;

        void OnImGui(Debug::ProfilerCore& profiler);

        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }
        void ToggleVisibility() { m_Visible = !m_Visible; }

        /** 模块页数量（CPU / GPU / Memory / Physics） */
        static constexpr int kModuleCount = 4;

        /** 选择模块页；越界索引 Fail-Closed 钳制到 [0, kModuleCount-1] */
        void SelectModule(int index);
        int GetSelectedModule() const { return m_SelectedModule; }

        /** CPU 火焰图开关 */
        void SetFlameGraphEnabled(bool enabled) { m_ShowFlameGraph = enabled; }
        bool IsFlameGraphEnabled() const { return m_ShowFlameGraph; }
        void ToggleFlameGraph() { m_ShowFlameGraph = !m_ShowFlameGraph; }

    private:
        void DrawLiveFrameHeader(Debug::ProfilerCore& profiler);
        void DrawModuleTabs();
        void DrawFlameGraph(Debug::ProfilerCore& profiler);
        void DrawCPUTimeline(Debug::ProfilerCore& profiler);
        void DrawGPUTimeline(Debug::ProfilerCore& profiler);
        void DrawTimelineGraph(
            const std::vector<const Debug::FrameSample*>& frames, bool gpuView,
            const char* invisibleButtonId);
        void DrawPhysicsView(Debug::ProfilerCore& profiler);
        void DrawMemoryChart(Debug::ProfilerCore& profiler);
        void DrawCaptureControls(Debug::ProfilerCore& profiler);
        void DrawAggregatedStats(const Debug::ProfilerCore::AggregatedStats& stats);

        bool m_Visible = true;
        int m_SelectedModule = 0;
        bool m_ShowFlameGraph = true;
    };

} // namespace Engine