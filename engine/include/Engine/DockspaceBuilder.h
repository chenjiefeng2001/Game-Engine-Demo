#pragma once

/**
 * @file DockspaceBuilder.h
 * @brief 全屏 Docking 工作台 — 实现 Unity/Unreal 风格的可拖拽面板系统
 *
 * 在 Application::OnImGui() 的最外层调用：
 * @code
 *   DockspaceBuilder dockspace;
 *   dockspace.Begin("MainDockspace");
 *
 *   // 在此之间渲染所有编辑器面板
 *   m_HierarchyPanel.OnImGui();
 *   m_InspectorPanel.OnImGui();
 *   m_ConsolePanel.OnImGui();
 *   ViewportPanel();
 *
 *   dockspace.End();
 * @endcode
 *
 * Begin() 内部会：
 *   1. 创建一个覆盖整个视口的透明窗口（无背景、无标题栏、无滚动条）
 *   2. 调用 ImGui::DockSpaceOverViewport() 挂载 Docking 系统
 *   3. 首次运行时调用 SetupDefaultLayout() 创建初始面板布局
 */

#include "Engine/Types.h"
#include <cstdint>

namespace Engine {

    class DockspaceBuilder {
    public:
        DockspaceBuilder();
        ~DockspaceBuilder();

        DockspaceBuilder(const DockspaceBuilder&) = delete;
        DockspaceBuilder& operator=(const DockspaceBuilder&) = delete;

        /**
         * @brief 开始 Dockspace 帧
         *
         * 创建全屏透明窗口，调用 DockSpaceOverViewport()。
         * 所有编辑器面板应在此调用之后、End() 之前渲染。
         *
         * @param dockspaceId  Dockspace 的唯一标识符（用于持久化布局）
         */
        void Begin(const char* dockspaceId = "MainDockspace");

        /** @brief 结束 Dockspace 帧 */
        void End();

        /**
         * @brief 设置初始布局（仅在首次运行或 ResetLayout() 之后生效）
         *
         * 默认布局：
         *   ┌────────────┬──────────────┬────────────┐
         *   │            │              │            │
         *   │ Hierarchy  │   Viewport   │ Inspector  │
         *   │   (Left)   │   (Center)   │  (Right)   │
         *   │            │              │            │
         *   ├────────────┴──────────────┴────────────┤
         *   │              Console (Bottom)          │
         *   └────────────────────────────────────────┘
         *
         * 具体切分比例与窗口归属来自 EditorLayoutSpec.h（kLayout*Fraction、
         * kEditorDockEntries），切分算术来自 EditorDockspaceLayoutTools.h；
         * 本函数只负责把计算结果交给 DockBuilder 应用。
         *
         * Fail-Closed：工作区尺寸非法或任一区域会被切到 0 面积时直接返回，
         * m_LastLayoutValid 保持 false，Begin() 下一帧重试而不是留下空布局。
         */
        void SetupDefaultLayout();

        /** @brief 查询是否已完成初始布局 */
        bool IsLayoutInitialized() const { return m_LayoutInitialized; }

        /** @brief 最近一次 SetupDefaultLayout() 是否真的应用成功 */
        bool IsLayoutApplied() const { return m_LastLayoutValid; }

        /** @brief 最近一次应用成功时停靠的窗口数量（未应用时为 0） */
        uint32 GetDockedWindowCount() const { return m_LastDockedWindowCount; }

        /** @brief 标记布局为未初始化，下次 Begin() 时重新创建（如用户请求重置布局） */
        void ResetLayout() { m_LayoutInitialized = false; }

    private:
        /** Dockspace 的 ImGuiID */
        uint64 m_DockspaceId = 0;

        /** 是否已完成初始布局设置 */
        bool m_LayoutInitialized = false;

        /** 最近一次布局应用是否成功（Fail-Closed 判定结果） */
        bool m_LastLayoutValid = false;

        /** 最近一次成功停靠的窗口数量 */
        uint32 m_LastDockedWindowCount = 0;
    };

} // namespace Engine