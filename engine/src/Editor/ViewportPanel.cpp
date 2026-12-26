#include "Engine/Editor/ViewportPanel.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/EditorViewportDropTools.h"
#include "Engine/Editor/SelectionAlignment.h"
#include "Engine/Editor/EditorMeshCleanup.h"
#include "Engine/Editor/EditorMeshComponents.h"
#include "Engine/Editor/EditorMeshSeparation.h"
#include "Engine/Editor/EditorMeshAnalysis.h"
#include "Engine/Editor/EditorMeshJoin.h"
#include "Engine/Editor/EditorMeshProportional.h"
#include "Engine/Editor/EditorMeshSelectionTools.h"
#include "Engine/Editor/EditorMeshModifierSerialization.h"
#include "Engine/Editor/EditorMeshBoxSelect.h"
#include "Engine/Editor/EditorMeshCircleSelect.h"
#include "Engine/Editor/EditorMeshLassoSelect.h"
#include "Engine/Editor/EditorMeshOrigin.h"
#include "Engine/Editor/EditorMeshSort.h"
#include "Engine/Editor/EditorMeshSnap.h"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/TransformComponent.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/Log.h"
#include "Engine/Editor/EditorTools.h"
#include "Engine/Editor/UndoSystem.h"
#include "Engine/Editor/IconsFontAwesome6.h"

#include <ImGuizmo.h>
#include <glad/gl.h>
#include <imgui.h>
#include <imgui_internal.h>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>
#include <unordered_map>

namespace {
inline glm::vec3 ToGlm(const Engine::Vec3 &v) {
  return glm::vec3(v.x, v.y, v.z);
}
const char *ViewportToolName(Engine::ViewportTool tool) {
  switch (tool) {
  case Engine::ViewportTool::Select:
    return "Select";
  case Engine::ViewportTool::Hand:
    return "Hand";
  case Engine::ViewportTool::Translate:
    return "Translate";
  case Engine::ViewportTool::Rotate:
    return "Rotate";
  case Engine::ViewportTool::Scale:
    return "Scale";
  }
  return "Select";
}
bool ViewportToolFromName(const std::string &name, Engine::ViewportTool &out) {
  if (name == "Select") { out = Engine::ViewportTool::Select; return true; }
  if (name == "Hand") { out = Engine::ViewportTool::Hand; return true; }
  if (name == "Translate") { out = Engine::ViewportTool::Translate; return true; }
  if (name == "Rotate") { out = Engine::ViewportTool::Rotate; return true; }
  if (name == "Scale") { out = Engine::ViewportTool::Scale; return true; }
  return false;
}
} // namespace

namespace Engine {

namespace {
const char* ModifierLabel(MeshModifierType type) {
  switch (type) {
    case MeshModifierType::Subdivide: return "Subdivide";
    case MeshModifierType::WeldByDistance: return "Weld";
    case MeshModifierType::FlipFaces: return "Flip";
    case MeshModifierType::BoxProjectUvs: return "Box UV";
    case MeshModifierType::Mirror: return "Mirror";
    case MeshModifierType::Array: return "Array";
    case MeshModifierType::Bevel: return "Bevel";
    case MeshModifierType::Smooth: return "Smooth";
    case MeshModifierType::Inflate: return "Inflate";
    case MeshModifierType::FillHoles: return "Fill Holes";
    case MeshModifierType::Poke: return "Poke";
    case MeshModifierType::Solidify: return "Solidify";
    case MeshModifierType::Twist: return "Twist";
    case MeshModifierType::Taper: return "Taper";
    case MeshModifierType::RadialArray: return "Radial Array";
    case MeshModifierType::Bend: return "Bend";
    case MeshModifierType::Decimate: return "Decimate";
    case MeshModifierType::SubdivisionSurface: return "Subdiv Surface";
    case MeshModifierType::Cast: return "Cast";
    case MeshModifierType::Shear: return "Shear";
    case MeshModifierType::Displace: return "Displace";
    case MeshModifierType::Screw: return "Screw";
    case MeshModifierType::EdgeSplit: return "Edge Split";
    case MeshModifierType::ConvexHull: return "Convex Hull";
  }
  return "?";
}

std::vector<ViewportPanel::SubElementHit> EnumerateSubElements(
    const Mesh& mesh, SelectionMode mode) {
  std::vector<ViewportPanel::SubElementHit> hits;
  const uint32 faces = static_cast<uint32>(mesh.GetIndices().size() / 3);
  if (mode == SelectionMode::Vertex) {
    hits.reserve(mesh.GetVertexCount());
    for (uint32 v = 0; v < static_cast<uint32>(mesh.GetVertexCount()); ++v)
      hits.push_back({SelectionMode::Vertex, v, 0, 0.0f});
  } else if (mode == SelectionMode::Edge) {
    hits.reserve(faces * 3);
    for (uint32 f = 0; f < faces; ++f) {
      for (uint32 e = 0; e < 3; ++e)
        hits.push_back({SelectionMode::Edge, f * 3 + e, f, 0.0f});
    }
  } else if (mode == SelectionMode::Face) {
    hits.reserve(faces);
    for (uint32 f = 0; f < faces; ++f)
      hits.push_back({SelectionMode::Face, f, f, 0.0f});
  }
  return hits;
}
} // namespace

ViewportPanel::ViewportPanel(const std::string &name) {
  m_Config.Name = name;
  m_Camera = std::make_unique<EditorCamera>();
  m_Camera->SetFlySpeed(m_Config.CameraFlySpeed);
  // 设置非零初始尺寸，确保 Render3DScene 在 OnImGui 初始化 FBO 前不会崩溃
  m_RenderWidth = 1;
  m_RenderHeight = 1;
  m_Width = 1;
  m_Height = 1;
}
ViewportPanel::~ViewportPanel() { Cleanup(); }

void ViewportPanel::SetCameraFlySpeed(float speed) {
  if (!std::isfinite(speed) || speed <= 0.0f) return;
  m_Config.CameraFlySpeed = speed;
  if (m_Camera) m_Camera->SetFlySpeed(speed);
}

EditorCamera& ViewportPanel::GetCamera() { return *m_Camera; }
const EditorCamera& ViewportPanel::GetCamera() const { return *m_Camera; }

ViewportConfig ViewportPanel::CaptureConfig() const {
  ViewportConfig config = m_Config;
  if (m_Camera) {
    const float flySpeed = m_Camera->GetFlySpeed();
    if (std::isfinite(flySpeed) && flySpeed > 0.0f)
      config.CameraFlySpeed = flySpeed;
    config.Camera.FOV = m_Camera->GetFieldOfView();
    config.Camera.NearClip = m_Camera->GetNearPlane();
    config.Camera.FarClip = m_Camera->GetFarPlane();
    config.Camera.Type =
        m_Camera->GetProjectionType() == CameraProjectionType::Orthographic
            ? ProjectionType::Orthographic
            : ProjectionType::Perspective;
    const Vec3 pos = m_Camera->GetPosition();
    config.Camera.PositionX = pos.x;
    config.Camera.PositionY = pos.y;
    config.Camera.PositionZ = pos.z;
    config.Camera.Pitch = m_Camera->GetPitch();
    config.Camera.Yaw = m_Camera->GetYaw();
    config.Camera.Distance = m_Camera->GetDistance();
    config.Camera.Roll = m_Camera->GetRoll();
    config.Camera.OrthoSize = m_Camera->GetOrthographicSize();
  }
  config.CurrentMode =
      m_RenderContext ? m_RenderContext->GetViewMode() : m_Config.CurrentMode;
  config.GizmoMode = m_CurrentTool == ViewportTool::Rotate    ? 1
                     : m_CurrentTool == ViewportTool::Scale ? 2
                                                            : 0;
  config.ActiveTool = ViewportToolName(m_CurrentTool);
  config.Measurements = m_Measurement.GetCompleted();
  config.PivotMode = static_cast<int>(m_PivotMode);
  config.CursorPosition = m_CursorPosition;
  config.RotationSnapDegrees = m_RotationSnapDegrees;
  config.ProportionalEditingEnabled = m_ProportionalEditingEnabled;
  config.ProportionalConnectedOnly = m_ProportionalConnectedOnly;
  config.ProportionalRadius = m_ProportionalRadius;
  config.ProportionalFalloff = static_cast<int>(m_ProportionalFalloff);
  config.SelectionFilter = m_SelMask;
  config.MeasureEnabled = m_Measurement.IsEnabled();
  config.MeasureMode = static_cast<int>(m_Measurement.GetMode());
  return config;
}

bool ViewportPanel::ApplyConfig(const ViewportConfig& config) {
  const CameraConfig& cam = config.Camera;
  const auto finite = [](float v) { return std::isfinite(v); };
  const bool validProjection = cam.Type == ProjectionType::Perspective ||
                               cam.Type == ProjectionType::Orthographic;
  const bool validViewMode =
      static_cast<uint16_t>(config.CurrentMode) <
      static_cast<uint16_t>(ViewMode::COUNT);
  ViewportTool activeTool = ViewportTool::Translate;
  if (!config.ActiveTool.empty()) {
    if (!ViewportToolFromName(config.ActiveTool, activeTool))
      return false;
  } else {
    activeTool = config.GizmoMode == 1   ? ViewportTool::Rotate
                 : config.GizmoMode == 2 ? ViewportTool::Scale
                                         : ViewportTool::Translate;
  }
  if (!finite(cam.FOV) || cam.FOV < 1.0f || cam.FOV > 179.0f ||
      !finite(cam.NearClip) || cam.NearClip <= 0.0f ||
      !finite(cam.FarClip) || cam.FarClip <= cam.NearClip ||
      !finite(cam.PositionX) || !finite(cam.PositionY) ||
      !finite(cam.PositionZ) || !finite(cam.Pitch) ||
      !finite(cam.Yaw) || !finite(cam.Distance) || cam.Distance <= 0.0f ||
      !finite(cam.Roll) || !finite(cam.OrthoSize) ||
      cam.OrthoSize < 0.01f || cam.OrthoSize > 10000.0f ||
      !validProjection ||
      !finite(config.CameraFlySpeed) || config.CameraFlySpeed <= 0.0f ||
      config.GizmoMode < 0 || config.GizmoMode > 2 || !validViewMode ||
      !finite(config.SnapValue) || !finite(config.GridSize) ||
      !finite(config.GridCellSize) || config.PivotMode < 0 ||
      config.PivotMode > 4 || !finite(config.CursorPosition.x) ||
      !finite(config.CursorPosition.y) || !finite(config.CursorPosition.z) ||
      !finite(config.RotationSnapDegrees) ||
      config.RotationSnapDegrees < 1.0f ||
      config.RotationSnapDegrees > 180.0f ||
      !finite(config.ProportionalRadius) ||
      config.ProportionalRadius < kMinProportionalRadius ||
      config.ProportionalRadius > kMaxProportionalRadius ||
      config.ProportionalFalloff < 0 || config.ProportionalFalloff > 5 ||
      config.MeasureMode < 0 || config.MeasureMode > 1)
    return false;

  m_Config = config;
  m_Config.GizmoLocal = config.GizmoLocal;
  if (m_Camera) {
    // Reconstruct the focus from the persisted eye position + view direction
    // so the focus-driven EditorCamera reproduces the exact eye pose.
    const float yawRad = glm::radians(cam.Yaw);
    const float pitchRad = glm::radians(cam.Pitch);
    const Vec3 forward(std::cos(pitchRad) * std::cos(yawRad),
                       std::sin(pitchRad),
                       std::cos(pitchRad) * std::sin(yawRad));
    const Vec3 focus(cam.PositionX + forward.x * cam.Distance,
                     cam.PositionY + forward.y * cam.Distance,
                     cam.PositionZ + forward.z * cam.Distance);
    m_Camera->SetFieldOfView(cam.FOV);
    m_Camera->SetClipPlanes(cam.NearClip, cam.FarClip);
    m_Camera->SetProjectionType(
        cam.Type == ProjectionType::Orthographic
            ? CameraProjectionType::Orthographic
            : CameraProjectionType::Perspective);
    m_Camera->SetOrthographicSize(cam.OrthoSize);
    m_Camera->SetFocusPoint(focus);
    m_Camera->SetDistance(cam.Distance);
    m_Camera->SetPitch(cam.Pitch);
    m_Camera->SetYaw(cam.Yaw);
    m_Camera->SetRoll(cam.Roll);
    m_Camera->SetFlySpeed(config.CameraFlySpeed);
    m_Camera->OnUpdate(0.0f);
  }
  m_CurrentTool = activeTool;
  m_Config.ActiveTool = ViewportToolName(activeTool);
  m_PivotMode = static_cast<PivotMode>(config.PivotMode);
  m_CursorPosition = config.CursorPosition;
  SetRotationSnapDegrees(config.RotationSnapDegrees);
  m_ProportionalEditingEnabled = config.ProportionalEditingEnabled;
  m_ProportionalConnectedOnly = config.ProportionalConnectedOnly;
  SetProportionalRadius(config.ProportionalRadius);
  SetProportionalFalloff(
      static_cast<ProportionalFalloff>(config.ProportionalFalloff));
  if (m_RenderContext) m_RenderContext->SetViewMode(config.CurrentMode);
  m_SelMask = config.SelectionFilter;
  m_Measurement.SetMode(
      config.MeasureMode == 1 ? MeasurementMode::Angle
                              : MeasurementMode::Distance);
  m_Measurement.SetEnabled(config.MeasureEnabled);
  m_Measurement.SetCompleted(config.Measurements);
  m_Config.SelectionFilter = m_SelMask;
  m_Config.MeasureEnabled = m_Measurement.IsEnabled();
  m_Config.MeasureMode = static_cast<int>(m_Measurement.GetMode());
  m_Config.Measurements = m_Measurement.GetCompleted();
  return true;
}

bool ViewportPanel::DropAssetAtScreenPosition(const std::string& physicalPath,
                                              float localX, float localY,
                                              float viewportWidth,
                                              float viewportHeight) {
  if (!m_DropAssetCallback || !m_Camera) return false;
  const std::string path = ExtractViewportDropAssetPath(
      physicalPath.c_str(), static_cast<int>(physicalPath.size() + 1));
  if (path.empty()) return false;
  if (!std::isfinite(localX) || !std::isfinite(localY) ||
      !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight) ||
      viewportWidth <= 0.0f || viewportHeight <= 0.0f)
    return false;
  if (localX < 0.0f || localY < 0.0f ||
      localX > viewportWidth || localY > viewportHeight)
    return false;

  const float ndcX = localX / viewportWidth * 2.0f - 1.0f;
  const float ndcY = 1.0f - localY / viewportHeight * 2.0f;
  Vec3 rayOrigin, rayDirection;
  m_Camera->ScreenToRay(ndcX, ndcY, rayOrigin, rayDirection);
  const float fallbackDistance =
      (std::max)(1.0f, m_Camera->GetDistance());
  const EditorViewportDropResult drop = ComputeEditorViewportDropPosition(
      rayOrigin, rayDirection, 0.0f, fallbackDistance);
  if (!drop.valid) return false;

  const float position[3] = { drop.position.x, drop.position.y,
                              drop.position.z };
  m_DropAssetCallback(path, position);
  return true;
}

Mat4 ViewportPanel::ComputeSceneViewProjection(float aspect, Mat4* outView) const {
  Mat4 result;
  if (!m_Camera) {
    if (outView) outView->Identity();
    return result;
  }
  if (!std::isfinite(aspect) || aspect <= 0.0f)
    aspect = 1.0f;
  const float nearClip = m_Camera->GetNearPlane();
  const float farClip = m_Camera->GetFarPlane();
  glm::mat4 proj;
  if (m_Camera->GetProjectionType() == CameraProjectionType::Orthographic) {
    // 9.350: match EditorCamera's orthographic projection half-height and
    // persisted OrthoSize instead of deriving it from orbit distance.
    const float halfHeight = m_Camera->GetOrthographicSize();
    proj = glm::ortho(-halfHeight * aspect, halfHeight * aspect, -halfHeight,
                      halfHeight, nearClip, farClip);
  } else {
    proj = glm::perspective(glm::radians(m_Camera->GetFieldOfView()), aspect,
                            nearClip, farClip);
  }
  const glm::mat4 view =
      glm::lookAt(ToGlm(m_Camera->GetPosition()),
                  ToGlm(m_Camera->GetFocusPoint()),
                  ToGlm(m_Camera->GetUpVector()));
  const glm::mat4 viewProj = proj * view;
  std::memcpy(result.data, &viewProj[0][0], sizeof(float) * 16);
  if (outView)
    std::memcpy(outView->data, &view[0][0], sizeof(float) * 16);
  return result;
}

void ViewportPanel::SetTool(ViewportTool tool) {
  m_CurrentTool = tool;
  m_Config.GizmoMode = m_CurrentTool == ViewportTool::Rotate    ? 1
                       : m_CurrentTool == ViewportTool::Scale ? 2
                                                              : 0;
  m_Config.ActiveTool = ViewportToolName(m_CurrentTool);
}

void ViewportPanel::CycleGizmoTool() {
  switch (m_CurrentTool) {
  case ViewportTool::Select:
    m_CurrentTool = ViewportTool::Translate;
    break;
  case ViewportTool::Hand:
    m_CurrentTool = ViewportTool::Translate;
    break;
  case ViewportTool::Translate:
    m_CurrentTool = ViewportTool::Rotate;
    break;
  case ViewportTool::Rotate:
    m_CurrentTool = ViewportTool::Scale;
    break;
  case ViewportTool::Scale:
    m_CurrentTool = ViewportTool::Translate;
    break;
  }
}
bool ViewportPanel::TryGizmoModeFromAbi(int32_t mode, ViewportTool& outTool) {
  switch (mode) {
  case 0:
    outTool = ViewportTool::Select;
    return true;
  case 1:
    outTool = ViewportTool::Translate;
    return true;
  case 2:
    outTool = ViewportTool::Rotate;
    return true;
  case 3:
    outTool = ViewportTool::Scale;
    return true;
  default:
    return false;
  }
}

int32_t ViewportPanel::GizmoModeToAbi(ViewportTool tool) {
  switch (tool) {
  case ViewportTool::Select:
    return 0;
  case ViewportTool::Translate:
    return 1;
  case ViewportTool::Rotate:
    return 2;
  case ViewportTool::Scale:
    return 3;
  case ViewportTool::Hand:
    // ABI 协议里没有 Hand；映射到 Select 而不是静默当成 Translate。
    return 0;
  }
  return 0;
}

void ViewportPanel::SetSnapMode(SnapMode mode) {
  if (m_Camera)
    m_Camera->SetSnapMode(mode);
}
SnapMode ViewportPanel::GetSnapMode() const {
  return m_Camera ? m_Camera->GetSnapMode() : SnapMode::None;
}
void ViewportPanel::InitResources(IGraphicsFactory *f, const std::string &,
                                  const std::string &) {
  m_Factory = f;
  if (f && m_GL)
    m_Overlay.Init(f, m_GL);
}
void ViewportPanel::Cleanup() {
  // 这是供析构函数使用的彻底清理
  if (m_GL && m_FBO_ID) {
    m_GL->DeleteFramebuffers(1, &m_FBO_ID);
    m_GL->DeleteTextures(1, &m_ColorTexture);
    m_GL->DeleteTextures(1, &m_IdTexture);
    m_GL->DeleteRenderbuffers(1, &m_DepthBuffer);
    m_FBO_ID = 0;
  }
  m_Overlay.Shutdown();
  m_GL = nullptr;
}

// ═══════════════════════════════════════════════════════════════
// 1. 工业级 MRT 帧缓冲 (RAII, 双附件 RGBA8 + R32I)
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::InitMRTFramebuffer() {
  if (!m_GL || m_Width == 0 || m_Height == 0)
    return;

  // [!] 核心修复：仅仅销毁现有的 FBO 资源，绝对不能调用 Cleanup()！
  if (m_FBO_ID) {
    m_GL->DeleteFramebuffers(1, &m_FBO_ID);
    m_GL->DeleteTextures(1, &m_ColorTexture);
    m_GL->DeleteTextures(1, &m_IdTexture);
    m_GL->DeleteRenderbuffers(1, &m_DepthBuffer);
    m_FBO_ID = 0;
  }

  m_GL->GenFramebuffers(1, &m_FBO_ID);
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_FBO_ID);

  // Attachment 0: 颜色缓冲 RGBA8
  m_GL->GenTextures(1, &m_ColorTexture);
  m_GL->BindTexture(GL_TEXTURE_2D, m_ColorTexture);
  m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_Width, m_Height, 0, GL_RGBA,
                   GL_UNSIGNED_BYTE, nullptr);
  m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, m_ColorTexture, 0);

  // Attachment 1: 实体 ID 缓冲 R32I (解决鼠标拾取)
  m_GL->GenTextures(1, &m_IdTexture);
  m_GL->BindTexture(GL_TEXTURE_2D, m_IdTexture);
  m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_R32I, m_Width, m_Height, 0,
                   GL_RED_INTEGER, GL_INT, nullptr);
  m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                      GL_NEAREST); // 必须是 NEAREST
  m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1,
                             GL_TEXTURE_2D, m_IdTexture, 0);

  // 深度缓冲
  m_GL->GenRenderbuffers(1, &m_DepthBuffer);
  m_GL->BindRenderbuffer(GL_RENDERBUFFER, m_DepthBuffer);
  m_GL->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, m_Width,
                            m_Height);
  m_GL->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                GL_RENDERBUFFER, m_DepthBuffer);

  // 声明多目标渲染
  GLenum buffers[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
  m_GL->DrawBuffers(2, buffers);

  if (m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
    ENGINE_LOG_ERROR("Viewport", "MRT Framebuffer incomplete!");
  }
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
}

// ═══════════════════════════════════════════════════════════════
// 2. OnUpdate — 仅负责相机平滑更新 + 渲染（输入处理移至 OnImGui）
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::OnUpdate(float32 dt, bool) {
  // 9.346/9.351: keep persisted config mirrors aligned with live state so a
  // host reading ViewportConfig sees completed annotations and active tool.
  m_Config.Measurements = m_Measurement.GetCompleted();
  m_Config.GizmoMode = m_CurrentTool == ViewportTool::Rotate    ? 1
                       : m_CurrentTool == ViewportTool::Scale ? 2
                                                              : 0;
  m_Config.ActiveTool = ViewportToolName(m_CurrentTool);
  m_Config.PivotMode = static_cast<int>(m_PivotMode);
  m_Config.CursorPosition = m_CursorPosition;
  m_Config.RotationSnapDegrees = m_RotationSnapDegrees;
  m_Config.ProportionalEditingEnabled = m_ProportionalEditingEnabled;
  m_Config.ProportionalConnectedOnly = m_ProportionalConnectedOnly;
  m_Config.ProportionalRadius = m_ProportionalRadius;
  m_Config.ProportionalFalloff = static_cast<int>(m_ProportionalFalloff);
  m_Config.SelectionFilter = m_SelMask;
  m_Config.MeasureEnabled = m_Measurement.IsEnabled();
  m_Config.MeasureMode = static_cast<int>(m_Measurement.GetMode());
  if (!m_Camera)
    return;

  // Persisted fly speed mirrors the live camera (ABI/panel edits).
  if (std::isfinite(m_Camera->GetFlySpeed()) && m_Camera->GetFlySpeed() > 0.0f)
    m_Config.CameraFlySpeed = m_Camera->GetFlySpeed();

  // 仅执行平滑运动的更新（惯性等）
  m_Camera->OnUpdate(dt);

  // 实时渲染（仅在窗口尺寸有效时执行，防止 FBO/GL 未初始化时的崩溃）
  if (m_Width > 0 && m_Height > 0 && m_GL && m_Factory)
    Render3DScene();
}

// ═══════════════════════════════════════════════════════════════
// 3. 渲染闭环 (使用 m_RenderWidth/Height 匹配 FBO 物理尺寸)
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::Render3DScene() {
  if (!m_GL || !m_GL->GenFramebuffers) return;

  // The context is authoritative for the view mode (other UI such as
  // ViewModePanel sets it directly): mirror it into the persisted config
  // so the stored value never lies about what was rendered (9.315).
  if (m_RenderContext) m_Config.CurrentMode = m_RenderContext->GetViewMode();

  // ── 处理 FBO 重建（立即执行，无延迟） ──
  if (m_NeedsFBOUpdate || !m_FBO_ID) {
    InitMRTFramebuffer();
    m_NeedsFBOUpdate = false;
  }

  // ── 绑定 FBO ──
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_FBO_ID);

  // 【关键】：Viewport 必须等于 FBO 的物理大小（m_RenderWidth/Height）
  GLsizei fbW = (GLsizei)(m_RenderWidth > 0 ? m_RenderWidth : m_Width);
  GLsizei fbH = (GLsizei)(m_RenderHeight > 0 ? m_RenderHeight : m_Height);
  if (fbW == 0 || fbH == 0) { m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0); return; }

  m_GL->Viewport(0, 0, fbW, fbH);
  m_GL->ClearColor(0.12f, 0.12f, 0.15f, 1.0f);
  m_GL->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  int clearId = -1;
  m_GL->ClearBufferiv(GL_COLOR, 1, &clearId);
  m_GL->Enable(GL_DEPTH_TEST);

  // ── 渲染场景 ──
  if (m_Camera && m_SceneRenderCallback) {
    const float aspect = static_cast<float>(fbW) / static_cast<float>(fbH);
    Mat4 viewMatrix;
    const Mat4 viewProj = ComputeSceneViewProjection(aspect, &viewMatrix);

    Vec3 cp = m_Camera->GetPosition();
    m_SceneRenderCallback(viewProj.data, &cp.x, false);

    if (m_Config.ShowGrid && m_Overlay.IsInitialized()) {
      m_GL->Enable(GL_BLEND);
      m_GL->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      m_Overlay.DrawGrid(m_GL, viewProj.data, &cp.x, m_Config);
      m_GL->Disable(GL_BLEND);
    }
    // Corner world-axis indicator (mainstream viewport convention);
    // gated by the persisted ShowGridAxis toggle (9.316).
    if (m_Config.ShowGridAxis && m_Overlay.IsInitialized()) {
      m_Overlay.DrawAxisIndicator(m_GL, viewMatrix.data, m_Config);
    }

    if (m_DebugRenderCallback) {
      m_DebugRenderCallback(viewProj.data, &cp.x);
    }
  }

  // ── 解绑 FBO ──
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);

  // ── Phase 7: FBO readback for Avalonia ──
  if (m_ReadbackEnabled && m_FBO_ID && fbW > 0 && fbH > 0) {
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_FBO_ID);
    m_GL->ReadBuffer(GL_COLOR_ATTACHMENT0);
    std::vector<uint8> pixels(fbW * fbH * 4);
    m_GL->ReadPixels(0, 0, fbW, fbH, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    m_GL->ReadBuffer(GL_COLOR_ATTACHMENT0);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
    {
      std::lock_guard<std::mutex> lock(m_ReadbackMutex);
      m_ReadbackPixels = std::move(pixels);
      m_ReadbackWidth = fbW;
      m_ReadbackHeight = fbH;
    }
  }

  // 【RenderDoc 兼容】：恢复主屏幕视口，否则 RenderDoc 和 ImGui 渲染会异常
  ImGuiIO& io = ImGui::GetIO();
  if (io.DisplaySize.x > 0 && io.DisplaySize.y > 0)
    m_GL->Viewport(0, 0, (GLsizei)io.DisplaySize.x, (GLsizei)io.DisplaySize.y);
}

int32 ViewportPanel::CopyReadbackPixels(uint8* dst, int32 dstSize) const {
  std::lock_guard<std::mutex> lock(m_ReadbackMutex);
  int32 needed = m_ReadbackWidth * m_ReadbackHeight * 4;
  if (!dst || dstSize < needed) return needed;
  if (!m_ReadbackPixels.empty()) {
    std::memcpy(dst, m_ReadbackPixels.data(), needed);
  }
  return needed;
}

// ═══════════════════════════════════════════════════════════════
// 4. ImGui 事件截获（工业级重构：先图后按钮，视角控制内置于 ImGui）
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::OnImGui() {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  std::string windowName = m_Config.Name;
  bool visible = true;
  ImGui::Begin(windowName.c_str(), &visible,
               ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse);

  // 1. 更新基础边界
  ImVec2 vMin = ImGui::GetWindowContentRegionMin();
  ImVec2 off = ImGui::GetWindowPos();
  m_ViewportBounds[0] = {vMin.x + off.x, vMin.y + off.y};
  m_ViewportBounds[1] = {
      m_ViewportBounds[0].x + ImGui::GetContentRegionAvail().x,
      m_ViewportBounds[0].y + ImGui::GetContentRegionAvail().y};

  ImVec2 viewportSize = ImGui::GetContentRegionAvail();

  // 2. DPI: presentation framebuffer follows the window content scale
  // (glfwGetWindowContentScale). A scale change forces the resize branch below.
  if (GLFWwindow* window = glfwGetCurrentContext()) {
    float sx = 1.0f, sy = 1.0f;
    glfwGetWindowContentScale(window, &sx, &sy);
    const float scale = sx > 0.0f ? sx : 1.0f;
    if (std::fabs(scale - m_ResolutionScale) > 0.001f) {
      m_ResolutionScale = scale;
      m_DisplayWidth = 0;
    }
  }

  // 3. 检查尺寸变化
  uint32 newDispW = (uint32)viewportSize.x;
  uint32 newDispH = (uint32)viewportSize.y;
  if (newDispW > 0 && newDispH > 0 &&
      (m_DisplayWidth != newDispW || m_DisplayHeight != newDispH ||
       m_Width == 0 || m_Height == 0)) {
    m_DisplayWidth = newDispW;
    m_DisplayHeight = newDispH;
    m_RenderWidth = (uint32)(m_DisplayWidth * m_ResolutionScale);
    m_RenderHeight = (uint32)(m_DisplayHeight * m_ResolutionScale);
    if (m_RenderWidth < 1) m_RenderWidth = 1;
    if (m_RenderHeight < 1) m_RenderHeight = 1;
    // 同步 m_Width/m_Height 供 OnUpdate 中的 Render3DScene 使用
    //（OnUpdate 执行在 OnImGui 之前，需要用上一次的值）
    m_Width = m_RenderWidth;
    m_Height = m_RenderHeight;
    m_NeedsFBOUpdate = true;
    if (m_Camera)
      m_Camera->SetViewportSize((float)m_RenderWidth, (float)m_RenderHeight);
    if (m_ResizeCallback)
      m_ResizeCallback(static_cast<int32>(m_RenderWidth),
                       static_cast<int32>(m_RenderHeight));
  }

  // 3. 先绘制 3D 纹理底图
  if (m_ColorTexture) {
    ImGui::SetCursorScreenPos(m_ViewportBounds[0]);
    ImGui::Image((ImTextureID)(uint64)m_ColorTexture,
                 ImVec2((float)m_DisplayWidth, (float)m_DisplayHeight),
                 ImVec2(0, 1), ImVec2(1, 0));
  }

  // 3b. 可选图层叠加（如 SceneViewerPanel 的包围盒/标签），绘制在场景图之上。
  if (m_LayerDrawCallback && m_Camera) {
    const ImVec2 savedCursor = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(m_ViewportBounds[0]);
    m_LayerDrawCallback(m_Camera.get(), ImGui::GetIO().DeltaTime);
    ImGui::SetCursorScreenPos(savedCursor);
  }

  // 4. 【交互层】：InvisibleButton 覆盖渲染区
  ImGui::SetCursorScreenPos(m_ViewportBounds[0]);
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton(
      "##VPInputLayer", ImVec2((float)m_DisplayWidth, (float)m_DisplayHeight),
      ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
          ImGuiButtonFlags_MouseButtonMiddle);

  // 5. 【状态捕获】：立即读取按钮状态
  m_Hovered = ImGui::IsItemHovered();
  m_Focused = ImGui::IsWindowFocused();

  // ── 资源拖放目标：从资产浏览器拖入视口 ──
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload* payload =
            ImGui::AcceptDragDropPayload("CONTENT_BROWSER_ITEM")) {
      const std::string assetPath = ExtractViewportDropAssetPath(
          static_cast<const char*>(payload->Data), payload->DataSize);
      if (!assetPath.empty() && m_DisplayWidth > 0 && m_DisplayHeight > 0) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        DropAssetAtScreenPosition(
            assetPath, mouse.x - m_ViewportBounds[0].x,
            mouse.y - m_ViewportBounds[0].y,
            static_cast<float>(m_DisplayWidth),
            static_cast<float>(m_DisplayHeight));
      }
    }
    ImGui::EndDragDropTarget();
  }
  if (m_DisplayWidth > 0 && m_DisplayHeight > 0) {
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float localX = mouse.x - m_ViewportBounds[0].x;
    const float localY = mouse.y - m_ViewportBounds[0].y;
    if (localX >= 0.0f && localY >= 0.0f &&
        localX <= static_cast<float>(m_DisplayWidth) &&
        localY <= static_cast<float>(m_DisplayHeight)) {
      m_LastViewportMouseNdc = Vec2(
          localX / static_cast<float>(m_DisplayWidth) * 2.0f - 1.0f,
          1.0f - localY / static_cast<float>(m_DisplayHeight) * 2.0f);
    }
  }

  // ── 视角控制：极简逻辑，委托 EditorCamera 处理一切 ──
  if (m_Camera) {
    bool rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
    bool middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    bool isInteracting = rightDown || middleDown;
    bool canControl = (m_Hovered || m_Focused || isInteracting) &&
                      !ImGuizmo::IsOver() && !ImGuizmo::IsUsing();
    m_Camera->SetActive(canControl);
    if (canControl) {
      m_Camera->ProcessInput(ImGui::GetIO().DeltaTime);
    }
  }

  // ── 右键菜单：BeginPopupContextItem 绑定到 InvisibleButton ──
  if (ImGui::BeginPopupContextItem("##VPCtxMenu", ImGuiPopupFlags_MouseButtonRight)) {
    HandleViewportContextMenu();
    ImGui::EndPopup();
  }

  // ── 左键拾取 / 框选 ──
  // A press starts a potential marquee; on release a drag (>4 px) in the
  // Select tool performs a rectangle pick, otherwise it is a click pick.
  if (m_Hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
      !ImGuizmo::IsOver()) {
    m_LeftPressInViewport = true;
    m_LeftPressPos = ImGui::GetIO().MousePos;
    const bool lassoModifiers =
        m_SelectionMode != SelectionMode::Object &&
        ImGui::GetIO().KeyAlt && ImGui::GetIO().KeyShift;
    if (lassoModifiers) {
      const float scaleX =
          m_DisplayWidth > 0
              ? static_cast<float>(m_Width) / static_cast<float>(m_DisplayWidth)
              : 1.0f;
      const float scaleY = m_DisplayHeight > 0
                               ? static_cast<float>(m_Height) /
                                     static_cast<float>(m_DisplayHeight)
                               : 1.0f;
      m_LassoDragging = true;
      m_LassoPoints.clear();
      m_LassoPoints.push_back(Vec2(
          (m_LeftPressPos.x - m_ViewportBounds[0].x) * scaleX,
          (m_LeftPressPos.y - m_ViewportBounds[0].y) * scaleY));
    }
  }
  if (m_LeftPressInViewport && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    if (m_LassoDragging) {
      m_LassoDragging = false;
      const bool additive = ImGui::GetIO().KeyCtrl;
      bool handledLasso = false;
      if (m_Hovered && m_LassoPoints.size() >= 3u &&
          m_SelectedObject.lock() && m_Camera) {
        const float scaleX =
            m_DisplayWidth > 0
                ? static_cast<float>(m_Width) /
                      static_cast<float>(m_DisplayWidth)
                : 1.0f;
        const float scaleY = m_DisplayHeight > 0
                                 ? static_cast<float>(m_Height) /
                                       static_cast<float>(m_DisplayHeight)
                                 : 1.0f;
        const float maxX = static_cast<float>(m_Width);
        const float maxY = static_cast<float>(m_Height);
        for (Vec2& point : m_LassoPoints) {
          point.x = (std::max)(0.0f, (std::min)(maxX, point.x));
          point.y = (std::max)(0.0f, (std::min)(maxY, point.y));
        }
        const Mat4 viewProjection = *reinterpret_cast<const Mat4*>(
            m_Camera->GetViewProjectionMatrixPtr());
        handledLasso = SelectMeshSubElementsInScreenLasso(
            viewProjection, static_cast<float>(m_Width),
            static_cast<float>(m_Height), m_LassoPoints, additive, false);
      }
      if (!handledLasso && !additive) ClearSelectedSubElement();
      m_LassoPoints.clear();
      m_LeftPressInViewport = false;
    } else {
    const ImVec2 release = ImGui::GetIO().MousePos;
    const float dx = release.x - m_LeftPressPos.x;
    const float dy = release.y - m_LeftPressPos.y;
    const bool isDrag = (dx * dx + dy * dy) > 16.0f; // 4 px threshold
    if (m_Measurement.IsEnabled()) {
      if (m_Hovered)
        HandleMeasurePicking((int)(release.x - m_ViewportBounds[0].x),
                             (int)(release.y - m_ViewportBounds[0].y));
    } else if (m_Hovered && m_CurrentTool == ViewportTool::Select &&
               isDrag) {
      bool handledSubElementSelect = false;
      const bool additive =
          ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
      if (m_SelectionMode != SelectionMode::Object &&
          m_SelectedObject.lock() && m_Camera) {
        const float scaleX =
            m_DisplayWidth > 0
                ? static_cast<float>(m_Width) /
                      static_cast<float>(m_DisplayWidth)
                : 1.0f;
        const float scaleY =
            m_DisplayHeight > 0
                ? static_cast<float>(m_Height) /
                      static_cast<float>(m_DisplayHeight)
                : 1.0f;
        const float x0 =
            (m_LeftPressPos.x - m_ViewportBounds[0].x) * scaleX;
        const float y0 =
            (m_LeftPressPos.y - m_ViewportBounds[0].y) * scaleY;
        const float x1 = (release.x - m_ViewportBounds[0].x) * scaleX;
        const float y1 = (release.y - m_ViewportBounds[0].y) * scaleY;
        const float minX = (std::max)(0.0f, (std::min)(x0, x1));
        const float minY = (std::max)(0.0f, (std::min)(y0, y1));
        const float maxX =
            (std::min)(static_cast<float>(m_Width), (std::max)(x0, x1));
        const float maxY =
            (std::min)(static_cast<float>(m_Height), (std::max)(y0, y1));
        const Mat4 viewProjection = *reinterpret_cast<const Mat4*>(
            m_Camera->GetViewProjectionMatrixPtr());
        if (ImGui::GetIO().KeyAlt) {
          const float radius =
              std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
          handledSubElementSelect = SelectMeshSubElementsInScreenCircle(
              viewProjection, static_cast<float>(m_Width),
              static_cast<float>(m_Height), x0, y0, radius, additive, false);
        } else {
          handledSubElementSelect = SelectMeshSubElementsInScreenRect(
              viewProjection, static_cast<float>(m_Width),
              static_cast<float>(m_Height), minX, minY, maxX, maxY, additive,
              false);
        }
        if (!handledSubElementSelect && !additive)
          ClearSelectedSubElement();
      }
      if (!handledSubElementSelect && m_MultiPickCallback &&
          m_SelectionMode == SelectionMode::Object)
        HandleRectPicking(m_LeftPressPos, release);
    } else if (m_Hovered && !ImGuizmo::IsOver()) {
      HandleMousePicking((int)(release.x - m_ViewportBounds[0].x),
                         (int)(release.y - m_ViewportBounds[0].y));
    }
    m_LeftPressInViewport = false;
    }
  }

  // 6. 选择工具：抗锯齿框选矩形 + 实时尺寸气泡
  if (m_LassoDragging && m_Hovered &&
      ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
    const float scaleX =
        m_DisplayWidth > 0
            ? static_cast<float>(m_Width) / static_cast<float>(m_DisplayWidth)
            : 1.0f;
    const float scaleY = m_DisplayHeight > 0
                             ? static_cast<float>(m_Height) /
                                   static_cast<float>(m_DisplayHeight)
                             : 1.0f;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const Vec2 sample((mouse.x - m_ViewportBounds[0].x) * scaleX,
                      (mouse.y - m_ViewportBounds[0].y) * scaleY);
    const bool duplicate =
        !m_LassoPoints.empty() &&
        std::fabs(m_LassoPoints.back().x - sample.x) < 0.5f &&
        std::fabs(m_LassoPoints.back().y - sample.y) < 0.5f;
    if (!duplicate) m_LassoPoints.push_back(sample);
    if (m_LassoPoints.size() >= 2u) {
      const float invScaleX = scaleX > 0.0f ? 1.0f / scaleX : 1.0f;
      const float invScaleY = scaleY > 0.0f ? 1.0f / scaleY : 1.0f;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      for (size_t i = 0; i + 1 < m_LassoPoints.size(); ++i) {
        const ImVec2 p1(m_ViewportBounds[0].x +
                            m_LassoPoints[i].x * invScaleX,
                        m_ViewportBounds[0].y +
                            m_LassoPoints[i].y * invScaleY);
        const ImVec2 p2(m_ViewportBounds[0].x +
                            m_LassoPoints[i + 1].x * invScaleX,
                        m_ViewportBounds[0].y +
                            m_LassoPoints[i + 1].y * invScaleY);
        dl->AddLine(p1, p2, IM_COL32(120, 180, 255, 235), 1.5f);
      }
      char bubble[64];
      std::snprintf(bubble, sizeof(bubble), "%zu pts", m_LassoPoints.size());
      const ImVec2 text = ImGui::CalcTextSize(bubble);
      const ImVec2 bp(mouse.x + 14.0f, mouse.y + 14.0f);
      dl->AddRectFilled(ImVec2(bp.x - 6.0f, bp.y - 4.0f),
                        ImVec2(bp.x + text.x + 6.0f, bp.y + text.y + 4.0f),
                        IM_COL32(18, 20, 26, 220), 4.0f);
      dl->AddText(bp, IM_COL32(232, 237, 247, 255), bubble);
    }
  } else if (m_CurrentTool == ViewportTool::Select && m_Hovered &&
      !m_Measurement.IsEnabled() &&
      ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && !ImGuizmo::IsOver()) {
    const ImVec2 a = ImGui::GetIO().MouseClickedPos[0];
    const ImVec2 b = ImGui::GetIO().MousePos;
    const bool circleDrag =
        m_SelectionMode != SelectionMode::Object && ImGui::GetIO().KeyAlt;
    if (circleDrag) {
      const float dx = b.x - a.x;
      const float dy = b.y - a.y;
      const float radius = std::sqrt(dx * dx + dy * dy);
      if (radius > 1.0f) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddCircleFilled(a, radius, IM_COL32(90, 160, 240, 36), 48);
        dl->AddCircle(a, radius, IM_COL32(120, 180, 255, 235), 48, 1.5f);
        char bubble[64];
        std::snprintf(bubble, sizeof(bubble), "R %.0f px", radius);
        const ImVec2 text = ImGui::CalcTextSize(bubble);
        const ImVec2 bp(b.x + 14.0f, b.y + 14.0f);
        dl->AddRectFilled(ImVec2(bp.x - 6.0f, bp.y - 4.0f),
                          ImVec2(bp.x + text.x + 6.0f, bp.y + text.y + 4.0f),
                          IM_COL32(18, 20, 26, 220), 4.0f);
        dl->AddText(bp, IM_COL32(232, 237, 247, 255), bubble);
      }
    } else {
      const ImVec2 lo(std::max(m_ViewportBounds[0].x, std::min(a.x, b.x)),
                      std::max(m_ViewportBounds[0].y, std::min(a.y, b.y)));
      const ImVec2 hi(std::min(m_ViewportBounds[1].x, std::max(a.x, b.x)),
                      std::min(m_ViewportBounds[1].y, std::max(a.y, b.y)));
      if (hi.x - lo.x > 1.0f && hi.y - lo.y > 1.0f) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(lo, hi, IM_COL32(90, 160, 240, 36), 3.0f);
        dl->AddRect(lo, hi, IM_COL32(120, 180, 255, 235), 3.0f, 0, 1.5f);

        char bubble[64];
        std::snprintf(bubble, sizeof(bubble), "%.0f x %.0f px",
                      hi.x - lo.x, hi.y - lo.y);
        const ImVec2 text = ImGui::CalcTextSize(bubble);
        const ImVec2 bp(b.x + 14.0f, b.y + 14.0f);
        dl->AddRectFilled(ImVec2(bp.x - 6.0f, bp.y - 4.0f),
                          ImVec2(bp.x + text.x + 6.0f, bp.y + text.y + 4.0f),
                          IM_COL32(18, 20, 26, 220), 4.0f);
        dl->AddText(bp, IM_COL32(232, 237, 247, 255), bubble);
      }
    }
  }

  // 7. 绘制覆盖层
  DrawGizmos();
  DrawOverlay();
  DrawViewportStats();

  // 7. 键盘快捷键（右键飞行模式下跳过 WASD/QE 工具切换，避免与相机移动冲突）
  if (m_Focused) {
    bool isFlying = ImGui::IsMouseDown(ImGuiMouseButton_Right);
    if (ImGui::IsKeyPressed(ImGuiKey_F))
      FocusOnSelected();
    if (ImGui::IsKeyPressed(ImGuiKey_Home))
      FrameAll();
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) &&
        !m_SelectedObject.expired()) {
      if (m_SelectionMode != SelectionMode::Object &&
          CanEditSelectedMeshElement())
        DeleteSelectedMeshElements();
      else if (m_SceneDeleteCallback)
        m_SceneDeleteCallback();
    }
    if (!isFlying) {
      if (ImGui::IsKeyPressed(ImGuiKey_Q))
        m_CurrentTool = ViewportTool::Select;
      if (ImGui::IsKeyPressed(ImGuiKey_W))
        m_CurrentTool = ViewportTool::Translate;
      if (ImGui::IsKeyPressed(ImGuiKey_E))
        m_CurrentTool = ViewportTool::Rotate;
      if (ImGui::IsKeyPressed(ImGuiKey_R))
        m_CurrentTool = ViewportTool::Scale;
      // H: Hand/pan tool (the toolbar tooltip already advertises it).
      if (ImGui::IsKeyPressed(ImGuiKey_H))
        m_CurrentTool = ViewportTool::Hand;
      // X: World/Local gizmo space (Unity convention).
      if (ImGui::IsKeyPressed(ImGuiKey_X))
        ToggleGizmoSpace();
      // O: object-mode proportional editing toggle (Blender convention).
      if (ImGui::IsKeyPressed(ImGuiKey_O))
        ToggleProportionalEditing();
      // M: measure/ruler toggle (managed editor parity, 9.335).
      if (ImGui::IsKeyPressed(ImGuiKey_M))
        m_Measurement.ToggleEnabled();
      if (ImGui::IsKeyPressed(ImGuiKey_Backspace) &&
          m_Measurement.IsEnabled() && m_Measurement.HasAnnotations())
        m_Measurement.RemoveLast();
    }
    // Numpad view presets (Blender/Unity/Maya convention):
    // 1 front, 3 right, 7 top; Ctrl inverts to back/left/bottom;
    // 5 toggles orthographic/perspective.
    if (m_Camera) {
      const bool ctrl = ImGui::GetIO().KeyCtrl;
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad1))
        m_Camera->SetStandardView(ctrl ? StandardView::Back : StandardView::Front);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad3))
        m_Camera->SetStandardView(ctrl ? StandardView::Left : StandardView::Right);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad7))
        m_Camera->SetStandardView(ctrl ? StandardView::Bottom : StandardView::Top);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad5)) {
        m_Camera->SetProjectionType(
            m_Camera->GetProjectionType() == CameraProjectionType::Perspective
                ? CameraProjectionType::Orthographic
                : CameraProjectionType::Perspective);
      }
      // Mainstream numpad navigation: 4/6 orbit yaw, 8/2 orbit pitch,
      // 0 frame all, decimal frame selected.
      const float orbitStep = 15.0f * (ctrl ? -1.0f : 1.0f);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad4))
        m_Camera->OrbitBy(-orbitStep, 0.0f);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad6))
        m_Camera->OrbitBy(orbitStep, 0.0f);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad8))
        m_Camera->OrbitBy(0.0f, orbitStep);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad2))
        m_Camera->OrbitBy(0.0f, -orbitStep);
      if (ImGui::IsKeyPressed(ImGuiKey_Keypad0))
        FrameAll();
      if (ImGui::IsKeyPressed(ImGuiKey_KeypadDecimal))
        FocusOnSelected();
    }
    // Ctrl+A select all / Alt+A deselect all (mainstream selection keys).
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A) &&
        m_SceneSelectAllCallback)
      m_SceneSelectAllCallback();
    if (ImGui::GetIO().KeyAlt && ImGui::IsKeyPressed(ImGuiKey_A) &&
        m_SceneSelectNoneCallback)
      m_SceneSelectNoneCallback();
    // Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y: global undo/redo (9.333).
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
      auto& stack = UndoManager::Get().GetGlobalStack();
      if (ImGui::GetIO().KeyShift) stack.Redo(); else stack.Undo();
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y))
      UndoManager::Get().GetGlobalStack().Redo();
    // Ctrl+C / Ctrl+V: entity clipboard snapshot copy/paste (9.332).
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C) &&
        m_SceneCopyCallback && !m_SelectedObject.expired())
      m_SceneCopyCallback();
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V) &&
        m_ScenePasteCallback &&
        (!m_ScenePasteAvailableCallback || m_ScenePasteAvailableCallback()))
      m_ScenePasteCallback();
    // Ctrl+D: duplicate the selection (mainstream editor convention).
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) &&
        m_SceneDuplicateCallback && !m_SelectedObject.expired())
      m_SceneDuplicateCallback();
    // Ctrl+I: local view (isolate selection) toggle.
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_I) &&
        m_SceneIsolateCallback)
      m_SceneIsolateCallback();
    // H / Alt+H: hide the selection / show everything (mainstream editors).
    if (ImGui::IsKeyPressed(ImGuiKey_H)) {
      if (ImGui::GetIO().KeyAlt) {
        if (m_SceneUnhideCallback) m_SceneUnhideCallback();
      } else if (m_SceneHideCallback) {
        m_SceneHideCallback();
      }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_G))
      m_Config.ShowGrid = !m_Config.ShowGrid;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab))
      CycleGizmoTool();
    // 1/2/3/4: vertex/edge/face/object mode (mainstream editor convention).
    for (int digit = 1; digit <= 4; ++digit) {
      const ImGuiKey key = digit == 1 ? ImGuiKey_1
                           : digit == 2 ? ImGuiKey_2
                           : digit == 3 ? ImGuiKey_3
                                        : ImGuiKey_4;
      if (ImGui::IsKeyPressed(key)) ApplySelectionModeShortcut(digit);
    }
    if (m_Camera)
      HandleCameraBookmarkShortcuts(*m_Camera);
  }

  ImGui::End();
  ImGui::PopStyleVar();
}

bool ViewportPanel::TryComputeFocusSphere(GameObject& object,
                                          Vec3& outCenter, float32& outRadius) {
  auto* meshComp = object.GetComponent<MeshComponent>();
  if (!meshComp || !meshComp->HasMesh())
    return false;
  const auto& vertices = meshComp->GetMesh()->GetVertices();
  if (vertices.empty())
    return false;
  const Mat4& world = object.GetTransform().GetWorldMatrix();
  const auto toWorld = [&world](const Vec3& p) {
    return Vec3(world.data[0] * p.x + world.data[4] * p.y + world.data[8] * p.z + world.data[12],
                world.data[1] * p.x + world.data[5] * p.y + world.data[9] * p.z + world.data[13],
                world.data[2] * p.x + world.data[6] * p.y + world.data[10] * p.z + world.data[14]);
  };
  Vec3 min = toWorld(vertices[0].position);
  Vec3 max = min;
  for (const auto& vertex : vertices) {
    const Vec3 p = toWorld(vertex.position);
    min = Vec3((std::min)(min.x, p.x), (std::min)(min.y, p.y), (std::min)(min.z, p.z));
    max = Vec3((std::max)(max.x, p.x), (std::max)(max.y, p.y), (std::max)(max.z, p.z));
  }
  outCenter = Vec3((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f,
                   (min.z + max.z) * 0.5f);
  const Vec3 extent(max.x - min.x, max.y - min.y, max.z - min.z);
  // Half the box diagonal keeps the whole object inside the frustum.
  outRadius = 0.5f * std::sqrt(extent.x * extent.x + extent.y * extent.y +
                              extent.z * extent.z);
  return true;
}

namespace {

struct ProjectedPoint {
  float x = 0.0f;      // top-left pixel coordinates
  float y = 0.0f;
  float w = 0.0f;      // clip w (depth ordering; <=0 is behind the camera)
  bool valid = false;
};

ProjectedPoint ProjectToScreen(const Mat4& vp, const Vec3& world,
                               float32 width, float32 height) {
  const float* m = vp.data;
  const float cx = m[0] * world.x + m[4] * world.y + m[8] * world.z + m[12];
  const float cy = m[1] * world.x + m[5] * world.y + m[9] * world.z + m[13];
  const float cz = m[2] * world.x + m[6] * world.y + m[10] * world.z + m[14];
  const float cw = m[3] * world.x + m[7] * world.y + m[11] * world.z + m[15];
  ProjectedPoint p;
  if (!(cw > 1e-6f)) return p; // behind the camera or on the eye plane
  p.x = (cx / cw * 0.5f + 0.5f) * width;
  p.y = (1.0f - (cy / cw * 0.5f + 0.5f)) * height;
  p.w = cw;
  p.valid = true;
  (void)cz;
  return p;
}

float PointSegmentDistanceSq(float px, float py, float ax, float ay,
                             float bx, float by) {
  const float dx = bx - ax, dy = by - ay;
  const float lenSq = dx * dx + dy * dy;
  float t = 0.0f;
  if (lenSq > 1e-9f) {
    t = ((px - ax) * dx + (py - ay) * dy) / lenSq;
    t = std::clamp(t, 0.0f, 1.0f);
  }
  const float qx = ax + dx * t - px;
  const float qy = ay + dy * t - py;
  return qx * qx + qy * qy;
}

/// Barycentric containment (with a tiny edge tolerance so clicks on
/// shared edges still hit a face deterministically).
bool PointInTriangle(float px, float py, float ax, float ay,
                     float bx, float by, float cx, float cy) {
  float d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
  if (std::abs(d) < 1e-9f) return false;
  // Dividing by the signed determinant already normalizes the sign,
  // so inside is u,v,w >= 0 for either winding.
  const float u = ((by - cy) * (px - cx) + (cx - bx) * (py - cy)) / d;
  const float v = ((cy - ay) * (px - cx) + (ax - cx) * (py - cy)) / d;
  const float w = 1.0f - u - v;
  constexpr float kEps = -1e-4f;
  return u >= kEps && v >= kEps && w >= kEps;
}

} // namespace

bool ViewportPanel::TryPickSubElement(GameObject& object,
                                      const Mat4& viewProjection,
                                      float32 screenX, float32 screenY,
                                      float32 viewportWidth, float32 viewportHeight,
                                      SelectionMode mode, float32 maxRadiusPx,
                                      SubElementHit& out) {
  if (mode == SelectionMode::Object || viewportWidth <= 0.0f ||
      viewportHeight <= 0.0f || maxRadiusPx <= 0.0f)
    return false;
  auto* meshComp = object.GetComponent<MeshComponent>();
  if (!meshComp || !meshComp->HasMesh())
    return false;
  const auto& mesh = *meshComp->GetMesh();
  const auto& vertices = mesh.GetVertices();
  const auto& indices = mesh.GetIndices();
  if (vertices.empty())
    return false;

  const Mat4& world = object.GetTransform().GetWorldMatrix();
  const auto toWorld = [&world](const Vec3& p) {
    return Vec3(world.data[0] * p.x + world.data[4] * p.y + world.data[8] * p.z + world.data[12],
                world.data[1] * p.x + world.data[5] * p.y + world.data[9] * p.z + world.data[13],
                world.data[2] * p.x + world.data[6] * p.y + world.data[10] * p.z + world.data[14]);
  };

  std::vector<ProjectedPoint> projected(vertices.size());
  for (size_t i = 0; i < vertices.size(); ++i) {
    projected[i] = ProjectToScreen(viewProjection, toWorld(vertices[i].position),
                                  viewportWidth, viewportHeight);
  }

  const float maxRadiusSq = maxRadiusPx * maxRadiusPx;
  bool found = false;
  float best = maxRadiusSq;
  // out is only written on success (standard out-param contract).
  SubElementHit foundHit;
  foundHit.mode = mode;

  // Triangle list: explicit indices, or a triangle soup over vertices.
  const size_t triCount = indices.empty() ? vertices.size() / 3
                                         : indices.size() / 3;
  const auto triVertex = [&](size_t tri, size_t corner) -> uint32 {
    if (indices.empty()) return static_cast<uint32>(tri * 3 + corner);
    return indices[tri * 3 + corner];
  };

  if (mode == SelectionMode::Vertex) {
    for (size_t i = 0; i < projected.size(); ++i) {
      const ProjectedPoint& p = projected[i];
      if (!p.valid) continue;
      const float dx = p.x - screenX, dy = p.y - screenY;
      const float distSq = dx * dx + dy * dy;
      if (distSq <= best) {
        best = distSq;
        foundHit.index = static_cast<uint32>(i);
        foundHit.triangle = 0;
        found = true;
      }
    }
  } else if (mode == SelectionMode::Edge) {
    for (size_t tri = 0; tri < triCount; ++tri) {
      for (size_t e = 0; e < 3; ++e) {
        const uint32 ia = triVertex(tri, e);
        const uint32 ib = triVertex(tri, (e + 1) % 3);
        if (ia >= projected.size() || ib >= projected.size()) continue;
        const ProjectedPoint& a = projected[ia];
        const ProjectedPoint& b = projected[ib];
        if (!a.valid || !b.valid) continue;
        const float distSq = PointSegmentDistanceSq(screenX, screenY, a.x, a.y,
                                                   b.x, b.y);
        if (distSq <= best) {
          best = distSq;
          foundHit.index = static_cast<uint32>(tri * 3 + e);
          foundHit.triangle = static_cast<uint32>(tri);
          found = true;
        }
      }
    }
  } else if (mode == SelectionMode::Face) {
    float bestDepth = 0.0f;
    for (size_t tri = 0; tri < triCount; ++tri) {
      const uint32 i0 = triVertex(tri, 0), i1 = triVertex(tri, 1), i2 = triVertex(tri, 2);
      if (i0 >= projected.size() || i1 >= projected.size() || i2 >= projected.size())
        continue;
      const ProjectedPoint& a = projected[i0];
      const ProjectedPoint& b = projected[i1];
      const ProjectedPoint& c = projected[i2];
      if (!a.valid || !b.valid || !c.valid) continue;
      if (!PointInTriangle(screenX, screenY, a.x, a.y, b.x, b.y, c.x, c.y))
        continue;
      const float depth = (a.w + b.w + c.w) / 3.0f;
      if (!found || depth < bestDepth) {
        bestDepth = depth;
        foundHit.index = static_cast<uint32>(tri);
        foundHit.triangle = static_cast<uint32>(tri);
        found = true;
      }
    }
  }

  if (found) {
    foundHit.distancePx = std::sqrt(best);
    out = foundHit;
  }
  return found;
}

bool ViewportPanel::TryGetSubElementWorldPosition(GameObject& object,
                                                  const SubElementHit& hit,
                                                  Vec3& out) {
  auto* meshComp = object.GetComponent<MeshComponent>();
  if (!meshComp || !meshComp->HasMesh()) return false;
  const auto& mesh = *meshComp->GetMesh();
  const auto& vertices = mesh.GetVertices();
  const auto& indices = mesh.GetIndices();
  if (vertices.empty()) return false;

  const Mat4& world = object.GetTransform().GetWorldMatrix();
  const auto toWorld = [&world](const Vec3& p) {
    return Vec3(world.data[0] * p.x + world.data[4] * p.y + world.data[8] * p.z + world.data[12],
                world.data[1] * p.x + world.data[5] * p.y + world.data[9] * p.z + world.data[13],
                world.data[2] * p.x + world.data[6] * p.y + world.data[10] * p.z + world.data[14]);
  };
  const auto triVertex = [&](size_t tri, size_t corner) -> uint32 {
    if (indices.empty()) return static_cast<uint32>(tri * 3 + corner);
    return indices[tri * 3 + corner];
  };

  switch (hit.mode) {
    case SelectionMode::Vertex:
      if (hit.index >= vertices.size()) return false;
      out = toWorld(vertices[hit.index].position);
      return true;
    case SelectionMode::Edge: {
      const size_t tri = hit.index / 3;
      const size_t edge = hit.index % 3;
      if (indices.empty() ? (tri * 3 + 2 >= vertices.size())
                          : (tri * 3 + 2 >= indices.size())) return false;
      const uint32 ia = triVertex(tri, edge);
      const uint32 ib = triVertex(tri, (edge + 1) % 3);
      if (ia >= vertices.size() || ib >= vertices.size()) return false;
      const Vec3 a = toWorld(vertices[ia].position);
      const Vec3 b = toWorld(vertices[ib].position);
      out = Vec3((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f);
      return true;
    }
    case SelectionMode::Face: {
      const size_t tri = hit.index;
      if (indices.empty() ? (tri * 3 + 2 >= vertices.size())
                          : (tri * 3 + 2 >= indices.size())) return false;
      const Vec3 a = toWorld(vertices[triVertex(tri, 0)].position);
      const Vec3 b = toWorld(vertices[triVertex(tri, 1)].position);
      const Vec3 c = toWorld(vertices[triVertex(tri, 2)].position);
      out = Vec3((a.x + b.x + c.x) / 3.0f, (a.y + b.y + c.y) / 3.0f,
                 (a.z + b.z + c.z) / 3.0f);
      return true;
    }
    default:
      return false;
  }
}

void ViewportPanel::ApplyWorldDeltaToTransform(TransformComponent& transform,
                                                const Mat4& worldDelta) {
  glm::mat4 newWorld = glm::make_mat4(worldDelta.Data()) *
                       glm::make_mat4(transform.GetWorldMatrix().Data());
  if (TransformComponent* parent = transform.GetParent()) {
    // World -> local through the parent's inverse world transform.
    const glm::mat4 parentWorld = glm::make_mat4(parent->GetWorldMatrix().Data());
    newWorld = glm::inverse(parentWorld) * newWorld;
  }
  glm::vec3 translation, scale, skew;
  glm::quat rotation;
  glm::vec4 perspective;
  glm::decompose(newWorld, scale, rotation, translation, skew, perspective);
  transform.SetPosition(translation.x, translation.y, translation.z);
  transform.SetRotationQuat(Quat(rotation.x, rotation.y, rotation.z, rotation.w));
  transform.SetScale(Vec3(scale.x, scale.y, scale.z));
}

Vec3 ViewportPanel::ComputeGizmoPivot(const std::vector<Vec3>& worldPositions,
                                      PivotMode mode, const Vec3& cursor,
                                      const WorldBounds* bounds) {
  if (worldPositions.empty()) return Vec3(0.0f, 0.0f, 0.0f);
  switch (mode) {
  case PivotMode::Cursor:
    return cursor;
  case PivotMode::Bounds:
    if (bounds && bounds->valid) return bounds->Center();
    break;
  case PivotMode::Active:
  case PivotMode::Individual:
    return worldPositions.back();
  case PivotMode::Median:
  default:
    break;
  }
  Vec3 sum(0.0f, 0.0f, 0.0f);
  for (const Vec3& p : worldPositions) {
    sum = Vec3(sum.x + p.x, sum.y + p.y, sum.z + p.z);
  }
  const float32 count = static_cast<float32>(worldPositions.size());
  return Vec3(sum.x / count, sum.y / count, sum.z / count);
}

void ViewportPanel::SetCursorPosition(const Vec3& position) {
  if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
      !std::isfinite(position.z))
    return;
  m_CursorPosition = position;
}

bool ViewportPanel::SnapCursorToSelection() {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  WorldBounds bounds;
  if (roots.empty() || !ComputeSelectionWorldBounds(roots, bounds))
    return false;
  SetCursorPosition(bounds.Center());
  return true;
}

bool ViewportPanel::SnapCursorToActive() {
  auto active = m_SelectedObject.lock();
  if (!active) return false;
  const Mat4& world = active->GetTransform().GetWorldMatrix();
  SetCursorPosition(Vec3(world.data[12], world.data[13], world.data[14]));
  return true;
}

bool ViewportPanel::SnapCursorToMedianOrigins() {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.empty()) return false;
  std::vector<Vec3> positions;
  positions.reserve(roots.size());
  for (GameObject* obj : roots) {
    if (!obj) continue;
    const Mat4& world = obj->GetTransform().GetWorldMatrix();
    positions.push_back(Vec3(world.data[12], world.data[13], world.data[14]));
  }
  if (positions.empty()) return false;
  SetCursorPosition(ComputeGizmoPivot(positions, PivotMode::Median));
  return true;
}

bool ViewportPanel::SnapCursorToWorldOrigin() {
  SetCursorPosition(Vec3(0.0f, 0.0f, 0.0f));
  return true;
}

bool ViewportPanel::SnapCursorToGrid() {
  if (!std::isfinite(m_Config.GridCellSize) || m_Config.GridCellSize <= 0.0f)
    return false;
  const Vec3 snapped = Engine::SnapCursorToGrid(m_CursorPosition,
                                                 m_Config.GridCellSize);
  if (!std::isfinite(snapped.x) || !std::isfinite(snapped.y) ||
      !std::isfinite(snapped.z))
    return false;
  SetCursorPosition(snapped);
  return true;
}

bool ViewportPanel::SnapCursorToSelectedMeshSurface(
    const Vec3& rayOrigin, const Vec3& rayDirection) {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSnapHit hit;
  if (!RaycastMesh(*mesh, selected->GetTransform().GetWorldMatrix(),
                   rayOrigin, rayDirection, hit))
    return false;
  SetCursorPosition(hit.point);
  return true;
}

bool ViewportPanel::SnapCursorToSelectedMeshSurfaceAt(float ndcX,
                                                      float ndcY) {
  if (!m_Camera || !std::isfinite(ndcX) || !std::isfinite(ndcY))
    return false;
  Vec3 rayOrigin(0.0f, 0.0f, 0.0f);
  Vec3 rayDirection(0.0f, 0.0f, -1.0f);
  m_Camera->ScreenToRay(ndcX, ndcY, rayOrigin, rayDirection);
  return SnapCursorToSelectedMeshSurface(rayOrigin, rayDirection);
}

bool ViewportPanel::SnapCursorToSelectedMeshClosestPoint(
    const Vec3& queryPoint, float maxDistance) {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSnapHit hit;
  if (!ClosestPointOnMesh(*mesh, selected->GetTransform().GetWorldMatrix(),
                          queryPoint, maxDistance, hit))
    return false;
  SetCursorPosition(hit.point);
  return true;
}

bool ViewportPanel::SnapCursorToSelectedMeshVertex(const Vec3& queryPoint,
                                                   float maxDistance) {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  Vec3 point(0.0f, 0.0f, 0.0f);
  uint32 vertexIndex = 0;
  if (!SnapToNearestMeshVertex(*mesh,
                               selected->GetTransform().GetWorldMatrix(),
                               queryPoint, maxDistance, point, vertexIndex))
    return false;
  SetCursorPosition(point);
  return true;
}

bool ViewportPanel::SnapCursorToSelectedMeshEdge(const Vec3& queryPoint,
                                                 float maxDistance) {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  Vec3 point(0.0f, 0.0f, 0.0f);
  if (!ClosestPointOnMeshEdge(*mesh, selected->GetTransform().GetWorldMatrix(),
                              queryPoint, maxDistance, point))
    return false;
  SetCursorPosition(point);
  return true;
}

bool ViewportPanel::SelectionToCursor() {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.empty()) return false;
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionToCursor(roots, m_CursorPosition);
  return ApplyAlignmentUpdates(updates);
}

void ViewportPanel::FrameAll() {
  if (!m_Camera || !m_SceneBoundsCallback) return;
  Vec3 center(0.0f, 0.0f, 0.0f);
  float32 radius = 1.0f;
  if (!m_SceneBoundsCallback(center, radius)) return;
  radius = (std::max)(radius, 0.5f);
  m_Camera->SetFocusPoint(center);
  m_Camera->SetDistance(radius * 2.5f); // same framing rule as F
}

void ViewportPanel::SetSelectedObject(std::shared_ptr<GameObject> obj) {
  m_SelectedObject = obj;
  m_Selection.clear();
  if (obj) m_Selection.push_back(obj);
  ClearSelectedSubElement(); // sub-element hits belong to the old object
}

void ViewportPanel::AddToSelection(std::shared_ptr<GameObject> obj) {
  if (!obj) return;
  for (auto& weak : m_Selection) {
    if (auto existing = weak.lock()) {
      if (existing.get() == obj.get()) {
        m_SelectedObject = obj; // re-click promotes to primary
        ClearSelectedSubElement();
        return;
      }
    }
  }
  m_Selection.erase(
      std::remove_if(m_Selection.begin(), m_Selection.end(),
                     [](const std::weak_ptr<GameObject>& w) { return w.expired(); }),
      m_Selection.end());
  m_Selection.push_back(obj);
  m_SelectedObject = obj;
  ClearSelectedSubElement();
}

void ViewportPanel::RemoveFromSelection(const GameObject* obj) {
  if (!obj) return;
  m_Selection.erase(
      std::remove_if(m_Selection.begin(), m_Selection.end(),
                     [obj](const std::weak_ptr<GameObject>& w) {
                       auto locked = w.lock();
                       return !locked || locked.get() == obj;
                     }),
      m_Selection.end());
  if (m_SelectedObject.lock().get() == obj) {
    m_SelectedObject.reset();
    for (auto it = m_Selection.rbegin(); it != m_Selection.rend(); ++it) {
      if (auto last = it->lock()) {
        m_SelectedObject = last;
        break;
      }
    }
    ClearSelectedSubElement();
  }
}

void ViewportPanel::ClearSelection() {
  m_Selection.clear();
  m_SelectedObject.reset();
  ClearSelectedSubElement();
}

bool ViewportPanel::IsSelected(const GameObject* obj) const {
  if (!obj) return false;
  for (const auto& weak : m_Selection) {
    if (auto locked = weak.lock()) {
      if (locked.get() == obj) return true;
    }
  }
  return false;
}

std::vector<GameObject*> ViewportPanel::SelectedRootObjects() const {
  std::vector<GameObject*> selected;
  for (const auto& weak : m_Selection) {
    if (auto obj = weak.lock()) {
      if (std::find(selected.begin(), selected.end(), obj.get()) == selected.end())
        selected.push_back(obj.get());
    }
  }
  if (selected.size() <= 1) return selected;
  // Only subtree roots move: an ancestor and its descendant cannot be
  // aligned independently (moving the parent changes the child's world).
  std::vector<GameObject*> roots;
  for (GameObject* obj : selected) {
    bool hasSelectedAncestor = false;
    for (GameObject* parent = obj ? obj->GetParent() : nullptr; parent;
         parent = parent->GetParent()) {
      if (std::find(selected.begin(), selected.end(), parent) != selected.end()) {
        hasSelectedAncestor = true;
        break;
      }
    }
    if (!hasSelectedAncestor) roots.push_back(obj);
  }
  return roots;
}

bool ViewportPanel::ApplyAlignmentUpdates(
    const std::vector<AlignmentUpdate>& updates) {
  if (updates.empty()) return false;
  struct Before {
    GameObject* object = nullptr;
    TransformChangeCommand::Entry entry;
  };
  std::vector<Before> before;
  before.reserve(updates.size());
  for (const AlignmentUpdate& update : updates) {
    if (!update.object) continue;
    before.push_back({update.object, TransformChangeCommand::Capture(*update.object)});
  }
  if (before.empty()) return false;
  for (const AlignmentUpdate& update : updates) {
    if (!update.object) continue;
    ApplyWorldDeltaToTransform(update.object->GetTransform(), update.worldDelta);
  }
  std::vector<TransformChangeCommand::Entry> entries;
  for (Before& b : before) {
    TransformChangeCommand::Entry after = TransformChangeCommand::Capture(*b.object);
    if (after.newValue != b.entry.oldValue) {
      b.entry.newValue = std::move(after.newValue);
      entries.push_back(std::move(b.entry));
    }
  }
  if (entries.empty()) return false;
  UndoManager::Get().GetGlobalStack().PushCommand(
      std::make_unique<TransformChangeCommand>(std::move(entries)));
  return true;
}

bool ViewportPanel::AlignSelection(SelectionAlignAxis axis,
                                   SelectionAlignMode mode,
                                   bool relativeToActive) {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.empty()) return false;
  GameObject* reference = nullptr;
  if (relativeToActive) {
    auto active = m_SelectedObject.lock();
    reference = active.get();
    if (!reference) return false;
  }
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionAlign(roots, axis, mode, reference);
  return ApplyAlignmentUpdates(updates);
}

bool ViewportPanel::AlignSelectionRotationToActive() {
  auto active = m_SelectedObject.lock();
  if (!active) return false;
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.size() < 2) return false;
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionRotationAlign(roots, *active);
  return ApplyAlignmentUpdates(updates);
}

bool ViewportPanel::AlignSelectionScaleToActive() {
  auto active = m_SelectedObject.lock();
  if (!active) return false;
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.size() < 2) return false;
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionScaleAlign(roots, *active);
  return ApplyAlignmentUpdates(updates);
}

bool ViewportPanel::SnapSelectionToActive() {
  auto active = m_SelectedObject.lock();
  if (!active) return false;
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.size() < 2) return false;
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionSnapToActive(roots, *active);
  return ApplyAlignmentUpdates(updates);
}

bool ViewportPanel::DistributeSelection(SelectionAlignAxis axis,
                                        SelectionDistributeMode mode) {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.size() < 3) return false;
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionDistribute(roots, axis, mode);
  return ApplyAlignmentUpdates(updates);
}

bool ViewportPanel::DropSelectedObjectsToFloor(float floorY) {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.empty()) return false;
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionDropToFloor(roots, floorY);
  return ApplyAlignmentUpdates(updates);
}

bool ViewportPanel::SnapSelectedObjectsToGrid(float gridSize) {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.empty()) return false;
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionSnapToGrid(roots, gridSize);
  return ApplyAlignmentUpdates(updates);
}

bool ViewportPanel::DropSelectedObjectsToSceneSurface(float maxDistance) {
  const std::vector<GameObject*> roots = SelectedRootObjects();
  if (roots.empty() || !m_SceneObjectsProvider) return false;
  const auto sharedObjects = m_SceneObjectsProvider();
  std::vector<GameObject*> sceneObjects;
  sceneObjects.reserve(sharedObjects.size());
  for (const auto& object : sharedObjects)
    if (object) sceneObjects.push_back(object.get());
  const std::vector<AlignmentUpdate> updates =
      PlanSelectionDropToSurface(roots, sceneObjects, maxDistance);
  return ApplyAlignmentUpdates(updates);
}

namespace {
bool SameSubElement(const ViewportPanel::SubElementHit& a,
                    const ViewportPanel::SubElementHit& b) {
  if (a.mode != b.mode) return false;
  if (a.mode == SelectionMode::Face) return a.triangle == b.triangle;
  return a.index == b.index;
}
} // namespace

void ViewportPanel::AddSelectedSubElement(const SubElementHit& hit) {
  if (hit.mode == SelectionMode::Object) return;
  if (hit.mode != m_SelectionMode) return;
  for (const SubElementHit& existing : m_SubElementSelection) {
    if (SameSubElement(existing, hit)) {
      m_SubSelection = hit;
      return;
    }
  }
  m_SubElementSelection.push_back(hit);
  m_SubSelection = hit;
}

std::vector<ViewportPanel::SubElementHit>
ViewportPanel::ActiveSubElements() const {
  std::vector<SubElementHit> result;
  if (m_SelectionMode == SelectionMode::Object) return result;
  if (!m_SubElementSelection.empty()) {
    for (const SubElementHit& hit : m_SubElementSelection) {
      if (hit.mode == m_SelectionMode) result.push_back(hit);
    }
    return result;
  }
  if (m_SubSelection.mode == m_SelectionMode)
    result.push_back(m_SubSelection);
  return result;
}

std::vector<uint32> ViewportPanel::SelectedVertexIndices(
    const Mesh& mesh) const {
  std::vector<uint32> result;
  for (const SubElementHit& hit : ActiveSubElements()) {
    const auto vertices = MeshVertexIndicesForElement(
        mesh, hit.mode, hit.index, hit.triangle);
    for (uint32 v : vertices) {
      if (std::find(result.begin(), result.end(), v) == result.end())
        result.push_back(v);
    }
  }
  return result;
}

bool ViewportPanel::TryGetSubElementSelectionCenter(GameObject& object,
                                                    Vec3& outCenter) const {
  auto* mc = object.GetComponent<MeshComponent>();
  if (!mc || !mc->HasMesh()) return false;
  const auto mesh = mc->GetMesh();
  if (!mesh || !mesh->IsValid()) return false;
  const auto vertexIndices = SelectedVertexIndices(*mesh);
  if (vertexIndices.empty()) return false;
  const auto& vertices = mesh->GetVertices();
  const Mat4& world = object.GetTransform().GetWorldMatrix();
  const auto toWorld = [&world](const Vec3& p) {
    return Vec3(
        world.data[0] * p.x + world.data[4] * p.y + world.data[8] * p.z +
            world.data[12],
        world.data[1] * p.x + world.data[5] * p.y + world.data[9] * p.z +
            world.data[13],
        world.data[2] * p.x + world.data[6] * p.y + world.data[10] * p.z +
            world.data[14]);
  };
  Vec3 sum(0.0f, 0.0f, 0.0f);
  uint32 count = 0;
  for (uint32 index : vertexIndices) {
    if (index >= vertices.size()) continue;
    const Vec3 p = toWorld(vertices[index].position);
    sum.x += p.x;
    sum.y += p.y;
    sum.z += p.z;
    ++count;
  }
  if (count == 0) return false;
  const float inv = 1.0f / static_cast<float>(count);
  outCenter = Vec3(sum.x * inv, sum.y * inv, sum.z * inv);
  return true;
}

bool ViewportPanel::CanEditSelectedMeshElement() const {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  if (!mc || !mc->HasMesh()) return false;
  const auto mesh = mc->GetMesh();
  if (!mesh || !mesh->IsValid()) return false;
  const auto elements = ActiveSubElements();
  if (elements.empty()) return false;
  const auto& indices = mesh->GetIndices();
  for (const SubElementHit& hit : elements) {
    if (hit.mode == SelectionMode::Vertex) {
      if (hit.index >= mesh->GetVertices().size()) return false;
    } else if (hit.mode == SelectionMode::Face) {
      if (hit.triangle >= indices.size() / 3) return false;
    } else if (hit.mode == SelectionMode::Edge) {
      uint32 a = 0, b = 0;
      if (!MeshEdgeEndpointsForElement(*mesh, hit.index, a, b)) return false;
    } else {
      return false;
    }
  }
  return true;
}

bool ViewportPanel::ApplyMeshEdit(
    const std::function<bool(Mesh&)>& operation, bool clearSubSelection) {
  auto selected = m_SelectedObject.lock();
  if (!selected || !operation) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  if (!mc || !mc->HasMesh()) return false;
  auto mesh = mc->GetMesh();
  if (!mesh) return false;
  MeshGeometryData before = CaptureMeshGeometry(*mesh);
  if (!operation(*mesh)) return false;
  MeshGeometryData after = CaptureMeshGeometry(*mesh);
  UndoManager::Get().GetGlobalStack().PushCommand(
      std::make_unique<MeshGeometryChangeCommand>(
          static_cast<uint64>(selected->GetID()), selected->GetName(),
          std::move(before), std::move(after)));
  if (clearSubSelection) ClearSelectedSubElement();
  return true;
}

bool ViewportPanel::MoveSelectedMeshElement(const Vec3& localDelta) {
  if (!CanEditSelectedMeshElement()) return false;
  if (!IsFiniteVec3(localDelta)) return false;
  if (localDelta.x == 0.0f && localDelta.y == 0.0f && localDelta.z == 0.0f)
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  if (m_ProportionalEditingEnabled) {
    return ApplyMeshEdit(
        [&](Mesh& m) {
          return ApplyMeshProportionalTranslation(
              m, vertices, localDelta, m_ProportionalRadius,
              m_ProportionalFalloff, m_ProportionalConnectedOnly);
        },
        false);
  }
  return ApplyMeshEdit(
      [&](Mesh& m) { return MoveMeshVertices(m, vertices, localDelta); },
      false);
}

bool ViewportPanel::DeleteSelectedMeshElements() {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto elements = ActiveSubElements();
  if (elements.empty()) return false;
  if (m_SelectionMode == SelectionMode::Vertex) {
    std::vector<uint32> vertices;
    for (const SubElementHit& hit : elements) {
      if (hit.mode == SelectionMode::Vertex &&
          std::find(vertices.begin(), vertices.end(), hit.index) ==
              vertices.end())
        vertices.push_back(hit.index);
    }
    if (vertices.empty()) return false;
    return ApplyMeshEdit(
        [&](Mesh& m) { return DeleteMeshVertices(m, vertices); }, true);
  }
  std::vector<uint32> faces;
  for (const SubElementHit& hit : elements) {
    const auto elementFaces = MeshFaceIndicesForElement(
        *mesh, hit.mode, hit.index, hit.triangle);
    for (uint32 face : elementFaces) {
      if (std::find(faces.begin(), faces.end(), face) == faces.end())
        faces.push_back(face);
    }
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return DeleteMeshFaces(m, faces); }, true);
}

bool ViewportPanel::ExtrudeSelectedMeshFace(const Vec3& localOffset) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  if (!IsFiniteVec3(localOffset)) return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return ExtrudeMeshFaces(m, faces, localOffset); }, true);
}

bool ViewportPanel::ExtrudeSelectedMeshFaceRegion(const Vec3& localOffset) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  if (!IsFiniteVec3(localOffset)) return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return ExtrudeMeshFaceRegion(m, faces, localOffset);
      },
      true);
}

bool ViewportPanel::SpinSelectedMeshFaces(float angleDegrees, int32 axis,
                                          uint32 steps) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return SpinMeshFaceRegion(m, faces, axis, center, angleDegrees,
                                  steps);
      },
      true);
}

bool ViewportPanel::ScrewSelectedMeshFaces(float angleDegrees, int32 axis,
                                           float screwOffset, uint32 steps) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return ScrewMeshFaceRegion(m, faces, axis, center, angleDegrees,
                                   steps, screwOffset);
      },
      true);
}

bool ViewportPanel::InsetSelectedMeshFaceRegion(float fraction) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return InsetMeshFaceRegion(m, faces, fraction); },
      true);
}

bool ViewportPanel::ExtrudeSelectedMeshFaces(float distance) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement() || !std::isfinite(distance))
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return ExtrudeMeshFacesAlongNormals(m, faces, distance);
      },
      true);
}

bool ViewportPanel::BevelSelectedMeshFaces(float insetFraction, float depth,
                                           uint32 segments) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return BevelMeshFaces(m, faces, insetFraction, depth, segments);
      },
      true);
}

bool ViewportPanel::SubdivideSelectedMeshFaces() {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return SubdivideMeshFaces(m, faces); }, true);
}

bool ViewportPanel::LoopSubdivideSelectedMesh() {
  return ApplyMeshEdit([](Mesh& m) { return LoopSubdivideMesh(m); }, true);
}

bool ViewportPanel::MergeSelectedMeshVerticesByDistance(float threshold) {
  if (m_SelectionMode != SelectionMode::Vertex ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> vertices;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Vertex) continue;
    if (std::find(vertices.begin(), vertices.end(), hit.index) ==
        vertices.end())
      vertices.push_back(hit.index);
  }
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return MergeMeshVerticesByDistance(m, vertices, threshold);
      },
      true);
}

bool ViewportPanel::FlipSelectedMeshFaces() {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit([&](Mesh& m) { return FlipMeshFaces(m, faces); }, true);
}

bool ViewportPanel::AssignMaterialToSelectedMeshFaces(uint32 materialIndex) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return AssignMeshFaceMaterial(m, faces, materialIndex);
      },
      true);
}

bool ViewportPanel::CollapseSelectedMeshEdges() {
  if (m_SelectionMode != SelectionMode::Edge ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> edges;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Edge) continue;
    if (std::find(edges.begin(), edges.end(), hit.index) == edges.end())
      edges.push_back(hit.index);
  }
  if (edges.empty()) return false;
  return ApplyMeshEdit([&](Mesh& m) { return CollapseMeshEdges(m, edges); },
                       true);
}

bool ViewportPanel::DissolveSelectedMeshVertices() {
  if (m_SelectionMode != SelectionMode::Vertex ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> vertices;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Vertex) continue;
    if (std::find(vertices.begin(), vertices.end(), hit.index) ==
        vertices.end())
      vertices.push_back(hit.index);
  }
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return DissolveMeshVertices(m, vertices); }, true);
}

bool ViewportPanel::TransformSelectedMeshElement(const Mat4& transform) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  if (m_ProportionalEditingEnabled) {
    return ApplyMeshEdit(
        [&](Mesh& m) {
          return ApplyMeshProportionalTransform(
              m, vertices, transform, m_ProportionalRadius,
              m_ProportionalFalloff, m_ProportionalConnectedOnly);
        },
        false);
  }
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return TransformMeshVertices(m, vertices, transform);
      },
      false);
}

bool ViewportPanel::RecalculateSelectedMeshNormals() {
  return ApplyMeshEdit([&](Mesh& m) { return RecalculateMeshNormals(m); },
                       false);
}

bool ViewportPanel::RecalculateSelectedMeshFacesOutside() {
  return ApplyMeshEdit(
      [](Mesh& m) { return RecalculateMeshFacesOutside(m); }, false);
}

bool ViewportPanel::ShadeSelectedMeshFlat() {
  return ApplyMeshEdit([](Mesh& m) { return ShadeMeshFlat(m); }, true);
}

bool ViewportPanel::ShadeSelectedMeshSmooth() {
  return ApplyMeshEdit([](Mesh& m) { return ShadeMeshSmooth(m); }, false);
}

bool ViewportPanel::EdgeSplitSelectedMesh(float thresholdDegrees) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return SplitMeshBySharpEdges(m, thresholdDegrees); },
      true);
}

bool ViewportPanel::SnapSelectedMeshVerticesToGrid(float grid) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return SnapMeshVerticesToGrid(m, vertices, grid); },
      false);
}

bool ViewportPanel::RotateSelectedMeshElementAroundCentroid(float degrees) {
  auto selected = m_SelectedObject.lock();
  if (!selected || !CanEditSelectedMeshElement()) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  Mat4 transform;
  if (!MakeRotationAroundZ(center, degrees, transform)) return false;
  return TransformSelectedMeshElement(transform);
}

bool ViewportPanel::ScaleSelectedMeshElementAroundCentroid(float factor) {
  auto selected = m_SelectedObject.lock();
  if (!selected || !CanEditSelectedMeshElement()) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  Mat4 transform;
  if (!MakeScaleAbout(center, factor, transform)) return false;
  return TransformSelectedMeshElement(transform);
}

bool ViewportPanel::RotateSelectedMeshElement(float degrees, int32 axis) {
  if (!CanEditSelectedMeshElement() || !std::isfinite(degrees) || axis < 0 ||
      axis > 2)
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  const auto& all = mesh->GetVertices();
  Vec3 centroid(0.0f, 0.0f, 0.0f);
  for (uint32 v : vertices) {
    centroid.x += all[v].position.x;
    centroid.y += all[v].position.y;
    centroid.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  centroid.x *= inv;
  centroid.y *= inv;
  centroid.z *= inv;
  const auto computePivot = [&]() -> Vec3 {
    if (m_PivotMode == PivotMode::Cursor)
      return selected->GetTransform().WorldToLocal(m_CursorPosition);
    if (m_PivotMode == PivotMode::Bounds) {
      Vec3 minP = all[vertices.front()].position;
      Vec3 maxP = minP;
      for (uint32 v : vertices) {
        const Vec3& p = all[v].position;
        minP.x = (std::min)(minP.x, p.x);
        minP.y = (std::min)(minP.y, p.y);
        minP.z = (std::min)(minP.z, p.z);
        maxP.x = (std::max)(maxP.x, p.x);
        maxP.y = (std::max)(maxP.y, p.y);
        maxP.z = (std::max)(maxP.z, p.z);
      }
      return Vec3((minP.x + maxP.x) * 0.5f, (minP.y + maxP.y) * 0.5f,
                  (minP.z + maxP.z) * 0.5f);
    }
    if (m_PivotMode == PivotMode::Active) {
      const SubElementHit* active = nullptr;
      if (m_SubSelection.mode != SelectionMode::Object)
        active = &m_SubSelection;
      else if (!m_SubElementSelection.empty())
        active = &m_SubElementSelection.back();
      if (active) {
        if (active->mode == SelectionMode::Vertex &&
            active->index < all.size())
          return all[active->index].position;
        if (active->mode == SelectionMode::Edge) {
          uint32 a = 0, b = 0;
          if (MeshEdgeEndpointsForElement(*mesh, active->index, a, b))
            return Vec3((all[a].position.x + all[b].position.x) * 0.5f,
                        (all[a].position.y + all[b].position.y) * 0.5f,
                        (all[a].position.z + all[b].position.z) * 0.5f);
        }
        if (active->mode == SelectionMode::Face) {
          const auto& indices = mesh->GetIndices();
          const size_t base = static_cast<size_t>(active->triangle) * 3u;
          if (base + 2u < indices.size()) {
            const Vec3& p0 = all[indices[base]].position;
            const Vec3& p1 = all[indices[base + 1]].position;
            const Vec3& p2 = all[indices[base + 2]].position;
            return Vec3((p0.x + p1.x + p2.x) / 3.0f,
                        (p0.y + p1.y + p2.y) / 3.0f,
                        (p0.z + p1.z + p2.z) / 3.0f);
          }
        }
      }
      return centroid;
    }
    return centroid;
  };
  const Vec3 pivot = computePivot();
  Mat4 transform;
  if (!MakeRotationAroundAxis(pivot, axis, degrees, transform)) return false;
  return TransformSelectedMeshElement(transform);
}

bool ViewportPanel::ScaleSelectedMeshElement(float factor, int32 axis) {
  if (!CanEditSelectedMeshElement() || !std::isfinite(factor) ||
      factor <= 0.0f || axis < -1 || axis > 2)
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  const auto& all = mesh->GetVertices();
  Vec3 centroid(0.0f, 0.0f, 0.0f);
  for (uint32 v : vertices) {
    centroid.x += all[v].position.x;
    centroid.y += all[v].position.y;
    centroid.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  centroid.x *= inv;
  centroid.y *= inv;
  centroid.z *= inv;
  const auto computePivot = [&]() -> Vec3 {
    if (m_PivotMode == PivotMode::Cursor)
      return selected->GetTransform().WorldToLocal(m_CursorPosition);
    if (m_PivotMode == PivotMode::Bounds) {
      Vec3 minP = all[vertices.front()].position;
      Vec3 maxP = minP;
      for (uint32 v : vertices) {
        const Vec3& p = all[v].position;
        minP.x = (std::min)(minP.x, p.x);
        minP.y = (std::min)(minP.y, p.y);
        minP.z = (std::min)(minP.z, p.z);
        maxP.x = (std::max)(maxP.x, p.x);
        maxP.y = (std::max)(maxP.y, p.y);
        maxP.z = (std::max)(maxP.z, p.z);
      }
      return Vec3((minP.x + maxP.x) * 0.5f, (minP.y + maxP.y) * 0.5f,
                  (minP.z + maxP.z) * 0.5f);
    }
    if (m_PivotMode == PivotMode::Active) {
      const SubElementHit* active = nullptr;
      if (m_SubSelection.mode != SelectionMode::Object)
        active = &m_SubSelection;
      else if (!m_SubElementSelection.empty())
        active = &m_SubElementSelection.back();
      if (active) {
        if (active->mode == SelectionMode::Vertex &&
            active->index < all.size())
          return all[active->index].position;
        if (active->mode == SelectionMode::Edge) {
          uint32 a = 0, b = 0;
          if (MeshEdgeEndpointsForElement(*mesh, active->index, a, b))
            return Vec3((all[a].position.x + all[b].position.x) * 0.5f,
                        (all[a].position.y + all[b].position.y) * 0.5f,
                        (all[a].position.z + all[b].position.z) * 0.5f);
        }
        if (active->mode == SelectionMode::Face) {
          const auto& indices = mesh->GetIndices();
          const size_t base = static_cast<size_t>(active->triangle) * 3u;
          if (base + 2u < indices.size()) {
            const Vec3& p0 = all[indices[base]].position;
            const Vec3& p1 = all[indices[base + 1]].position;
            const Vec3& p2 = all[indices[base + 2]].position;
            return Vec3((p0.x + p1.x + p2.x) / 3.0f,
                        (p0.y + p1.y + p2.y) / 3.0f,
                        (p0.z + p1.z + p2.z) / 3.0f);
          }
        }
      }
      return centroid;
    }
    return centroid;
  };
  const Vec3 pivot = computePivot();
  Mat4 transform;
  if (!MakeScaleAboutAxis(pivot, factor, axis, transform)) return false;
  return TransformSelectedMeshElement(transform);
}

bool ViewportPanel::ToSphereSelectedMeshVertices(float factor) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return ToSphereMeshVertices(m, vertices, factor); },
      false);
}

bool ViewportPanel::TwistSelectedMeshVertices(int32 axis, float degrees) {
  if (!CanEditSelectedMeshElement() || axis < 0 || axis > 2) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return TwistMeshVertices(m, vertices, axis, degrees, center);
      },
      false);
}

bool ViewportPanel::TaperSelectedMeshVertices(int32 axis, float factor) {
  if (!CanEditSelectedMeshElement() || axis < 0 || axis > 2) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return TaperMeshVertices(m, vertices, axis, factor, center);
      },
      false);
}

bool ViewportPanel::BendSelectedMeshVertices(int32 bendAxis,
                                             int32 offsetAxis,
                                             float degrees) {
  if (!CanEditSelectedMeshElement() || bendAxis < 0 || bendAxis > 2 ||
      offsetAxis < 0 || offsetAxis > 2 || bendAxis == offsetAxis)
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return BendMeshVertices(m, vertices, bendAxis, offsetAxis, degrees,
                                center);
      },
      false);
}

bool ViewportPanel::SnapSelectedMeshVerticesToCursor() {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  const auto& all = mesh->GetVertices();
  Vec3 center(0.0f, 0.0f, 0.0f);
  for (uint32 v : vertices) {
    center.x += all[v].position.x;
    center.y += all[v].position.y;
    center.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  center.x *= inv;
  center.y *= inv;
  center.z *= inv;
  const Vec3 localCursor =
      selected->GetTransform().WorldToLocal(m_CursorPosition);
  if (!IsFiniteVec3(localCursor)) return false;
  return MoveSelectedMeshElement(localCursor - center);
}

bool ViewportPanel::MergeSelectedMeshVerticesAtCenter() {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return MergeMeshVerticesAtCenter(m, vertices); }, true);
}

bool ViewportPanel::TransformSelectedMeshUvs(const Vec2& offset, float scale) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return TransformMeshUvs(m, offset, scale); }, false);
}

bool ViewportPanel::MirrorSelectedMeshVertices(int axis) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return MirrorMeshVertices(m, vertices, axis); }, false);
}

bool ViewportPanel::SymmetrizeSelectedMesh(int axis) {
  return ApplyMeshEdit([&](Mesh& m) { return SymmetrizeMesh(m, axis); },
                       true);
}

bool ViewportPanel::UnwrapSelectedMeshUvs(float padding) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return UnwrapMeshUvs(m, padding); }, true);
}

bool ViewportPanel::FillSelectedMeshHoles() {
  return ApplyMeshEdit([&](Mesh& m) { return FillMeshHoles(m); }, true);
}

bool ViewportPanel::BridgeSelectedMeshHoles() {
  return ApplyMeshEdit([&](Mesh& m) { return BridgeMeshHoles(m); }, true);
}

bool ViewportPanel::MirrorSelectedMeshGeometry(int32 axis,
                                               float weldThreshold) {
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return MirrorMeshGeometry(m, axis, weldThreshold);
      },
      true);
}

bool ViewportPanel::ArraySelectedMeshGeometry(int32 axis, uint32 count,
                                              float spacing) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return ArrayMeshGeometry(m, axis, count, spacing); },
      true);
}

bool ViewportPanel::RadialArraySelectedMeshGeometry(int32 axis,
                                                    const Vec3& pivot,
                                                    uint32 count,
                                                    float stepAngleDegrees) {
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return RadialArrayMeshGeometry(m, axis, pivot, count,
                                       stepAngleDegrees);
      },
      true);
}

bool ViewportPanel::RandomizeSelectedMeshVertices(float strength,
                                                  uint32 seed) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return RandomizeMeshVertices(m, vertices, strength, seed);
      },
      false);
}

bool ViewportPanel::ShearSelectedMeshVertices(int32 displacementAxis,
                                              int32 alongAxis,
                                              float factor) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  Vec3 pivot(0.0f, 0.0f, 0.0f);
  const auto& all = mesh->GetVertices();
  for (uint32 v : vertices) {
    pivot.x += all[v].position.x;
    pivot.y += all[v].position.y;
    pivot.z += all[v].position.z;
  }
  const float inv = 1.0f / static_cast<float>(vertices.size());
  pivot.x *= inv;
  pivot.y *= inv;
  pivot.z *= inv;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return ShearMeshVertices(m, vertices, displacementAxis, alongAxis,
                                 factor, pivot);
      },
      false);
}

bool ViewportPanel::InflateSelectedMeshVertices(float amount) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return InflateMeshVertices(m, vertices, amount); },
      false);
}

bool ViewportPanel::DisplaceSelectedMeshVertices(float amplitude,
                                                 float frequency) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return DisplaceMeshVertices(m, vertices, amplitude, frequency);
      },
      false);
}

bool ViewportPanel::PokeSelectedMeshFaces() {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit([&](Mesh& m) { return PokeMeshFaces(m, faces); }, true);
}

bool ViewportPanel::SolidifySelectedMesh(float thickness) {
  return ApplyMeshEdit([&](Mesh& m) { return SolidifyMesh(m, thickness); },
                       true);
}

bool ViewportPanel::ConvexHullSelectedMesh() {
  return ApplyMeshEdit(
      [](Mesh& m) {
        Mesh hull;
        if (!ComputeMeshConvexHull(m, hull)) return false;
        m = std::move(hull);
        return true;
      },
      true);
}

bool ViewportPanel::SortSelectedMeshVertices(int axis, bool descending) {
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return SortMeshVerticesByAxis(m, Vec3(0.0f, 0.0f, 0.0f), axis,
                                      descending);
      },
      true);
}

bool ViewportPanel::SortSelectedMeshFaces(int axis, bool descending) {
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return SortMeshFacesByAxis(m, Vec3(0.0f, 0.0f, 0.0f), axis,
                                   descending);
      },
      true);
}

bool ViewportPanel::SortSelectedMeshFacesByMaterial() {
  return ApplyMeshEdit(
      [](Mesh& m) { return SortMeshFacesByMaterial(m); }, true);
}

bool ViewportPanel::ClipSelectedMeshByPlane(const Vec3& planePoint,
                                            const Vec3& planeNormal,
                                            bool keepPositive, bool fillCap) {
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return ClipMeshByPlane(m, planePoint, planeNormal, keepPositive,
                               fillCap);
      },
      true);
}

bool ViewportPanel::BisectSelectedMeshByPlane(const Vec3& planePoint,
                                              const Vec3& planeNormal) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return BisectMeshByPlane(m, planePoint, planeNormal); },
      true);
}

MeshModifierStack* ViewportPanel::SelectedModifierStack() {
  auto selected = m_SelectedObject.lock();
  if (!selected) return nullptr;
  return &m_ModifierStacks[static_cast<uint64>(selected->GetID())];
}

bool ViewportPanel::ApplySelectedModifierStack() {
  MeshModifierStack* stack = SelectedModifierStack();
  if (!stack || stack->Empty()) return false;
  return ApplyMeshEdit([stack](Mesh& m) { return stack->Apply(m); }, false);
}

bool ViewportPanel::SaveSelectedModifierStackToFile(
    const std::string& path) const {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  const MeshModifierStack empty;
  const auto it = m_ModifierStacks.find(static_cast<uint64>(selected->GetID()));
  const MeshModifierStack& stack =
      it != m_ModifierStacks.end() ? it->second : empty;
  return SaveMeshModifierStackToFile(stack, path);
}

bool ViewportPanel::LoadSelectedModifierStackFromFile(
    const std::string& path) {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  MeshModifierStack loaded;
  if (!LoadMeshModifierStackFromFile(path, loaded)) return false;
  m_ModifierStacks[static_cast<uint64>(selected->GetID())] =
      std::move(loaded);
  return true;
}

bool ViewportPanel::SelectAllMeshSubElements() {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto hits = EnumerateSubElements(*mesh, m_SelectionMode);
  if (hits.empty()) return false;
  ClearSelectedSubElement();
  for (const auto& hit : hits) AddSelectedSubElement(hit);
  return true;
}

bool ViewportPanel::ClearMeshSubElementSelection() {
  const bool hadSelection =
      !m_SubElementSelection.empty() ||
      m_SubSelection.mode != SelectionMode::Object;
  ClearSelectedSubElement();
  return hadSelection;
}

bool ViewportPanel::InvertMeshSubElementSelection() {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto all = EnumerateSubElements(*mesh, m_SelectionMode);
  if (all.empty()) return false;
  const auto wasSelected = [this](const SubElementHit& hit) {
    return std::any_of(m_SubElementSelection.begin(),
                       m_SubElementSelection.end(),
                       [&hit](const SubElementHit& s) {
                         return s.mode == hit.mode && s.index == hit.index &&
                                s.triangle == hit.triangle;
                       });
  };
  std::vector<SubElementHit> inverted;
  for (const auto& hit : all) {
    if (!wasSelected(hit)) inverted.push_back(hit);
  }
  ClearSelectedSubElement();
  for (const auto& hit : inverted) AddSelectedSubElement(hit);
  return true;
}

bool ViewportPanel::SelectMeshFacesByMaterial(uint32 materialIndex) {
  auto selected = m_SelectedObject.lock();
  if (!selected || m_SelectionMode != SelectionMode::Face) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const size_t faceCount = mesh->GetIndices().size() / 3;
  std::vector<uint32> faces;
  if (!FindMeshFacesByMaterial(*mesh, materialIndex, faces)) return false;
  ClearSelectedSubElement();
  for (uint32 face : faces) {
    if (face < faceCount)
      AddSelectedSubElement({SelectionMode::Face, face, face, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshBoundary() {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSelectionElements elements;
  if (!FindMeshBoundarySelection(*mesh, elements)) return false;
  const std::vector<uint32>& ids = elements.ForMode(m_SelectionMode);
  if (ids.empty()) return false;
  ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshNonManifold() {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSelectionElements elements;
  if (!FindMeshNonManifoldSelection(*mesh, elements)) return false;
  const std::vector<uint32>& ids = elements.ForMode(m_SelectionMode);
  if (ids.empty()) return false;
  ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshLooseVertices() {
  if (m_SelectionMode != SelectionMode::Vertex) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSelectionElements elements;
  if (!FindMeshLooseSelection(*mesh, elements) || elements.vertices.empty())
    return false;
  ClearSelectedSubElement();
  for (uint32 v : elements.vertices)
    AddSelectedSubElement({SelectionMode::Vertex, v, 0, 0.0f});
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshFacesByNormal(const Vec3& referenceNormal,
                                            float maxAngleDegrees) {
  if (m_SelectionMode != SelectionMode::Face) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> faces;
  if (!FindMeshFacesByNormal(*mesh, referenceNormal, maxAngleDegrees, faces))
    return false;
  ClearSelectedSubElement();
  for (uint32 face : faces)
    AddSelectedSubElement({SelectionMode::Face, face, face, 0.0f});
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshFacesByArea(float minArea, float maxArea) {
  if (m_SelectionMode != SelectionMode::Face) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> faces;
  if (!FindMeshFacesByArea(*mesh, minArea, maxArea, faces)) return false;
  ClearSelectedSubElement();
  for (uint32 face : faces)
    AddSelectedSubElement({SelectionMode::Face, face, face, 0.0f});
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshShortestVertexPath(uint32 startVertex,
                                                 uint32 endVertex,
                                                 bool additive) {
  if (m_SelectionMode != SelectionMode::Vertex) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> path;
  if (!FindMeshShortestVertexPath(*mesh, startVertex, endVertex, path))
    return false;
  if (!additive) ClearSelectedSubElement();
  for (uint32 vertex : path)
    AddSelectedSubElement(
        {SelectionMode::Vertex, vertex, vertex, 0.0f});
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshShortestPathBetweenSelected() {
  if (m_SelectionMode != SelectionMode::Vertex) return false;
  if (m_SubSelection.mode != SelectionMode::Vertex) return false;
  const uint32 active = m_SubSelection.index;
  bool hasStart = false;
  uint32 start = 0;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Vertex) continue;
    if (hit.index == active) continue;
    start = hit.index;
    hasStart = true;
    break;
  }
  if (!hasStart) return false;
  return SelectMeshShortestVertexPath(start, active, false);
}

bool ViewportPanel::ComputeSelectedMeshStatistics(
    MeshStatistics& outStats) const {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  return ComputeMeshStatistics(*mesh, outStats);
}

bool ViewportPanel::SelectMeshInteriorFaces() {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSelectionElements elements;
  if (!FindMeshInteriorFaces(*mesh, elements)) return false;
  const std::vector<uint32>& ids = elements.ForMode(m_SelectionMode);
  if (ids.empty()) return false;
  ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshRandomElements(float32 fraction, uint32 seed) {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSelectionElements elements;
  if (!FindMeshRandomSelection(*mesh, m_SelectionMode, fraction, seed,
                               elements))
    return false;
  const std::vector<uint32>& ids = elements.ForMode(m_SelectionMode);
  if (ids.empty()) return false;
  ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::RemoveSelectedMeshDegenerateFaces() {
  return ApplyMeshEdit(
      [](Mesh& m) { return RemoveDegenerateMeshFaces(m); }, true);
}

bool ViewportPanel::RemoveSelectedMeshDuplicateFaces() {
  return ApplyMeshEdit(
      [](Mesh& m) { return RemoveDuplicateMeshFaces(m); }, true);
}

bool ViewportPanel::RemoveSelectedMeshInteriorFaces() {
  return ApplyMeshEdit(
      [](Mesh& m) { return RemoveMeshInteriorFaces(m); }, true);
}

bool ViewportPanel::CleanupSelectedMesh(const MeshCleanupOptions& options) {
  return ApplyMeshEdit([&](Mesh& m) { return CleanupMesh(m, options); },
                       true);
}

bool ViewportPanel::DecimateSelectedMesh(float cellSize) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return DecimateMeshByClustering(m, cellSize); }, true);
}

bool ViewportPanel::RemoveSmallSelectedMeshComponents(uint32 minVertices) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return RemoveSmallMeshComponents(m, minVertices); },
      true);
}

bool ViewportPanel::KeepLargestSelectedMeshComponent() {
  return ApplyMeshEdit(
      [](Mesh& m) { return KeepLargestMeshComponent(m); }, true);
}

bool ViewportPanel::SeparateSelectedMeshLooseParts() {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh || !m_SeparateLoosePartsCallback) return false;
  Mesh base;
  std::vector<Mesh> parts;
  if (!SeparateMeshLooseParts(*mesh, base, parts)) return false;
  const std::string suggestedBaseName = selected->GetName() + " Part";
  if (!m_SeparateLoosePartsCallback(parts, suggestedBaseName)) return false;

  MeshGeometryData before = CaptureMeshGeometry(*mesh);
  *mesh = std::move(base);
  MeshGeometryData after = CaptureMeshGeometry(*mesh);
  UndoManager::Get().GetGlobalStack().PushCommand(
      std::make_unique<MeshGeometryChangeCommand>(
          static_cast<uint64>(selected->GetID()), selected->GetName(),
          std::move(before), std::move(after)));
  if (m_SelectedObject.lock() == selected) ClearSelectedSubElement();
  return true;
}

bool ViewportPanel::SeparateSelectedMeshByMaterial() {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh || !m_SeparateLoosePartsCallback) return false;
  Mesh base;
  std::vector<Mesh> parts;
  if (!SeparateMeshByMaterial(*mesh, base, parts)) return false;
  const std::string suggestedBaseName = selected->GetName() + " Mat";
  if (!m_SeparateLoosePartsCallback(parts, suggestedBaseName)) return false;

  MeshGeometryData before = CaptureMeshGeometry(*mesh);
  *mesh = std::move(base);
  MeshGeometryData after = CaptureMeshGeometry(*mesh);
  UndoManager::Get().GetGlobalStack().PushCommand(
      std::make_unique<MeshGeometryChangeCommand>(
          static_cast<uint64>(selected->GetID()), selected->GetName(),
          std::move(before), std::move(after)));
  if (m_SelectedObject.lock() == selected) ClearSelectedSubElement();
  return true;
}

bool ViewportPanel::CanJoinSelectedMeshObjects() const {
  std::vector<GameObject*> unique;
  for (const auto& weak : m_Selection) {
    auto obj = weak.lock();
    if (!obj) continue;
    if (std::find(unique.begin(), unique.end(), obj.get()) == unique.end())
      unique.push_back(obj.get());
  }
  if (unique.size() < 2u) return false;
  auto active = m_SelectedObject.lock();
  if (!active) return false;
  bool activeFound = false;
  for (GameObject* obj : unique)
    if (obj == active.get()) activeFound = true;
  if (!activeFound) return false;
  for (GameObject* obj : unique) {
    auto* mc = obj->GetComponent<MeshComponent>();
    if (!mc || !mc->HasMesh()) return false;
    auto mesh = mc->GetMesh();
    if (!mesh || !mesh->IsValid() || !ValidateMeshIndices(*mesh))
      return false;
    if (obj != active.get() && !obj->GetChildren().empty()) return false;
  }
  return true;
}

bool ViewportPanel::JoinSelectedMeshObjects() {
  if (!m_SceneJoinCallback || !CanJoinSelectedMeshObjects()) return false;
  return m_SceneJoinCallback();
}

bool ViewportPanel::CanApplySelectedMeshTransform() const {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  if (!mc || !mc->HasMesh()) return false;
  auto mesh = mc->GetMesh();
  if (!mesh || !ValidateMeshIndices(*mesh) ||
      mesh->GetVertices().empty())
    return false;
  const Mat4 local = selected->GetTransform().GetLocalMatrix();
  return !IsIdentityMat4(local);
}

bool ViewportPanel::ApplySelectedMeshTransform() {
  if (!CanApplySelectedMeshTransform()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const Mat4 local = selected->GetTransform().GetLocalMatrix();
  Mesh baked = *mesh;
  if (!BakeTransformIntoMesh(baked, local)) return false;

  TransformChangeCommand::Entry transformEntry =
      TransformChangeCommand::Capture(*selected);
  MeshGeometryData beforeMesh = CaptureMeshGeometry(*mesh);
  MeshGeometryData afterMesh = CaptureMeshGeometry(baked);
  selected->GetTransform().SetPosition(0.0f, 0.0f, 0.0f);
  selected->GetTransform().SetRotationQuat(Quat(0.0f, 0.0f, 0.0f, 1.0f));
  selected->GetTransform().SetScale(Vec3(1.0f, 1.0f, 1.0f));
  TransformChangeCommand::Entry afterTransform =
      TransformChangeCommand::Capture(*selected);
  transformEntry.newValue = afterTransform.newValue;
  *mesh = std::move(baked);

  auto& stack = UndoManager::Get().GetGlobalStack();
  stack.PushCommand(std::make_unique<TransformChangeCommand>(
      std::vector<TransformChangeCommand::Entry>{transformEntry}));
  stack.PushCommand(std::make_unique<MeshGeometryChangeCommand>(
      static_cast<uint64>(selected->GetID()), selected->GetName(),
      std::move(beforeMesh), std::move(afterMesh)));
  ClearSelectedSubElement();
  return true;
}

bool ViewportPanel::ResetSelectedObjectTransform() {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  const Vec3 position = selected->GetTransform().GetPosition();
  const Vec3 scale = selected->GetTransform().GetScale();
  const bool isIdentity =
      position.x == 0.0f && position.y == 0.0f && position.z == 0.0f &&
      scale.x == 1.0f && scale.y == 1.0f && scale.z == 1.0f &&
      selected->GetTransform().GetRotationQuat() ==
          Quat(0.0f, 0.0f, 0.0f, 1.0f);
  if (isIdentity) return false;
  TransformChangeCommand::Entry entry =
      TransformChangeCommand::Capture(*selected);
  selected->GetTransform().SetPosition(0.0f, 0.0f, 0.0f);
  selected->GetTransform().SetRotationQuat(Quat(0.0f, 0.0f, 0.0f, 1.0f));
  selected->GetTransform().SetScale(Vec3(1.0f, 1.0f, 1.0f));
  TransformChangeCommand::Entry after =
      TransformChangeCommand::Capture(*selected);
  entry.newValue = after.newValue;
  UndoManager::Get().GetGlobalStack().PushCommand(
      std::make_unique<TransformChangeCommand>(
          std::vector<TransformChangeCommand::Entry>{entry}));
  return true;
}

bool ViewportPanel::CanSetSelectedMeshOrigin() const {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  if (!mc || !mc->HasMesh()) return false;
  auto mesh = mc->GetMesh();
  return mesh && ValidateMeshIndices(*mesh) &&
         !mesh->GetVertices().empty();
}

bool ViewportPanel::SetSelectedMeshOriginToLocalPoint(
    const Vec3& localOrigin) {
  if (!IsFiniteVec3(localOrigin) || !CanSetSelectedMeshOrigin()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  Mesh shifted = *mesh;
  if (!ShiftMeshToLocalOrigin(shifted, localOrigin)) return false;
  Vec3 localShift;
  if (!ComputeMeshOriginLocalShift(selected->GetTransform().GetLocalMatrix(),
                                   localOrigin, localShift))
    return false;
  const Vec3 oldPosition = selected->GetTransform().GetPosition();
  const Vec3 newPosition(oldPosition.x + localShift.x,
                         oldPosition.y + localShift.y,
                         oldPosition.z + localShift.z);
  if (!IsFiniteVec3(newPosition)) return false;

  TransformChangeCommand::Entry transformEntry =
      TransformChangeCommand::Capture(*selected);
  MeshGeometryData beforeMesh = CaptureMeshGeometry(*mesh);
  MeshGeometryData afterMesh = CaptureMeshGeometry(shifted);
  selected->GetTransform().SetPosition(newPosition);
  *mesh = std::move(shifted);
  TransformChangeCommand::Entry afterTransform =
      TransformChangeCommand::Capture(*selected);
  transformEntry.newValue = afterTransform.newValue;

  auto& stack = UndoManager::Get().GetGlobalStack();
  stack.PushCommand(std::make_unique<TransformChangeCommand>(
      std::vector<TransformChangeCommand::Entry>{transformEntry}));
  stack.PushCommand(std::make_unique<MeshGeometryChangeCommand>(
      static_cast<uint64>(selected->GetID()), selected->GetName(),
      std::move(beforeMesh), std::move(afterMesh)));
  ClearSelectedSubElement();
  return true;
}

bool ViewportPanel::SetSelectedMeshOriginToGeometry() {
  if (!CanSetSelectedMeshOrigin()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  Vec3 center(0.0f, 0.0f, 0.0f);
  if (!ComputeMeshBoundsCenter(*mesh, center)) return false;
  return SetSelectedMeshOriginToLocalPoint(center);
}

bool ViewportPanel::SetSelectedMeshOriginToCursor() {
  if (!CanSetSelectedMeshOrigin()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  const Vec3 localCursor =
      selected->GetTransform().WorldToLocal(m_CursorPosition);
  if (!IsFiniteVec3(localCursor)) return false;
  return SetSelectedMeshOriginToLocalPoint(localCursor);
}

bool ViewportPanel::SelectMeshSharpEdges(float thresholdDegrees,
                                         bool includeBoundary) {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  MeshSelectionElements elements;
  if (!FindMeshSharpEdges(*mesh, thresholdDegrees, elements,
                          includeBoundary))
    return false;
  const std::vector<uint32>& ids = elements.ForMode(m_SelectionMode);
  if (ids.empty()) return false;
  ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshLinkedFlatFaces(float maxAngleDegrees) {
  if (m_SelectionMode != SelectionMode::Face) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  uint32 seedFace = 0;
  bool hasSeed = false;
  if (m_SubSelection.mode == SelectionMode::Face) {
    seedFace = m_SubSelection.triangle;
    hasSeed = true;
  } else {
    for (const SubElementHit& hit : m_SubElementSelection) {
      if (hit.mode == SelectionMode::Face) {
        seedFace = hit.triangle;
        hasSeed = true;
        break;
      }
    }
  }
  if (!hasSeed) return false;
  std::vector<uint32> faces;
  if (!FindMeshLinkedFlatFaces(*mesh, seedFace, maxAngleDegrees, faces))
    return false;
  if (faces.empty()) return false;
  ClearSelectedSubElement();
  for (uint32 face : faces)
    AddSelectedSubElement({SelectionMode::Face, face, face, 0.0f});
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::RipSelectedMeshVertices(const Vec3& ripOffset) {
  if (m_SelectionMode != SelectionMode::Vertex ||
      !CanEditSelectedMeshElement())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> vertices;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Vertex) continue;
    if (std::find(vertices.begin(), vertices.end(), hit.index) ==
        vertices.end())
      vertices.push_back(hit.index);
  }
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return RipMeshVertices(m, vertices, ripOffset); },
      true);
}

bool ViewportPanel::MergeSelectedMeshVerticesToActive() {
  if (m_SelectionMode != SelectionMode::Vertex ||
      !CanEditSelectedMeshElement())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  uint32 targetVertex = 0;
  bool hasTarget = false;
  if (m_SubSelection.mode == SelectionMode::Vertex) {
    targetVertex = m_SubSelection.index;
    hasTarget = true;
  } else {
    for (const SubElementHit& hit : m_SubElementSelection) {
      if (hit.mode == SelectionMode::Vertex) {
        targetVertex = hit.index;
        hasTarget = true;
        break;
      }
    }
  }
  if (!hasTarget) return false;
  std::vector<uint32> vertices;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Vertex) continue;
    if (std::find(vertices.begin(), vertices.end(), hit.index) ==
        vertices.end())
      vertices.push_back(hit.index);
  }
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return MergeMeshVerticesToTarget(m, vertices, targetVertex);
      },
      true);
}

bool ViewportPanel::SelectMeshSubElementsInScreenRect(
    const Mat4& viewProjection, float viewportWidth, float viewportHeight,
    float minX, float minY, float maxX, float maxY, bool additive,
    bool fullyInside) {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> ids;
  if (!Engine::SelectMeshSubElementsInScreenRect(
          *mesh, selected->GetTransform().GetWorldMatrix(), viewProjection,
          viewportWidth, viewportHeight, minX, minY, maxX, maxY,
          m_SelectionMode, ids, fullyInside))
    return false;
  if (!additive) ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshSubElementsInScreenCircle(
    const Mat4& viewProjection, float viewportWidth, float viewportHeight,
    float centerX, float centerY, float radius, bool additive,
    bool fullyInside) {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> ids;
  if (!Engine::SelectMeshSubElementsInScreenCircle(
          *mesh, selected->GetTransform().GetWorldMatrix(), viewProjection,
          viewportWidth, viewportHeight, centerX, centerY, radius,
          m_SelectionMode, ids, fullyInside))
    return false;
  if (!additive) ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

bool ViewportPanel::SelectMeshSubElementsInScreenLasso(
    const Mat4& viewProjection, float viewportWidth, float viewportHeight,
    const std::vector<Vec2>& lassoPoints, bool additive, bool fullyInside) {
  if (m_SelectionMode == SelectionMode::Object) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<uint32> ids;
  if (!Engine::SelectMeshSubElementsInScreenLasso(
          *mesh, selected->GetTransform().GetWorldMatrix(), viewProjection,
          viewportWidth, viewportHeight, lassoPoints, m_SelectionMode, ids,
          fullyInside))
    return false;
  if (!additive) ClearSelectedSubElement();
  for (uint32 id : ids) {
    if (m_SelectionMode == SelectionMode::Vertex)
      AddSelectedSubElement({SelectionMode::Vertex, id, 0, 0.0f});
    else if (m_SelectionMode == SelectionMode::Edge)
      AddSelectedSubElement({SelectionMode::Edge, id, id / 3u, 0.0f});
    else if (m_SelectionMode == SelectionMode::Face)
      AddSelectedSubElement({SelectionMode::Face, id, id, 0.0f});
  }
  return !m_SubElementSelection.empty();
}

namespace {
// Corner vertex indices of a sub-element hit (1 for a vertex, 2 for an edge,
// 3 for a face).
std::vector<uint32> SubElementCornerVertices(const Mesh& mesh,
                                             const ViewportPanel::SubElementHit& hit) {
  std::vector<uint32> out;
  const auto& indices = mesh.GetIndices();
  if (hit.mode == SelectionMode::Vertex) {
    if (hit.index < mesh.GetVertexCount()) out.push_back(hit.index);
  } else if (hit.mode == SelectionMode::Edge) {
    const size_t face = hit.index / 3;
    const size_t edge = hit.index % 3;
    if (face < indices.size() / 3) {
      out.push_back(indices[face * 3 + edge]);
      out.push_back(indices[face * 3 + (edge + 1) % 3]);
    }
  } else if (hit.mode == SelectionMode::Face) {
    const size_t face = hit.triangle;
    if (face < indices.size() / 3) {
      for (size_t corner = 0; corner < 3; ++corner)
        out.push_back(indices[face * 3 + corner]);
    }
  }
  return out;
}

// Number of shared corner vertices required for adjacency.
size_t RequiredSharedVertices(SelectionMode mode) {
  return mode == SelectionMode::Face ? 2u : 1u;
}
} // namespace

bool ViewportPanel::GrowMeshSubElementSelection() {
  auto selected = m_SelectedObject.lock();
  if (!selected || m_SubElementSelection.empty()) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto all = EnumerateSubElements(*mesh, m_SelectionMode);
  if (all.empty()) return false;
  const size_t required = RequiredSharedVertices(m_SelectionMode);

  std::unordered_set<uint32> selectedVertices;
  for (const auto& hit : m_SubElementSelection) {
    for (uint32 v : SubElementCornerVertices(*mesh, hit))
      selectedVertices.insert(v);
  }
  const auto isSelected = [this](const SubElementHit& hit) {
    return std::any_of(m_SubElementSelection.begin(),
                       m_SubElementSelection.end(),
                       [&hit](const SubElementHit& s) {
                         return s.mode == hit.mode && s.index == hit.index &&
                                s.triangle == hit.triangle;
                       });
  };
  std::vector<SubElementHit> added;
  if (m_SelectionMode == SelectionMode::Vertex) {
    // A vertex grows to the vertices connected to it by a mesh edge (a
    // neighbour never shares the same corner index).
    std::unordered_map<uint32, std::unordered_set<uint32>> adjacency;
    const auto& indices = mesh->GetIndices();
    for (size_t face = 0; face + 2 < indices.size(); face += 3) {
      for (int e = 0; e < 3; ++e) {
        const uint32 a = indices[face + e];
        const uint32 b = indices[face + (e + 1) % 3];
        adjacency[a].insert(b);
        adjacency[b].insert(a);
      }
    }
    for (const auto& hit : all) {
      if (isSelected(hit)) continue;
      for (uint32 neighbour : adjacency[hit.index]) {
        if (selectedVertices.count(neighbour)) {
          added.push_back(hit);
          break;
        }
      }
    }
    if (added.empty()) return false;
    for (const auto& hit : added) AddSelectedSubElement(hit);
    return true;
  }
  for (const auto& hit : all) {
    if (isSelected(hit)) continue;
    size_t shared = 0;
    for (uint32 v : SubElementCornerVertices(*mesh, hit)) {
      if (selectedVertices.count(v)) ++shared;
    }
    if (shared >= required) added.push_back(hit);
  }
  if (added.empty()) return false;
  for (const auto& hit : added) AddSelectedSubElement(hit);
  return true;
}

bool ViewportPanel::ShrinkMeshSubElementSelection() {
  auto selected = m_SelectedObject.lock();
  if (!selected || m_SubElementSelection.empty()) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto all = EnumerateSubElements(*mesh, m_SelectionMode);
  if (all.empty()) return false;
  const auto& indices = mesh->GetIndices();
  const auto isSelected = [this](const SubElementHit& hit) {
    return std::any_of(m_SubElementSelection.begin(),
                       m_SubElementSelection.end(),
                       [&hit](const SubElementHit& s) {
                         return s.mode == hit.mode && s.index == hit.index &&
                                s.triangle == hit.triangle;
                       });
  };
  const auto edgeKey = [](uint32 a, uint32 b) {
    return (static_cast<uint64>((std::min)(a, b)) << 32) |
           static_cast<uint64>((std::max)(a, b));
  };

  // Vertex adjacency from the triangle edges, plus the edges owned by
  // unselected faces: a face is on the border when it shares an edge with an
  // unselected face, a vertex/edge when it touches an unselected vertex.
  std::unordered_map<uint32, std::unordered_set<uint32>> adjacency;
  for (size_t face = 0; face + 2 < indices.size(); face += 3) {
    for (int e = 0; e < 3; ++e) {
      const uint32 a = indices[face + e];
      const uint32 b = indices[face + (e + 1) % 3];
      adjacency[a].insert(b);
      adjacency[b].insert(a);
    }
  }
  std::unordered_set<uint32> selectedVertices;
  for (const auto& hit : m_SubElementSelection) {
    for (uint32 v : SubElementCornerVertices(*mesh, hit))
      selectedVertices.insert(v);
  }
  std::unordered_set<uint64> unselectedFaceEdges;
  if (m_SelectionMode == SelectionMode::Face) {
    for (const auto& hit : all) {
      if (isSelected(hit)) continue;
      const size_t face = hit.triangle;
      for (int e = 0; e < 3; ++e) {
        unselectedFaceEdges.insert(
            edgeKey(indices[face * 3 + e], indices[face * 3 + (e + 1) % 3]));
      }
    }
  }

  std::vector<SubElementHit> kept;
  for (const auto& hit : m_SubElementSelection) {
    const auto corners = SubElementCornerVertices(*mesh, hit);
    bool boundary = false;
    if (m_SelectionMode == SelectionMode::Face) {
      for (size_t e = 0; e < corners.size() && !boundary; ++e) {
        boundary = unselectedFaceEdges.count(
                       edgeKey(corners[e], corners[(e + 1) % corners.size()])) >
                   0;
      }
    } else {
      for (uint32 v : corners) {
        for (uint32 neighbour : adjacency[v]) {
          if (!selectedVertices.count(neighbour)) {
            boundary = true;
            break;
          }
        }
        if (boundary) break;
      }
    }
    if (!boundary) kept.push_back(hit);
  }
  if (kept.size() == m_SubElementSelection.size()) return false;
  ClearSelectedSubElement();
  for (const auto& hit : kept) AddSelectedSubElement(hit);
  return true;
}

bool ViewportPanel::ConnectSelectedMeshVertices() {
  if (m_SelectionMode != SelectionMode::Vertex ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> vertices;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Vertex) continue;
    if (std::find(vertices.begin(), vertices.end(), hit.index) ==
        vertices.end())
      vertices.push_back(hit.index);
  }
  if (vertices.size() != 3) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return ConnectMeshVertices(m, vertices); }, true);
}

bool ViewportPanel::DeleteLooseSelectedMeshVertices() {
  return ApplyMeshEdit([&](Mesh& m) { return RemoveLooseMeshVertices(m); },
                       true);
}

bool ViewportPanel::SelectLinkedMeshSubElements() {
  if (m_SubElementSelection.empty()) return false;
  bool changed = false;
  while (GrowMeshSubElementSelection()) changed = true;
  return changed;
}

bool ViewportPanel::SelectMeshEdgeLoop() {
  if (m_SelectionMode != SelectionMode::Edge ||
      m_SubElementSelection.empty())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  uint32 seedA = 0, seedB = 0;
  if (!MeshEdgeEndpointsForElement(*mesh, m_SubElementSelection[0].index,
                                   seedA, seedB))
    return false;
  const auto loop = FindMeshEdgeLoop(*mesh, seedA, seedB);
  if (loop.empty()) return false;
  const auto key = [](uint32 x, uint32 y) {
    return (static_cast<uint64>((std::min)(x, y)) << 32) |
           static_cast<uint64>((std::max)(x, y));
  };
  std::unordered_set<uint64> loopKeys;
  for (const auto& [x, y] : loop) loopKeys.insert(key(x, y));
  const auto& indices = mesh->GetIndices();
  const uint32 faces = static_cast<uint32>(indices.size() / 3);
  std::vector<SubElementHit> hits;
  for (uint32 f = 0; f < faces; ++f) {
    for (uint32 e = 0; e < 3; ++e) {
      const uint32 a = indices[f * 3 + e];
      const uint32 b = indices[f * 3 + (e + 1) % 3];
      if (loopKeys.count(key(a, b)))
        hits.push_back({SelectionMode::Edge, f * 3 + e, f, 0.0f});
    }
  }
  if (hits.empty()) return false;
  for (const auto& hit : hits) AddSelectedSubElement(hit);
  return true;
}

bool ViewportPanel::SmoothSelectedMeshVertices(float factor) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return SmoothMeshVertices(m, vertices, factor); },
      false);
}

bool ViewportPanel::ApplySelectionModeShortcut(int digit) {
  SelectionMode mode = SelectionMode::Object;
  switch (digit) {
    case 1: mode = SelectionMode::Vertex; break;
    case 2: mode = SelectionMode::Edge; break;
    case 3: mode = SelectionMode::Face; break;
    case 4: mode = SelectionMode::Object; break;
    default: return false;
  }
  if (mode == m_SelectionMode) return false;
  ClearSelectedSubElement();
  SetSelectionMode(mode);
  return true;
}

bool ViewportPanel::ExtrudeSelectedMeshEdges(float distance) {
  if (m_SelectionMode != SelectionMode::Edge ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> edges;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Edge) continue;
    if (std::find(edges.begin(), edges.end(), hit.index) == edges.end())
      edges.push_back(hit.index);
  }
  if (edges.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return ExtrudeMeshBoundaryEdges(m, edges, distance); },
      true);
}

bool ViewportPanel::SetSelectedMeshVertexColor(const Vec4& color) {
  if (!CanEditSelectedMeshElement()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  const auto vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return SetMeshVertexColor(m, vertices, color); }, false);
}

bool ViewportPanel::InvertSelectedMeshVertexColors(bool invertAlpha) {
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh || !ValidateMeshIndices(*mesh)) return false;
  // Prefer the sub-element selection; fall back to every referenced
  // vertex when no sub-element is picked (mainstream "invert all").
  std::vector<uint32> vertices = SelectedVertexIndices(*mesh);
  if (vertices.empty()) {
    vertices.reserve(mesh->GetVertices().size());
    for (uint32 index : mesh->GetIndices())
      if (std::find(vertices.begin(), vertices.end(), index) ==
          vertices.end())
        vertices.push_back(index);
  }
  if (vertices.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) {
        return InvertMeshVertexColors(m, vertices, invertAlpha);
      },
      true);
}

bool ViewportPanel::FlipSelectedMeshUvs(bool horizontal) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return FlipMeshUvs(m, horizontal); }, false);
}

bool ViewportPanel::RotateSelectedMeshUvs(float degrees) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return RotateMeshUvs(m, degrees); }, false);
}

bool ViewportPanel::SnapSelectedMeshUvsToGrid(float grid) {
  return ApplyMeshEdit([&](Mesh& m) { return SnapMeshUvsToGrid(m, grid); },
                       false);
}

bool ViewportPanel::NormalizeSelectedMeshUvs(float padding) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return NormalizeMeshUvs(m, padding); }, false);
}

bool ViewportPanel::DuplicateSelectedMeshFaces() {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit([&](Mesh& m) { return DuplicateMeshFaces(m, faces); },
                       true);
}

bool ViewportPanel::SeparateSelectedMeshFaces() {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh || !m_SeparateMeshCallback) return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  Mesh separated;
  Mesh remaining;
  if (!SeparateMeshFaces(*mesh, faces, separated, remaining)) return false;
  const std::string suggestedName = selected->GetName() + " Separated";
  if (!m_SeparateMeshCallback(separated, suggestedName)) return false;

  MeshGeometryData before = CaptureMeshGeometry(*mesh);
  *mesh = std::move(remaining);
  MeshGeometryData after = CaptureMeshGeometry(*mesh);
  UndoManager::Get().GetGlobalStack().PushCommand(
      std::make_unique<MeshGeometryChangeCommand>(
          static_cast<uint64>(selected->GetID()), selected->GetName(),
          std::move(before), std::move(after)));
  if (m_SelectedObject.lock() == selected) ClearSelectedSubElement();
  return true;
}

bool ViewportPanel::BoxProjectSelectedMeshUvs(float tileSize) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return BoxProjectMeshUvs(m, tileSize); }, false);
}

bool ViewportPanel::PlanarProjectSelectedMeshUvs(UvProjectionAxis axis,
                                                 float tileSize) {
  return ApplyMeshEdit(
      [&](Mesh& m) { return PlanarProjectMeshUvs(m, axis, tileSize); }, false);
}

bool ViewportPanel::InsetSelectedMeshFaces(float fraction) {
  if (m_SelectionMode != SelectionMode::Face ||
      !CanEditSelectedMeshElement())
    return false;
  std::vector<uint32> faces;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Face) continue;
    if (std::find(faces.begin(), faces.end(), hit.triangle) == faces.end())
      faces.push_back(hit.triangle);
  }
  if (faces.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return InsetMeshFaces(m, faces, fraction); }, true);
}

bool ViewportPanel::SplitSelectedMeshEdge() {
  if (m_SelectionMode != SelectionMode::Edge ||
      !CanEditSelectedMeshElement())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  std::vector<std::pair<uint32, uint32>> edges;
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Edge) continue;
    uint32 a = 0, b = 0;
    if (!MeshEdgeEndpointsForElement(*mesh, hit.index, a, b)) continue;
    const auto key = std::make_pair((std::min)(a, b), (std::max)(a, b));
    if (std::find(edges.begin(), edges.end(), key) == edges.end())
      edges.push_back(key);
  }
  if (edges.empty()) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return SplitMeshEdges(m, edges); }, true);
}

bool ViewportPanel::CanSaveSelectedMeshAsset() const {
  if (!m_SaveMeshAssetCallback) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  return mc && mc->HasMesh();
}

bool ViewportPanel::SaveSelectedMeshAsset() {
  if (!CanSaveSelectedMeshAsset()) return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  return m_SaveMeshAssetCallback(*selected);
}

bool ViewportPanel::LoopCutSelectedMeshEdge() {
  if (m_SelectionMode != SelectionMode::Edge ||
      !CanEditSelectedMeshElement())
    return false;
  auto selected = m_SelectedObject.lock();
  if (!selected) return false;
  auto* mc = selected->GetComponent<MeshComponent>();
  auto mesh = mc ? mc->GetMesh() : nullptr;
  if (!mesh) return false;
  bool found = false;
  std::pair<uint32, uint32> seed{0, 0};
  for (const SubElementHit& hit : ActiveSubElements()) {
    if (hit.mode != SelectionMode::Edge) continue;
    uint32 a = 0, b = 0;
    if (!MeshEdgeEndpointsForElement(*mesh, hit.index, a, b)) continue;
    const std::pair<uint32, uint32> key((std::min)(a, b), (std::max)(a, b));
    if (!found || key < seed) {
      seed = key;
      found = true;
    }
  }
  if (!found) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return LoopCutMeshEdges(m, seed.first, seed.second); },
      true);
}

bool ViewportPanel::FlipSelectedMeshEdge() {
  if (m_SelectionMode != SelectionMode::Edge ||
      !CanEditSelectedMeshElement())
    return false;
  uint32 edgeId = 0;
  bool hasEdge = false;
  if (m_SubSelection.mode == SelectionMode::Edge) {
    edgeId = m_SubSelection.index;
    hasEdge = true;
  } else {
    for (const SubElementHit& hit : m_SubElementSelection) {
      if (hit.mode == SelectionMode::Edge) {
        edgeId = hit.index;
        hasEdge = true;
        break;
      }
    }
  }
  if (!hasEdge) return false;
  return ApplyMeshEdit(
      [&](Mesh& m) { return FlipMeshEdge(m, edgeId); }, true);
}

void ViewportPanel::FocusOnSelected() {
  auto sel = m_SelectedObject.lock();
  if (!sel || !m_Camera)
    return;
  Vec3 center = sel->GetTransform().GetPosition();
  float32 radius = 1.0f;
  if (TryComputeFocusSphere(*sel, center, radius))
    radius = (std::max)(radius, 0.5f);
  // Same framing rule as FocusCameraOnObject (radius * 2.5), so a
  // selected object fills the view instead of a fixed 5-unit guess.
  m_Camera->SetFocusPoint(center);
  m_Camera->SetDistance(radius * 2.5f);
}

// ═══════════════════════════════════════════════════════════════
// 5. 鼠标拾取: 从 ID 附件读取像素 (GL_COLOR_ATTACHMENT1)
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::HandleMeasurePicking(int localX, int localY) {
  if (!m_MeasurePointCallback || m_Width == 0 || m_Height == 0) return;
  if (m_ResolutionScale < 1.0f && m_DisplayWidth > 0) {
    const float scaleX = (float)m_RenderWidth / (float)m_DisplayWidth;
    const float scaleY = (float)m_RenderHeight / (float)m_DisplayHeight;
    localX = (int)(localX * scaleX);
    localY = (int)(localY * scaleY);
  }
  const int pixelY = (int)m_Height - localY;
  if (localX < 0 || localX >= (int)m_Width || pixelY < 0 ||
      pixelY >= (int)m_Height)
    return;
  int32 entityId = -1;
  if (m_FBO_ID && m_GL) {
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_FBO_ID);
    m_GL->ReadBuffer(GL_COLOR_ATTACHMENT1);
    int32 eid = -1;
    m_GL->ReadPixels(localX, pixelY, 1, 1, GL_RED_INTEGER, GL_INT, &eid);
    m_GL->ReadBuffer(GL_COLOR_ATTACHMENT0);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (eid > 0 && eid <= 65535) entityId = eid;
  }
  const float ndcX = (localX / (float)m_Width) * 2.0f - 1.0f;
  const float ndcY = 1.0f - (localY / (float)m_Height) * 2.0f;
  Vec3 world;
  if (!m_MeasurePointCallback(ndcX, ndcY, entityId, world)) {
    Log::Warn("[Viewport] Measurement needs a surface hit");
    return;
  }
  if (!m_Measurement.AddPoint(world))
    Log::Warn("[Viewport] Measurement point rejected");
}

void ViewportPanel::HandleMousePicking(int localX, int localY) {
  // ── 分辨率缩放适配：将显示坐标转为渲染坐标（拾取在 FBO 的渲染空间中进行） ──
  if (m_ResolutionScale < 1.0f && m_DisplayWidth > 0) {
    float scaleX = (float)m_RenderWidth / (float)m_DisplayWidth;
    float scaleY = (float)m_RenderHeight / (float)m_DisplayHeight;
    localX = (int)(localX * scaleX);
    localY = (int)(localY * scaleY);
  }
  int pixelY = (int)m_Height - localY;
  if (localX < 0 || localX >= (int)m_Width ||
      pixelY < 0 || pixelY >= (int)m_Height ||
      !m_FBO_ID || !m_GL)
    return;

  // Mesh sub-element modes pick on the CPU against the selected
  // object's mesh instead of the entity ID attachment (9.272).
  if (m_SelectionMode != SelectionMode::Object) {
    auto selected = m_SelectedObject.lock();
    if (!selected || !m_Camera) return;
    const Mat4 viewProjection = *reinterpret_cast<const Mat4*>(
        m_Camera->GetViewProjectionMatrixPtr());
    SubElementHit hit;
    // 12 px is the axis hit radius the gizmo uses; element handles
    // are thinner, so allow a tighter 8 px.
    const bool additive = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
    if (TryPickSubElement(*selected, viewProjection,
                          static_cast<float32>(localX),
                          static_cast<float32>(localY),
                          static_cast<float32>(m_Width),
                          static_cast<float32>(m_Height),
                          m_SelectionMode, 8.0f, hit)) {
      if (additive)
        AddSelectedSubElement(hit);
      else
        SetSelectedSubElement(hit);
    } else if (!additive) {
      ClearSelectedSubElement();
    }
    return;
  }

  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_FBO_ID);
  m_GL->ReadBuffer(GL_COLOR_ATTACHMENT1);
  int32 eid = -1;
  m_GL->ReadPixels(localX, pixelY, 1, 1, GL_RED_INTEGER, GL_INT, &eid);
  m_GL->ReadBuffer(GL_COLOR_ATTACHMENT0);
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);

  if (eid > 65535) eid = -1;
  if (m_PickCallback) {
    float ndcX = (localX / (float)m_Width) * 2 - 1;
    float ndcY = 1 - (localY / (float)m_Height) * 2;
    const ImGuiIO& io = ImGui::GetIO();
    m_PickCallback(ndcX, ndcY, eid, io.KeyCtrl || io.KeyShift);
  }
}

std::vector<int32> ViewportPanel::UniqueEntityIds(const int32* pixels,
                                                  size_t count) {
  std::vector<int32> ids;
  if (!pixels) return ids;
  for (size_t i = 0; i < count; ++i) {
    const int32 id = pixels[i];
    if (id <= 0 || id > 65535) continue; // background / invalid (single-pick rule)
    if (std::find(ids.begin(), ids.end(), id) == ids.end())
      ids.push_back(id);
  }
  return ids;
}

void ViewportPanel::HandleRectPicking(const ImVec2& a, const ImVec2& b) {
  const float loX = (std::max)(m_ViewportBounds[0].x, (std::min)(a.x, b.x));
  const float loY = (std::max)(m_ViewportBounds[0].y, (std::min)(a.y, b.y));
  const float hiX = (std::min)(m_ViewportBounds[1].x, (std::max)(a.x, b.x));
  const float hiY = (std::min)(m_ViewportBounds[1].y, (std::max)(a.y, b.y));
  int x0 = static_cast<int>(loX - m_ViewportBounds[0].x);
  int y0 = static_cast<int>(loY - m_ViewportBounds[0].y);
  int x1 = static_cast<int>(hiX - m_ViewportBounds[0].x);
  int y1 = static_cast<int>(hiY - m_ViewportBounds[0].y);
  // Same display -> render space conversion as the single-pixel pick.
  if (m_ResolutionScale < 1.0f && m_DisplayWidth > 0) {
    const float scaleX = (float)m_RenderWidth / (float)m_DisplayWidth;
    const float scaleY = (float)m_RenderHeight / (float)m_DisplayHeight;
    x0 = (int)(x0 * scaleX);
    x1 = (int)(x1 * scaleX);
    y0 = (int)(y0 * scaleY);
    y1 = (int)(y1 * scaleY);
  }
  if (x1 <= x0 || y1 <= y0 || !m_FBO_ID || !m_GL) return;
  const int w = x1 - x0;
  const int h = y1 - y0;
  const int glY = (int)m_Height - y1; // GL bottom-left origin
  std::vector<int32> pixels(static_cast<size_t>(w) * h, -1);
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_FBO_ID);
  m_GL->ReadBuffer(GL_COLOR_ATTACHMENT1);
  m_GL->ReadPixels(x0, glY, w, h, GL_RED_INTEGER, GL_INT, pixels.data());
  m_GL->ReadBuffer(GL_COLOR_ATTACHMENT0);
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);

  const std::vector<int32> ids = UniqueEntityIds(pixels.data(), pixels.size());
  const ImGuiIO& io = ImGui::GetIO();
  m_MultiPickCallback(ids, io.KeyCtrl || io.KeyShift);
}

// ═══════════════════════════════════════════════════════════════
// 6. 右键上下文菜单（由 BeginPopupContextItem 驱动，不需手动判定右键）
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::HandleViewportContextMenu() {
  auto selected = m_SelectedObject.lock();
  auto drawCursorMenu = [&]() {
    if (!ImGui::BeginMenu("3D Cursor")) return;
    const bool hasSel = selected != nullptr;
    if (ImGui::MenuItem("Cursor to Selected", nullptr, false, hasSel))
      SnapCursorToSelection();
    if (ImGui::MenuItem("Cursor to Active", nullptr, false, hasSel))
      SnapCursorToActive();
    if (ImGui::MenuItem("Cursor to Median", nullptr, false, hasSel))
      SnapCursorToMedianOrigins();
    ImGui::Separator();
    if (ImGui::MenuItem("Cursor to World Origin"))
      SnapCursorToWorldOrigin();
    if (ImGui::MenuItem("Cursor to Grid"))
      SnapCursorToGrid();
    if (ImGui::MenuItem("Cursor to Selected Mesh Surface (under mouse)",
                        nullptr, false, hasSel)) {
      SnapCursorToSelectedMeshSurfaceAt(m_LastViewportMouseNdc.x,
                                        m_LastViewportMouseNdc.y);
    }
    if (hasSel) {
      ImGui::Separator();
      if (ImGui::MenuItem("Selection to 3D Cursor"))
        SelectionToCursor();
    }
    ImGui::EndMenu();
  };

  if (selected) {
    ImGui::TextDisabled("Entity: %s", selected->GetName().c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(ICON_FA_CROSSHAIRS " Focus", "F"))
      FocusOnSelected();
    const std::vector<GameObject*> roots = SelectedRootObjects();
    static const char* kAxes[3] = {"X", "Y", "Z"};
    static const char* kAlignModes[3] = {"Min", "Center", "Max"};
    if (ImGui::BeginMenu("Align")) {
      for (int axis = 0; axis < 3; ++axis) {
        for (int mode = 0; mode < 3; ++mode) {
          char label[48];
          std::snprintf(label, sizeof(label), "%s %s", kAlignModes[mode], kAxes[axis]);
          if (ImGui::MenuItem(label))
            AlignSelection(static_cast<SelectionAlignAxis>(axis),
                           static_cast<SelectionAlignMode>(mode), false);
        }
        if (axis < 2) ImGui::Separator();
      }
      ImGui::Separator();
      if (ImGui::BeginMenu("To Active", roots.size() > 1)) {
        for (int axis = 0; axis < 3; ++axis) {
          for (int mode = 0; mode < 3; ++mode) {
            char label[48];
            std::snprintf(label, sizeof(label), "%s %s", kAlignModes[mode], kAxes[axis]);
            if (ImGui::MenuItem(label))
              AlignSelection(static_cast<SelectionAlignAxis>(axis),
                             static_cast<SelectionAlignMode>(mode), true);
          }
          if (axis < 2) ImGui::Separator();
        }
        ImGui::EndMenu();
      }
      if (ImGui::MenuItem("Rotation to Active", nullptr, false, roots.size() > 1))
        AlignSelectionRotationToActive();
      if (ImGui::MenuItem("Scale to Active", nullptr, false, roots.size() > 1))
        AlignSelectionScaleToActive();
      if (ImGui::MenuItem("Selection to Active", nullptr, false,
                          roots.size() > 1))
        SnapSelectionToActive();
      ImGui::EndMenu();
    }
    if (roots.size() >= 3 && ImGui::BeginMenu("Distribute")) {
      const bool enough = roots.size() >= 3;
      for (int axis = 0; axis < 3; ++axis) {
        char centers[48];
        char gaps[48];
        std::snprintf(centers, sizeof(centers), "Centers %s", kAxes[axis]);
        std::snprintf(gaps, sizeof(gaps), "Gaps %s", kAxes[axis]);
        if (ImGui::MenuItem(centers, nullptr, false, enough))
          DistributeSelection(static_cast<SelectionAlignAxis>(axis),
                              SelectionDistributeMode::Centers);
        if (ImGui::MenuItem(gaps, nullptr, false, enough))
          DistributeSelection(static_cast<SelectionAlignAxis>(axis),
                              SelectionDistributeMode::Gaps);
        if (axis < 2) ImGui::Separator();
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Drop to Floor (Y=0)")) {
      DropSelectedObjectsToFloor(0.0f);
    }
    if (ImGui::MenuItem("Snap to Grid (1.0)")) {
      SnapSelectedObjectsToGrid(1.0f);
    }
    if (ImGui::MenuItem("Drop to Scene Surface")) {
      DropSelectedObjectsToSceneSurface();
    }
    if (ImGui::MenuItem("Isolate Selection (Local View)", "Ctrl+I")) {
      if (m_SceneIsolateCallback) m_SceneIsolateCallback();
    }
    if (ImGui::MenuItem("Hide Selection", "H")) {
      if (m_SceneHideCallback) m_SceneHideCallback();
    }
    if (ImGui::MenuItem("Show All", "Alt+H")) {
      if (m_SceneUnhideCallback) m_SceneUnhideCallback();
    }
    drawCursorMenu();
    const bool canPaste =
        m_ScenePasteCallback &&
        (!m_ScenePasteAvailableCallback || m_ScenePasteAvailableCallback());
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, m_SceneCopyCallback != nullptr)) {
      if (m_SceneCopyCallback) m_SceneCopyCallback();
    }
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, canPaste)) {
      if (m_ScenePasteCallback) m_ScenePasteCallback();
    }
    if (ImGui::MenuItem("Join Selected Objects", nullptr, false,
                        m_SceneJoinCallback && CanJoinSelectedMeshObjects())) {
      if (m_SceneJoinCallback) m_SceneJoinCallback();
    }
    if (ImGui::MenuItem("Origin to Geometry", nullptr, false,
                        CanSetSelectedMeshOrigin()))
      SetSelectedMeshOriginToGeometry();
    if (ImGui::MenuItem("Origin to 3D Cursor", nullptr, false,
                        CanSetSelectedMeshOrigin()))
      SetSelectedMeshOriginToCursor();
    if (ImGui::MenuItem("Apply Transform to Mesh", nullptr, false,
                        CanApplySelectedMeshTransform()))
      ApplySelectedMeshTransform();
    if (ImGui::MenuItem("Reset Transform", nullptr, false,
                        m_SelectedObject.lock() != nullptr)) {
      ResetSelectedObjectTransform();
    }
    if (m_SelectionMode != SelectionMode::Object &&
        ImGui::BeginMenu("Mesh Edit")) {
      const bool canEdit = CanEditSelectedMeshElement();
      if (ImGui::MenuItem("Delete Element", "Del", false, canEdit))
        DeleteSelectedMeshElements();
      if (m_SelectionMode == SelectionMode::Face) {
        if (ImGui::MenuItem("Extrude Selection (+0.5 Normal)", nullptr, false,
                            canEdit))
          ExtrudeSelectedMeshFaces(0.5f);
        if (ImGui::MenuItem("Extrude Region (+0.5 Z)", nullptr, false,
                            canEdit))
          ExtrudeSelectedMeshFaceRegion(Vec3(0.0f, 0.0f, 0.5f));
        if (ImGui::MenuItem("Inset Region 25%", nullptr, false, canEdit))
          InsetSelectedMeshFaceRegion(0.25f);
        if (ImGui::MenuItem("Separate Faces", nullptr, false, canEdit))
          SeparateSelectedMeshFaces();
        if (ImGui::BeginMenu("Spin Faces", canEdit)) {
          if (ImGui::MenuItem("Z 90 deg x4"))
            SpinSelectedMeshFaces(90.0f, 2, 4u);
          if (ImGui::MenuItem("Z 360 deg x8"))
            SpinSelectedMeshFaces(360.0f, 2, 8u);
          if (ImGui::MenuItem("X 90 deg x4"))
            SpinSelectedMeshFaces(90.0f, 0, 4u);
          if (ImGui::MenuItem("Y 90 deg x4"))
            SpinSelectedMeshFaces(90.0f, 1, 4u);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Screw Faces", canEdit)) {
          if (ImGui::MenuItem("Z 360 deg x8 (+1.0)"))
            ScrewSelectedMeshFaces(360.0f, 2, 1.0f, 8u);
          if (ImGui::MenuItem("Z 720 deg x16 (+2.0)"))
            ScrewSelectedMeshFaces(720.0f, 2, 2.0f, 16u);
          if (ImGui::MenuItem("Z 180 deg x6 (+0.5)"))
            ScrewSelectedMeshFaces(180.0f, 2, 0.5f, 6u);
          if (ImGui::MenuItem("X 360 deg x8 (+1.0)"))
            ScrewSelectedMeshFaces(360.0f, 0, 1.0f, 8u);
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Bevel Face (Inset 25%)", nullptr, false, canEdit))
          BevelSelectedMeshFaces(0.25f, 0.0f);
        if (ImGui::MenuItem("Inset Faces (25%)", nullptr, false, canEdit))
          InsetSelectedMeshFaces(0.25f);
      }
      if (m_SelectionMode == SelectionMode::Edge) {
        if (ImGui::MenuItem("Loop Cut", nullptr, false, canEdit))
          LoopCutSelectedMeshEdge();
        if (ImGui::MenuItem("Flip Edge", nullptr, false, canEdit))
          FlipSelectedMeshEdge();
        if (ImGui::MenuItem("Split Edge", nullptr, false, canEdit))
          SplitSelectedMeshEdge();
        if (ImGui::MenuItem("Collapse Edges", nullptr, false, canEdit))
          CollapseSelectedMeshEdges();
        if (ImGui::MenuItem("Subdivide Faces", nullptr, false, canEdit))
          SubdivideSelectedMeshFaces();
        if (ImGui::MenuItem("Loop Subdivide (Smooth)", nullptr, false,
                            canEdit))
          LoopSubdivideSelectedMesh();
        if (ImGui::MenuItem("Select All Sub-Elements", nullptr, false,
                            canEdit))
          SelectAllMeshSubElements();
        if (ImGui::MenuItem("Select None Sub-Elements", nullptr, false,
                            canEdit))
          ClearMeshSubElementSelection();
        if (ImGui::MenuItem("Invert Sub-Element Selection", nullptr, false,
                            canEdit))
          InvertMeshSubElementSelection();
        if (ImGui::MenuItem("Grow Sub-Element Selection", nullptr, false,
                            canEdit))
          GrowMeshSubElementSelection();
        if (ImGui::MenuItem("Shrink Sub-Element Selection", nullptr, false,
                            canEdit))
          ShrinkMeshSubElementSelection();
        if (ImGui::MenuItem("Select Linked", nullptr, false, canEdit))
          SelectLinkedMeshSubElements();
        if (ImGui::MenuItem("Select Edge Loop", nullptr, false, canEdit))
          SelectMeshEdgeLoop();
        if (ImGui::BeginMenu("Select Advanced", canEdit)) {
          if (ImGui::MenuItem("Boundary"))
            SelectMeshBoundary();
          if (ImGui::MenuItem("Non-Manifold"))
            SelectMeshNonManifold();
          if (ImGui::MenuItem("Loose Vertices"))
            SelectMeshLooseVertices();
          if (ImGui::MenuItem("Interior Faces"))
            SelectMeshInteriorFaces();
          if (ImGui::BeginMenu("Random")) {
            if (ImGui::MenuItem("25%"))
              SelectMeshRandomElements(0.25f, 1u);
            if (ImGui::MenuItem("50%"))
              SelectMeshRandomElements(0.50f, 1u);
            if (ImGui::MenuItem("75%"))
              SelectMeshRandomElements(0.75f, 1u);
            ImGui::EndMenu();
          }
          if (ImGui::BeginMenu("Sharp Edges")) {
            if (ImGui::MenuItem("30 deg"))
              SelectMeshSharpEdges(30.0f);
            if (ImGui::MenuItem("60 deg"))
              SelectMeshSharpEdges(60.0f);
            if (ImGui::MenuItem("90 deg"))
              SelectMeshSharpEdges(90.0f);
            ImGui::EndMenu();
          }
          if (ImGui::BeginMenu("Faces by Normal")) {
            if (ImGui::MenuItem("+X"))
              SelectMeshFacesByNormal(Vec3(1, 0, 0), 5.0f);
            if (ImGui::MenuItem("-X"))
              SelectMeshFacesByNormal(Vec3(-1, 0, 0), 5.0f);
            if (ImGui::MenuItem("+Y"))
              SelectMeshFacesByNormal(Vec3(0, 1, 0), 5.0f);
            if (ImGui::MenuItem("-Y"))
              SelectMeshFacesByNormal(Vec3(0, -1, 0), 5.0f);
            if (ImGui::MenuItem("+Z"))
              SelectMeshFacesByNormal(Vec3(0, 0, 1), 5.0f);
            if (ImGui::MenuItem("-Z"))
              SelectMeshFacesByNormal(Vec3(0, 0, -1), 5.0f);
            ImGui::EndMenu();
          }
          if (ImGui::BeginMenu("Faces by Area")) {
            if (ImGui::MenuItem("Small (0 - 0.25)"))
              SelectMeshFacesByArea(0.0f, 0.25f);
            if (ImGui::MenuItem("Medium (0.25 - 1)"))
              SelectMeshFacesByArea(0.25f, 1.0f);
            if (ImGui::MenuItem("Large (>= 1)"))
              SelectMeshFacesByArea(1.0f, 1e9f);
            ImGui::EndMenu();
          }
          if (ImGui::BeginMenu("Linked Flat Faces")) {
            if (ImGui::MenuItem("5 deg"))
              SelectMeshLinkedFlatFaces(5.0f);
            if (ImGui::MenuItem("15 deg"))
              SelectMeshLinkedFlatFaces(15.0f);
            if (ImGui::MenuItem("30 deg"))
              SelectMeshLinkedFlatFaces(30.0f);
            if (ImGui::MenuItem("45 deg"))
              SelectMeshLinkedFlatFaces(45.0f);
            ImGui::EndMenu();
          }
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Smooth Selected Vertices (0.5)", nullptr, false,
                            canEdit))
          SmoothSelectedMeshVertices(0.5f);
        if (ImGui::MenuItem("Extrude Edges (+0.5 Normal)", nullptr, false,
                            canEdit))
          ExtrudeSelectedMeshEdges(0.5f);
        if (ImGui::BeginMenu("Set Vertex Color", canEdit)) {
          if (ImGui::MenuItem("White")) SetSelectedMeshVertexColor(Vec4(1, 1, 1, 1));
          if (ImGui::MenuItem("Red")) SetSelectedMeshVertexColor(Vec4(1, 0, 0, 1));
          if (ImGui::MenuItem("Green")) SetSelectedMeshVertexColor(Vec4(0, 1, 0, 1));
          if (ImGui::MenuItem("Blue")) SetSelectedMeshVertexColor(Vec4(0, 0, 1, 1));
          ImGui::Separator();
          if (ImGui::MenuItem("Invert RGB"))
            InvertSelectedMeshVertexColors(false);
          if (ImGui::MenuItem("Invert RGBA"))
            InvertSelectedMeshVertexColors(true);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Select Faces by Material", canEdit)) {
          for (uint32 slot = 0; slot < 4; ++slot) {
            const std::string label = "Slot " + std::to_string(slot);
            if (ImGui::MenuItem(label.c_str()))
              SelectMeshFacesByMaterial(slot);
          }
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Merge by Distance (0.01)", nullptr, false,
                            canEdit))
          MergeSelectedMeshVerticesByDistance(0.01f);
        if (ImGui::MenuItem("Dissolve Vertices", nullptr, false, canEdit))
          DissolveSelectedMeshVertices();
        if (ImGui::MenuItem("Merge at Center", nullptr, false, canEdit))
          MergeSelectedMeshVerticesAtCenter();
        if (ImGui::MenuItem("Merge at Active Vertex", nullptr, false,
                            canEdit))
          MergeSelectedMeshVerticesToActive();
        if (ImGui::MenuItem("Shortest Path (Selected)", nullptr, false,
                            canEdit))
          SelectMeshShortestPathBetweenSelected();
        if (ImGui::MenuItem("Connect Vertices (Make Face)", nullptr, false,
                            canEdit))
          ConnectSelectedMeshVertices();
        if (ImGui::MenuItem("Delete Loose Vertices", nullptr, false, canEdit))
          DeleteLooseSelectedMeshVertices();
        if (ImGui::BeginMenu("Rip/Split Vertices", canEdit)) {
          if (ImGui::MenuItem("Split Only"))
            RipSelectedMeshVertices(Vec3(0, 0, 0));
          if (ImGui::MenuItem("Rip +X 0.2"))
            RipSelectedMeshVertices(Vec3(0.2f, 0, 0));
          if (ImGui::MenuItem("Rip +Y 0.2"))
            RipSelectedMeshVertices(Vec3(0, 0.2f, 0));
          if (ImGui::MenuItem("Rip +Z 0.2"))
            RipSelectedMeshVertices(Vec3(0, 0, 0.2f));
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Mesh Cleanup", canEdit)) {
          if (ImGui::MenuItem("Print Mesh Statistics")) {
            MeshStatistics stats;
            if (ComputeSelectedMeshStatistics(stats))
              Log::Info(
                  "[Viewport] Mesh stats: V={} F={} E={} boundary={} "
                  "nonManifold={} windingConflicts={} loose={} components={} "
                  "degenerate={} area={:.4f} volume={:.4f} closed={}",
                  static_cast<unsigned long long>(stats.vertexCount),
                  static_cast<unsigned long long>(stats.triangleCount),
                  static_cast<unsigned long long>(stats.edgeCount),
                  static_cast<unsigned long long>(stats.boundaryEdgeCount),
                  static_cast<unsigned long long>(stats.nonManifoldEdgeCount),
                  static_cast<unsigned long long>(
                      stats.windingConflictEdgeCount),
                  static_cast<unsigned long long>(stats.looseVertexCount),
                  static_cast<unsigned long long>(
                      stats.connectedComponentCount),
                  static_cast<unsigned long long>(
                      stats.degenerateTriangleCount),
                  stats.surfaceArea, stats.signedVolume,
                  stats.isClosedManifold ? "true" : "false");
            else
              Log::Warn("[Viewport] Mesh statistics unavailable");
          }
          if (ImGui::MenuItem("Clean Up All (Weld 0.001, Degenerate, Duplicate, Interior, Loose)")) {
            MeshCleanupOptions options;
            CleanupSelectedMesh(options);
          }
          if (ImGui::MenuItem("Remove Degenerate Faces"))
            RemoveSelectedMeshDegenerateFaces();
          if (ImGui::MenuItem("Remove Duplicate Faces"))
            RemoveSelectedMeshDuplicateFaces();
          if (ImGui::MenuItem("Remove Interior Faces"))
            RemoveSelectedMeshInteriorFaces();
          if (ImGui::MenuItem("Weld All by Distance (0.001)")) {
            MeshCleanupOptions options;
            options.weldByDistance = true;
            options.weldThreshold = 0.001f;
            options.removeDegenerateFaces = false;
            options.removeDuplicateFaces = false;
            options.removeInteriorFaces = false;
            options.removeLooseVertices = false;
            CleanupSelectedMesh(options);
          }
          if (ImGui::MenuItem("Decimate 0.25")) DecimateSelectedMesh(0.25f);
          if (ImGui::MenuItem("Delete Small Loose Parts (Min 4 Verts)"))
            RemoveSmallSelectedMeshComponents(4u);
          if (ImGui::MenuItem("Keep Largest Loose Part"))
            KeepLargestSelectedMeshComponent();
          if (ImGui::MenuItem("Separate Loose Parts"))
            SeparateSelectedMeshLooseParts();
          if (ImGui::MenuItem("Separate By Material"))
            SeparateSelectedMeshByMaterial();
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Fill Holes", nullptr, false, canEdit))
          FillSelectedMeshHoles();
        if (ImGui::MenuItem("Bridge Holes", nullptr, false, canEdit))
          BridgeSelectedMeshHoles();
        if (ImGui::MenuItem("Poke Faces", nullptr, false, canEdit))
          PokeSelectedMeshFaces();
        if (ImGui::MenuItem("Solidify 0.1", nullptr, false, canEdit))
          SolidifySelectedMesh(0.1f);
        if (ImGui::MenuItem("Convex Hull", nullptr, false, canEdit))
          ConvexHullSelectedMesh();
        if (ImGui::BeginMenu("Sort Elements", canEdit)) {
          if (ImGui::BeginMenu("Vertices by Axis")) {
            if (ImGui::MenuItem("X Ascending"))
              SortSelectedMeshVertices(0, false);
            if (ImGui::MenuItem("Y Ascending"))
              SortSelectedMeshVertices(1, false);
            if (ImGui::MenuItem("Z Ascending"))
              SortSelectedMeshVertices(2, false);
            if (ImGui::MenuItem("X Descending"))
              SortSelectedMeshVertices(0, true);
            ImGui::EndMenu();
          }
          if (ImGui::BeginMenu("Faces by Axis")) {
            if (ImGui::MenuItem("X Ascending"))
              SortSelectedMeshFaces(0, false);
            if (ImGui::MenuItem("Y Ascending"))
              SortSelectedMeshFaces(1, false);
            if (ImGui::MenuItem("Z Ascending"))
              SortSelectedMeshFaces(2, false);
            if (ImGui::MenuItem("X Descending"))
              SortSelectedMeshFaces(0, true);
            ImGui::EndMenu();
          }
          if (ImGui::MenuItem("Faces by Material"))
            SortSelectedMeshFacesByMaterial();
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Clip Plane (Origin)", canEdit)) {
          if (ImGui::MenuItem("+X"))
            ClipSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(1, 0, 0), true, true);
          if (ImGui::MenuItem("-X"))
            ClipSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(1, 0, 0), false, true);
          if (ImGui::MenuItem("+Y"))
            ClipSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(0, 1, 0), true, true);
          if (ImGui::MenuItem("-Y"))
            ClipSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(0, 1, 0), false, true);
          if (ImGui::MenuItem("+Z"))
            ClipSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(0, 0, 1), true, true);
          if (ImGui::MenuItem("-Z"))
            ClipSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(0, 0, 1), false, true);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Bisect Plane (Origin)", canEdit)) {
          if (ImGui::MenuItem("X"))
            BisectSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(1, 0, 0));
          if (ImGui::MenuItem("Y"))
            BisectSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(0, 1, 0));
          if (ImGui::MenuItem("Z"))
            BisectSelectedMeshByPlane(Vec3(0, 0, 0), Vec3(0, 0, 1));
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Displace Selection", canEdit)) {
          if (ImGui::MenuItem("Amp 0.1 Freq 2"))
            DisplaceSelectedMeshVertices(0.1f, 2.0f);
          if (ImGui::MenuItem("Amp 0.25 Freq 3"))
            DisplaceSelectedMeshVertices(0.25f, 3.0f);
          if (ImGui::MenuItem("Amp -0.1 Freq 2"))
            DisplaceSelectedMeshVertices(-0.1f, 2.0f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Randomize", canEdit)) {
          if (ImGui::MenuItem("Strength 0.05"))
            RandomizeSelectedMeshVertices(0.05f, 1u);
          if (ImGui::MenuItem("Strength 0.1"))
            RandomizeSelectedMeshVertices(0.1f, 1u);
          if (ImGui::MenuItem("Strength 0.25"))
            RandomizeSelectedMeshVertices(0.25f, 1u);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Shear", canEdit)) {
          if (ImGui::MenuItem("X along Y 0.5"))
            ShearSelectedMeshVertices(0, 1, 0.5f);
          if (ImGui::MenuItem("Y along X 0.5"))
            ShearSelectedMeshVertices(1, 0, 0.5f);
          if (ImGui::MenuItem("Z along X 0.5"))
            ShearSelectedMeshVertices(2, 0, 0.5f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Inflate", canEdit)) {
          if (ImGui::MenuItem("+0.05"))
            InflateSelectedMeshVertices(0.05f);
          if (ImGui::MenuItem("+0.1"))
            InflateSelectedMeshVertices(0.1f);
          if (ImGui::MenuItem("-0.05"))
            InflateSelectedMeshVertices(-0.05f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Mirror Whole Mesh", canEdit)) {
          if (ImGui::MenuItem("X"))
            MirrorSelectedMeshGeometry(0, 0.001f);
          if (ImGui::MenuItem("Y"))
            MirrorSelectedMeshGeometry(1, 0.001f);
          if (ImGui::MenuItem("Z"))
            MirrorSelectedMeshGeometry(2, 0.001f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Array Mesh", canEdit)) {
          if (ImGui::MenuItem("X 3 @ 1.0"))
            ArraySelectedMeshGeometry(0, 3u, 1.0f);
          if (ImGui::MenuItem("Y 3 @ 1.0"))
            ArraySelectedMeshGeometry(1, 3u, 1.0f);
          if (ImGui::MenuItem("Z 3 @ 1.0"))
            ArraySelectedMeshGeometry(2, 3u, 1.0f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Radial Array (Origin)", canEdit)) {
          if (ImGui::MenuItem("Z x4 @ 90 deg"))
            RadialArraySelectedMeshGeometry(2, Vec3(0, 0, 0), 4u, 90.0f);
          if (ImGui::MenuItem("Z x6 @ 60 deg"))
            RadialArraySelectedMeshGeometry(2, Vec3(0, 0, 0), 6u, 60.0f);
          if (ImGui::MenuItem("X x4 @ 90 deg"))
            RadialArraySelectedMeshGeometry(0, Vec3(0, 0, 0), 4u, 90.0f);
          if (ImGui::MenuItem("Y x4 @ 90 deg"))
            RadialArraySelectedMeshGeometry(1, Vec3(0, 0, 0), 4u, 90.0f);
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Box Project UVs", nullptr, false, canEdit))
          BoxProjectSelectedMeshUvs(1.0f);
        if (ImGui::MenuItem("Duplicate Faces", nullptr, false, canEdit))
          DuplicateSelectedMeshFaces();
        if (ImGui::MenuItem("Recalculate Normals", nullptr, false, canEdit))
          RecalculateSelectedMeshNormals();
        if (ImGui::MenuItem("Recalculate Outside", nullptr, false, canEdit))
          RecalculateSelectedMeshFacesOutside();
        if (ImGui::BeginMenu("Shading", canEdit)) {
          if (ImGui::MenuItem("Shade Smooth"))
            ShadeSelectedMeshSmooth();
          if (ImGui::MenuItem("Shade Flat"))
            ShadeSelectedMeshFlat();
          if (ImGui::MenuItem("Edge Split 45 deg"))
            EdgeSplitSelectedMesh(45.0f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Snap Vertices to Grid", canEdit)) {
          if (ImGui::MenuItem("1.0")) SnapSelectedMeshVerticesToGrid(1.0f);
          if (ImGui::MenuItem("0.5")) SnapSelectedMeshVerticesToGrid(0.5f);
          if (ImGui::MenuItem("0.1")) SnapSelectedMeshVerticesToGrid(0.1f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Mirror Selection", canEdit)) {
          if (ImGui::MenuItem("X")) MirrorSelectedMeshVertices(0);
          if (ImGui::MenuItem("Y")) MirrorSelectedMeshVertices(1);
          if (ImGui::MenuItem("Z")) MirrorSelectedMeshVertices(2);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Symmetrize (+ side)", canEdit)) {
          if (ImGui::MenuItem("X")) SymmetrizeSelectedMesh(0);
          if (ImGui::MenuItem("Y")) SymmetrizeSelectedMesh(1);
          if (ImGui::MenuItem("Z")) SymmetrizeSelectedMesh(2);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Modifier Stack", canEdit)) {
          MeshModifierStack* stack = SelectedModifierStack();
          if (stack) {
            for (size_t i = 0; i < stack->modifiers.size(); ++i) {
              MeshModifier& modifier = stack->modifiers[i];
              ImGui::PushID(static_cast<int>(i));
              ImGui::Checkbox("##on", &modifier.enabled);
              ImGui::SameLine();
              ImGui::TextUnformatted(ModifierLabel(modifier.type));
              ImGui::SameLine();
              ImGui::SetNextItemWidth(70.0f);
              float amount = modifier.amount;
              const float amountMin =
                  modifier.type == MeshModifierType::Screw
                      ? -720.0f
                      : (modifier.type == MeshModifierType::EdgeSplit ? 0.0f
                                                                     : -10.0f);
              const float amountMax =
                  modifier.type == MeshModifierType::Screw
                      ? 720.0f
                      : (modifier.type == MeshModifierType::EdgeSplit ? 180.0f
                                                                     : 10.0f);
              if (ImGui::DragFloat("##amount", &amount, 0.01f, amountMin,
                                   amountMax, "%.3f") &&
                  std::isfinite(amount))
                modifier.amount = amount;
              if (modifier.type == MeshModifierType::Mirror ||
                  modifier.type == MeshModifierType::Array ||
                  modifier.type == MeshModifierType::Shear ||
                  modifier.type == MeshModifierType::Screw) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(55.0f);
                int axis = modifier.axis;
                if (ImGui::Combo("##axis", &axis, "X\0Y\0Z\0")) {
                  if (axis >= 0 && axis <= 2) modifier.axis = axis;
                }
              }
              if (modifier.type == MeshModifierType::Array) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(55.0f);
                int count = static_cast<int>(modifier.count);
                if (ImGui::DragInt("##count", &count, 1.0f, 1, 256)) {
                  if (count >= 1 && count <= 256)
                    modifier.count = static_cast<uint32>(count);
                }
              }
              if (modifier.type == MeshModifierType::Displace) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(70.0f);
                float frequency = modifier.frequency;
                if (ImGui::DragFloat("##freq", &frequency, 0.05f, 0.01f,
                                     100.0f, "%.2f") &&
                    std::isfinite(frequency) && frequency > 0.0f)
                  modifier.frequency = frequency;
              }
              if (modifier.type == MeshModifierType::Screw) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(70.0f);
                float pitch = modifier.screwOffset;
                if (ImGui::DragFloat("##pitch", &pitch, 0.05f, -10.0f,
                                     10.0f, "%.2f") &&
                    std::isfinite(pitch))
                  modifier.screwOffset = pitch;
              }
              if (modifier.type == MeshModifierType::Bevel ||
                  modifier.type == MeshModifierType::Smooth ||
                  modifier.type == MeshModifierType::SubdivisionSurface ||
                  modifier.type == MeshModifierType::Screw) {
                ImGui::SameLine();
                ImGui::SetNextItemWidth(55.0f);
                int segments = static_cast<int>(modifier.segments);
                if (ImGui::DragInt("##segments", &segments, 1.0f, 1, 16)) {
                  if (segments >= 1 && segments <= 16)
                    modifier.segments = static_cast<uint32>(segments);
                }
              }
              ImGui::SameLine();
              if (i > 0 && ImGui::SmallButton("^")) stack->Move(i, i - 1);
              ImGui::SameLine();
              if (i + 1 < stack->modifiers.size() && ImGui::SmallButton("v"))
                stack->Move(i, i + 1);
              ImGui::SameLine();
              if (ImGui::SmallButton("x")) {
                stack->Remove(i);
                ImGui::PopID();
                break;
              }
              ImGui::PopID();
            }
            if (ImGui::BeginMenu("Add")) {
              if (ImGui::MenuItem("Subdivide"))
                stack->Add({MeshModifierType::Subdivide, 0.0f, true});
              if (ImGui::MenuItem("Weld 0.01"))
                stack->Add({MeshModifierType::WeldByDistance, 0.01f, true});
              if (ImGui::MenuItem("Flip Faces"))
                stack->Add({MeshModifierType::FlipFaces, 0.0f, true});
              if (ImGui::MenuItem("Box Project UVs"))
                stack->Add({MeshModifierType::BoxProjectUvs, 1.0f, true});
              if (ImGui::MenuItem("Mirror X"))
                stack->Add({MeshModifierType::Mirror, 0.001f, true, 0});
              if (ImGui::MenuItem("Mirror Y"))
                stack->Add({MeshModifierType::Mirror, 0.001f, true, 1});
              if (ImGui::MenuItem("Mirror Z"))
                stack->Add({MeshModifierType::Mirror, 0.001f, true, 2});
              if (ImGui::MenuItem("Array X 3 @ 1.0"))
                stack->Add({MeshModifierType::Array, 1.0f, true, 0, 3u});
              if (ImGui::MenuItem("Array Y 3 @ 1.0"))
                stack->Add({MeshModifierType::Array, 1.0f, true, 1, 3u});
              if (ImGui::MenuItem("Array Z 3 @ 1.0"))
                stack->Add({MeshModifierType::Array, 1.0f, true, 2, 3u});
              if (ImGui::MenuItem("Bevel 0.1"))
                stack->Add({MeshModifierType::Bevel, 0.1f, true, 0, 1u, 1u});
              if (ImGui::MenuItem("Smooth 2 iterations"))
                stack->Add({MeshModifierType::Smooth, 0.5f, true, 0, 1u, 2u});
              if (ImGui::MenuItem("Inflate 0.05"))
                stack->Add({MeshModifierType::Inflate, 0.05f, true});
              if (ImGui::MenuItem("Fill Holes"))
                stack->Add({MeshModifierType::FillHoles, 0.0f, true});
              if (ImGui::MenuItem("Poke"))
                stack->Add({MeshModifierType::Poke, 0.0f, true});
              if (ImGui::MenuItem("Solidify 0.1"))
                stack->Add({MeshModifierType::Solidify, 0.1f, true});
              if (ImGui::MenuItem("Twist 45 deg (Z)"))
                stack->Add({MeshModifierType::Twist, 45.0f, true, 2});
              if (ImGui::MenuItem("Taper 0.5 (Z)"))
                stack->Add({MeshModifierType::Taper, 0.5f, true, 2});
              if (ImGui::MenuItem("Radial Array Z 6 @ 60 deg"))
                stack->Add({MeshModifierType::RadialArray, 60.0f, true, 2,
                            6u});
              if (ImGui::MenuItem("Bend 45 deg (X->Y)"))
                stack->Add({MeshModifierType::Bend, 45.0f, true, 0});
              if (ImGui::MenuItem("Bend 45 deg (Z->X)"))
                stack->Add({MeshModifierType::Bend, 45.0f, true, 2});
              if (ImGui::MenuItem("Decimate 0.1"))
                stack->Add({MeshModifierType::Decimate, 0.1f, true});
              if (ImGui::MenuItem("Subdiv Surface 1 iteration"))
                stack->Add({MeshModifierType::SubdivisionSurface, 0.0f, true,
                            0, 1u, 1u});
              if (ImGui::MenuItem("Cast To Sphere 0.5"))
                stack->Add({MeshModifierType::Cast, 0.5f, true});
              if (ImGui::MenuItem("Shear X into Y 0.5"))
                stack->Add({MeshModifierType::Shear, 0.5f, true, 0});
              if (ImGui::MenuItem("Displace 0.1 (Freq 2)"))
                stack->Add({MeshModifierType::Displace, 0.1f, true, 0, 1u,
                            1u, 2.0f});
              if (ImGui::MenuItem("Screw Z 360 deg x8 (+1.0)"))
                stack->Add({MeshModifierType::Screw, 360.0f, true, 2, 1u, 8u,
                            1.0f, 1.0f});
              if (ImGui::MenuItem("Edge Split 45 deg"))
                stack->Add({MeshModifierType::EdgeSplit, 45.0f, true});
              if (ImGui::MenuItem("Convex Hull"))
                stack->Add({MeshModifierType::ConvexHull, 0.0f, true});
              ImGui::EndMenu();
            }
            if (ImGui::MenuItem("Apply Stack", nullptr, false,
                                !stack->Empty()))
              ApplySelectedModifierStack();
            if (ImGui::MenuItem("Clear Stack", nullptr, false,
                                !stack->Empty()))
              stack->Clear();
            if (ImGui::MenuItem("Save Stack (mesh_modifiers.json)"))
              SaveSelectedModifierStackToFile("mesh_modifiers.json");
            if (ImGui::MenuItem("Load Stack (mesh_modifiers.json)"))
              LoadSelectedModifierStackFromFile("mesh_modifiers.json");
          }
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Scale Selection x1.1", nullptr, false, canEdit))
          ScaleSelectedMeshElementAroundCentroid(1.1f);
        if (ImGui::MenuItem("Rotate Selection 15 deg (Z)", nullptr, false,
                            canEdit))
          RotateSelectedMeshElementAroundCentroid(15.0f);
        if (ImGui::BeginMenu("Rotate Around Pivot", canEdit)) {
          if (ImGui::MenuItem("X 15 deg"))
            RotateSelectedMeshElement(15.0f, 0);
          if (ImGui::MenuItem("Y 15 deg"))
            RotateSelectedMeshElement(15.0f, 1);
          if (ImGui::MenuItem("Z 15 deg"))
            RotateSelectedMeshElement(15.0f, 2);
          if (ImGui::MenuItem("X 90 deg"))
            RotateSelectedMeshElement(90.0f, 0);
          if (ImGui::MenuItem("Y 90 deg"))
            RotateSelectedMeshElement(90.0f, 1);
          if (ImGui::MenuItem("Z 90 deg"))
            RotateSelectedMeshElement(90.0f, 2);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Scale Around Pivot", canEdit)) {
          if (ImGui::MenuItem("Uniform x1.1"))
            ScaleSelectedMeshElement(1.1f, -1);
          if (ImGui::MenuItem("Uniform x0.5"))
            ScaleSelectedMeshElement(0.5f, -1);
          if (ImGui::MenuItem("X x0.9"))
            ScaleSelectedMeshElement(0.9f, 0);
          if (ImGui::MenuItem("Y x0.9"))
            ScaleSelectedMeshElement(0.9f, 1);
          if (ImGui::MenuItem("Z x0.9"))
            ScaleSelectedMeshElement(0.9f, 2);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("To Sphere", canEdit)) {
          if (ImGui::MenuItem("Factor 0.5"))
            ToSphereSelectedMeshVertices(0.5f);
          if (ImGui::MenuItem("Factor 1.0"))
            ToSphereSelectedMeshVertices(1.0f);
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Snap Selection to 3D Cursor", nullptr, false,
                            canEdit))
          SnapSelectedMeshVerticesToCursor();
        if (ImGui::BeginMenu("Twist Selection", canEdit)) {
          if (ImGui::MenuItem("Z 45 deg"))
            TwistSelectedMeshVertices(2, 45.0f);
          if (ImGui::MenuItem("Z 90 deg"))
            TwistSelectedMeshVertices(2, 90.0f);
          if (ImGui::MenuItem("X 45 deg"))
            TwistSelectedMeshVertices(0, 45.0f);
          if (ImGui::MenuItem("Y 45 deg"))
            TwistSelectedMeshVertices(1, 45.0f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Bend Selection", canEdit)) {
          if (ImGui::MenuItem("X into Y 45 deg"))
            BendSelectedMeshVertices(0, 1, 45.0f);
          if (ImGui::MenuItem("Y into Z 45 deg"))
            BendSelectedMeshVertices(1, 2, 45.0f);
          if (ImGui::MenuItem("Z into X 45 deg"))
            BendSelectedMeshVertices(2, 0, 45.0f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Taper Selection", canEdit)) {
          if (ImGui::MenuItem("Z 0.5"))
            TaperSelectedMeshVertices(2, 0.5f);
          if (ImGui::MenuItem("Z 2.0"))
            TaperSelectedMeshVertices(2, 2.0f);
          if (ImGui::MenuItem("X 0.5"))
            TaperSelectedMeshVertices(0, 0.5f);
          if (ImGui::MenuItem("Y 0.5"))
            TaperSelectedMeshVertices(1, 0.5f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Planar Project UVs", canEdit)) {
          if (ImGui::MenuItem("X"))
            PlanarProjectSelectedMeshUvs(UvProjectionAxis::X, 1.0f);
          if (ImGui::MenuItem("Y"))
            PlanarProjectSelectedMeshUvs(UvProjectionAxis::Y, 1.0f);
          if (ImGui::MenuItem("Z"))
            PlanarProjectSelectedMeshUvs(UvProjectionAxis::Z, 1.0f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Transform UVs", canEdit)) {
          if (ImGui::MenuItem("Offset +0.1"))
            TransformSelectedMeshUvs(Vec2(0.1f, 0.1f), 1.0f);
          if (ImGui::MenuItem("Scale x2"))
            TransformSelectedMeshUvs(Vec2(0.0f, 0.0f), 2.0f);
          if (ImGui::MenuItem("Scale x0.5"))
            TransformSelectedMeshUvs(Vec2(0.0f, 0.0f), 0.5f);
          ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Flip UVs", canEdit)) {
          if (ImGui::MenuItem("Horizontal")) FlipSelectedMeshUvs(true);
          if (ImGui::MenuItem("Vertical")) FlipSelectedMeshUvs(false);
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Rotate UVs 90 deg", nullptr, false, canEdit))
          RotateSelectedMeshUvs(90.0f);
        if (ImGui::BeginMenu("Snap UVs to Grid", canEdit)) {
          if (ImGui::MenuItem("0.25")) SnapSelectedMeshUvsToGrid(0.25f);
          if (ImGui::MenuItem("0.1")) SnapSelectedMeshUvsToGrid(0.1f);
          if (ImGui::MenuItem("0.05")) SnapSelectedMeshUvsToGrid(0.05f);
          ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Normalize UVs to 0-1", nullptr, false, canEdit))
          NormalizeSelectedMeshUvs(0.0f);
        if (ImGui::MenuItem("Unwrap UVs", nullptr, false, canEdit))
          UnwrapSelectedMeshUvs(0.01f);
        if (ImGui::MenuItem("Flip Faces", nullptr, false, canEdit))
          FlipSelectedMeshFaces();
        // Bounded slot list: the method accepts any slot, the menu offers the
        // first four (the usual material count in these scenes).
        if (ImGui::BeginMenu("Assign Material", canEdit)) {
          for (uint32 slot = 0; slot < 4; ++slot) {
            const std::string label = "Slot " + std::to_string(slot);
            if (ImGui::MenuItem(label.c_str()))
              AssignMaterialToSelectedMeshFaces(slot);
          }
          ImGui::EndMenu();
        }
      }
      ImGui::Separator();
      const bool canSaveAsset = CanSaveSelectedMeshAsset();
      if (ImGui::MenuItem("Save Mesh Asset", nullptr, false, canSaveAsset))
        SaveSelectedMeshAsset();
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem(ICON_FA_TRASH " Delete", "Del")) {
      if (m_SceneDeleteCallback) m_SceneDeleteCallback();
    }
  } else {
    ImGui::TextDisabled("Viewport Options");
    ImGui::Separator();
    if (ImGui::BeginMenu(ICON_FA_PLUS " Add...")) {
      if (ImGui::MenuItem("Cube"))
        if (m_SceneCreateCallback) m_SceneCreateCallback("Cube");
      if (ImGui::MenuItem("Point Light"))
        if (m_SceneCreateCallback) m_SceneCreateCallback("PointLight");
      ImGui::EndMenu();
    }
    drawCursorMenu();
    const bool canPaste =
        m_ScenePasteCallback &&
        (!m_ScenePasteAvailableCallback || m_ScenePasteAvailableCallback());
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, canPaste)) {
      if (m_ScenePasteCallback) m_ScenePasteCallback();
    }
    if (ImGui::MenuItem("Join Selected Objects", nullptr, false,
                        m_SceneJoinCallback && CanJoinSelectedMeshObjects())) {
      if (m_SceneJoinCallback) m_SceneJoinCallback();
    }
    if (ImGui::MenuItem("Origin to Geometry", nullptr, false,
                        CanSetSelectedMeshOrigin()))
      SetSelectedMeshOriginToGeometry();
    if (ImGui::MenuItem("Origin to 3D Cursor", nullptr, false,
                        CanSetSelectedMeshOrigin()))
      SetSelectedMeshOriginToCursor();
    if (ImGui::MenuItem("Apply Transform to Mesh", nullptr, false,
                        CanApplySelectedMeshTransform()))
      ApplySelectedMeshTransform();
    if (ImGui::MenuItem("Reset Transform", nullptr, false,
                        m_SelectedObject.lock() != nullptr)) {
      ResetSelectedObjectTransform();
    }
  }

  ImGui::Separator();
  {
    auto& stack = UndoManager::Get().GetGlobalStack();
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, stack.GetUndoCount() > 0))
      stack.Undo();
    if (ImGui::MenuItem("Redo", "Ctrl+Shift+Z", false, stack.GetRedoCount() > 0))
      stack.Redo();
  }
  if (ImGui::MenuItem(m_Config.ShowGrid ? "Hide Grid" : "Show Grid", "G")) {
    m_Config.ShowGrid = !m_Config.ShowGrid;
  }
  if (ImGui::MenuItem("Select All", "Ctrl+A", false, m_SceneSelectAllCallback != nullptr)) {
    if (m_SceneSelectAllCallback) m_SceneSelectAllCallback();
  }
  if (ImGui::MenuItem("Deselect All", "Alt+A", false, m_SceneSelectNoneCallback != nullptr)) {
    if (m_SceneSelectNoneCallback) m_SceneSelectNoneCallback();
  }
  if (ImGui::MenuItem("Invert Selection", nullptr, false, m_SceneSelectInvertCallback != nullptr)) {
    if (m_SceneSelectInvertCallback) m_SceneSelectInvertCallback();
  }
  // Selection filter (9.301): the pick owner reads this mask, so the
  // categories are editable where the picking happens.
  if (ImGui::BeginMenu("Selection Filter")) {
    ImGui::Checkbox("Geometry", &m_SelMask.allowGeometry);
    ImGui::Checkbox("Lights", &m_SelMask.allowLights);
    ImGui::Checkbox("Audio", &m_SelMask.allowAudio);
    ImGui::Checkbox("Triggers", &m_SelMask.allowTriggers);
    ImGui::Checkbox("Particles", &m_SelMask.allowParticles);
    ImGui::Checkbox("Cameras", &m_SelMask.allowCameras);
    ImGui::Checkbox("Colliders", &m_SelMask.allowColliders);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem("Measure (Ruler)", "M", m_Measurement.IsEnabled()))
    m_Measurement.ToggleEnabled();
  if (m_Measurement.IsEnabled() &&
      ImGui::BeginMenu("Measure Mode")) {
    if (ImGui::MenuItem("Distance", nullptr,
                        m_Measurement.GetMode() == MeasurementMode::Distance))
      m_Measurement.SetMode(MeasurementMode::Distance);
    if (ImGui::MenuItem("Angle", nullptr,
                        m_Measurement.GetMode() == MeasurementMode::Angle))
      m_Measurement.SetMode(MeasurementMode::Angle);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem("Remove Last Measurement", "Backspace", false,
                      m_Measurement.HasAnnotations()))
    m_Measurement.RemoveLast();
  if (ImGui::MenuItem("Clear Measurements", nullptr, false,
                      m_Measurement.HasAnnotations()))
    m_Measurement.Clear();
  if (ImGui::MenuItem("Proportional Editing", "O", m_ProportionalEditingEnabled))
    m_ProportionalEditingEnabled = !m_ProportionalEditingEnabled;
  if (m_ProportionalEditingEnabled) {
    if (ImGui::BeginMenu("Proportional Falloff")) {
      struct FalloffEntry { ProportionalFalloff value; const char* label; };
      static const FalloffEntry kFalloffs[] = {
          {ProportionalFalloff::Constant, "Constant"},
          {ProportionalFalloff::Linear, "Linear"},
          {ProportionalFalloff::Smooth, "Smooth"},
          {ProportionalFalloff::Sharp, "Sharp"},
          {ProportionalFalloff::Sphere, "Sphere"},
          {ProportionalFalloff::Root, "Root"},
      };
      for (const FalloffEntry& entry : kFalloffs) {
        if (ImGui::MenuItem(entry.label, nullptr,
                            m_ProportionalFalloff == entry.value))
          SetProportionalFalloff(entry.value);
      }
      ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Connected Only", nullptr,
                        m_ProportionalConnectedOnly))
      m_ProportionalConnectedOnly = !m_ProportionalConnectedOnly;
    float radius = m_ProportionalRadius;
    if (ImGui::SliderFloat("Proportional Radius", &radius,
                           kMinProportionalRadius, kMaxProportionalRadius,
                           "%.2f"))
      SetProportionalRadius(radius);
  }
  if (ImGui::BeginMenu("Pivot Mode")) {
    struct Entry { PivotMode mode; const char* label; };
    static const Entry kEntries[] = {
        {PivotMode::Median, "Median (Center)"},
        {PivotMode::Active, "Active"},
        {PivotMode::Individual, "Individual Origins"},
        {PivotMode::Bounds, "Bounding Box Center"},
        {PivotMode::Cursor, "3D Cursor"},
    };
    for (const Entry& entry : kEntries) {
      if (ImGui::MenuItem(entry.label, nullptr,
                          m_PivotMode == entry.mode))
        SetPivotMode(entry.mode);
    }
    ImGui::EndMenu();
  }
}

// ═══════════════════════════════════════════════════════════════
// 8. Viewport 状态栏 (FPS / CPU ms)
// ═══════════════════════════════════════════════════════════════
// P1-c/OBS（GP-DX-011 同脉）：摘除假数据段 —— "GPU: ms" 由帧率推算属编造、
// "DC: m_GL?0u:0u" 恒 0；真实 DrawCalls 已由底栏 StatusBar 显示
// （EngineEditor 每帧喂 ctx->GetAndResetDrawCallCount）。只显示真实量。
void ViewportPanel::DrawViewportStats() {
  char stats[96];
  std::snprintf(stats, sizeof(stats), "FPS %.0f  |  %.1f ms",
                ImGui::GetIO().Framerate,
                ImGui::GetIO().DeltaTime * 1000.0f);
  const ImVec2 text = ImGui::CalcTextSize(stats);
  const ImVec2 pos(m_ViewportBounds[0].x + 10.0f,
                   m_ViewportBounds[1].y - text.y - 14.0f);
  ImGui::SetCursorScreenPos(pos);

  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.09f, 0.11f, 0.78f));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 4));
  if (ImGui::BeginChild("##VPStats", ImVec2(text.x + 18.0f, text.y + 10.0f),
                        false, ImGuiWindowFlags_NoScrollbar)) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.72f, 0.76f, 0.82f, 0.95f));
    ImGui::TextUnformatted(stats);
    ImGui::PopStyleColor();
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
}

// ═══════════════════════════════════════════════════════════════
// 9. Gizmo & Toolbar
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::DrawGizmos() {
  auto sel = m_SelectedObject.lock();
  if (!sel || !m_Camera)
    return;
  // Persisted visibility toggles now really gate the overlay (9.316):
  // previously ShowGizmos/ShowGridAxis were serialized but never read.
  if (!m_Config.ShowGizmos)
    return;
  if (m_Measurement.IsEnabled())
    return;
  // GizmoMode is a mirror of the active tool (the tool is authoritative).
  m_Config.GizmoMode = m_CurrentTool == ViewportTool::Rotate    ? 1
                       : m_CurrentTool == ViewportTool::Scale ? 2
                                                              : 0;
  if (m_CurrentTool != ViewportTool::Translate &&
      m_CurrentTool != ViewportTool::Rotate &&
      m_CurrentTool != ViewportTool::Scale)
    return;

  // Native mesh sub-element translate gizmo (9.336): draw at the picked
  // vertex/edge midpoint/face centroid and move its vertices in local space.
  if (m_SelectionMode != SelectionMode::Object) {
    if (m_CurrentTool != ViewportTool::Translate) {
      m_SubElementWasUsing = false;
      return;
    }
    Vec3 anchor;
    auto* meshComp = sel->GetComponent<MeshComponent>();
    auto mesh = meshComp ? meshComp->GetMesh() : nullptr;
    if (!mesh || !TryGetSubElementSelectionCenter(*sel, anchor)) return;
    ImGuizmo::SetOrthographic(m_Camera->GetProjectionType() ==
                              CameraProjectionType::Orthographic);
    ImGuizmo::SetDrawlist();
    const float vpW = m_ViewportBounds[1].x - m_ViewportBounds[0].x;
    const float vpH = m_ViewportBounds[1].y - m_ViewportBounds[0].y;
    ImGuizmo::SetRect(m_ViewportBounds[0].x, m_ViewportBounds[0].y, vpW, vpH);
    glm::mat4 model = glm::translate(
        glm::mat4(1.0f), glm::vec3(anchor.x, anchor.y, anchor.z));
    const glm::mat4 pivotBefore = model;
    glm::mat4 view = glm::make_mat4(m_Camera->GetViewMatrixPtr());
    glm::mat4 proj = glm::make_mat4(m_Camera->GetProjectionMatrixPtr());
    float sv[3] = {m_Config.SnapValue, m_Config.SnapValue, m_Config.SnapValue};
    bool snap = m_Config.SnapEnabled ||
                (Input::Get() && Input::IsKeyDown(KeyCode::LeftCtrl));
    ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj),
                         ImGuizmo::TRANSLATE,
                         m_Config.GizmoLocal ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
                         glm::value_ptr(model), nullptr, snap ? sv : nullptr);
    const bool usingNow = ImGuizmo::IsUsing();
    if (!usingNow) {
      if (m_SubElementWasUsing) {
        MeshGeometryData after = CaptureMeshGeometry(*mesh);
        const uint64 afterHash = mesh->GetContentHash();
        if (afterHash != m_SubElementDragBeforeHash) {
          UndoManager::Get().GetGlobalStack().PushCommand(
              std::make_unique<MeshGeometryChangeCommand>(
                  static_cast<uint64>(sel->GetID()), sel->GetName(),
                  std::move(m_SubElementDragBefore), std::move(after)));
        }
        m_SubElementWasUsing = false;
      }
      m_SubElementDragBefore = CaptureMeshGeometry(*mesh);
      m_SubElementDragBeforeHash = mesh->GetContentHash();
    } else {
      const glm::mat4 delta = model * glm::inverse(pivotBefore);
      const glm::vec3 worldDelta(delta[3]);
      const glm::mat3 invWorld = glm::inverse(glm::mat3(glm::make_mat4(
          sel->GetTransform().GetWorldMatrix().Data())));
      const glm::vec3 localDelta = invWorld * worldDelta;
      const auto vertexIndices = SelectedVertexIndices(*mesh);
      if (!vertexIndices.empty())
        MoveMeshVertices(*mesh, vertexIndices,
                         Vec3(localDelta.x, localDelta.y, localDelta.z));
      m_SubElementWasUsing = true;
    }
    return;
  }

  // Multi-selection: the gizmo sits at the median pivot and its
  // transform delta is applied to every selected object (9.274).
  std::vector<std::shared_ptr<GameObject>> selectedObjects;
  for (const auto& weak : m_Selection) {
    if (auto obj = weak.lock()) selectedObjects.push_back(obj);
  }
  ImGuizmo::OPERATION op;
  switch (m_CurrentTool) {
  case ViewportTool::Translate:
    op = ImGuizmo::TRANSLATE;
    break;
  case ViewportTool::Rotate:
    op = ImGuizmo::ROTATE;
    break;
  case ViewportTool::Scale:
    op = ImGuizmo::SCALE;
    break;
  default:
    return;
  }
  ImGuizmo::SetOrthographic(m_Camera->GetProjectionType() ==
                            CameraProjectionType::Orthographic);
  ImGuizmo::SetDrawlist();
  float vpW = m_ViewportBounds[1].x - m_ViewportBounds[0].x;
  float vpH = m_ViewportBounds[1].y - m_ViewportBounds[0].y;
  ImGuizmo::SetRect(m_ViewportBounds[0].x, m_ViewportBounds[0].y, vpW, vpH);
  auto &xf = sel->GetTransform();
  const bool multi = selectedObjects.size() > 1;
  std::vector<Vec3> positions;
  positions.reserve(selectedObjects.size());
  for (const auto& obj : selectedObjects) {
    const Mat4& world = obj->GetTransform().GetWorldMatrix();
    positions.push_back(Vec3(world.data[12], world.data[13], world.data[14]));
  }
  const std::vector<GameObject*> roots = SelectedRootObjects();
  WorldBounds selectionBounds;
  const bool hasBounds = ComputeSelectionWorldBounds(roots, selectionBounds);
  const Vec3 pivot = ComputeGizmoPivot(
      positions, m_PivotMode, m_CursorPosition,
      hasBounds ? &selectionBounds : nullptr);
  // Capture pre-drag transforms (selection + proportional neighbors) while
  // idle; the whole edit becomes one undo entry on release (9.276/9.334).
  if (!ImGuizmo::IsUsing()) {
    m_GizmoDragStart.clear();
    m_GizmoProportionalTargets.clear();
    for (const auto& obj : selectedObjects) {
      auto& t = obj->GetTransform();
      m_GizmoDragStart.push_back(
          {static_cast<uint64>(obj->GetID()), t.GetPosition(),
           t.GetRotationEuler(), t.GetScale()});
    }
    if (m_ProportionalEditingEnabled && m_SceneObjectsProvider) {
      const auto sharedObjects = m_SceneObjectsProvider();
      std::vector<GameObject*> allObjects;
      allObjects.reserve(sharedObjects.size());
      std::unordered_map<GameObject*, std::shared_ptr<GameObject>> byRaw;
      for (const auto& shared : sharedObjects) {
        if (!shared) continue;
        allObjects.push_back(shared.get());
        byRaw.emplace(shared.get(), shared);
      }
      const auto neighbors = CollectProportionalNeighbors(
          allObjects, roots, pivot, m_ProportionalRadius, m_ProportionalFalloff);
      m_GizmoProportionalPivot = pivot;
      for (const ProportionalNeighbor& neighbor : neighbors) {
        auto it = byRaw.find(neighbor.object);
        if (it == byRaw.end() || !(neighbor.weight > 0.0f)) continue;
        auto& t = it->second->GetTransform();
        m_GizmoDragStart.push_back(
            {static_cast<uint64>(it->second->GetID()), t.GetPosition(),
             t.GetRotationEuler(), t.GetScale()});
        m_GizmoProportionalTargets.push_back({it->second, neighbor.weight});
      }
    }
  }
  glm::vec3 primaryT, primaryS, primarySkew;
  glm::quat primaryR;
  glm::vec4 primaryP;
  glm::decompose(glm::make_mat4(xf.GetWorldMatrix().Data()),
                 primaryS, primaryR, primaryT, primarySkew, primaryP);
  glm::mat4 model;
  if (multi) {
    // Pivot from the selection per the pivot mode, oriented like the primary.
    model = glm::translate(glm::mat4(1.0f), glm::vec3(pivot.x, pivot.y, pivot.z)) *
            glm::mat4_cast(primaryR);
  } else {
    // For the default origin pivots this equals the object's world matrix;
    // Bounds/Cursor rotate and scale around the authored pivot instead.
    model = glm::translate(glm::mat4(1.0f), glm::vec3(pivot.x, pivot.y, pivot.z)) *
            glm::mat4_cast(primaryR) *
            glm::scale(glm::mat4(1.0f), primaryS);
  }
  const glm::mat4 pivotBefore = model;
  glm::mat4 view = glm::make_mat4(m_Camera->GetViewMatrixPtr());
  glm::mat4 proj = glm::make_mat4(m_Camera->GetProjectionMatrixPtr());
  float sv[3] = {m_Config.SnapValue, m_Config.SnapValue, m_Config.SnapValue};
  if (m_CurrentTool == ViewportTool::Rotate)
    sv[0] = sv[1] = sv[2] = m_RotationSnapDegrees;
  bool snap =
      m_Config.SnapEnabled || (Input::Get() && Input::IsKeyDown(KeyCode::LeftCtrl));
  ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj), op,
                       m_Config.GizmoLocal ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
                       glm::value_ptr(model), nullptr, snap ? sv : nullptr);
  if (ImGuizmo::IsUsing()) {
    const glm::mat4 delta = model * glm::inverse(pivotBefore);
    Mat4 deltaMat;
    Mat4Copy(glm::value_ptr(delta), deltaMat);
    if (multi && m_PivotMode == PivotMode::Individual &&
        m_CurrentTool != ViewportTool::Translate) {
      // Individual Origins: every object rotates/scales around its own
      // origin by the same world rotation/scale delta (no shared offset).
      glm::vec3 dT, dS, dSkew;
      glm::quat dR;
      glm::vec4 dP;
      glm::decompose(delta, dS, dR, dT, dSkew, dP);
      for (const auto& obj : selectedObjects) {
        const glm::mat4 oldWorld =
            glm::make_mat4(obj->GetTransform().GetWorldMatrix().Data());
        const glm::vec3 origin(oldWorld[3]);
        const glm::mat4 localDelta =
            glm::translate(glm::mat4(1.0f), origin) *
            glm::mat4_cast(dR) *
            glm::scale(glm::mat4(1.0f), dS) *
            glm::translate(glm::mat4(1.0f), -origin);
        Mat4 localDeltaMat;
        Mat4Copy(glm::value_ptr(localDelta), localDeltaMat);
        ApplyWorldDeltaToTransform(obj->GetTransform(), localDeltaMat);
      }
    } else if (multi) {
      for (const auto& obj : selectedObjects) {
        ApplyWorldDeltaToTransform(obj->GetTransform(), deltaMat);
      }
    } else {
      // Same world-delta + quaternion decomposition as the multi path
      // (9.297): the old euler round-trip could flip at gimbal angles.
      ApplyWorldDeltaToTransform(xf, deltaMat);
    }
    // 9.334: proportional neighbors follow the same drag with a weighted
    // world delta around the drag-start pivot (one undo entry on release).
    if (!m_GizmoProportionalTargets.empty()) {
      const ProportionalTool proportionalTool =
          m_CurrentTool == ViewportTool::Translate
              ? ProportionalTool::Translate
              : (m_CurrentTool == ViewportTool::Rotate
                     ? ProportionalTool::Rotate
                     : ProportionalTool::Scale);
      for (const ProportionalDragTarget& target : m_GizmoProportionalTargets) {
        auto neighbor = target.object.lock();
        if (!neighbor || !(target.weight > 0.0f)) continue;
        Mat4 weightedDelta;
        if (!BuildProportionalNeighborDelta(deltaMat, proportionalTool,
                                            m_GizmoProportionalPivot,
                                            target.weight, weightedDelta))
          continue;
        ApplyWorldDeltaToTransform(neighbor->GetTransform(), weightedDelta);
      }
    }
  }

  // Release edge: push one undo command covering every changed object.
  const bool usingNow = ImGuizmo::IsUsing();
  if (!usingNow && m_GizmoWasUsing) {
    std::vector<TransformChangeCommand::Entry> entries;
    std::unordered_set<uint64> appended;
    const auto appendEntry = [&](GameObject* obj) {
      if (!obj) return;
      const uint64 objectId = static_cast<uint64>(obj->GetID());
      if (!appended.insert(objectId).second) return;
      TransformChangeCommand::Entry entry =
          TransformChangeCommand::Capture(*obj);
      for (const auto& old : m_GizmoDragStart) {
        if (old.objectID == entry.objectID) {
          entry.oldValue = {
              {"name", entry.objectName},
              {"position", {old.position.x, old.position.y, old.position.z}},
              {"rotation", {old.rotation.x, old.rotation.y, old.rotation.z}},
              {"scale", {old.scale.x, old.scale.y, old.scale.z}}};
          break;
        }
      }
      if (entry.oldValue != entry.newValue) entries.push_back(std::move(entry));
    };
    for (const auto& obj : selectedObjects) appendEntry(obj.get());
    for (const ProportionalDragTarget& target : m_GizmoProportionalTargets)
      if (auto neighbor = target.object.lock()) appendEntry(neighbor.get());
    if (!entries.empty()) {
      UndoManager::Get().GetGlobalStack().PushCommand(
          std::make_unique<TransformChangeCommand>(std::move(entries)));
    }
    m_GizmoProportionalTargets.clear();
  }
  m_GizmoWasUsing = usingNow;
}

void ViewportPanel::DrawOverlay() {
  ImVec2 pos(m_ViewportBounds[0].x + 10, m_ViewportBounds[0].y + 10);
  ImGui::SetCursorScreenPos(pos);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.12f, 0.85f));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 4));

  // P1-c/OBS-P1（GP1-DX 审计 §7）：固定 400px 在 snap 展开时逼近溢出、
  // 且不随字体缩放 —— 改为按当前字体度量逐项估算内容宽度，杜绝折行裁切。
  {
    const float btnW = ImGui::GetFrameHeight() + 6.0f;   // 方形图标按钮估宽
    const float sepW = 8.0f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    float content = 8.0f * 2.0f;                          // WindowPadding
    const int btnCount = 5 + 1 + 1 + 1 + 3 + 1;           // 工具×5 + 空间切换 + 枢轴 + 磁铁 + 网格 + 选择模式×3
    // Snap 数值框**恒定计入**，不按 m_Config.SnapEnabled 条件化：宽度在 BeginChild 之前
    // 计算，而磁铁点击发生在其之后，按当前值预留会让宽度在开启 snap 的那一帧
    // 少算约 48px 并随后跳变。恒定预留换来宽度与帧无关。
    content += static_cast<float>(btnCount) * btnW
             + 48.0f + spacing                             // Snap 数值框
             + sepW * 5.0f + spacing * 14.0f;
    const float maxW = (m_ViewportBounds[1].x - m_ViewportBounds[0].x) - 20.0f;
    // 上限取 max(maxW, 1) 而非 200：视口窄于约 220px 时，200px 的下限会让子窗口
    // 宽于视口边框本身。宁可子窗口内部裁切内容，也不要让它溢出边框。
    const float childW = std::min(std::max(content, 200.0f), std::max(maxW, 1.0f));
    if (ImGui::BeginChild("##VPToolbar", ImVec2(childW, 32), false,
                          ImGuiWindowFlags_NoScrollbar)) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 0));

    auto TB = [&](const char *ic, ViewportTool tl, const char *tip) {
      bool a = (m_CurrentTool == tl);
      if (a)
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.3f, 0.5f, 0.8f, 1.0f));
      if (ImGui::Button(ic))
        m_CurrentTool = tl;
      if (a)
        ImGui::PopStyleColor();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tip);
      ImGui::SameLine();
    };
    TB(ICON_FA_MOUSE_POINTER, ViewportTool::Select, "Select (Q)");
    TB(ICON_FA_HAND_POINTER, ViewportTool::Hand, "Pan (H)");
    TB(ICON_FA_ARROWS, ViewportTool::Translate, "Move (W)");
    TB(ICON_FA_ROTATE_LEFT, ViewportTool::Rotate, "Rotate (E)");
    TB(ICON_FA_EXPAND, ViewportTool::Scale, "Scale (R)");

    // OBS-P3：与 Toolbar/GP01 统一的自绘竖分隔线（替换水平流内 Separator 短横线）
    auto VSep = [&]() {
      ImGui::SameLine();
      ImVec2 p = ImGui::GetCursorScreenPos();
      ImDrawList *dl = ImGui::GetWindowDrawList();
      dl->AddLine(ImVec2(p.x + 2.0f, p.y + 3.0f),
                  ImVec2(p.x + 2.0f, p.y + ImGui::GetFrameHeight() - 3.0f),
                  IM_COL32(80, 80, 90, 160), 1.0f);
      ImGui::Dummy(ImVec2(6.0f, 0.0f));
      ImGui::SameLine();
    };
    VSep();
    if (ImGui::Button(m_Config.GizmoLocal ? ICON_FA_CUBE : ICON_FA_DOT_CIRCLE))
      m_Config.GizmoLocal = !m_Config.GizmoLocal;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(m_Config.GizmoLocal ? "Local" : "World");
    ImGui::SameLine();
    // Pivot mode cycles Median / Active / Individual / Bounds / Cursor.
    const char* pivotButton = "C";
    const char* pivotTooltip = "Median (Center)";
    switch (m_PivotMode) {
    case PivotMode::Active:
      pivotButton = "P"; pivotTooltip = "Active"; break;
    case PivotMode::Individual:
      pivotButton = "I"; pivotTooltip = "Individual Origins"; break;
    case PivotMode::Bounds:
      pivotButton = "B"; pivotTooltip = "Bounding Box Center"; break;
    case PivotMode::Cursor:
      pivotButton = "3"; pivotTooltip = "3D Cursor"; break;
    case PivotMode::Median:
    default:
      break;
    }
    if (ImGui::Button(pivotButton))
      CyclePivotMode();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Pivot: %s", pivotTooltip);
    ImGui::SameLine();
    VSep();
    if (ImGui::Button(ICON_FA_MAGNET))
      m_Config.SnapEnabled = !m_Config.SnapEnabled;
    if (m_Config.SnapEnabled) {
      ImGui::SameLine();
      ImGui::SetNextItemWidth(44);
      // Rotation has its own increment; the field is shared so the
      // toolbar width does not depend on the active tool (9.308).
      if (m_CurrentTool == ViewportTool::Rotate) {
        float rotationSnap = m_RotationSnapDegrees;
        if (ImGui::DragFloat("##snapRot", &rotationSnap, 1.0f, 1.0f, 180.0f,
                             "%.0f")) {
          SetRotationSnapDegrees(rotationSnap);
        }
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Rotation snap (degrees)");
      } else {
        ImGui::DragFloat("##snap", &m_Config.SnapValue, 0.01f, 0.01f, 100.0f, "%.2f");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("Snap");
      }
    }

    ImGui::SameLine();
    VSep();
    if (ImGui::Button(ICON_FA_GRID))
      m_Config.ShowGrid = !m_Config.ShowGrid;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Grid (G)");

    // Mesh sub-element selection modes (9.272): toggles, one active
    // at a time; clicking the active one returns to Object mode.
    ImGui::SameLine();
    VSep();
    auto SubModeBtn = [&](const char* label, SelectionMode mode, const char* tip) {
      const bool active = m_SelectionMode == mode;
      if (active)
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.5f, 0.2f, 1.0f));
      if (ImGui::Button(label)) {
        m_SelectionMode = active ? SelectionMode::Object : mode;
        if (m_SelectionMode == SelectionMode::Object)
          ClearSelectedSubElement();
      }
      if (active)
        ImGui::PopStyleColor();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tip);
      ImGui::SameLine();
    };
    SubModeBtn("V", SelectionMode::Vertex, "Vertex select");
    SubModeBtn("E", SelectionMode::Edge, "Edge select");
    SubModeBtn("F", SelectionMode::Face, "Face select");

    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();

  // Sub-element markers (9.338): projected anchors of every selected
  // vertex/edge midpoint/face centroid.
  if (m_SelectionMode != SelectionMode::Object && m_Camera) {
    auto selected = m_SelectedObject.lock();
    if (selected) {
      const Mat4 vp = *reinterpret_cast<const Mat4*>(
          m_Camera->GetViewProjectionMatrixPtr());
      const ImVec2 b0 = m_ViewportBounds[0];
      const ImVec2 b1 = m_ViewportBounds[1];
      ImDrawList* dl = ImGui::GetWindowDrawList();
      for (const SubElementHit& element : ActiveSubElements()) {
        Vec3 anchor;
        if (!TryGetSubElementWorldPosition(*selected, element, anchor))
          continue;
        const ProjectedPoint p = ProjectToScreen(
            vp, anchor, static_cast<float32>(m_Width),
            static_cast<float32>(m_Height));
        if (!p.valid) continue;
        const float sx = b0.x + p.x / (float)m_Width * (b1.x - b0.x);
        const float sy = b0.y + p.y / (float)m_Height * (b1.y - b0.y);
        dl->AddCircleFilled(ImVec2(sx, sy), 5.0f, IM_COL32(255, 180, 40, 230));
        const char* label = element.mode == SelectionMode::Vertex ? "V"
                            : element.mode == SelectionMode::Edge ? "E"
                                                                  : "F";
        dl->AddText(ImVec2(sx + 8.0f, sy - 6.0f),
                    IM_COL32(255, 210, 120, 255), label);
      }
    }
  }

  // 3D cursor marker (9.325): screen-space ring plus projected world-axis
  // arms so the authored cursor is visible in every pivot mode.
  if (m_Camera && m_Config.ShowGizmos) {
    const Mat4 vp = *reinterpret_cast<const Mat4*>(
        m_Camera->GetViewProjectionMatrixPtr());
    const auto projectToScreen = [&](const Vec3& world, ImVec2& out) {
      const ProjectedPoint p = ProjectToScreen(
          vp, world, static_cast<float32>(m_Width),
          static_cast<float32>(m_Height));
      if (!p.valid) return false;
      const ImVec2 b0 = m_ViewportBounds[0];
      const ImVec2 b1 = m_ViewportBounds[1];
      out.x = b0.x + p.x / static_cast<float>(m_Width) * (b1.x - b0.x);
      out.y = b0.y + p.y / static_cast<float>(m_Height) * (b1.y - b0.y);
      return true;
    };
    ImVec2 center;
    if (projectToScreen(m_CursorPosition, center)) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const Vec3 cursor = m_CursorPosition;
      const Vec3 ends[3] = {
          Vec3(cursor.x + 0.35f, cursor.y, cursor.z),
          Vec3(cursor.x, cursor.y + 0.35f, cursor.z),
          Vec3(cursor.x, cursor.y, cursor.z + 0.35f),
      };
      const ImU32 colors[3] = {
          IM_COL32(235, 90, 90, 230),
          IM_COL32(90, 220, 110, 230),
          IM_COL32(100, 150, 245, 230),
      };
      for (int i = 0; i < 3; ++i) {
        ImVec2 end;
        if (projectToScreen(ends[i], end))
          dl->AddLine(center, end, colors[i], 1.5f);
      }
      dl->AddCircle(center, 5.0f, IM_COL32(245, 245, 250, 230), 16, 1.5f);
      dl->AddCircleFilled(center, 1.8f, IM_COL32(255, 255, 255, 240));
    }
  }

  // Ruler annotations + pending picks (9.335): projected world points,
  // distance/angle readouts; completed segments stay visible when inactive.
  if (m_Camera && m_Config.ShowGizmos && m_Measurement.HasAnnotations()) {
    const Mat4 vp = *reinterpret_cast<const Mat4*>(
        m_Camera->GetViewProjectionMatrixPtr());
    const auto projectWorld = [&](const Vec3& world, ImVec2& out) -> bool {
      const ProjectedPoint p = ProjectToScreen(
          vp, world, static_cast<float32>(m_Width),
          static_cast<float32>(m_Height));
      if (!p.valid) return false;
      const ImVec2 b0 = m_ViewportBounds[0];
      const ImVec2 b1 = m_ViewportBounds[1];
      out.x = b0.x + p.x / static_cast<float>(m_Width) * (b1.x - b0.x);
      out.y = b0.y + p.y / static_cast<float>(m_Height) * (b1.y - b0.y);
      return true;
    };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 lineColor = IM_COL32(120, 220, 255, 230);
    const ImU32 pointColor = IM_COL32(255, 220, 120, 240);
    const auto drawPoint = [&](const Vec3& world) {
      ImVec2 screen;
      if (!projectWorld(world, screen)) return;
      dl->AddCircleFilled(screen, 4.0f, pointColor);
      dl->AddCircle(screen, 6.0f, lineColor, 12, 1.2f);
    };
    const auto drawLine = [&](const Vec3& aWorld, const Vec3& bWorld) {
      ImVec2 a, b;
      if (projectWorld(aWorld, a) && projectWorld(bWorld, b))
        dl->AddLine(a, b, lineColor, 1.5f);
    };
    const auto drawLabel = [&](const ImVec2& at, const char* text) {
      const ImVec2 size = ImGui::CalcTextSize(text);
      const ImVec2 pos(at.x + 6.0f, at.y - size.y - 4.0f);
      dl->AddRectFilled(ImVec2(pos.x - 3.0f, pos.y - 2.0f),
                        ImVec2(pos.x + size.x + 3.0f,
                               pos.y + size.y + 2.0f),
                        IM_COL32(18, 20, 26, 220), 3.0f);
      dl->AddText(pos, IM_COL32(232, 237, 247, 255), text);
    };
    const auto labelAt = [&](const Vec3& a, const Vec3& b) {
      ImVec2 pa, pb;
      if (projectWorld(a, pa) && projectWorld(b, pb))
        return ImVec2((pa.x + pb.x) * 0.5f, (pa.y + pb.y) * 0.5f);
      return ImVec2(m_ViewportBounds[0].x, m_ViewportBounds[0].y);
    };

    for (const MeasurementSegment& segment : m_Measurement.GetCompleted()) {
      char text[48];
      if (segment.angle) {
        drawLine(segment.vertex, segment.start);
        drawLine(segment.vertex, segment.end);
        drawPoint(segment.start);
        drawPoint(segment.vertex);
        drawPoint(segment.end);
        float degrees = 0.0f;
        if (segment.TryGetAngleDegrees(degrees)) {
          std::snprintf(text, sizeof(text), "%.2f deg", degrees);
          ImVec2 vertexScreen;
          if (projectWorld(segment.vertex, vertexScreen))
            drawLabel(vertexScreen, text);
        }
      } else {
        drawLine(segment.start, segment.end);
        drawPoint(segment.start);
        drawPoint(segment.end);
        std::snprintf(text, sizeof(text), "%.3f", segment.Length());
        drawLabel(labelAt(segment.start, segment.end), text);
      }
    }

    const Vec3* pendingStart = m_Measurement.GetPendingStart();
    const Vec3* pendingVertex = m_Measurement.GetPendingVertex();
    const Vec3* pendingEnd = m_Measurement.GetPendingEnd();
    if (pendingStart) drawPoint(*pendingStart);
    if (pendingVertex) {
      drawPoint(*pendingVertex);
      if (pendingStart) drawLine(*pendingVertex, *pendingStart);
    }
    if (pendingEnd) {
      drawPoint(*pendingEnd);
      if (pendingVertex)
        drawLine(*pendingVertex, *pendingEnd);
      else if (pendingStart) {
        drawLine(*pendingStart, *pendingEnd);
        char text[48];
        std::snprintf(text, sizeof(text), "%.3f",
                      Vec3::Length(Vec3(pendingEnd->x - pendingStart->x,
                                        pendingEnd->y - pendingStart->y,
                                        pendingEnd->z - pendingStart->z)));
        drawLabel(labelAt(*pendingStart, *pendingEnd), text);
      }
    }
    if (pendingStart && pendingVertex && pendingEnd) {
      float degrees = 0.0f;
      if (m_Measurement.TryGetPendingAngle(degrees)) {
        char text[48];
        std::snprintf(text, sizeof(text), "%.2f deg", degrees);
        ImVec2 vertexScreen;
        if (projectWorld(*pendingVertex, vertexScreen))
          drawLabel(vertexScreen, text);
      }
    }
  }

  // Proportional falloff ring during an active transform drag (9.334).
  if (m_Camera && m_Config.ShowGizmos && m_ProportionalEditingEnabled &&
      m_GizmoWasUsing && !m_GizmoDragStart.empty()) {
    const Mat4 vp = *reinterpret_cast<const Mat4*>(
        m_Camera->GetViewProjectionMatrixPtr());
    const auto projectToScreen = [&](const Vec3& world, ImVec2& out) {
      const ProjectedPoint p = ProjectToScreen(
          vp, world, static_cast<float32>(m_Width),
          static_cast<float32>(m_Height));
      if (!p.valid) return false;
      const ImVec2 b0 = m_ViewportBounds[0];
      const ImVec2 b1 = m_ViewportBounds[1];
      out.x = b0.x + p.x / static_cast<float>(m_Width) * (b1.x - b0.x);
      out.y = b0.y + p.y / static_cast<float>(m_Height) * (b1.y - b0.y);
      return true;
    };
    const Vec3 right = m_Camera->GetRightVector();
    const Vec3 up = m_Camera->GetUpVector();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    constexpr int kSegments = 48;
    ImVec2 previous;
    bool hasPrevious = false;
    for (int i = 0; i <= kSegments; ++i) {
      const float angle = 6.28318530718f * static_cast<float>(i) /
                          static_cast<float>(kSegments);
      const Vec3 point = m_GizmoProportionalPivot +
          right * (std::cos(angle) * m_ProportionalRadius) +
          up * (std::sin(angle) * m_ProportionalRadius);
      ImVec2 screen;
      if (!projectToScreen(point, screen)) {
        hasPrevious = false;
        continue;
      }
      if (hasPrevious)
        dl->AddLine(previous, screen, IM_COL32(255, 200, 80, 190), 1.5f);
      previous = screen;
      hasPrevious = true;
    }
  }
}
}
} // namespace Engine