#include "Engine/Editor/MaterialGraphPanel.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace Engine {

namespace {

    ImU32 Rgba(int r, int g, int b, int a = 255) {
        return IM_COL32(r, g, b, a);
    }

    ImU32 NodeHeaderColor(MaterialGraph::MaterialNodeKind kind) {
        using MaterialGraph::MaterialNodeKind;
        switch (kind) {
            case MaterialNodeKind::Output:
                return Rgba(150, 72, 72);
            case MaterialNodeKind::ConstantFloat:
            case MaterialNodeKind::Color:
            case MaterialNodeKind::VectorParameter:
            case MaterialNodeKind::UV:
            case MaterialNodeKind::Time:
                return Rgba(58, 104, 148);
            case MaterialNodeKind::TextureSample:
                return Rgba(112, 78, 148);
            case MaterialNodeKind::Panner:
                return Rgba(58, 128, 122);
            default:
                return Rgba(68, 116, 78);
        }
    }

    ImU32 PinColor(MaterialGraph::MaterialValueType type) {
        using MaterialGraph::MaterialValueType;
        switch (type) {
            case MaterialValueType::Float:
            case MaterialValueType::Bool:
                return Rgba(190, 194, 202);
            case MaterialValueType::Vec2:
                return Rgba(120, 200, 125);
            case MaterialValueType::Vec3:
                return Rgba(110, 160, 240);
            case MaterialValueType::Vec4:
            case MaterialValueType::Color:
                return Rgba(240, 190, 90);
            case MaterialValueType::Texture2D:
                return Rgba(190, 120, 220);
        }
        return Rgba(200, 200, 200);
    }

    Vec2 PinWorldPosition(const MaterialGraph::MaterialNode& node,
                          bool outputPin, uint32 pinIndex) {
        const MaterialGraph::MaterialNodeMetrics metrics =
            MaterialGraph::DefaultMaterialNodeMetrics();
        const Vec2 size = MaterialGraph::GetMaterialNodeSize(node.kind);
        const float32 x = outputPin ? node.position.x + size.x : node.position.x;
        const float32 y = node.position.y + metrics.headerHeight +
                          (static_cast<float32>(pinIndex) + 0.5f) *
                              metrics.pinRowHeight;
        return Vec2(x, y);
    }

    float32 DistanceSquared(const ImVec2& a, const ImVec2& b) {
        const float32 dx = a.x - b.x;
        const float32 dy = a.y - b.y;
        return dx * dx + dy * dy;
    }

} // namespace

MaterialGraphPanel::MaterialGraphPanel() {
    m_PreviewSettings.width = 192;
    m_PreviewSettings.height = 192;
    m_PreviewSettings.time = 0.0f;
    InitializeDefaultGraph();
}

MaterialGraphPanel::~MaterialGraphPanel() = default;

void MaterialGraphPanel::InitializeDefaultGraph() {
    namespace MG = MaterialGraph;
    MG::MaterialGraph graph;
    const uint32 out = MG::AddMaterialNode(graph, MG::MaterialNodeKind::Output,
                                           Vec2(360.0f, 120.0f));
    const uint32 color = MG::AddMaterialNode(graph, MG::MaterialNodeKind::Color,
                                             Vec2(60.0f, 120.0f));
    if (out != 0 && color != 0)
        MG::AddMaterialLink(graph, color, 0, out, 0);
    if (!m_State.SetGraph(graph)) {
        SetStatus(false, "", "Failed to initialize material graph.");
        return;
    }
    m_Drag = DragKind::None;
    m_FitRequested = true;
    InvalidatePreview();
    SetStatus(true, "New material graph.", "");
}

void MaterialGraphPanel::SetStatus(bool ok, const char* okText,
                                   const char* failText) {
    m_StatusOk = ok;
    const char* text = ok ? okText : failText;
    m_Status = (text && text[0]) ? text
                                 : (ok ? "Done." : "Operation failed.");
    if (ok) {
        m_LastStateError.clear();
        return;
    }
    // Surface the editor state's concrete failure reason in the status bar.
    // The error is consumed so unrelated later failures never repeat a stale
    // message; it is cached for the Validation panel display.
    std::string error = m_State.TakeLastError();
    if (!error.empty()) {
        m_LastStateError = error;
        if (m_Status.find(m_LastStateError) == std::string::npos)
            m_Status += " (" + m_LastStateError + ")";
    }
}

void MaterialGraphPanel::InvalidatePreview() { m_PreviewDirty = true; }

void MaterialGraphPanel::MarkGraphEdited() { InvalidatePreview(); }

void MaterialGraphPanel::RefreshPreview() {
    m_PreviewSettings.width = 192;
    m_PreviewSettings.height = 192;
    m_PreviewSettings.time =
        std::isfinite(m_PreviewTime) ? m_PreviewTime : 0.0f;
    m_PreviewValid = MaterialGraph::RenderMaterialGraphPreview(
        m_State.Graph(), m_PreviewSettings, nullptr, m_PreviewImage);
    m_PreviewDirty = false;
}

void MaterialGraphPanel::FitView(float32 width, float32 height) {
    if (width <= 1.0f || height <= 1.0f) return;
    const MaterialGraph::MaterialGraph& graph = m_State.Graph();
    m_View.SetDpiScale(1.0f);
    if (graph.nodes.empty()) {
        m_View.SetZoom(1.0f);
        m_View.SetPan(Vec2(width * 0.5f, height * 0.5f));
        return;
    }
    float32 minX = 0.0f;
    float32 minY = 0.0f;
    float32 maxX = 0.0f;
    float32 maxY = 0.0f;
    bool first = true;
    for (const MaterialGraph::MaterialNode& node : graph.nodes) {
        const Vec2 size = MaterialGraph::GetMaterialNodeSize(node.kind);
        const float32 x0 = node.position.x;
        const float32 y0 = node.position.y;
        const float32 x1 = node.position.x + size.x;
        const float32 y1 = node.position.y + size.y;
        if (first) {
            minX = x0;
            minY = y0;
            maxX = x1;
            maxY = y1;
            first = false;
        } else {
            minX = (std::min)(minX, x0);
            minY = (std::min)(minY, y0);
            maxX = (std::max)(maxX, x1);
            maxY = (std::max)(maxY, y1);
        }
    }
    const float32 pad = 80.0f;
    const float32 worldW = (std::max)(1.0f, maxX - minX + pad * 2.0f);
    const float32 worldH = (std::max)(1.0f, maxY - minY + pad * 2.0f);
    float32 zoom = (std::min)(width / worldW, height / worldH) * 0.92f;
    if (!std::isfinite(zoom) || zoom <= 0.0f) zoom = 1.0f;
    m_View.SetZoom(zoom);
    const float32 scale = m_View.ScreenScale();
    const float32 centerX = (minX + maxX) * 0.5f;
    const float32 centerY = (minY + maxY) * 0.5f;
    m_View.SetPan(Vec2(width * 0.5f - centerX * scale,
                       height * 0.5f - centerY * scale));
}

bool MaterialGraphPanel::ApplyComputedPositions(
    const std::unordered_map<uint32, Vec2>& positions, const char* okText,
    const char* failText) {
    if (positions.empty()) {
        SetStatus(false, "", failText);
        return false;
    }
    bool changed = false;
    for (const auto& entry : positions) {
        const MaterialGraph::MaterialNode* node =
            MaterialGraph::FindMaterialNode(m_State.Graph(), entry.first);
        if (!node) {
            SetStatus(false, "", failText);
            return false;
        }
        if (!(node->position == entry.second)) changed = true;
    }
    if (!changed) {
        SetStatus(true, okText, "");
        return true;
    }
    if (!m_State.ApplyNodePositions(positions)) {
        SetStatus(false, "", failText);
        return false;
    }
    MarkGraphEdited();
    SetStatus(true, okText, "");
    return true;
}

bool MaterialGraphPanel::AddNodeAtCanvasCenter(
    MaterialGraph::MaterialNodeKind kind) {
    const Vec2 size = MaterialGraph::GetMaterialNodeSize(kind);
    const uint32 count =
        static_cast<uint32>(m_State.Graph().nodes.size());
    const float32 offset = static_cast<float32>(count % 5u) * 18.0f;
    const Vec2 position(m_LastCanvasCenterWorld.x - size.x * 0.5f + offset,
                        m_LastCanvasCenterWorld.y - size.y * 0.5f + offset);
    const uint32 id = m_State.AddNode(kind, position);
    if (id == 0) {
        SetStatus(false, "", "Add node failed.");
        return false;
    }
    MarkGraphEdited();
    SetStatus(true, "Node added.", "");
    return true;
}

void MaterialGraphPanel::AddPaletteNode(
    MaterialGraph::MaterialNodeKind kind) {
    AddNodeAtCanvasCenter(kind);
}

bool MaterialGraphPanel::SyncTarget(const std::shared_ptr<Mesh>& mesh,
                                    const std::string& name) {
    const bool changed = (m_SelectedMesh.get() != mesh.get()) ||
                         (m_SelectedName != name);
    m_SelectedMesh = mesh;
    m_SelectedName = name;
    if (changed) {
        if (mesh && mesh->IsValid())
            SetStatus(true, "Selected mesh bound for material authoring.", "");
        else
            SetStatus(true, "No mesh selected.", "");
    }
    return true;
}

bool MaterialGraphPanel::SelectAllNodes() {
    if (m_State.Graph().nodes.empty()) return false;
    m_State.SelectAllNodes();
    return true;
}

bool MaterialGraphPanel::NudgeSelectedNodes(float32 dx, float32 dy,
                                            bool largeStep) {
    const float32 step = largeStep ? kNodeNudgeLargeStep : kNodeNudgeStep;
    const Vec2 delta(dx * step, dy * step);
    if (!m_State.MoveSelectedNodes(delta)) return false;
    MarkGraphEdited();
    return true;
}

bool MaterialGraphPanel::SnapSelectedNodesToGrid(float32 gridSize) {
    if (!m_State.SnapSelectedNodesToGrid(gridSize)) return false;
    MarkGraphEdited();
    return true;
}

bool MaterialGraphPanel::ClearHistory() {
    if (!m_State.CanUndo() && !m_State.CanRedo()) return false;
    m_State.ClearHistory();
    return true;
}

void MaterialGraphPanel::OnImGui() {
    if (!m_Visible) return;
    ImGui::SetNextWindowSize(ImVec2(1280.0f, 780.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Material Graph", &m_Visible)) {
        ImGui::End();
        return;
    }
    if (m_PreviewDirty) RefreshPreview();
    DrawToolbar();
    DrawWorkspace();
    ImGui::End();
}

void MaterialGraphPanel::DrawToolbar() {
    ImGui::BeginChild("##MaterialGraphToolbar", ImVec2(0.0f, 78.0f), false,
                      ImGuiWindowFlags_NoScrollbar);

    const auto reportEdit = [this](bool ok, const char* okText,
                                   const char* failText) {
        SetStatus(ok, okText, failText);
        if (ok) MarkGraphEdited();
    };

    // Row 1: file, history, clipboard, fit.
    if (ImGui::Button("New")) InitializeDefaultGraph();
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        if (MaterialGraph::SaveMaterialGraphToFile(m_State.Graph(),
                                                   m_FilePath)) {
            SetStatus(true, "Graph saved.", "");
        } else {
            SetStatus(false, "", "Save failed.");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Load")) {
        MaterialGraph::MaterialGraph loaded;
        if (MaterialGraph::LoadMaterialGraphFromFile(m_FilePath, loaded) &&
            m_State.SetGraph(loaded)) {
            m_Drag = DragKind::None;
            m_FitRequested = true;
            MarkGraphEdited();
            SetStatus(true, "Graph loaded.", "");
        } else {
            SetStatus(false, "", "Load failed.");
        }
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(190.0f);
    ImGui::InputText("##MaterialGraphFile", m_FilePath, sizeof(m_FilePath));
    ImGui::SameLine();
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();

    ImGui::BeginDisabled(!m_State.CanUndo());
    if (ImGui::Button("Undo")) {
        reportEdit(m_State.Undo(), "Undo applied.", "Undo failed.");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_State.CanRedo());
    if (ImGui::Button("Redo")) {
        reportEdit(m_State.Redo(), "Redo applied.", "Redo failed.");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_State.CanUndo() && !m_State.CanRedo());
    if (ImGui::Button("Clear History")) {
        if (ClearHistory())
            SetStatus(true, "History cleared.", "");
        else
            SetStatus(false, "", "No history to clear.");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(m_State.SelectedNodes().empty());
    if (ImGui::Button("Copy")) {
        if (m_State.CopySelection())
            SetStatus(true, "Selection copied.", "");
        else
            SetStatus(false, "", "Copy failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Duplicate")) {
        reportEdit(m_State.DuplicateSelection(), "Selection duplicated.",
                   "Duplicate failed.");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_State.HasClipboard());
    if (ImGui::Button("Paste")) {
        reportEdit(m_State.PasteClipboard(), "Clipboard pasted.",
                   "Paste failed.");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(m_State.SelectedNodes().empty() &&
                         m_State.SelectedLinks().empty());
    if (ImGui::Button("Delete")) {
        reportEdit(m_State.DeleteSelection(), "Selection deleted.",
                   "Delete failed.");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Fit")) {
        m_FitRequested = true;
        SetStatus(true, "View fitted.", "");
    }

    // Row 2: auto layout, alignment and distribution.
    if (ImGui::Button("Auto Layout")) {
        std::unordered_map<uint32, Vec2> positions;
        MaterialGraph::MaterialGraphLayoutOptions options;
        if (!MaterialGraph::ComputeMaterialGraphAutoLayout(
                m_State.Graph(), options, positions)) {
            SetStatus(false, "", "Auto layout failed.");
        } else {
            ApplyComputedPositions(positions, "Auto layout applied.",
                                   "Auto layout failed.");
        }
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Spacing");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(64.0f);
    ImGui::InputFloat("##MaterialAlignSpacing", &m_AlignSpacing, 0.0f, 0.0f,
                      "%.1f");
    ImGui::SameLine();
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();

    const auto alignButton = [&](const char* label,
                                 MaterialGraph::MaterialNodeAlignMode mode) {
        if (ImGui::Button(label)) {
            std::unordered_map<uint32, Vec2> positions;
            if (!MaterialGraph::ComputeMaterialNodeAlignment(
                    m_State.Graph(), m_State.SelectedNodes(), mode,
                    m_AlignSpacing, positions)) {
                SetStatus(false, "", "Alignment failed.");
            } else {
                ApplyComputedPositions(positions, "Alignment applied.",
                                       "Alignment failed.");
            }
        }
        ImGui::SameLine();
    };
    alignButton("Left", MaterialGraph::MaterialNodeAlignMode::Left);
    alignButton("Center X", MaterialGraph::MaterialNodeAlignMode::CenterX);
    alignButton("Right", MaterialGraph::MaterialNodeAlignMode::Right);
    alignButton("Top", MaterialGraph::MaterialNodeAlignMode::Top);
    alignButton("Center Y", MaterialGraph::MaterialNodeAlignMode::CenterY);
    alignButton("Bottom", MaterialGraph::MaterialNodeAlignMode::Bottom);
    alignButton("Dist H",
                MaterialGraph::MaterialNodeAlignMode::DistributeHorizontal);
    alignButton("Dist V",
                MaterialGraph::MaterialNodeAlignMode::DistributeVertical);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Grid");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(64.0f);
    ImGui::InputFloat("##MaterialSnapGrid", &m_SnapGridSize, 0.0f, 0.0f,
                      "%.1f");
    ImGui::SameLine();
    ImGui::Checkbox("Snap Drag", &m_SnapDragToGrid);
    ImGui::SameLine();
    if (ImGui::Button("Snap Grid")) {
        if (SnapSelectedNodesToGrid(m_SnapGridSize))
            SetStatus(true, "Selection snapped to grid.", "");
        else
            SetStatus(false, "", "Snap to grid failed.");
    }
    ImGui::NewLine();

    ImGui::EndChild();
}

void MaterialGraphPanel::DrawWorkspace() {
    if (ImGui::BeginTable("##MaterialGraphWorkspace", 2,
                          ImGuiTableFlags_Resizable |
                              ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Canvas", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Properties", ImGuiTableColumnFlags_WidthFixed,
                                340.0f);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        DrawCanvas();

        ImGui::TableSetColumnIndex(1);
        DrawSidePanel();

        ImGui::EndTable();
    }
}

void MaterialGraphPanel::DrawCanvas() {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 32.0f || avail.y < 32.0f) {
        ImGui::TextDisabled("Canvas too small.");
        return;
    }
    if (m_FitRequested) {
        FitView(avail.x, avail.y);
        m_FitRequested = false;
    }
    m_LastCanvasSize = Vec2(avail.x, avail.y);

    ImGui::InvisibleButton("##MaterialGraphCanvasSurface", avail,
                           ImGuiButtonFlags_MouseButtonLeft |
                               ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const ImVec2 canvasMin = ImGui::GetItemRectMin();
    const ImVec2 canvasMax = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(canvasMin, canvasMax, Rgba(24, 26, 31));

    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetMousePos();
    const Vec2 localMouse(mouse.x - canvasMin.x, mouse.y - canvasMin.y);
    const Vec2 worldMouse = m_View.ScreenToWorld(localMouse);
    m_LastCanvasCenterWorld =
        m_View.ScreenToWorld(Vec2(avail.x * 0.5f, avail.y * 0.5f));

    const auto toScreen = [&](const Vec2& world) {
        const Vec2 screen = m_View.WorldToScreen(world);
        return ImVec2(canvasMin.x + screen.x, canvasMin.y + screen.y);
    };

    // Pan and cursor-centred zoom.
    if (hovered && ImGui::GetIO().MouseWheel != 0.0f) {
        const float32 factor =
            std::pow(1.12f, ImGui::GetIO().MouseWheel);
        m_View.ZoomAt(localMouse, factor);
    }
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
        m_View.PanBy(Vec2(ImGui::GetIO().MouseDelta.x,
                          ImGui::GetIO().MouseDelta.y));
    }

    // Active node drag preview / commit / cancel.
    if (m_Drag == DragKind::Node) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_State.EndNodeDrag(false);
            m_Drag = DragKind::None;
            SetStatus(true, "Drag cancelled.", "");
        } else if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) ||
                   !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const bool changed = m_State.EndNodeDrag(true);
            m_Drag = DragKind::None;
            if (changed) {
                MarkGraphEdited();
                SetStatus(true, "Nodes moved.", "");
            }
        } else {
            const Vec2 delta(worldMouse.x - m_DragStartWorld.x,
                             worldMouse.y - m_DragStartWorld.y);
            if (!(delta == m_DragTotalDelta)) {
                if (m_State.PreviewMoveSelection(delta, SnapDragGridSize()))
                    m_DragTotalDelta = delta;
            }
        }
    }
    if (m_Drag == DragKind::Link) {
        m_LinkCurrentWorld = worldMouse;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_Drag = DragKind::None;
            SetStatus(true, "Link cancelled.", "");
        }
    }

    // Grid.
    {
        const Vec2 tl = m_View.ScreenToWorld(Vec2(0.0f, 0.0f));
        const Vec2 br = m_View.ScreenToWorld(Vec2(avail.x, avail.y));
        const float32 wMinX = (std::min)(tl.x, br.x);
        const float32 wMaxX = (std::max)(tl.x, br.x);
        const float32 wMinY = (std::min)(tl.y, br.y);
        const float32 wMaxY = (std::max)(tl.y, br.y);
        const ImU32 gridColor = Rgba(45, 49, 58, 255);
        const ImU32 axisColor = Rgba(78, 84, 96, 255);
        for (float32 x : m_View.GridLinesInWorld(wMinX, wMaxX, 32.0f)) {
            const float32 sx = canvasMin.x + m_View.WorldToScreen(Vec2(x, 0)).x;
            if (sx < canvasMin.x || sx > canvasMax.x) continue;
            dl->AddLine(ImVec2(sx, canvasMin.y), ImVec2(sx, canvasMax.y),
                        gridColor, 1.0f);
        }
        for (float32 y : m_View.GridLinesInWorld(wMinY, wMaxY, 32.0f)) {
            const float32 sy = canvasMin.y + m_View.WorldToScreen(Vec2(0, y)).y;
            if (sy < canvasMin.y || sy > canvasMax.y) continue;
            dl->AddLine(ImVec2(canvasMin.x, sy), ImVec2(canvasMax.x, sy),
                        gridColor, 1.0f);
        }
        const Vec2 origin = m_View.WorldToScreen(Vec2(0.0f, 0.0f));
        const float32 axisX = canvasMin.x + origin.x;
        const float32 axisY = canvasMin.y + origin.y;
        if (axisX >= canvasMin.x && axisX <= canvasMax.x)
            dl->AddLine(ImVec2(axisX, canvasMin.y), ImVec2(axisX, canvasMax.y),
                        axisColor, 1.5f);
        if (axisY >= canvasMin.y && axisY <= canvasMax.y)
            dl->AddLine(ImVec2(canvasMin.x, axisY), ImVec2(canvasMax.x, axisY),
                        axisColor, 1.5f);
    }

    const MaterialGraph::MaterialGraph& graph = m_State.Graph();
    const float32 scale = m_View.ScreenScale();

    // Links.
    for (const MaterialGraph::MaterialLink& link : graph.links) {
        const MaterialGraph::MaterialNode* from =
            MaterialGraph::FindMaterialNode(graph, link.fromNode);
        const MaterialGraph::MaterialNode* to =
            MaterialGraph::FindMaterialNode(graph, link.toNode);
        if (!from || !to) continue;
        const ImVec2 p0 =
            toScreen(PinWorldPosition(*from, true, link.fromOutput));
        const ImVec2 p1 =
            toScreen(PinWorldPosition(*to, false, link.toInput));
        const float32 dx =
            (std::max)(36.0f, std::fabs(p1.x - p0.x) * 0.5f);
        const bool selected = m_State.IsLinkSelected(link.id);
        dl->AddBezierCubic(
            p0, ImVec2(p0.x + dx, p0.y), ImVec2(p1.x - dx, p1.y), p1,
            selected ? Rgba(255, 175, 60, 255) : Rgba(135, 175, 225, 230),
            selected ? 3.0f : 2.0f);
    }

    // Nodes.
    for (const MaterialGraph::MaterialNode& node : graph.nodes) {
        const Vec2 size = MaterialGraph::GetMaterialNodeSize(node.kind);
        const ImVec2 nmin = toScreen(node.position);
        const ImVec2 nmax =
            toScreen(Vec2(node.position.x + size.x, node.position.y + size.y));
        const bool selected = m_State.IsNodeSelected(node.id);
        const MaterialGraph::MaterialNodeDesc& desc =
            MaterialGraph::GetMaterialNodeDesc(node.kind);
        dl->AddRectFilled(nmin, nmax,
                          node.enabled ? Rgba(42, 45, 53, 245)
                                       : Rgba(33, 35, 41, 220),
                          6.0f);
        const float32 headerHeight =
            MaterialGraph::DefaultMaterialNodeMetrics().headerHeight * scale;
        dl->AddRectFilled(nmin, ImVec2(nmax.x, nmin.y + headerHeight),
                          NodeHeaderColor(node.kind), 6.0f,
                          ImDrawFlags_RoundCornersTop);
        dl->AddRect(nmin, nmax,
                    selected ? Rgba(255, 175, 60, 255)
                             : Rgba(90, 96, 110, 255),
                    6.0f, 0, selected ? 2.5f : 1.2f);

        dl->PushClipRect(nmin, nmax, true);
        const std::string title =
            node.name.empty() ? desc.name : node.name;
        dl->AddText(ImVec2(nmin.x + 8.0f * scale,
                           nmin.y + 6.0f * scale),
                    Rgba(240, 242, 248), title.c_str());
        dl->PopClipRect();

        if (scale > 0.35f) {
            const float32 pinRadius = (std::max)(3.0f, 4.5f * scale);
            for (uint32 i = 0; i < desc.inputs.size(); ++i) {
                const ImVec2 p =
                    toScreen(PinWorldPosition(node, false, i));
                const bool occupied =
                    MaterialGraph::FindMaterialInputLink(graph, node.id, i) !=
                    nullptr;
                dl->AddCircleFilled(p, pinRadius,
                                    PinColor(desc.inputs[i].type));
                if (!occupied)
                    dl->AddCircle(p, pinRadius, Rgba(25, 27, 32, 255), 0,
                                  1.2f);
                dl->AddText(ImVec2(p.x + 8.0f * scale,
                                   p.y - 7.0f * scale),
                            Rgba(205, 210, 220), desc.inputs[i].name);
            }
            for (uint32 i = 0; i < desc.outputs.size(); ++i) {
                const ImVec2 p =
                    toScreen(PinWorldPosition(node, true, i));
                dl->AddCircleFilled(p, pinRadius,
                                    PinColor(desc.outputs[i].type));
                const char* label = desc.outputs[i].name;
                const ImVec2 textSize = ImGui::CalcTextSize(label);
                dl->AddText(ImVec2(p.x - 8.0f * scale - textSize.x,
                                   p.y - 7.0f * scale),
                            Rgba(205, 210, 220), label);
            }
        }
    }

    // Link drag preview.
    if (m_Drag == DragKind::Link) {
        const MaterialGraph::MaterialNode* from =
            MaterialGraph::FindMaterialNode(graph, m_LinkFromNode);
        if (from) {
            const ImVec2 p0 =
                toScreen(PinWorldPosition(*from, true, m_LinkFromOutput));
            const ImVec2 p1 = toScreen(m_LinkCurrentWorld);
            const float32 dx =
                (std::max)(36.0f, std::fabs(p1.x - p0.x) * 0.5f);
            dl->AddBezierCubic(p0, ImVec2(p0.x + dx, p0.y),
                               ImVec2(p1.x - dx, p1.y), p1,
                               Rgba(255, 210, 90, 240), 2.5f);
        }
    }

    // Input handling.
    if (m_Drag == DragKind::Link) {
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            uint32 targetNode = 0;
            uint32 targetInput = 0;
            bool found = false;
            float32 bestDistance = 81.0f;
            for (const MaterialGraph::MaterialNode& node : graph.nodes) {
                const MaterialGraph::MaterialNodeDesc& desc =
                    MaterialGraph::GetMaterialNodeDesc(node.kind);
                for (uint32 i = 0; i < desc.inputs.size(); ++i) {
                    const ImVec2 p =
                        toScreen(PinWorldPosition(node, false, i));
                    const float32 distance = DistanceSquared(p, mouse);
                    if (distance <= bestDistance) {
                        bestDistance = distance;
                        targetNode = node.id;
                        targetInput = i;
                        found = true;
                    }
                }
            }
            if (found) {
                const uint32 linkId = m_State.ConnectPins(
                    m_LinkFromNode, m_LinkFromOutput, targetNode, targetInput);
                if (linkId != 0) {
                    MarkGraphEdited();
                    SetStatus(true, "Link created.", "");
                } else {
                    SetStatus(false, "",
                               "Link rejected: incompatible or occupied input.");
                }
            } else {
                SetStatus(true, "Link cancelled.", "");
            }
            m_Drag = DragKind::None;
        }
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        bool handled = false;
        // Pins first (reverse draw order).
        for (auto it = graph.nodes.rbegin();
             it != graph.nodes.rend() && !handled; ++it) {
            const MaterialGraph::MaterialNode& node = *it;
            const MaterialGraph::MaterialNodeDesc& desc =
                MaterialGraph::GetMaterialNodeDesc(node.kind);
            for (uint32 i = 0; i < desc.outputs.size(); ++i) {
                const ImVec2 p =
                    toScreen(PinWorldPosition(node, true, i));
                if (DistanceSquared(p, mouse) <= 81.0f) {
                    m_Drag = DragKind::Link;
                    m_LinkFromNode = node.id;
                    m_LinkFromOutput = i;
                    m_LinkCurrentWorld = worldMouse;
                    SetStatus(true, "Drag to an input pin.", "");
                    handled = true;
                    break;
                }
            }
            if (handled) break;
            for (uint32 i = 0; i < desc.inputs.size(); ++i) {
                const ImVec2 p =
                    toScreen(PinWorldPosition(node, false, i));
                if (DistanceSquared(p, mouse) <= 81.0f) {
                    const MaterialGraph::MaterialLink* link =
                        MaterialGraph::FindMaterialInputLink(graph, node.id,
                                                             i);
                    if (link) {
                        m_State.SelectLink(link->id);
                        SetStatus(true, "Link selected.", "");
                    } else {
                        SetStatus(true,
                                   "Drag from an output pin to connect.", "");
                    }
                    handled = true;
                    break;
                }
            }
        }
        if (!handled) {
            for (auto it = graph.nodes.rbegin(); it != graph.nodes.rend();
                 ++it) {
                const MaterialGraph::MaterialNode& node = *it;
                const Vec2 size =
                    MaterialGraph::GetMaterialNodeSize(node.kind);
                const ImVec2 nmin = toScreen(node.position);
                const ImVec2 nmax = toScreen(
                    Vec2(node.position.x + size.x, node.position.y + size.y));
                if (mouse.x >= nmin.x && mouse.x <= nmax.x &&
                    mouse.y >= nmin.y && mouse.y <= nmax.y) {
                    const bool additive = ImGui::GetIO().KeyShift ||
                                          ImGui::GetIO().KeyCtrl;
                    if (m_State.SelectNode(node.id, additive)) {
                        m_DragNodeId = node.id;
                        m_DragStartWorld = worldMouse;
                        m_DragTotalDelta = Vec2(0.0f, 0.0f);
                        if (m_State.BeginNodeDrag()) {
                            m_Drag = DragKind::Node;
                            SetStatus(true, "Dragging node.", "");
                        }
                    }
                    handled = true;
                    break;
                }
            }
        }
        if (!handled) {
            m_State.ClearSelection();
            SetStatus(true, "Selection cleared.", "");
        }
    }

    // Keyboard shortcuts while the canvas is hovered.
    if (hovered && !ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Delete)) {
            if (m_State.DeleteSelection()) {
                MarkGraphEdited();
                SetStatus(true, "Selection deleted.", "");
            }
        }
        if (ImGui::GetIO().KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_Z)) {
                if (m_State.Undo()) {
                    MarkGraphEdited();
                    SetStatus(true, "Undo applied.", "");
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Y)) {
                if (m_State.Redo()) {
                    MarkGraphEdited();
                    SetStatus(true, "Redo applied.", "");
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_C)) {
                if (m_State.CopySelection())
                    SetStatus(true, "Selection copied.", "");
            }
            if (ImGui::IsKeyPressed(ImGuiKey_V)) {
                if (m_State.PasteClipboard()) {
                    MarkGraphEdited();
                    SetStatus(true, "Clipboard pasted.", "");
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_D)) {
                if (m_State.DuplicateSelection()) {
                    MarkGraphEdited();
                    SetStatus(true, "Selection duplicated.", "");
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_A)) {
                if (SelectAllNodes())
                    SetStatus(true, "All nodes selected.", "");
            }
        }
        // Arrow keys nudge the selected nodes (Shift = large step).
        float32 nudgeX = 0.0f;
        float32 nudgeY = 0.0f;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) nudgeX -= 1.0f;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) nudgeX += 1.0f;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) nudgeY -= 1.0f;
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) nudgeY += 1.0f;
        if ((nudgeX != 0.0f || nudgeY != 0.0f) &&
            NudgeSelectedNodes(nudgeX, nudgeY, ImGui::GetIO().KeyShift))
            SetStatus(true, "Selection nudged.", "");
    }

    dl->AddRect(canvasMin, canvasMax, Rgba(80, 84, 94, 255));
}

void MaterialGraphPanel::DrawSidePanel() {
    ImGui::BeginChild("##MaterialGraphSidePanel", ImVec2(0.0f, 0.0f), false);

    ImGui::PushStyleColor(ImGuiCol_Text,
                          m_StatusOk ? ImVec4(0.55f, 0.85f, 0.55f, 1.0f)
                                     : ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
    ImGui::TextWrapped("%s", m_Status.c_str());
    ImGui::PopStyleColor();
    if (!m_SelectedName.empty())
        ImGui::TextDisabled("Selected mesh: %s", m_SelectedName.c_str());
    ImGui::Separator();

    DrawPreview();
    DrawPalette();
    DrawInspector();
    DrawIssues();

    ImGui::EndChild();
}

void MaterialGraphPanel::DrawPreview() {
    if (!ImGui::CollapsingHeader("Preview",
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;
    const float previewSize = 192.0f;
    if (m_PreviewValid && m_PreviewImage.Valid()) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const int cells = 48;
        const float cellSize = previewSize / static_cast<float>(cells);
        const uint32 srcW = m_PreviewImage.width;
        const uint32 srcH = m_PreviewImage.height;
        for (int cy = 0; cy < cells; ++cy) {
            for (int cx = 0; cx < cells; ++cx) {
                const uint32 sx = (static_cast<uint32>(cx) * srcW) /
                                  static_cast<uint32>(cells);
                const uint32 sy = (static_cast<uint32>(cy) * srcH) /
                                  static_cast<uint32>(cells);
                const size_t idx = (static_cast<size_t>(sy) * srcW + sx) * 4u;
                if (idx + 3u >= m_PreviewImage.rgba.size()) continue;
                const ImU32 col =
                    IM_COL32(m_PreviewImage.rgba[idx + 0],
                             m_PreviewImage.rgba[idx + 1],
                             m_PreviewImage.rgba[idx + 2],
                             m_PreviewImage.rgba[idx + 3]);
                const ImVec2 p0(origin.x + static_cast<float>(cx) * cellSize,
                                origin.y + static_cast<float>(cy) * cellSize);
                const ImVec2 p1(p0.x + cellSize + 0.5f,
                                p0.y + cellSize + 0.5f);
                dl->AddRectFilled(p0, p1, col);
            }
        }
        ImGui::Dummy(ImVec2(previewSize, previewSize));
        dl->AddRect(origin,
                    ImVec2(origin.x + previewSize, origin.y + previewSize),
                    Rgba(80, 84, 94, 255));
    } else {
        ImGui::TextWrapped(
            "Preview unavailable. Check graph validity and texture paths.");
    }
    ImGui::SetNextItemWidth(120.0f);
    if (ImGui::DragFloat("Time", &m_PreviewTime, 0.05f, 0.0f, 100.0f,
                         "%.2f")) {
        if (!std::isfinite(m_PreviewTime)) m_PreviewTime = 0.0f;
        InvalidatePreview();
    }
}

void MaterialGraphPanel::DrawPalette() {
    if (!ImGui::CollapsingHeader("Node Palette",
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::InputTextWithHint("##MaterialPaletteSearch", "Search nodes",
                             m_SearchBuffer, sizeof(m_SearchBuffer));
    static const char* kCategories[] = {"All", "Output", "Input", "Texture",
                                        "Coordinates", "Math"};
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    ImGui::Combo("##MaterialPaletteCategory", &m_CategoryFilter, kCategories,
                 IM_ARRAYSIZE(kCategories));
    const std::string category =
        (m_CategoryFilter > 0 && m_CategoryFilter < IM_ARRAYSIZE(kCategories))
            ? kCategories[m_CategoryFilter]
            : "";
    const std::vector<MaterialGraph::MaterialNodeCatalogEntry> results =
        MaterialGraph::SearchMaterialNodeCatalog(m_SearchBuffer, category);
    ImGui::BeginChild("##MaterialPaletteResults", ImVec2(0.0f, 130.0f),
                      true);
    for (const MaterialGraph::MaterialNodeCatalogEntry& entry : results) {
        ImGui::PushID(static_cast<int>(entry.kind));
        const std::string label =
            entry.name + "  [" + entry.category + "]";
        if (ImGui::Selectable(label.c_str())) AddPaletteNode(entry.kind);
        ImGui::PopID();
    }
    if (results.empty()) ImGui::TextDisabled("No matching nodes.");
    ImGui::EndChild();
}

void MaterialGraphPanel::DrawInspector() {
    if (!ImGui::CollapsingHeader("Inspector",
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;
    const MaterialGraph::MaterialGraph& graph = m_State.Graph();
    ImGui::Text("Nodes: %zu  Links: %zu", graph.nodes.size(),
                graph.links.size());
    if (m_State.SelectedNodes().empty()) {
        ImGui::TextWrapped("Select a node to edit its properties.");
        return;
    }
    const uint32 nodeId = m_State.SelectedNodes().front();
    const MaterialGraph::MaterialNode* node =
        MaterialGraph::FindMaterialNode(graph, nodeId);
    if (!node) return;
    const MaterialGraph::MaterialNodeDesc& desc =
        MaterialGraph::GetMaterialNodeDesc(node->kind);
    ImGui::Text("Node #%u  %s", nodeId, desc.name);
    if (m_State.SelectedNodes().size() > 1) {
        ImGui::TextDisabled("(%zu nodes selected; editing first)",
                            m_State.SelectedNodes().size());
    }

    char nameBuffer[129] = {};
    const size_t nameLength =
        (std::min)(node->name.size(), sizeof(nameBuffer) - 1);
    std::memcpy(nameBuffer, node->name.data(), nameLength);
    if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer))) {
        if (m_State.SetNodeName(nodeId, nameBuffer)) {
            MarkGraphEdited();
            SetStatus(true, "Node renamed.", "");
        } else {
            SetStatus(false, "", "Rename rejected.");
        }
    }

    bool enabled = node->enabled;
    if (ImGui::Checkbox("Enabled", &enabled)) {
        if (m_State.SetNodeEnabled(nodeId, enabled)) {
            MarkGraphEdited();
            SetStatus(true, "Node enabled state updated.", "");
        } else {
            SetStatus(false, "", "Enable toggle failed.");
        }
    }

    float position[2] = {node->position.x, node->position.y};
    if (ImGui::InputFloat2("Position", position, "%.1f")) {
        if (m_State.SetNodePosition(
                nodeId, Vec2(position[0], position[1]))) {
            MarkGraphEdited();
            SetStatus(true, "Position updated.", "");
        } else {
            SetStatus(false, "", "Position rejected.");
        }
    }

    using MaterialGraph::MaterialNodeKind;
    switch (node->kind) {
        case MaterialNodeKind::ConstantFloat: {
            float value = node->values[0];
            if (ImGui::DragFloat("Value", &value, 0.01f)) {
                if (m_State.SetNodeValue(nodeId, 0, value)) {
                    MarkGraphEdited();
                    SetStatus(true, "Value updated.", "");
                } else {
                    SetStatus(false, "", "Value rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::Color: {
            float values[4] = {node->values[0], node->values[1],
                               node->values[2], node->values[3]};
            if (ImGui::ColorEdit4("Color", values)) {
                if (m_State.SetNodeValues(nodeId, values)) {
                    MarkGraphEdited();
                    SetStatus(true, "Color updated.", "");
                } else {
                    SetStatus(false, "", "Color rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::VectorParameter: {
            float values[4] = {node->values[0], node->values[1],
                               node->values[2], node->values[3]};
            if (ImGui::DragFloat4("Value", values, 0.01f)) {
                if (m_State.SetNodeValues(nodeId, values)) {
                    MarkGraphEdited();
                    SetStatus(true, "Vector updated.", "");
                } else {
                    SetStatus(false, "", "Vector rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::UV: {
            float values[4] = {node->values[0], node->values[1],
                               node->values[2], node->values[3]};
            bool changed = false;
            changed |= ImGui::DragFloat2("Scale", &values[0], 0.01f);
            changed |= ImGui::DragFloat2("Offset", &values[2], 0.01f);
            if (changed) {
                if (m_State.SetNodeValues(nodeId, values)) {
                    MarkGraphEdited();
                    SetStatus(true, "UV transform updated.", "");
                } else {
                    SetStatus(false, "", "UV transform rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::TextureSample: {
            float tile[2] = {node->values[0], node->values[1]};
            if (ImGui::DragFloat2("Tile", tile, 0.01f)) {
                const float values[4] = {tile[0], tile[1], node->values[2],
                                         node->values[3]};
                if (m_State.SetNodeValues(nodeId, values)) {
                    MarkGraphEdited();
                    SetStatus(true, "Texture tile updated.", "");
                } else {
                    SetStatus(false, "", "Texture tile rejected.");
                }
            }
            char pathBuffer[512] = {};
            const size_t pathLength =
                (std::min)(node->texturePath.size(), sizeof(pathBuffer) - 1);
            std::memcpy(pathBuffer, node->texturePath.data(), pathLength);
            if (ImGui::InputText("Texture Path", pathBuffer,
                                 sizeof(pathBuffer))) {
                if (m_State.SetNodeTexturePath(nodeId, pathBuffer)) {
                    MarkGraphEdited();
                    SetStatus(true, "Texture path updated.", "");
                } else {
                    SetStatus(false, "", "Texture path rejected.");
                }
            }
            ImGui::TextDisabled(
                "Preview fails closed when a texture path cannot be sampled.");
            break;
        }
        case MaterialNodeKind::Panner: {
            float speed[2] = {node->values[0], node->values[1]};
            if (ImGui::DragFloat2("Speed", speed, 0.01f)) {
                const float values[4] = {speed[0], speed[1], node->values[2],
                                         node->values[3]};
                if (m_State.SetNodeValues(nodeId, values)) {
                    MarkGraphEdited();
                    SetStatus(true, "Panner speed updated.", "");
                } else {
                    SetStatus(false, "", "Panner speed rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::Clamp: {
            float values[4] = {node->values[0], node->values[1],
                               node->values[2], node->values[3]};
            bool changed = false;
            changed |= ImGui::DragFloat("Min", &values[0], 0.01f);
            changed |= ImGui::DragFloat("Max", &values[1], 0.01f);
            if (changed) {
                if (m_State.SetNodeValues(nodeId, values)) {
                    MarkGraphEdited();
                    SetStatus(true, "Clamp range updated.", "");
                } else {
                    SetStatus(false, "", "Clamp range rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::Power: {
            float exponent = node->values[0];
            if (ImGui::DragFloat("Exponent", &exponent, 0.01f)) {
                if (m_State.SetNodeValue(nodeId, 0, exponent)) {
                    MarkGraphEdited();
                    SetStatus(true, "Exponent updated.", "");
                } else {
                    SetStatus(false, "", "Exponent rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::Noise: {
            float scale = node->values[0];
            if (ImGui::DragFloat("Scale", &scale, 0.01f)) {
                if (m_State.SetNodeValue(nodeId, 0, scale)) {
                    MarkGraphEdited();
                    SetStatus(true, "Noise scale updated.", "");
                } else {
                    SetStatus(false, "", "Noise scale rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::Fresnel: {
            float exponent = node->values[0];
            if (ImGui::DragFloat("Exponent", &exponent, 0.05f, 0.0f, 32.0f)) {
                if (m_State.SetNodeValue(nodeId, 0, exponent)) {
                    MarkGraphEdited();
                    SetStatus(true, "Fresnel exponent updated.", "");
                } else {
                    SetStatus(false, "", "Fresnel exponent rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::Checker: {
            float scale = node->values[0];
            if (ImGui::DragFloat("Scale", &scale, 0.01f)) {
                if (m_State.SetNodeValue(nodeId, 0, scale)) {
                    MarkGraphEdited();
                    SetStatus(true, "Checker scale updated.", "");
                } else {
                    SetStatus(false, "", "Checker scale rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::Step: {
            float edge = node->values[0];
            if (ImGui::DragFloat("Edge", &edge, 0.01f)) {
                if (m_State.SetNodeValue(nodeId, 0, edge)) {
                    MarkGraphEdited();
                    SetStatus(true, "Step edge updated.", "");
                } else {
                    SetStatus(false, "", "Step edge rejected.");
                }
            }
            break;
        }
        case MaterialNodeKind::ComponentMask: {
            static const char* kCheckboxLabels[4] = {
                "X##ComponentMaskX", "Y##ComponentMaskY",
                "Z##ComponentMaskZ", "W##ComponentMaskW"};
            bool changed = false;
            for (uint32 channel = 0; channel < 4; ++channel) {
                bool enabled = node->values[channel] > 0.5f;
                if (ImGui::Checkbox(kCheckboxLabels[channel], &enabled)) {
                    if (m_State.SetNodeValue(
                            nodeId, channel, enabled ? 1.0f : 0.0f)) {
                        MarkGraphEdited();
                        changed = true;
                    } else {
                        SetStatus(false, "",
                                  "ComponentMask channel rejected.");
                    }
                }
                if (channel != 3) ImGui::SameLine();
            }
            if (changed)
                SetStatus(true, "ComponentMask channels updated.", "");
            break;
        }
        case MaterialNodeKind::Swizzle: {
            static const char* kChannelItems = "X\0Y\0Z\0W\0\0";
            static const char* kChannelIds[4] = {
                "##SwizzleChannelX", "##SwizzleChannelY",
                "##SwizzleChannelZ", "##SwizzleChannelW"};
            for (uint32 channel = 0; channel < 4; ++channel) {
                const float raw = node->values[channel];
                int selected = static_cast<int>(
                    (std::isfinite(raw) ? raw : 0.0f) + 0.5f);
                if (selected < 0) selected = 0;
                if (selected > 3) selected = 3;
                if (ImGui::Combo(kChannelIds[channel], &selected,
                                 kChannelItems)) {
                    if (m_State.SetNodeValue(
                            nodeId, channel,
                            static_cast<float>(selected))) {
                        MarkGraphEdited();
                        SetStatus(true, "Swizzle channel updated.", "");
                    } else {
                        SetStatus(false, "", "Swizzle channel rejected.");
                    }
                }
            }
            break;
        }
        default:
            break;
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Inputs");
    for (uint32 i = 0; i < desc.inputs.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(desc.inputs[i].name);
        const MaterialGraph::MaterialLink* link =
            MaterialGraph::FindMaterialInputLink(graph, nodeId, i);
        if (link) {
            const MaterialGraph::MaterialNode* from =
                MaterialGraph::FindMaterialNode(graph, link->fromNode);
            ImGui::SameLine();
            ImGui::TextDisabled("<- #%u %s", link->fromNode,
                                from ? from->name.c_str() : "?");
            ImGui::SameLine();
            if (ImGui::SmallButton("Disconnect")) {
                if (m_State.DisconnectInput(nodeId, i)) {
                    MarkGraphEdited();
                    SetStatus(true, "Input disconnected.", "");
                } else {
                    SetStatus(false, "", "Disconnect failed.");
                }
            }
        } else {
            ImGui::SameLine();
            ImGui::TextDisabled("(unconnected)");
        }
        ImGui::PopID();
    }

    ImGui::Separator();
    if (ImGui::Button("Delete Node")) {
        if (m_State.RemoveNode(nodeId)) {
            MarkGraphEdited();
            SetStatus(true, "Node deleted.", "");
        } else {
            SetStatus(false, "", "Delete failed.");
        }
    }
}

void MaterialGraphPanel::DrawIssues() {
    if (!ImGui::CollapsingHeader("Validation",
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;
    std::vector<MaterialGraph::MaterialGraphIssue> issues;
    const bool valid = m_State.Validate(issues);
    if (valid && issues.empty()) {
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1.0f),
                           "Graph valid.");
    } else {
        for (size_t i = 0; i < issues.size() && i < 16; ++i) {
            const MaterialGraph::MaterialGraphIssue& issue = issues[i];
            const ImVec4 color =
                issue.severity == MaterialGraph::MaterialIssueSeverity::Error
                    ? ImVec4(0.95f, 0.45f, 0.40f, 1.0f)
                    : ImVec4(0.92f, 0.78f, 0.40f, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextWrapped("[%s] %s (node %u, link %u)",
                               issue.code.c_str(), issue.message.c_str(),
                               issue.nodeId, issue.linkId);
            ImGui::PopStyleColor();
        }
        if (issues.size() > 16) {
            ImGui::TextDisabled("... %zu more", issues.size() - 16);
        }
    }
    const std::string& lastError =
        !m_LastStateError.empty() ? m_LastStateError : m_State.LastError();
    if (!lastError.empty()) {
        ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.0f),
                           "Last error: %s", lastError.c_str());
    }
}

} // namespace Engine
