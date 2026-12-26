#include "Engine/DockspaceBuilder.h"

#include "Engine/Core/Log.h"
#include "Engine/Editor/EditorDockspaceLayoutTools.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace Engine {

    DockspaceBuilder::DockspaceBuilder() = default;

    DockspaceBuilder::~DockspaceBuilder() = default;

    void DockspaceBuilder::Begin(const char* dockspaceId) {
        // ── 1. 挂载 DockSpace（全屏覆盖主视口） ──
        // DockSpaceOverViewport() 内部会创建一个覆盖整个视口的透明窗口，
        // 然后调用 DockSpace() 挂载 Docking 系统。
        // ImGuiDockNodeFlags_PassthruCentralNode 让中央节点的背景透明，
        // 使得场景渲染内容能透过面板间隙可见。
        ImGuiID id = ImGui::GetID(dockspaceId);
        m_DockspaceId = static_cast<uint64>(ImGui::DockSpaceOverViewport(
            id, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode));

        // ── 2. 首次运行（或 ResetLayout 之后）→ 创建默认布局 ──
        if (!m_LayoutInitialized) {
            SetupDefaultLayout();
            // SetupDefaultLayout 失败（工作区尺寸非法）时保持未初始化，
            // 下一帧再试；否则会留下一个完全没有停靠关系的空 DockSpace。
            m_LayoutInitialized = m_LastLayoutValid;
        }
    }

    void DockspaceBuilder::End() {
        // DockSpaceOverViewport 不需要手动 End()
        // 窗口在 DockSpaceOverViewport 内部自动管理
    }

    // ============================================================
    // 默认布局
    //
    //   ┌──────────────┬──────────────────────┬──────────────┐
    //   │              │                      │  Inspector   │
    //   │  Left Side   │      Center          │  (RightTop)  │
    //   │  (Hierarchy) │    (Viewport)        ├──────────────┤
    //   │              │                      │  RightBottom │
    //   ├──────────────┴──────────────────────┴──────────────┤
    //   │                   Bottom (Console)                 │
    //   └────────────────────────────────────────────────────┘
    //
    // 切分顺序与比例来自 EditorLayoutSpec.h（kLayout*Fraction），
    // 窗口归属来自 kEditorDockEntries，切分算术来自
    // EditorDockspaceLayoutTools.h —— 三处都不在这里重复写死。
    // ============================================================

    void DockspaceBuilder::SetupDefaultLayout() {
        m_LastLayoutValid = false;

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        if (!viewport || m_DockspaceId == 0) return;

        const ImVec2 workSize = viewport->WorkSize;
        if (!IsValidEditorDockspaceExtent(workSize.x, workSize.y)) return;

        // 先算纯逻辑矩形：它同时充当 Fail-Closed 校验（任一区域塌陷即拒绝建布局）。
        const EditorDockspaceLayout layout =
            ComputeEditorDockspaceLayout(workSize.x, workSize.y);
        if (!layout.valid) return;

        const ImGuiID dockspaceId = static_cast<ImGuiID>(m_DockspaceId);

        ImGui::DockBuilderRemoveNode(dockspaceId);
        ImGui::DockBuilderAddNode(
            dockspaceId,
            ImGuiDockNodeFlags_DockSpace | ImGuiDockNodeFlags_PassthruCentralNode);
        ImGui::DockBuilderSetNodeSize(dockspaceId, workSize);

        ImGuiID mainNode = dockspaceId;
        const ImGuiID dockBottom = ImGui::DockBuilderSplitNode(
            mainNode, ImGuiDir_Down, kLayoutBottomFraction, nullptr, &mainNode);
        const ImGuiID dockRight = ImGui::DockBuilderSplitNode(
            mainNode, ImGuiDir_Right, kLayoutRightFraction, nullptr, &mainNode);
        const ImGuiID dockLeft = ImGui::DockBuilderSplitNode(
            mainNode, ImGuiDir_Left, kLayoutLeftFraction, nullptr, &mainNode);

        ImGuiID dockRightTop = dockRight;
        const ImGuiID dockRightBottom = ImGui::DockBuilderSplitNode(
            dockRightTop, ImGuiDir_Down, kLayoutRightBottomFraction, nullptr,
            &dockRightTop);

        // 下标必须与 EditorDockZone 的枚举值一一对应。
        const ImGuiID zoneNode[kEditorZoneCount] = {
            dockLeft, mainNode, dockBottom, dockRightTop, dockRightBottom};

        uint32 dockedWindows = 0;
        for (size_t i = 0; i < kEditorDockEntryCount; ++i) {
            const EditorDockEntry& entry = kEditorDockEntries[i];
            const int zone = EditorDockZoneIndex(entry.Zone);
            if (zone < 0 || zone >= kEditorZoneCount) continue;
            if (!entry.WindowTitle || *entry.WindowTitle == '\0') continue;
            ImGui::DockBuilderDockWindow(entry.WindowTitle, zoneNode[zone]);
            ++dockedWindows;
        }

        ImGui::DockBuilderFinish(dockspaceId);

        m_LastLayoutValid = dockedWindows > 0;
        if (!m_LastLayoutValid) return;

        m_LastDockedWindowCount = dockedWindows;
        Log::Info("DockspaceBuilder: default layout applied ({} windows, {} zones)",
                  dockedWindows, kEditorZoneCount);
    }

} // namespace Engine
