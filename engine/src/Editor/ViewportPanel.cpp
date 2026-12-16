#include "Engine/Editor/ViewportPanel.h"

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

namespace {
inline glm::vec3 ToGlm(const Engine::Vec3 &v) {
  return glm::vec3(v.x, v.y, v.z);
}
} // namespace

namespace Engine {

ViewportPanel::ViewportPanel(const std::string &name) {
  m_Config.Name = name;
  m_Camera = std::make_unique<EditorCamera>();
  // 设置非零初始尺寸，确保 Render3DScene 在 OnImGui 初始化 FBO 前不会崩溃
  m_RenderWidth = 1;
  m_RenderHeight = 1;
  m_Width = 1;
  m_Height = 1;
}
ViewportPanel::~ViewportPanel() { Cleanup(); }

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
  if (!m_Camera)
    return;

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
    float aspect = (float)fbW / (float)fbH;
    glm::mat4 proj =
        (m_Camera->GetProjectionType() == CameraProjectionType::Orthographic)
            ? glm::ortho(-m_Camera->GetDistance() * 0.5f * aspect,
                         m_Camera->GetDistance() * 0.5f * aspect,
                         -m_Camera->GetDistance() * 0.5f,
                         m_Camera->GetDistance() * 0.5f, 0.1f, 1000.0f)
            : glm::perspective(glm::radians(60.0f), aspect, 0.1f, 1000.0f);
    glm::mat4 view =
        glm::lookAt(ToGlm(m_Camera->GetPosition()),
                    ToGlm(m_Camera->GetFocusPoint()), glm::vec3(0, 1, 0));
    glm::mat4 vp = proj * view;

    Vec3 cp = m_Camera->GetPosition();
    m_SceneRenderCallback(glm::value_ptr(vp), &cp.x, false);

    if (m_Config.ShowGrid && m_Overlay.IsInitialized()) {
      m_GL->Enable(GL_BLEND);
      m_GL->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
      m_Overlay.DrawGrid(m_GL, glm::value_ptr(vp), &cp.x, m_Config);
      m_GL->Disable(GL_BLEND);
    }

    if (m_DebugRenderCallback) {
      m_DebugRenderCallback(glm::value_ptr(vp), &cp.x);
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
  }

  // 3. 先绘制 3D 纹理底图
  if (m_ColorTexture) {
    ImGui::SetCursorScreenPos(m_ViewportBounds[0]);
    ImGui::Image((ImTextureID)(uint64)m_ColorTexture,
                 ImVec2((float)m_DisplayWidth, (float)m_DisplayHeight),
                 ImVec2(0, 1), ImVec2(1, 0));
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

  // ── 左键拾取 ──
  if (m_Hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
      !ImGuizmo::IsOver()) {
    ImVec2 mp = ImGui::GetMousePos();
    HandleMousePicking(
        (int)(mp.x - m_ViewportBounds[0].x),
        (int)(mp.y - m_ViewportBounds[0].y));
  }

  // 6. 选择工具：抗锯齿框选矩形 + 实时尺寸气泡
  if (m_CurrentTool == ViewportTool::Select && m_Hovered &&
      ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && !ImGuizmo::IsOver()) {
    const ImVec2 a = ImGui::GetIO().MouseClickedPos[0];
    const ImVec2 b = ImGui::GetIO().MousePos;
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

  // 7. 绘制覆盖层
  DrawGizmos();
  DrawOverlay();
  DrawViewportStats();

  // 7. 键盘快捷键（右键飞行模式下跳过 WASD/QE 工具切换，避免与相机移动冲突）
  if (m_Focused) {
    bool isFlying = ImGui::IsMouseDown(ImGuiMouseButton_Right);
    if (ImGui::IsKeyPressed(ImGuiKey_F))
      FocusOnSelected();
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) && m_SceneDeleteCallback &&
        !m_SelectedObject.expired())
      m_SceneDeleteCallback();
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
    }
    // Ctrl+D: duplicate the selection (mainstream editor convention).
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) &&
        m_SceneDuplicateCallback && !m_SelectedObject.expired())
      m_SceneDuplicateCallback();
    if (ImGui::IsKeyPressed(ImGuiKey_G))
      m_Config.ShowGrid = !m_Config.ShowGrid;
    if (ImGui::IsKeyPressed(ImGuiKey_Tab))
      CycleGizmoTool();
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
    m_PickCallback(ndcX, ndcY, eid);
  }
}

// ═══════════════════════════════════════════════════════════════
// 6. 右键上下文菜单（由 BeginPopupContextItem 驱动，不需手动判定右键）
// ═══════════════════════════════════════════════════════════════
void ViewportPanel::HandleViewportContextMenu() {
  auto selected = m_SelectedObject.lock();

  if (selected) {
    ImGui::TextDisabled("Entity: %s", selected->GetName().c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(ICON_FA_CROSSHAIRS " Focus", "F"))
      FocusOnSelected();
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
  }

  ImGui::Separator();
  if (ImGui::MenuItem(m_Config.ShowGrid ? "Hide Grid" : "Show Grid", "G")) {
    m_Config.ShowGrid = !m_Config.ShowGrid;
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
  if (m_CurrentTool != ViewportTool::Translate &&
      m_CurrentTool != ViewportTool::Rotate &&
      m_CurrentTool != ViewportTool::Scale)
    return;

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
  glm::mat4 model = glm::make_mat4(xf.GetWorldMatrix().Data());
  glm::mat4 view = glm::make_mat4(m_Camera->GetViewMatrixPtr());
  glm::mat4 proj = glm::make_mat4(m_Camera->GetProjectionMatrixPtr());
  float sv[3] = {m_SnapValue, m_SnapValue, m_SnapValue};
  if (m_CurrentTool == ViewportTool::Rotate)
    sv[0] = sv[1] = sv[2] = 45.0f;
  bool snap =
      m_SnapEnabled || (Input::Get() && Input::IsKeyDown(KeyCode::LeftCtrl));
  ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj), op,
                       m_GizmoLocal ? ImGuizmo::LOCAL : ImGuizmo::WORLD,
                       glm::value_ptr(model), nullptr, snap ? sv : nullptr);
  if (ImGuizmo::IsUsing()) {
    glm::vec3 t, s, sk;
    glm::quat r;
    glm::vec4 p;
    glm::decompose(model, s, r, t, sk, p);
    xf.SetPosition(Vec3(t.x, t.y, t.z));
    glm::vec3 euler = glm::degrees(glm::eulerAngles(r));
    xf.SetRotation(Vec3(euler.x, euler.y, euler.z));
    xf.SetScale(Vec3(s.x, s.y, s.z));
  }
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
    const int btnCount = 5 + 1 + 1 + 1;                   // 工具×5 + 空间切换 + 磁铁 + 网格
    // Snap 数值框**恒定计入**，不按 m_SnapEnabled 条件化：宽度在 BeginChild 之前
    // 计算，而磁铁点击发生在其之后，按当前值预留会让宽度在开启 snap 的那一帧
    // 少算约 48px 并随后跳变。恒定预留换来宽度与帧无关。
    content += static_cast<float>(btnCount) * btnW
             + 48.0f + spacing                             // Snap 数值框
             + sepW * 3.0f + spacing * 9.0f;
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
    if (ImGui::Button(m_GizmoLocal ? ICON_FA_CUBE : ICON_FA_DOT_CIRCLE))
      m_GizmoLocal = !m_GizmoLocal;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(m_GizmoLocal ? "Local" : "World");
    ImGui::SameLine();
    VSep();
    if (ImGui::Button(ICON_FA_MAGNET))
      m_SnapEnabled = !m_SnapEnabled;
    if (m_SnapEnabled) {
      ImGui::SameLine();
      ImGui::SetNextItemWidth(44);
      ImGui::DragFloat("##snap", &m_SnapValue, 0.01f, 0.01f, 100.0f, "%.2f");
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Snap");

    ImGui::SameLine();
    VSep();
    if (ImGui::Button(ICON_FA_GRID))
      m_Config.ShowGrid = !m_Config.ShowGrid;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Grid (G)");

    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
  }
  ImGui::EndChild();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
}
}
} // namespace Engine