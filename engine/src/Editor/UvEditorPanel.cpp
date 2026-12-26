#include "Engine/Editor/UvEditorPanel.h"

#include "Engine/Editor/EditorUvDocument.h"
#include "Engine/Editor/EditorUvSelection.h"
#include "Engine/Editor/EditorUvUnwrap.h"

#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine {

namespace {

    ImU32 Rgba(int r, int g, int b, int a = 255) {
        return IM_COL32(r, g, b, a);
    }

    ImU32 Vec3Color(const Vec3& c, int alpha) {
        const auto toByte = [](float32 v) {
            const float32 clamped = (std::max)(0.0f, (std::min)(1.0f, v));
            return static_cast<int>(std::lround(clamped * 255.0f));
        };
        return Rgba(toByte(c.x), toByte(c.y), toByte(c.z), alpha);
    }

    ImVec2 ToImVec(const Vec2& v) {
        return ImVec2(v.x, v.y);
    }

    int32 ClampInt(int32 value, int32 lo, int32 hi) {
        return (std::max)(lo, (std::min)(hi, value));
    }

    bool IsFinite2(const Vec2& v) {
        return std::isfinite(v.x) && std::isfinite(v.y);
    }

} // namespace

bool UvEditorPanel::SyncTarget(const std::shared_ptr<Mesh>& mesh,
                               const std::string& name) {
    const bool validMesh = mesh && mesh->IsValid();
    const void* ptr = validMesh ? static_cast<const void*>(mesh.get())
                               : nullptr;
    const uint64 hash = validMesh ? mesh->GetContentHash() : 0;
    const bool ok = m_State.SyncTarget(mesh, name);
    if (!ok) {
        const bool hadTarget = m_SyncedTarget != nullptr;
        m_SyncedTarget = nullptr;
        m_SyncedHash = 0;
        m_HasMetrics = false;
        m_HasDiagnostics = false;
        m_AnalysisDirty = true;
        m_FitRequested = true;
        m_Drag = DragKind::None;
        m_MovePreview = Vec2(0.0f, 0.0f);
        m_ChannelChoice = static_cast<int32>(m_State.Channel());
        if (hadTarget) SetStatus(false, "", "UV target unavailable.");
        m_StatusOk = true;
        m_Status = "No editable mesh selected.";
        return false;
    }

    const bool changed = (m_SyncedTarget != ptr) || (m_SyncedHash != hash);
    if (changed) {
        if (m_SyncedTarget != ptr) {
            m_FitRequested = true;
            m_Drag = DragKind::None;
            m_MovePreview = Vec2(0.0f, 0.0f);
            m_ChannelChoice = static_cast<int32>(m_State.Channel());
            SetStatus(true, "UV target bound.", "");
        } else {
            SetStatus(true, "UV target reloaded.", "");
        }
        m_SyncedTarget = ptr;
        m_SyncedHash = hash;
        InvalidateAnalysis();
    }
    return true;
}

void UvEditorPanel::SetStatus(bool ok, const char* okText,
                              const char* failText) {
    m_StatusOk = ok;
    const char* text = ok ? okText : failText;
    m_Status = (text && text[0]) ? text
                                 : (ok ? "Done." : "Operation failed.");
}

void UvEditorPanel::InvalidateAnalysis() { m_AnalysisDirty = true; }

void UvEditorPanel::MarkDocumentEdited() {
    InvalidateAnalysis();
    if (m_State.HasTarget()) {
        m_SyncedTarget = m_State.TargetMesh().get();
        m_SyncedHash = m_State.TargetMesh()->GetContentHash();
    }
}

void UvEditorPanel::RefreshAnalysis() {
    if (!m_State.HasDocument()) {
        m_HasMetrics = false;
        m_HasDiagnostics = false;
        m_AnalysisDirty = false;
        return;
    }
    m_HasMetrics = m_State.ComputeMetrics(m_Metrics);
    m_HasDiagnostics = m_State.ComputeDiagnostics(m_Diagnostics);
    if (!m_HasMetrics) m_Metrics = UvDocumentMetrics{};
    if (!m_HasDiagnostics) m_Diagnostics = UvDiagnostics{};
    m_AnalysisDirty = false;
}

void UvEditorPanel::FitView(float32 width, float32 height) {
    if (width <= 1.0f || height <= 1.0f || !m_State.HasDocument()) return;
    const UvDocument& doc = m_State.Document();
    if (doc.uvs.empty()) return;

    float32 minU = doc.uvs[0].x;
    float32 maxU = doc.uvs[0].x;
    float32 minV = doc.uvs[0].y;
    float32 maxV = doc.uvs[0].y;
    for (const Vec2& uv : doc.uvs) {
        if (!IsFinite2(uv)) return;
        minU = (std::min)(minU, uv.x);
        maxU = (std::max)(maxU, uv.x);
        minV = (std::min)(minV, uv.y);
        maxV = (std::max)(maxV, uv.y);
    }
    const float32 span = (std::max)(maxU - minU, maxV - minV);
    const float32 pad = (std::max)(0.05f, span * 0.08f);
    const float32 worldMinX = minU - pad;
    const float32 worldMaxX = maxU + pad;
    const float32 worldMinY = -(maxV + pad);
    const float32 worldMaxY = -(minV - pad);
    const float32 worldW = (std::max)(1e-4f, worldMaxX - worldMinX);
    const float32 worldH = (std::max)(1e-4f, worldMaxY - worldMinY);

    m_View.SetDpiScale(1.0f);
    float32 zoom = (std::min)(width / worldW, height / worldH) * 0.92f;
    if (!std::isfinite(zoom) || zoom <= 0.0f) zoom = 1.0f;
    m_View.SetZoom(zoom);
    const float32 scale = m_View.ScreenScale();
    const float32 centerX = (worldMinX + worldMaxX) * 0.5f;
    const float32 centerY = (worldMinY + worldMaxY) * 0.5f;
    m_View.SetPan(Vec2(width * 0.5f - centerX * scale,
                       height * 0.5f - centerY * scale));
}

bool UvEditorPanel::ComputeSelectionCentroid(Vec2& outCentroid) const {
    if (!m_State.HasDocument()) return false;
    const UvDocument& doc = m_State.Document();
    const UvSelectionController& ctrl = m_State.Controller();
    std::vector<uint32> vertices;
    switch (ctrl.Mode()) {
        case UvSelectionMode::Vertex:
            vertices = ctrl.SelectedVertices();
            break;
        case UvSelectionMode::Edge:
            for (const UvEdge& edge : ctrl.SelectedEdges()) {
                vertices.push_back(edge.a);
                vertices.push_back(edge.b);
            }
            break;
        case UvSelectionMode::Face: {
            const uint32 faceCount =
                static_cast<uint32>(doc.triangles.size() / 3);
            for (uint32 face : ctrl.SelectedFaces()) {
                if (face >= faceCount) return false;
                vertices.push_back(doc.triangles[face * 3 + 0]);
                vertices.push_back(doc.triangles[face * 3 + 1]);
                vertices.push_back(doc.triangles[face * 3 + 2]);
            }
            break;
        }
        case UvSelectionMode::Island: {
            std::vector<UvIsland> islands;
            if (!ExtractUvIslands(doc, islands)) return false;
            for (uint32 id : ctrl.SelectedIslands()) {
                if (id >= islands.size()) return false;
                vertices.insert(vertices.end(), islands[id].vertices.begin(),
                                islands[id].vertices.end());
            }
            break;
        }
    }
    if (vertices.empty()) return false;
    std::sort(vertices.begin(), vertices.end());
    vertices.erase(std::unique(vertices.begin(), vertices.end()),
                   vertices.end());
    Vec2 sum(0.0f, 0.0f);
    for (uint32 index : vertices) {
        if (index >= doc.uvs.size()) return false;
        sum.x += doc.uvs[index].x;
        sum.y += doc.uvs[index].y;
    }
    const float32 inv = 1.0f / static_cast<float32>(vertices.size());
    const Vec2 centroid(sum.x * inv, sum.y * inv);
    if (!IsFinite2(centroid)) return false;
    outCentroid = centroid;
    return true;
}

void UvEditorPanel::OnImGui() {
    if (!m_Visible) return;
    ImGui::SetNextWindowSize(ImVec2(1120.0f, 720.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("UV Editor", &m_Visible)) {
        ImGui::End();
        return;
    }
    DrawToolbar();
    DrawWorkspace();
    ImGui::End();
}

void UvEditorPanel::DrawToolbar() {
    ImGui::BeginChild("##UvToolbar", ImVec2(0.0f, 88.0f), false,
                      ImGuiWindowFlags_NoScrollbar);

    const auto reportWhole = [this](bool ok, const char* okText,
                                    const char* failText) {
        SetStatus(ok, okText, failText);
        if (ok) {
            MarkDocumentEdited();
            m_FitRequested = true;
        }
    };
    const auto reportEdit = [this](bool ok, const char* okText,
                                   const char* failText) {
        SetStatus(ok, okText, failText);
        if (ok) MarkDocumentEdited();
    };

    // ── Row 1: channel, selection mode, history, fit ──────────────
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Channel");
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_State.HasTarget());
    ImGui::SetNextItemWidth(76.0f);
    int channel = m_ChannelChoice;
    if (ImGui::Combo("##UvChannel", &channel, "UV0\0UV1\0UV2\0\0")) {
        if (m_State.SetChannel(static_cast<uint32>(channel))) {
            m_ChannelChoice = channel;
            InvalidateAnalysis();
            m_FitRequested = true;
            SetStatus(true, "UV channel changed.", "");
        } else {
            m_ChannelChoice = static_cast<int32>(m_State.Channel());
            SetStatus(false, "", "UV channel unavailable.");
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();

    const UvSelectionMode currentMode = m_State.Controller().Mode();
    const auto modeButton = [&](const char* label, UvSelectionMode mode) {
        const bool active = (currentMode == mode);
        if (active)
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  ImVec4(0.22f, 0.42f, 0.72f, 1.0f));
        if (ImGui::Button(label, ImVec2(58.0f, 0.0f))) {
            if (m_State.SetSelectionMode(mode))
                SetStatus(true, label, "");
            else
                SetStatus(false, "", "Selection mode unavailable.");
        }
        if (active) ImGui::PopStyleColor();
        ImGui::SameLine();
    };
    modeButton("Vertex", UvSelectionMode::Vertex);
    modeButton("Edge", UvSelectionMode::Edge);
    modeButton("Face", UvSelectionMode::Face);
    modeButton("Island", UvSelectionMode::Island);
    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
    ImGui::SameLine();

    ImGui::BeginDisabled(!m_State.HasDocument());
    if (ImGui::Button("All")) {
        SetStatus(m_State.SelectAll(), "Selected all.", "Select all failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("None")) {
        SetStatus(m_State.ClearSelection(), "Selection cleared.",
                  "Clear selection failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("More")) {
        SetStatus(m_State.GrowSelection(), "Selection grown.",
                  "Grow selection failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Less")) {
        SetStatus(m_State.ShrinkSelection(), "Selection shrunk.",
                  "Shrink selection failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Pin")) {
        SetStatus(m_State.PinSelection(), "Selection pinned.",
                  "Pin requires a selection.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Unpin")) {
        SetStatus(m_State.UnpinSelection(), "Selection unpinned.",
                  "No pinned vertices in selection.");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_State.CanUndo());
    if (ImGui::Button("Undo")) {
        reportEdit(m_State.Undo(), "Undo applied.", "Undo failed.");
        m_Drag = DragKind::None;
        m_MovePreview = Vec2(0.0f, 0.0f);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_State.CanRedo());
    if (ImGui::Button("Redo")) {
        reportEdit(m_State.Redo(), "Redo applied.", "Redo failed.");
        m_Drag = DragKind::None;
        m_MovePreview = Vec2(0.0f, 0.0f);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Fit")) {
        m_FitRequested = true;
        SetStatus(true, "View fitted to UVs.", "");
    }

    // ── Row 2: projection / unwrap / pack ─────────────────────────
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Axis");
    ImGui::SameLine();
    ImGui::BeginDisabled(!m_State.HasDocument());
    ImGui::SetNextItemWidth(56.0f);
    ImGui::Combo("##UvAxis", &m_AxisChoice, "X\0Y\0Z\0\0");
    ImGui::SameLine();
    ImGui::TextUnformatted("Tile");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(72.0f);
    ImGui::InputFloat("##UvTile", &m_TileSize, 0.0f, 0.0f, "%.3f");
    ImGui::SameLine();
    const auto axis = [this]() {
        return static_cast<UvProjectionAxis>(ClampInt(m_AxisChoice, 0, 2));
    };
    if (ImGui::Button("Planar")) {
        reportWhole(m_State.ProjectPlanar(axis(), m_TileSize),
                    "Planar projection applied.",
                    "Planar projection failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Box")) {
        reportWhole(m_State.ProjectBox(m_TileSize),
                    "Box projection applied.", "Box projection failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Cylindrical")) {
        reportWhole(m_State.ProjectCylindrical(axis(), m_TileSize),
                    "Cylindrical projection applied.",
                    "Cylindrical projection failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Sphere")) {
        reportWhole(m_State.ProjectSpherical(axis(), m_TileSize),
                    "Spherical projection applied.",
                    "Spherical projection failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Unfold")) {
        reportWhole(m_State.Unfold(), "Islands unfolded.",
                    "Unfold failed.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Avg Scale")) {
        reportWhole(m_State.AverageIslandScale(),
                    "Island scales averaged.",
                    "Average island scale failed.");
    }
    ImGui::SameLine();
    ImGui::TextUnformatted("Pad");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(64.0f);
    ImGui::InputFloat("##UvPad", &m_PackPadding, 0.0f, 0.0f, "%.4f");
    ImGui::SameLine();
    ImGui::Checkbox("Rotate Islands", &m_PackRotation);
    ImGui::SameLine();
    if (ImGui::Button("Pack")) {
        reportWhole(m_State.Pack(m_PackPadding, m_PackRotation),
                    "Islands packed.", "Pack failed.");
    }
    ImGui::EndDisabled();

    // ── Row 3: overlay toggles ────────────────────────────────────
    ImGui::Checkbox("Checker", &m_ShowChecker);
    ImGui::SameLine();
    ImGui::Checkbox("Grid", &m_ShowGrid);
    ImGui::SameLine();
    ImGui::Checkbox("Vertices", &m_ShowVertices);
    ImGui::SameLine();
    ImGui::Checkbox("Heat", &m_ShowHeat);
    ImGui::SameLine();
    ImGui::TextDisabled("Wheel zoom, right/middle drag pan, Shift/Ctrl add to selection.");

    ImGui::EndChild();
    ImGui::Separator();
}

void UvEditorPanel::DrawWorkspace() {
    if (m_State.HasDocument() && m_AnalysisDirty) RefreshAnalysis();
    if (ImGui::BeginTable("UvWorkspace", 2,
                          ImGuiTableFlags_Resizable |
                              ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Canvas", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Properties",
                                ImGuiTableColumnFlags_WidthFixed, 320.0f);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        DrawCanvas();

        ImGui::TableSetColumnIndex(1);
        DrawSidePanel();

        ImGui::EndTable();
    }
}

void UvEditorPanel::DrawCanvas() {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 32.0f || avail.y < 32.0f) {
        ImGui::TextDisabled("Canvas too small.");
        return;
    }
    if (m_FitRequested) {
        FitView(avail.x, avail.y);
        m_FitRequested = false;
    }

    ImGui::InvisibleButton("##UvCanvasSurface", avail,
                           ImGuiButtonFlags_MouseButtonLeft |
                               ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const ImVec2 canvasMin = ImGui::GetItemRectMin();
    const ImVec2 canvasMax = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(canvasMin, canvasMax, Rgba(18, 18, 22));

    const bool hovered = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mouse = io.MousePos;
    const Vec2 local(mouse.x - canvasMin.x, mouse.y - canvasMin.y);
    const auto screenToUv = [this](const Vec2& p) {
        const Vec2 world = m_View.ScreenToWorld(p);
        return Vec2(world.x, -world.y);
    };
    const auto uvToLocal = [this](const Vec2& uv) {
        return m_View.WorldToScreen(Vec2(uv.x, -uv.y));
    };
    const auto toCanvas = [&canvasMin](const Vec2& localPoint) {
        return ImVec2(canvasMin.x + localPoint.x, canvasMin.y + localPoint.y);
    };

    // ── Input: zoom / pan ─────────────────────────────────────────
    if (hovered && io.MouseWheel != 0.0f) {
        const float32 factor = std::pow(1.15f, io.MouseWheel);
        m_View.ZoomAt(local, factor);
    }
    if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                    ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        m_Drag = DragKind::Pan;
    }
    if (m_Drag == DragKind::Pan) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right) ||
            ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            m_View.PanBy(Vec2(io.MouseDelta.x, io.MouseDelta.y));
        } else {
            m_Drag = DragKind::None;
        }
    }

    // ── Input: left select / marquee / move ───────────────────────
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        m_Drag == DragKind::None && m_State.HasDocument()) {
        const Vec2 uv = screenToUv(local);
        const bool additive = io.KeyCtrl || io.KeyShift;
        const float32 scale = (std::max)(0.0001f, m_View.ScreenScale());
        const float32 radiusUv = 8.0f / scale;
        const bool hit = m_State.PickElement(uv, radiusUv, additive);
        if (hit) {
            m_Drag = DragKind::Move;
            m_DragAdditive = additive;
            m_DragStartUv = uv;
            m_DragCurrentUv = uv;
            m_MovePreview = Vec2(0.0f, 0.0f);
        } else {
            m_Drag = DragKind::Marquee;
            m_DragAdditive = additive;
            m_DragStartUv = uv;
            m_DragCurrentUv = uv;
            m_MovePreview = Vec2(0.0f, 0.0f);
        }
    }
    if (m_Drag == DragKind::Move || m_Drag == DragKind::Marquee) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (m_State.HasDocument()) {
                m_DragCurrentUv = screenToUv(local);
                if (m_Drag == DragKind::Move) {
                    m_MovePreview =
                        Vec2(m_DragCurrentUv.x - m_DragStartUv.x,
                             m_DragCurrentUv.y - m_DragStartUv.y);
                }
            }
        } else {
            if (m_Drag == DragKind::Move) {
                const Vec2 delta = m_MovePreview;
                const float32 lenSq =
                    delta.x * delta.x + delta.y * delta.y;
                if (lenSq > 1e-12f) {
                    if (m_State.MoveSelection(delta)) {
                        MarkDocumentEdited();
                        SetStatus(true, "Moved selection.", "");
                    } else {
                        SetStatus(false, "",
                                  "Move requires an unpinned selection.");
                    }
                }
            } else {
                const bool ok = m_State.SelectMarquee(
                    m_DragStartUv, m_DragCurrentUv, m_DragAdditive);
                SetStatus(ok, "Marquee selection updated.",
                          "Marquee selection failed.");
            }
            m_Drag = DragKind::None;
            m_MovePreview = Vec2(0.0f, 0.0f);
        }
    }

    // ── Visible UV range ──────────────────────────────────────────
    const Vec2 uvTopLeft = screenToUv(Vec2(0.0f, 0.0f));
    const Vec2 uvBottomRight = screenToUv(Vec2(avail.x, avail.y));
    const float32 minU = (std::min)(uvTopLeft.x, uvBottomRight.x);
    const float32 maxU = (std::max)(uvTopLeft.x, uvBottomRight.x);
    const float32 minV = (std::min)(uvTopLeft.y, uvBottomRight.y);
    const float32 maxV = (std::max)(uvTopLeft.y, uvBottomRight.y);

    // ── Checker background ────────────────────────────────────────
    if (m_ShowChecker) {
        const int32 cells = ClampInt(m_CheckerCells, 2, 32);
        const int32 cx0 = ClampInt(static_cast<int32>(std::floor(minU * cells)),
                                   0, cells - 1);
        const int32 cx1 = ClampInt(static_cast<int32>(std::ceil(maxU * cells)) - 1,
                                   0, cells - 1);
        const int32 cy0 = ClampInt(static_cast<int32>(std::floor(minV * cells)),
                                   0, cells - 1);
        const int32 cy1 = ClampInt(static_cast<int32>(std::ceil(maxV * cells)) - 1,
                                   0, cells - 1);
        const int alpha = static_cast<int>(std::lround(
            (std::max)(0.0f, (std::min)(1.0f, m_CheckerOpacity)) * 255.0f));
        const ImU32 colorA = Rgba(209, 209, 209, alpha);
        const ImU32 colorB = Rgba(71, 77, 87, alpha);
        const ImU32 labelColor = Rgba(30, 30, 36, 220);
        for (int32 cy = cy0; cy <= cy1; ++cy) {
            for (int32 cx = cx0; cx <= cx1; ++cx) {
                const float32 invCells = 1.0f / static_cast<float32>(cells);
                const Vec2 a = uvToLocal(
                    Vec2(cx * invCells, cy * invCells));
                const Vec2 b = uvToLocal(
                    Vec2((cx + 1) * invCells, (cy + 1) * invCells));
                const float32 x0 = canvasMin.x + (std::min)(a.x, b.x);
                const float32 x1 = canvasMin.x + (std::max)(a.x, b.x);
                const float32 y0 = canvasMin.y + (std::min)(a.y, b.y);
                const float32 y1 = canvasMin.y + (std::max)(a.y, b.y);
                dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1),
                                  ((cx + cy) & 1) ? colorB : colorA);
                if (x1 - x0 > 24.0f && y1 - y0 > 16.0f) {
                    const std::string label =
                        std::to_string(cy * cells + cx);
                    const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
                    dl->AddText(
                        ImVec2((x0 + x1 - textSize.x) * 0.5f,
                               (y0 + y1 - textSize.y) * 0.5f),
                        labelColor, label.c_str());
                }
            }
        }
    }

    // ── Grid ──────────────────────────────────────────────────────
    if (m_ShowGrid) {
        const Vec2 worldTopLeft = m_View.ScreenToWorld(Vec2(0.0f, 0.0f));
        const Vec2 worldBottomRight =
            m_View.ScreenToWorld(Vec2(avail.x, avail.y));
        const float32 wMinX = (std::min)(worldTopLeft.x, worldBottomRight.x);
        const float32 wMaxX = (std::max)(worldTopLeft.x, worldBottomRight.x);
        const float32 wMinY = (std::min)(worldTopLeft.y, worldBottomRight.y);
        const float32 wMaxY = (std::max)(worldTopLeft.y, worldBottomRight.y);
        const ImU32 gridColor = Rgba(120, 125, 135, 110);
        const ImU32 axisColor = Rgba(210, 190, 110, 190);
        const float32 lineHeight = canvasMax.y - canvasMin.y;
        const float32 lineWidth = canvasMax.x - canvasMin.x;

        for (float32 x : m_View.GridLinesInWorld(wMinX, wMaxX, 24.0f)) {
            const float32 sx =
                canvasMin.x + m_View.WorldToScreen(Vec2(x, 0.0f)).x;
            if (sx < canvasMin.x || sx > canvasMax.x) continue;
            dl->AddLine(ImVec2(sx, canvasMin.y),
                        ImVec2(sx, canvasMin.y + lineHeight), gridColor, 1.0f);
        }
        for (float32 y : m_View.GridLinesInWorld(wMinY, wMaxY, 24.0f)) {
            const float32 sy =
                canvasMin.y + m_View.WorldToScreen(Vec2(0.0f, y)).y;
            if (sy < canvasMin.y || sy > canvasMax.y) continue;
            dl->AddLine(ImVec2(canvasMin.x, sy),
                        ImVec2(canvasMin.x + lineWidth, sy), gridColor, 1.0f);
        }
        const Vec2 axisOrigin =
            m_View.WorldToScreen(Vec2(0.0f, 0.0f));
        const float32 axisX = canvasMin.x + axisOrigin.x;
        const float32 axisY = canvasMin.y + axisOrigin.y;
        if (axisX >= canvasMin.x && axisX <= canvasMax.x)
            dl->AddLine(ImVec2(axisX, canvasMin.y),
                        ImVec2(axisX, canvasMin.y + lineHeight), axisColor, 1.5f);
        if (axisY >= canvasMin.y && axisY <= canvasMax.y)
            dl->AddLine(ImVec2(canvasMin.x, axisY),
                        ImVec2(canvasMin.x + lineWidth, axisY), axisColor, 1.5f);
    }

    // ── UV geometry ───────────────────────────────────────────────
    if (m_State.HasDocument()) {
        const UvDocument& doc = m_State.Document();
        const UvSelectionController& ctrl = m_State.Controller();
        const size_t triangleCount = doc.triangles.size() / 3;
        std::vector<uint8> selectedFaceMask(triangleCount, 0);
        std::vector<uint8> selectedVertexMask(doc.uvs.size(), 0);

        switch (ctrl.Mode()) {
            case UvSelectionMode::Vertex:
                for (uint32 v : ctrl.SelectedVertices()) {
                    if (v < selectedVertexMask.size())
                        selectedVertexMask[v] = 1;
                }
                break;
            case UvSelectionMode::Edge:
                for (const UvEdge& edge : ctrl.SelectedEdges()) {
                    if (edge.a < selectedVertexMask.size())
                        selectedVertexMask[edge.a] = 1;
                    if (edge.b < selectedVertexMask.size())
                        selectedVertexMask[edge.b] = 1;
                }
                break;
            case UvSelectionMode::Face:
                for (uint32 face : ctrl.SelectedFaces()) {
                    if (face >= triangleCount) continue;
                    selectedFaceMask[face] = 1;
                    for (int k = 0; k < 3; ++k) {
                        const uint32 v = doc.triangles[face * 3 + k];
                        if (v < selectedVertexMask.size())
                            selectedVertexMask[v] = 1;
                    }
                }
                break;
            case UvSelectionMode::Island: {
                std::vector<UvIsland> islands;
                if (ExtractUvIslands(doc, islands)) {
                    for (uint32 id : ctrl.SelectedIslands()) {
                        if (id >= islands.size()) continue;
                        for (uint32 face : islands[id].triangles) {
                            if (face < triangleCount)
                                selectedFaceMask[face] = 1;
                        }
                        for (uint32 v : islands[id].vertices) {
                            if (v < selectedVertexMask.size())
                                selectedVertexMask[v] = 1;
                        }
                    }
                }
                break;
            }
        }

        const std::vector<uint32>& pinned = ctrl.PinnedVertices();
        const auto effectiveUv = [&](uint32 index) {
            Vec2 uv = doc.uvs[index];
            if (index < selectedVertexMask.size() &&
                selectedVertexMask[index] &&
                !std::binary_search(pinned.begin(), pinned.end(), index)) {
                uv.x += m_MovePreview.x;
                uv.y += m_MovePreview.y;
            }
            return uv;
        };

        // Heat overlay.
        if (m_ShowHeat && m_HasDiagnostics &&
            m_Diagnostics.faces.size() == triangleCount) {
            for (size_t t = 0; t < triangleCount; ++t) {
                const float32 heat = EvaluateUvDiagnosticHeat(
                    m_Diagnostics.faces[t], m_HeatMode);
                const Vec3 color = EvaluateUvHeatColor(heat);
                const ImVec2 p0 = toCanvas(
                    uvToLocal(effectiveUv(doc.triangles[t * 3 + 0])));
                const ImVec2 p1 = toCanvas(
                    uvToLocal(effectiveUv(doc.triangles[t * 3 + 1])));
                const ImVec2 p2 = toCanvas(
                    uvToLocal(effectiveUv(doc.triangles[t * 3 + 2])));
                dl->AddTriangleFilled(p0, p1, p2, Vec3Color(color, 130));
            }
        }

        // Selected face fills.
        for (size_t t = 0; t < triangleCount; ++t) {
            if (!selectedFaceMask[t]) continue;
            const ImVec2 p0 = toCanvas(
                uvToLocal(effectiveUv(doc.triangles[t * 3 + 0])));
            const ImVec2 p1 = toCanvas(
                uvToLocal(effectiveUv(doc.triangles[t * 3 + 1])));
            const ImVec2 p2 = toCanvas(
                uvToLocal(effectiveUv(doc.triangles[t * 3 + 2])));
            dl->AddTriangleFilled(p0, p1, p2, Rgba(245, 160, 60, 80));
        }

        // Wireframe edges.
        std::vector<UvEdge> edges;
        if (ExtractUvEdges(doc, edges)) {
            const ImU32 wireColor = Rgba(195, 205, 220, 220);
            const ImU32 selectedEdgeColor = Rgba(255, 175, 55, 255);
            const bool edgeMode = (ctrl.Mode() == UvSelectionMode::Edge);
            const std::vector<UvEdge>& selectedEdges =
                ctrl.SelectedEdges();
            for (const UvEdge& edge : edges) {
                const ImVec2 p0 =
                    toCanvas(uvToLocal(effectiveUv(edge.a)));
                const ImVec2 p1 =
                    toCanvas(uvToLocal(effectiveUv(edge.b)));
                const bool selected =
                    edgeMode &&
                    std::binary_search(selectedEdges.begin(),
                                       selectedEdges.end(), edge);
                dl->AddLine(p0, p1,
                            selected ? selectedEdgeColor : wireColor,
                            selected ? 2.5f : 1.0f);
            }
        }

        // Vertices and pins.
        const uint32 vertexCount = static_cast<uint32>(doc.uvs.size());
        for (uint32 v = 0; v < vertexCount; ++v) {
            const ImVec2 p =
                toCanvas(uvToLocal(effectiveUv(v)));
            const bool selected =
                v < selectedVertexMask.size() && selectedVertexMask[v] != 0;
            const bool isPinned =
                std::binary_search(pinned.begin(), pinned.end(), v);
            if (m_ShowVertices || selected || isPinned) {
                const float32 radius =
                    selected ? 4.0f : (isPinned ? 3.5f : 2.0f);
                const ImU32 fill =
                    selected ? Rgba(255, 170, 55, 255)
                             : (isPinned ? Rgba(90, 220, 140, 255)
                                         : Rgba(220, 225, 235, 220));
                dl->AddCircleFilled(p, radius, fill);
                if (selected)
                    dl->AddCircle(p, radius + 2.0f, Rgba(255, 230, 180, 220),
                                  0, 1.2f);
            }
        }
    }

    // ── Marquee overlay ───────────────────────────────────────────
    if (m_Drag == DragKind::Marquee) {
        const Vec2 a = uvToLocal(m_DragStartUv);
        const Vec2 b = uvToLocal(m_DragCurrentUv);
        const ImVec2 p0 = toCanvas(
            Vec2((std::min)(a.x, b.x), (std::min)(a.y, b.y)));
        const ImVec2 p1 = toCanvas(
            Vec2((std::max)(a.x, b.x), (std::max)(a.y, b.y)));
        dl->AddRectFilled(p0, p1, Rgba(80, 150, 255, 45));
        dl->AddRect(p0, p1, Rgba(120, 180, 255, 220));
    }

    dl->AddRect(canvasMin, canvasMax, Rgba(80, 84, 94, 255));
}

void UvEditorPanel::DrawSidePanel() {
    ImGui::BeginChild("##UvSidePanel", ImVec2(0.0f, 0.0f), false);

    ImGui::PushStyleColor(ImGuiCol_Text,
                          m_StatusOk ? ImVec4(0.55f, 0.85f, 0.55f, 1.0f)
                                     : ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
    ImGui::TextWrapped("%s", m_Status.c_str());
    ImGui::PopStyleColor();
    ImGui::Separator();

    if (!m_State.HasDocument()) {
        ImGui::TextWrapped(
            "Select a GameObject with a MeshComponent to edit UVs.");
        ImGui::EndChild();
        return;
    }

    const UvDocument& doc = m_State.Document();
    const UvSelectionController& ctrl = m_State.Controller();

    if (ImGui::CollapsingHeader("Target",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Text("Mesh: %s",
                    m_State.TargetName().empty()
                        ? "(unnamed)"
                        : m_State.TargetName().c_str());
        ImGui::Text("Channel: UV%u", m_State.Channel());
        ImGui::Text("Vertices: %zu", doc.uvs.size());
        ImGui::Text("Triangles: %zu", doc.triangles.size() / 3);
        ImGui::Text("Selected: %zu vertices, %zu edges, %zu faces, %zu islands",
                    ctrl.SelectedVertices().size(),
                    ctrl.SelectedEdges().size(),
                    ctrl.SelectedFaces().size(),
                    ctrl.SelectedIslands().size());
        ImGui::Text("Pinned: %zu", ctrl.PinnedVertices().size());
        ImGui::Separator();
        ImGui::TextUnformatted("Channel Tools");
        ImGui::SetNextItemWidth(86.0f);
        ImGui::Combo("##UvChannelTarget", &m_ChannelTargetChoice,
                     "UV0\0UV1\0UV2\0\0");
        const uint32 targetChannel =
            static_cast<uint32>(ClampInt(m_ChannelTargetChoice, 0, 2));
        if (ImGui::Button("Copy To")) {
            if (m_State.CopyChannelTo(targetChannel)) {
                MarkDocumentEdited();
                SetStatus(true, "Active channel copied.", "");
            } else {
                SetStatus(false, "", "Copy requires a different valid channel.");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Swap With")) {
            if (m_State.SwapChannelWith(targetChannel)) {
                MarkDocumentEdited();
                m_ChannelChoice = static_cast<int32>(m_State.Channel());
                SetStatus(true, "Swapped UV channels.", "");
            } else {
                SetStatus(false, "", "Swap requires a different valid channel.");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Channel")) {
            if (m_State.ClearChannel(targetChannel)) {
                MarkDocumentEdited();
                SetStatus(true, "UV channel cleared.", "");
            } else {
                SetStatus(false, "", "Clear channel failed.");
            }
        }
    }

    if (ImGui::CollapsingHeader("Transform",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::InputFloat2("Delta", m_MoveDelta, "%.4f");
        if (ImGui::Button("Apply Move", ImVec2(-1.0f, 0.0f))) {
            const bool ok = m_State.MoveSelection(
                Vec2(m_MoveDelta[0], m_MoveDelta[1]));
            if (ok) {
                MarkDocumentEdited();
                SetStatus(true, "Moved selection.", "");
            } else {
                SetStatus(false, "",
                          "Move requires an unpinned selection.");
            }
        }
        ImGui::InputFloat("Degrees", &m_RotateDegrees, 1.0f, 15.0f,
                          "%.2f");
        if (ImGui::Button("Apply Rotate", ImVec2(-1.0f, 0.0f))) {
            Vec2 pivot;
            const bool hasPivot = ComputeSelectionCentroid(pivot);
            const bool ok =
                hasPivot && m_State.RotateSelection(m_RotateDegrees, pivot);
            if (ok) {
                MarkDocumentEdited();
                SetStatus(true, "Rotated selection.", "");
            } else {
                SetStatus(false, "",
                          "Rotate requires an unpinned selection.");
            }
        }
        ImGui::InputFloat("Factor", &m_ScaleFactor, 0.05f, 0.25f,
                          "%.3f");
        if (ImGui::Button("Apply Scale", ImVec2(-1.0f, 0.0f))) {
            Vec2 pivot;
            const bool hasPivot = ComputeSelectionCentroid(pivot);
            const bool ok =
                hasPivot && m_State.ScaleSelection(m_ScaleFactor, pivot);
            if (ok) {
                MarkDocumentEdited();
                SetStatus(true, "Scaled selection.", "");
            } else {
                SetStatus(false, "",
                          "Scale requires an unpinned selection.");
            }
        }
        ImGui::InputFloat("Grid Step", &m_SnapGrid, 0.01f, 0.1f,
                          "%.4f");
        if (ImGui::Button("Snap Grid", ImVec2(-1.0f, 0.0f))) {
            const bool ok = m_State.SnapSelectionToGrid(m_SnapGrid);
            if (ok) {
                MarkDocumentEdited();
                SetStatus(true, "Snapped selection to grid.", "");
            } else {
                SetStatus(false, "",
                          "Grid snap requires an unpinned selection.");
            }
        }
        ImGui::InputInt("Pixels X", &m_SnapPixelsX);
        ImGui::InputInt("Pixels Y", &m_SnapPixelsY);
        if (ImGui::Button("Snap Pixels", ImVec2(-1.0f, 0.0f))) {
            if (m_SnapPixelsX <= 0 || m_SnapPixelsY <= 0) {
                SetStatus(false, "", "Pixel dimensions must be positive.");
            } else {
                const bool ok = m_State.SnapSelectionToPixels(
                    static_cast<uint32>(m_SnapPixelsX),
                    static_cast<uint32>(m_SnapPixelsY));
                if (ok) {
                    MarkDocumentEdited();
                    SetStatus(true, "Snapped selection to pixels.", "");
                } else {
                    SetStatus(false, "",
                              "Pixel snap requires an unpinned selection.");
                }
            }
        }
    }

    if (ImGui::CollapsingHeader("Layout",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        const auto layoutButton = [this](const char* label, bool ok,
                                         const char* success,
                                         const char* failure) {
            if (!ok) {
                SetStatus(false, "", failure);
                return;
            }
            MarkDocumentEdited();
            SetStatus(true, success, "");
        };
        ImGui::TextUnformatted("Align U");
        ImGui::SameLine();
        if (ImGui::Button("Min##AlignUMin"))
            layoutButton("", m_State.AlignSelectionUv(
                                 UvAlignAxis::U, UvAlignMode::Min),
                         "Aligned U to min.", "Align requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Center##AlignUCenter"))
            layoutButton("", m_State.AlignSelectionUv(
                                 UvAlignAxis::U, UvAlignMode::Center),
                         "Aligned U to center.", "Align requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Max##AlignUMax"))
            layoutButton("", m_State.AlignSelectionUv(
                                 UvAlignAxis::U, UvAlignMode::Max),
                         "Aligned U to max.", "Align requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Align V Min"))
            layoutButton("", m_State.AlignSelectionUv(
                                 UvAlignAxis::V, UvAlignMode::Min),
                         "Aligned V to min.", "Align requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Center##AlignVCenter"))
            layoutButton("", m_State.AlignSelectionUv(
                                 UvAlignAxis::V, UvAlignMode::Center),
                         "Aligned V to center.", "Align requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Max##AlignVMax"))
            layoutButton("", m_State.AlignSelectionUv(
                                 UvAlignAxis::V, UvAlignMode::Max),
                         "Aligned V to max.", "Align requires an unpinned selection.");

        if (ImGui::Button("Distribute U"))
            layoutButton("", m_State.DistributeSelectionUv(UvAlignAxis::U),
                         "Distributed U.", "Distribute needs at least 3 unpinned vertices.");
        ImGui::SameLine();
        if (ImGui::Button("Distribute V"))
            layoutButton("", m_State.DistributeSelectionUv(UvAlignAxis::V),
                         "Distributed V.", "Distribute needs at least 3 unpinned vertices.");
        ImGui::SameLine();
        if (ImGui::Button("Straighten U"))
            layoutButton("", m_State.StraightenSelectionUv(UvAlignAxis::U),
                         "Straightened U.", "Straighten needs at least 2 unpinned vertices.");
        ImGui::SameLine();
        if (ImGui::Button("Straighten V"))
            layoutButton("", m_State.StraightenSelectionUv(UvAlignAxis::V),
                         "Straightened V.", "Straighten needs at least 2 unpinned vertices.");

        if (ImGui::Button("Flip Horizontal"))
            layoutButton("", m_State.FlipSelectionUv(true),
                         "Flipped selection horizontally.", "Flip requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Flip Vertical"))
            layoutButton("", m_State.FlipSelectionUv(false),
                         "Flipped selection vertically.", "Flip requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Rotate 90"))
            layoutButton("", m_State.RotateSelection90(1),
                         "Rotated selection 90 degrees.", "Rotate requires an unpinned selection.");
        ImGui::SameLine();
        if (ImGui::Button("Rotate -90"))
            layoutButton("", m_State.RotateSelection90(-1),
                         "Rotated selection -90 degrees.", "Rotate requires an unpinned selection.");

        ImGui::InputFloat("Weld Tolerance", &m_WeldTolerance, 0.001f, 0.01f,
                          "%.4f");
        if (ImGui::Button("Weld Selected"))
            layoutButton("", m_State.WeldSelectionUv(m_WeldTolerance),
                         "Welded selection by distance.",
                         "Weld requires 2+ unpinned vertices within tolerance.");
        ImGui::SameLine();
        if (ImGui::Button("Merge at Center"))
            layoutButton("", m_State.MergeSelectionUvAtCenter(),
                         "Merged selection at center.",
                         "Merge requires 2+ unpinned vertices.");
        ImGui::InputFloat("Norm Pad", &m_NormalizePadding, 0.01f, 0.05f,
                          "%.3f");
        if (ImGui::Button("Normalize 0-1"))
            layoutButton("", m_State.NormalizeSelectionToTile(m_NormalizePadding),
                         "Selection normalized to tile.",
                         "Normalize requires non-degenerate unpinned selection.");
    }

    if (ImGui::CollapsingHeader("Metrics",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        if (m_HasMetrics) {
            ImGui::Text("Area scale: %.3f .. %.3f",
                        m_Metrics.minAreaScale, m_Metrics.maxAreaScale);
            ImGui::Text("Mean area scale: %.3f",
                        m_Metrics.meanAreaScale);
            ImGui::Text("Anisotropy: %.3f .. %.3f",
                        m_Metrics.minAnisotropy, m_Metrics.maxAnisotropy);
            ImGui::Text("UV area: %.4f", m_Metrics.totalUvArea);
            ImGui::Text("Overlap pairs: %u", m_Metrics.overlappingPairs);
            ImGui::Text("Degenerate: %u", m_Metrics.degenerateTriangles);
        } else {
            ImGui::TextDisabled("Metrics unavailable.");
        }
    }

    if (ImGui::CollapsingHeader("Diagnostics",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        int heatMode = static_cast<int>(m_HeatMode);
        if (ImGui::Combo("Heat Mode", &heatMode,
                         "Area\0Angle\0Overlap\0\0")) {
            m_HeatMode = static_cast<UvDiagnosticMode>(
                ClampInt(heatMode, 0, 2));
        }
        if (m_HasDiagnostics) {
            ImGui::Text("Max area distortion: %.3f",
                        m_Diagnostics.maxAreaDistortion);
            ImGui::Text("Max angle distortion: %.2f deg",
                        m_Diagnostics.maxAngleDistortionDegrees);
            ImGui::Text("Overlapping faces: %u",
                        m_Diagnostics.overlappingFaces);
            ImGui::Text("Degenerate faces: %u",
                        m_Diagnostics.degenerateFaces);
            ImGui::Text("Max overlap fraction: %.3f",
                        m_Diagnostics.maxOverlapFraction);
        } else {
            ImGui::TextDisabled("Diagnostics unavailable.");
        }
        if (ImGui::Button("Select Overlaps")) {
            SetStatus(m_State.SelectUvOverlaps(false),
                      "Selected overlapping UV elements.",
                      "No overlapping UV faces.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Select Degenerate")) {
            SetStatus(m_State.SelectUvDegenerate(false),
                      "Selected degenerate UV elements.",
                      "No degenerate UV faces.");
        }
    }

    if (ImGui::CollapsingHeader("View", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("Show Checker", &m_ShowChecker);
        ImGui::Checkbox("Show Grid", &m_ShowGrid);
        ImGui::Checkbox("Show Vertices", &m_ShowVertices);
        ImGui::Checkbox("Show Heat Overlay", &m_ShowHeat);
        if (m_ShowChecker) {
            int cells = m_CheckerCells;
            if (ImGui::SliderInt("Checker Cells", &cells, 2, 32))
                m_CheckerCells = cells;
            ImGui::SliderFloat("Checker Opacity", &m_CheckerOpacity, 0.1f,
                               1.0f, "%.2f");
        }
    }

    ImGui::EndChild();
}

} // namespace Engine
