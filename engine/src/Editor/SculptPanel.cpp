#include "Engine/Editor/Sculpt/SculptPanel.h"
#include "Engine/Editor/Sculpt/EditorSculptSerialization.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace Engine {
namespace Sculpt {

    SculptPanel::SculptPanel() {
        // Minimal valid mesh: one triangle.
        m_Mesh.name = "SculptMesh";
        m_Mesh.vertices = {
            SculptVertex{Vec3(-1, 0, -1), Vec3(0, 1, 0), 0.0f, false},
            SculptVertex{Vec3(1, 0, -1), Vec3(0, 1, 0), 0.0f, false},
            SculptVertex{Vec3(0, 0, 1), Vec3(0, 1, 0), 0.0f, false}};
        m_Mesh.triangles = {0, 1, 2};
        ComputeSculptNormals(m_Mesh);
    }

    void SculptPanel::SetStatus(bool ok, const char* okText,
                                const char* failText) {
        m_StatusOk = ok;
        const char* text = ok ? okText : failText;
        m_Status = (text && text[0]) ? text : (ok ? "Done." : "Operation failed.");
    }

    bool SculptPanel::SyncTarget(const std::shared_ptr<Engine::Mesh>& mesh,
                                 const std::string& name) {
        const Engine::Mesh* ptr = mesh.get();
        const bool changed = (m_SelectedMesh.get() != ptr) ||
                             (m_SelectedName != name);
        m_SelectedMesh = mesh;
        m_SelectedName = name;
        if (changed && mesh && mesh->IsValid())
            SetStatus(true, "Selected mesh bound. Use Load to import.", "");
        else if (changed)
            SetStatus(true, "No editable mesh selected.", "");
        return true;
    }

    namespace {
        bool IsFiniteVec3(const Vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }
        bool IsValidSculptBrush(const SculptBrushParams& brush) {
            return std::isfinite(brush.radius) && brush.radius > 0.0f &&
                   std::isfinite(brush.strength) &&
                   std::isfinite(brush.falloff);
        }
        SculptStrokePoint MakeStrokePoint(const SculptBrushParams& brush,
                                          const Vec3& center) {
            SculptStrokePoint point;
            point.position = center;
            point.brush = brush;
            point.brush.center = center;
            return point;
        }
        // For the Grab brush, a stroke point's grabDelta is the drag delta
        // from the previous stroke point (dragging moves the surface).
        SculptBrushParams StrokePointBrush(const SculptBrushParams& base,
                                           const Vec3& center,
                                           const SculptStroke& stroke) {
            SculptBrushParams brush = base;
            if (base.type == SculptBrushType::Grab && !stroke.points.empty()) {
                const Vec3& previous = stroke.points.back().position;
                brush.grabDelta = Vec3(center.x - previous.x,
                                       center.y - previous.y,
                                       center.z - previous.z);
            }
            return brush;
        }
        bool SculptMeshesEqual(const EditorSculptMesh& a,
                               const EditorSculptMesh& b) {
            if (a.triangles != b.triangles) return false;
            if (a.vertices.size() != b.vertices.size()) return false;
            for (size_t i = 0; i < a.vertices.size(); ++i) {
                const SculptVertex& va = a.vertices[i];
                const SculptVertex& vb = b.vertices[i];
                if (va.position.x != vb.position.x ||
                    va.position.y != vb.position.y ||
                    va.position.z != vb.position.z ||
                    va.normal.x != vb.normal.x ||
                    va.normal.y != vb.normal.y ||
                    va.normal.z != vb.normal.z || va.mask != vb.mask ||
                    va.locked != vb.locked)
                    return false;
            }
            return true;
        }
    } // namespace

    void SculptPanel::PushUndo(EditorSculptMesh snapshot) {
        m_UndoStack.push_back(std::move(snapshot));
        while (m_UndoStack.size() > kMaxUndoDepth) m_UndoStack.pop_front();
        m_RedoStack.clear();
    }

    void SculptPanel::RecordUndoIfChanged(EditorSculptMesh& before) {
        if (!SculptMeshesEqual(before, m_Mesh)) PushUndo(std::move(before));
    }

    bool SculptPanel::Undo() {
        if (m_UndoStack.empty()) return false;
        m_RedoStack.push_back(m_Mesh);
        m_Mesh = m_UndoStack.back();
        m_UndoStack.pop_back();
        return true;
    }

    bool SculptPanel::Redo() {
        if (m_RedoStack.empty()) return false;
        m_UndoStack.push_back(m_Mesh);
        while (m_UndoStack.size() > kMaxUndoDepth) m_UndoStack.pop_front();
        m_Mesh = m_RedoStack.back();
        m_RedoStack.pop_back();
        return true;
    }

    bool SculptPanel::SmoothMesh(int iterations) {
        if (iterations <= 0) return false;
        EditorSculptMesh before = m_Mesh;
        if (!SmoothSculptMesh(m_Mesh, iterations)) return false;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::SubdivideMesh(int iterations) {
        if (iterations <= 0) return false;
        EditorSculptMesh before = m_Mesh;
        if (!SubdivideSculptMesh(m_Mesh, iterations)) {
            m_Mesh = std::move(before);
            return false;
        }
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::DecimateMesh(float32 cellSize) {
        if (!std::isfinite(cellSize) || cellSize <= 0.0f) return false;
        EditorSculptMesh before = m_Mesh;
        if (!DecimateSculptMesh(m_Mesh, cellSize)) {
            m_Mesh = std::move(before);
            return false;
        }
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::SymmetrizeMesh(int axis, bool keepPositive,
                                     float32 epsilon) {
        if (axis < 0 || axis > 2 || !std::isfinite(epsilon) ||
            epsilon <= 0.0f)
            return false;
        EditorSculptMesh before = m_Mesh;
        if (!SymmetrizeSculptMesh(m_Mesh, axis, keepPositive, epsilon)) {
            m_Mesh = std::move(before);
            return false;
        }
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::ClearMask() {
        EditorSculptMesh before = m_Mesh;
        if (!ClearSculptMask(m_Mesh)) return false;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::InvertMask() {
        EditorSculptMesh before = m_Mesh;
        if (!InvertSculptMask(m_Mesh)) return false;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::BlurMask(int iterations) {
        if (iterations <= 0) return false;
        EditorSculptMesh before = m_Mesh;
        if (!BlurSculptMask(m_Mesh, iterations)) return false;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::GrowMask(int iterations, float32 strength) {
        if (iterations <= 0 || !std::isfinite(strength) ||
            strength <= 0.0f || strength > 1.0f)
            return false;
        EditorSculptMesh before = m_Mesh;
        if (!GrowSculptMask(m_Mesh, iterations, strength)) return false;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::ShrinkMask(int iterations, float32 strength) {
        if (iterations <= 0 || !std::isfinite(strength) ||
            strength <= 0.0f || strength > 1.0f)
            return false;
        EditorSculptMesh before = m_Mesh;
        if (!ShrinkSculptMask(m_Mesh, iterations, strength)) return false;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::SetVerticesLockedInRadius(const Vec3& center,
                                                float32 radius, bool locked) {
        if (!IsFiniteVec3(center)) return false;
        if (!std::isfinite(radius) || radius <= 0.0f) return false;
        if (!m_Mesh.IsValid()) return false;
        EditorSculptMesh before = m_Mesh;
        for (SculptVertex& vertex : m_Mesh.vertices) {
            if (Vec3::Length(vertex.position - center) <= radius)
                vertex.locked = locked;
        }
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::SetAllVerticesLocked(bool locked) {
        if (!m_Mesh.IsValid()) return false;
        EditorSculptMesh before = m_Mesh;
        for (SculptVertex& vertex : m_Mesh.vertices) vertex.locked = locked;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::PaintMaskInRadius(const Vec3& center, float32 radius,
                                        float32 value) {
        if (!m_Mesh.IsValid()) return false;
        EditorSculptMesh before = m_Mesh;
        if (!PaintSculptMask(m_Mesh, center, radius, value)) return false;
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::ApplyToSelectedMesh() {
        std::shared_ptr<Engine::Mesh> target = m_SelectedMesh;
        if (!target || !target->IsValid()) return false;
        if (!m_Mesh.IsValid() || m_Mesh.triangles.empty()) return false;
        const std::vector<Engine::Vertex3D>& targetVertices = target->GetVertices();
        const bool topologyMatches =
            targetVertices.size() == m_Mesh.vertices.size() &&
            target->GetIndices() == m_Mesh.triangles;
        if (topologyMatches) {
            // Same topology: keep UVs/colors/tangents/spans/flags and only
            // write back the sculpted positions and normals.
            std::vector<Engine::Vertex3D> updated = targetVertices;
            for (size_t i = 0; i < updated.size(); ++i) {
                updated[i].position = m_Mesh.vertices[i].position;
                updated[i].normal = m_Mesh.vertices[i].normal;
            }
            target->SetVertices(updated);
            return target->IsValid();
        }
        Engine::Mesh converted;
        if (!ConvertSculptMeshToEngineMesh(m_Mesh, converted)) return false;
        target->SetVertices(converted.GetVertices());
        target->SetIndices(converted.GetIndices());
        target->SetSpans({});
        target->SetVertexFlags({});
        return target->IsValid();
    }

    bool SculptPanel::ImportSelectedMesh() {
        if (!m_SelectedMesh || !m_SelectedMesh->IsValid()) return false;
        EditorSculptMesh imported;
        imported.name =
            m_SelectedName.empty() ? "SelectedMesh" : m_SelectedName;
        imported.triangles = m_SelectedMesh->GetIndices();
        for (const Vertex3D& vertex : m_SelectedMesh->GetVertices()) {
            SculptVertex sculptVertex;
            sculptVertex.position = vertex.position;
            sculptVertex.normal = vertex.normal;
            sculptVertex.mask = 0.0f;
            sculptVertex.locked = false;
            imported.vertices.push_back(sculptVertex);
        }
        ComputeSculptNormals(imported);
        if (!imported.IsValid()) return false;
        EditorSculptMesh before = m_Mesh;
        m_Mesh = std::move(imported);
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::LoadMeshFile(const std::string& path) {
        EditorSculptMesh loaded;
        if (!LoadSculptMeshFromFile(path, loaded) || !loaded.IsValid())
            return false;
        EditorSculptMesh before = m_Mesh;
        m_Mesh = std::move(loaded);
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::ApplySculptDab(const Vec3& center) {
        if (!IsFiniteVec3(center) || !IsValidSculptBrush(m_Brush))
            return false;
        if (!m_Mesh.IsValid()) return false;
        SculptBrushParams params = m_Brush;
        params.center = center;
        EditorSculptMesh before = m_Mesh;
        ApplySculptBrush(m_Mesh, params);
        ComputeSculptNormals(m_Mesh);
        if (!m_Mesh.IsValid()) {
            m_Mesh = std::move(before);
            return false;
        }
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::BeginStrokeAt(const Vec3& center) {
        if (!IsFiniteVec3(center) || !IsValidSculptBrush(m_Brush)) return false;
        BeginSculptStroke(m_Stroke, MakeStrokePoint(m_Brush, center));
        return true;
    }

    bool SculptPanel::AppendStrokePointAt(const Vec3& center) {
        if (!m_Stroke.active || !IsFiniteVec3(center)) return false;
        AppendSculptStrokePoint(
            m_Stroke,
            MakeStrokePoint(StrokePointBrush(m_Brush, center, m_Stroke),
                            center));
        return true;
    }

    bool SculptPanel::EndStroke() {
        if (!m_Stroke.active || m_Stroke.points.empty()) return false;
        EditorSculptMesh before = m_Mesh;
        const bool applied = ApplySculptStroke(m_Mesh, m_Stroke);
        EndSculptStroke(m_Stroke);
        m_Stroke.points.clear();
        if (!applied) {
            m_Mesh = std::move(before);
            return false;
        }
        RecordUndoIfChanged(before);
        return true;
    }

    bool SculptPanel::CancelStroke() {
        if (!m_Stroke.active && m_Stroke.points.empty()) return false;
        m_Stroke.points.clear();
        m_Stroke.active = false;
        return true;
    }

    std::vector<Vec3> SculptPanel::BrushOutlineCenters() const {
        SculptBrushParams params = m_Brush;
        params.center = BrushCenter();
        Vec3 centers[8];
        const int count = CollectSculptBrushCenters(params, centers);
        return std::vector<Vec3>(centers, centers + count);
    }

    bool SculptPanel::ViewportPointToBrushCenter(float localX, float localY,
                                                 float viewportWidth,
                                                 float viewportHeight,
                                                 Vec3& outCenter,
                                                 float pixelsPerUnit) {
        if (!std::isfinite(localX) || !std::isfinite(localY) ||
            !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
            !std::isfinite(pixelsPerUnit))
            return false;
        if (viewportWidth <= 0.0f || viewportHeight <= 0.0f ||
            pixelsPerUnit <= 0.0f)
            return false;
        if (localX < 0.0f || localY < 0.0f || localX > viewportWidth ||
            localY > viewportHeight)
            return false;
        outCenter = Vec3((localX - viewportWidth * 0.5f) / pixelsPerUnit,
                         0.0f,
                         (localY - viewportHeight * 0.5f) / pixelsPerUnit);
        return true;
    }

    bool SculptPanel::PickBrushCenterAt(float localX, float localY,
                                        float viewportWidth,
                                        float viewportHeight) {
        Vec3 center;
        if (!ViewportPointToBrushCenter(localX, localY, viewportWidth,
                                        viewportHeight, center))
            return false;
        m_BrushCenter[0] = center.x;
        m_BrushCenter[1] = center.y;
        m_BrushCenter[2] = center.z;
        return true;
    }

    bool SculptPanel::BeginViewportStrokeAt(float localX, float localY,
                                            float viewportWidth,
                                            float viewportHeight) {
        Vec3 center;
        if (!ViewportPointToBrushCenter(localX, localY, viewportWidth,
                                        viewportHeight, center))
            return false;
        if (!IsFiniteVec3(center) || !IsValidSculptBrush(m_Brush))
            return false;
        m_BrushCenter[0] = center.x;
        m_BrushCenter[1] = center.y;
        m_BrushCenter[2] = center.z;
        BeginSculptStroke(m_Stroke, MakeStrokePoint(m_Brush, center));
        return true;
    }

    bool SculptPanel::AppendViewportStrokePointAt(float localX, float localY,
                                                  float viewportWidth,
                                                  float viewportHeight) {
        if (!m_Stroke.active) return false;
        Vec3 center;
        if (!ViewportPointToBrushCenter(localX, localY, viewportWidth,
                                        viewportHeight, center))
            return false;
        m_BrushCenter[0] = center.x;
        m_BrushCenter[1] = center.y;
        m_BrushCenter[2] = center.z;
        // Skip repeated frames while the pointer stays on the same spot.
        if (!m_Stroke.points.empty() &&
            Vec3::Length(m_Stroke.points.back().position - center) <= 1e-5f)
            return false;
        AppendSculptStrokePoint(
            m_Stroke,
            MakeStrokePoint(StrokePointBrush(m_Brush, center, m_Stroke),
                            center));
        return true;
    }

    void SculptPanel::DrawToolbar() {
        ImGui::BeginDisabled(!CanUndo());
        if (ImGui::Button("Undo")) {
            if (Undo()) SetStatus(true, "Undo applied.", "");
            else SetStatus(false, "", "Undo failed.");
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!CanRedo());
        if (ImGui::Button("Redo")) {
            if (Redo()) SetStatus(true, "Redo applied.", "");
            else SetStatus(false, "", "Redo failed.");
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        const char* types[] = {"Draw", "Inflate", "Smooth", "Pinch",
                               "Flatten", "Grab", "Clay", "Scrape", "Mask",
                               "Crease"};
        int typeIndex = static_cast<int>(m_Brush.type);
        ImGui::Combo("Brush", &typeIndex, types, IM_ARRAYSIZE(types));
        m_Brush.type = static_cast<SculptBrushType>(typeIndex);
        ImGui::SameLine();
        ImGui::SliderFloat("Radius", &m_Brush.radius, 0.1f, 5.0f);
        ImGui::SameLine();
        ImGui::SliderFloat("Strength", &m_Brush.strength, 0.0f, 1.0f);
        ImGui::SameLine();
        ImGui::SliderFloat("Falloff", &m_Brush.falloff, 0.1f, 10.0f, "%.1f");
        ImGui::SameLine();
        if (ImGui::Checkbox("Invert", &m_InvertBrush)) {
            m_Brush.strength = m_InvertBrush ? -std::fabs(m_Brush.strength)
                                              : std::fabs(m_Brush.strength);
        }
        ImGui::SameLine();
        bool mirrorX = (m_Brush.mirrorMask & 1u) != 0u;
        bool mirrorY = (m_Brush.mirrorMask & 2u) != 0u;
        bool mirrorZ = (m_Brush.mirrorMask & 4u) != 0u;
        if (ImGui::Checkbox("Mirror X", &mirrorX) |
            ImGui::Checkbox("Mirror Y", &mirrorY) |
            ImGui::Checkbox("Mirror Z", &mirrorZ)) {
            m_Brush.mirrorMask = (mirrorX ? 1u : 0u) |
                                 (mirrorY ? 2u : 0u) |
                                 (mirrorZ ? 4u : 0u);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0f);
        ImGui::InputInt("##SculptSmoothIterations", &m_SmoothIterations);
        ImGui::SameLine();
        if (ImGui::Button("Smooth Mesh")) {
            if (SmoothMesh(m_SmoothIterations))
                SetStatus(true, "Mesh smoothed.", "");
            else
                SetStatus(false, "", "Smooth failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0f);
        ImGui::InputInt("##SculptSubdivideIterations", &m_SubdivideIterations);
        ImGui::SameLine();
        if (ImGui::Button("Subdivide Mesh")) {
            if (SubdivideMesh(m_SubdivideIterations))
                SetStatus(true, "Mesh subdivided.", "");
            else
                SetStatus(false, "", "Subdivide failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0f);
        ImGui::InputFloat("##SculptDecimateCellSize", &m_DecimateCellSize,
                          0.0f, 0.0f, "%.2f");
        ImGui::SameLine();
        if (ImGui::Button("Decimate Mesh")) {
            if (DecimateMesh(m_DecimateCellSize))
                SetStatus(true, "Mesh decimated.", "");
            else
                SetStatus(false, "", "Decimate failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(50.0f);
        ImGui::Combo("##SculptSymAxis", &m_SymmetrizeAxis,
                     "X\0Y\0Z\0\0");
        ImGui::SameLine();
        ImGui::Checkbox("+##SculptSymSide", &m_SymmetrizePositive);
        ImGui::SameLine();
        if (ImGui::Button("Symmetrize Mesh")) {
            if (SymmetrizeMesh(m_SymmetrizeAxis, m_SymmetrizePositive))
                SetStatus(true, "Mesh symmetrized.", "");
            else
                SetStatus(false, "", "Symmetrize failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Mask")) {
            if (ClearMask()) SetStatus(true, "Mask cleared.", "");
            else SetStatus(false, "", "Clear mask failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Invert Mask")) {
            if (InvertMask()) SetStatus(true, "Mask inverted.", "");
            else SetStatus(false, "", "Invert mask failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0f);
        ImGui::InputInt("##SculptMaskBlurIterations", &m_MaskBlurIterations);
        ImGui::SameLine();
        if (ImGui::Button("Blur Mask")) {
            if (BlurMask(m_MaskBlurIterations))
                SetStatus(true, "Mask blurred.", "");
            else
                SetStatus(false, "", "Blur mask failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0f);
        ImGui::InputInt("##SculptMaskGrowIterations", &m_MaskGrowIterations);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(60.0f);
        ImGui::InputFloat("##SculptMaskGrowStrength", &m_MaskGrowStrength,
                          0.05f, 0.0f, "%.2f");
        ImGui::SameLine();
        if (ImGui::Button("Grow Mask")) {
            if (GrowMask(m_MaskGrowIterations, m_MaskGrowStrength))
                SetStatus(true, "Mask grown.", "");
            else
                SetStatus(false, "", "Grow mask failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Shrink Mask")) {
            if (ShrinkMask(m_MaskGrowIterations, m_MaskGrowStrength))
                SetStatus(true, "Mask shrunk.", "");
            else
                SetStatus(false, "", "Shrink mask failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Load Selected Mesh")) {
            if (ImportSelectedMesh())
                SetStatus(true, "Selected mesh imported.", "");
            else
                SetStatus(false, "", "No valid selected mesh.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Apply To Selected Mesh")) {
            if (ApplyToSelectedMesh())
                SetStatus(true, "Sculpt mesh applied to selection.", "");
            else
                SetStatus(false, "", "Apply to selected mesh failed.");
        }
        ImGui::SameLine();
        ImGui::InputText("File", m_FilePath, sizeof(m_FilePath));
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            if (SaveSculptMeshToFile(m_Mesh, m_FilePath))
                SetStatus(true, "Mesh saved.", "");
            else
                SetStatus(false, "", "Save failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Load")) {
            if (LoadMeshFile(m_FilePath))
                SetStatus(true, "Mesh loaded.", "");
            else
                SetStatus(false, "", "Load failed.");
        }
        ImGui::Separator();
        ImGui::InputFloat3("Brush Center", m_BrushCenter);
        const Vec3 dabCenter(m_BrushCenter[0], m_BrushCenter[1],
                             m_BrushCenter[2]);
        if (ImGui::Button("Sculpt Dab")) {
            if (ApplySculptDab(dabCenter))
                SetStatus(true, "Brush dab applied.", "");
            else
                SetStatus(false, "", "Brush dab failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Begin Stroke")) {
            if (BeginStrokeAt(dabCenter))
                SetStatus(true, "Stroke started.", "");
            else
                SetStatus(false, "", "Begin stroke failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Stroke Point")) {
            if (AppendStrokePointAt(dabCenter))
                SetStatus(true, "Stroke point added.", "");
            else
                SetStatus(false, "", "Add stroke point failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("End Stroke")) {
            if (EndStroke())
                SetStatus(true, "Stroke applied.", "");
            else
                SetStatus(false, "", "End stroke failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel Stroke")) {
            if (CancelStroke())
                SetStatus(true, "Stroke cancelled.", "");
            else
                SetStatus(false, "", "No stroke to cancel.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Lock In Radius")) {
            if (SetVerticesLockedInRadius(dabCenter, m_Brush.radius, true))
                SetStatus(true, "Vertices locked.", "");
            else
                SetStatus(false, "", "Lock vertices failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Unlock In Radius")) {
            if (SetVerticesLockedInRadius(dabCenter, m_Brush.radius, false))
                SetStatus(true, "Vertices unlocked.", "");
            else
                SetStatus(false, "", "Unlock vertices failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Unlock All")) {
            if (SetAllVerticesLocked(false))
                SetStatus(true, "All vertices unlocked.", "");
            else
                SetStatus(false, "", "Unlock all failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(96.0f);
        ImGui::InputFloat("Mask Value", &m_MaskValue, 0.05f, 0.0f, "%.2f");
        ImGui::SameLine();
        if (ImGui::Button("Mask In Radius")) {
            if (PaintMaskInRadius(dabCenter, m_Brush.radius, m_MaskValue))
                SetStatus(true, "Mask painted in radius.", "");
            else
                SetStatus(false, "", "Paint mask failed.");
        }
    }

    void SculptPanel::DrawViewport() {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        if (avail.x < 32.0f || avail.y < 32.0f) {
            ImGui::TextDisabled("Viewport too small.");
            return;
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(origin, ImVec2(origin.x + avail.x, origin.y + avail.y),
                          IM_COL32(24, 26, 31, 255));
        // Draw triangle wireframe projected simply.
        const float scale = 40.0f;
        const ImVec2 center(origin.x + avail.x * 0.5f,
                            origin.y + avail.y * 0.5f);
        for (size_t i = 0; i + 2 < m_Mesh.triangles.size(); i += 3) {
            ImVec2 pts[3];
            for (int k = 0; k < 3; ++k) {
                const uint32 idx = m_Mesh.triangles[i + k];
                if (idx >= m_Mesh.vertices.size()) continue;
                const Vec3& p = m_Mesh.vertices[idx].position;
                pts[k] = ImVec2(center.x + p.x * scale,
                                center.y + p.z * scale);
            }
            dl->AddTriangle(pts[0], pts[1], pts[2],
                            IM_COL32(120, 180, 255, 255), 1.5f);
        }
        for (const SculptVertex& v : m_Mesh.vertices) {
            const ImVec2 p(center.x + v.position.x * scale,
                           center.y + v.position.z * scale);
            const ImU32 col = v.locked
                                  ? IM_COL32(110, 140, 190, 255)
                                  : (v.mask > 0.0f
                                         ? IM_COL32(255, 120, 120, 255)
                                         : IM_COL32(200, 200, 200, 255));
            dl->AddCircleFilled(p, 3.0f, col);
        }
        // Brush outline rings at the brush center and its mirror axes, plus
        // the brush center dot.
        const float outlineRadius = m_Brush.radius * scale;
        if (std::isfinite(outlineRadius) && outlineRadius > 0.0f) {
            for (const Vec3& outline : BrushOutlineCenters()) {
                dl->AddCircle(ImVec2(center.x + outline.x * scale,
                                     center.y + outline.z * scale),
                              outlineRadius, IM_COL32(255, 220, 90, 120), 0,
                              1.5f);
            }
        }
        dl->AddCircleFilled(ImVec2(center.x + m_BrushCenter[0] * scale,
                                   center.y + m_BrushCenter[2] * scale),
                            4.0f, IM_COL32(255, 220, 90, 255));
        // Press-drag-release inside the viewport sculpts at the pointer:
        // press starts a stroke at the picked center, dragging appends
        // stroke points, release applies the whole stroke.
        ImGui::InvisibleButton("##SculptViewport", avail);
        if (ImGui::IsItemActivated()) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (BeginViewportStrokeAt(mouse.x - origin.x, mouse.y - origin.y,
                                      avail.x, avail.y))
                SetStatus(true, "Stroke started.", "");
            else
                SetStatus(false, "", "Stroke start failed.");
        } else if (ImGui::IsItemActive()) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            if (AppendViewportStrokePointAt(mouse.x - origin.x,
                                            mouse.y - origin.y, avail.x,
                                            avail.y))
                SetStatus(true, "Stroke point added.", "");
        }
        if (ImGui::IsItemDeactivated() && m_Stroke.active) {
            if (EndStroke())
                SetStatus(true, "Stroke applied.", "");
            else
                SetStatus(false, "", "Stroke failed.");
        }
    }

    void SculptPanel::DrawDiagnostics() {
        ImGui::BeginChild("##SculptDiagnostics", ImVec2(0, 0), true);
        if (!m_SelectedName.empty())
            ImGui::Text("Selected Mesh: %s", m_SelectedName.c_str());
        ImGui::Text("Vertices: %zu  Triangles: %zu",
                    m_Mesh.vertices.size(), m_Mesh.TriangleCount());
        Vec3 boundsMin{0, 0, 0};
        Vec3 boundsMax{0, 0, 0};
        RecomputeSculptBounds(m_Mesh, boundsMin, boundsMax);
        ImGui::Text("Bounds: (%.2f, %.2f, %.2f) - (%.2f, %.2f, %.2f)",
                    boundsMin.x, boundsMin.y, boundsMin.z, boundsMax.x,
                    boundsMax.y, boundsMax.z);
        const auto issues = DiagnoseSculptMesh(m_Mesh);
        if (issues.empty())
            ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1.0f),
                               "Mesh valid.");
        else {
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.0f),
                               "Issues: %zu", issues.size());
            for (const SculptIssue& issue : issues)
                ImGui::TextWrapped("%s: %s", issue.code.c_str(),
                                   issue.message.c_str());
        }
        ImGui::EndChild();
    }

    void SculptPanel::OnImGui() {
        if (!m_Visible) return;
        ImGui::SetNextWindowSize(ImVec2(1080.0f, 640.0f), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Sculpt", &m_Visible)) {
            ImGui::End();
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Text,
                              m_StatusOk ? ImVec4(0.55f, 0.85f, 0.55f, 1.0f)
                                         : ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
        ImGui::TextWrapped("%s", m_Status.c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
        DrawToolbar();
        ImGui::Separator();
        if (ImGui::BeginTable("##SculptWorkspace", 2,
                              ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Viewport", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Diagnostics",
                                    ImGuiTableColumnFlags_WidthFixed, 260.0f);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            DrawViewport();
            ImGui::TableSetColumnIndex(1);
            DrawDiagnostics();
            ImGui::EndTable();
        }
        ImGui::End();
    }

} // namespace Sculpt
} // namespace Engine
