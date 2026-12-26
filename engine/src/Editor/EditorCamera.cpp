#include "Engine/Editor/EditorCamera.h"
#include <imgui.h>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Engine {

    namespace {
        inline glm::vec3 ToGlm(const Vec3& v) { return glm::vec3(v.x, v.y, v.z); }
        inline Vec3 ToEngine(const glm::vec3& v) { return Vec3(v.x, v.y, v.z); }
        inline void StoreGlm(const glm::mat4& src, Mat4& dst) { std::memcpy(dst.data, &src, sizeof(float32) * 16); }
    }

    EditorCamera::EditorCamera() { Reset(); }

    void EditorCamera::Reset() {
        m_FocusPoint  = { 0.0f, 0.0f, 0.0f };
        m_Distance    = 10.0f;
        m_SmoothZoom  = m_Distance;
        m_OrthographicSize = 5.0f;
        m_SmoothOrthographicSize = m_OrthographicSize;
        m_Yaw         = 45.0f;
        m_Pitch       = -30.0f;
        m_Roll        = 0.0f;
        m_FlySpeed    = kDefaultFlySpeed;
        m_MouseSensitivity = 1.0f;
        m_InvertY     = false;
        m_Dirty       = true;
        m_SnapMode    = SnapMode::None;
        m_GridSnapSize = 0.5f;
    }

    void EditorCamera::SetMouseSensitivity(float32 sensitivity) {
        if (std::isfinite(sensitivity) && sensitivity > 0.0f) {
            m_MouseSensitivity = sensitivity;
        }
    }

    void EditorCamera::SetViewportSize(float32 width, float32 height) {
        if (m_ViewportWidth != width || m_ViewportHeight != height) {
            m_ViewportWidth  = (std::max)(width, 1.0f);
            m_ViewportHeight = (std::max)(height, 1.0f);
            m_Dirty = true;
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // 空间查询（由 RecalculateMatrices 同步 m_Position，可直接读取）
    // ═══════════════════════════════════════════════════════════════
    namespace {
        // Up hint for the camera basis. The world up (0,1,0) degenerates
        // when looking straight down/up (top/bottom views): cross(fwd, up)
        // is zero and normalize yields NaN, which poisoned the whole view
        // matrix. Pick a horizontal hint instead (looking down -> -Z,
        // looking up -> +Z) so that right stays +X and up is -Z/+Z.
        glm::vec3 BasisUpHint(const glm::vec3& fwd) {
            const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
            if (std::abs(glm::dot(fwd, worldUp)) > 0.999f) {
                return glm::vec3(0.0f, 0.0f, fwd.y > 0.0f ? 1.0f : -1.0f);
            }
            return worldUp;
        }
    }

    Vec3 EditorCamera::GetForwardVector() const {
        float32 yr = glm::radians(m_Yaw), pr = glm::radians(m_Pitch);
        return ToEngine(glm::normalize(glm::vec3(std::cos(pr)*std::cos(yr), std::sin(pr), std::cos(pr)*std::sin(yr))));
    }
    Vec3 EditorCamera::GetRightVector() const {
        glm::vec3 fwd = ToGlm(GetForwardVector());
        glm::vec3 right = glm::normalize(glm::cross(fwd, BasisUpHint(fwd)));
        glm::vec3 up = glm::normalize(glm::cross(right, fwd));
        float32 r = glm::radians(m_Roll);
        return ToEngine(glm::normalize(right * std::cos(r) + up * std::sin(r)));
    }
    Vec3 EditorCamera::GetUpVector() const {
        glm::vec3 fwd = ToGlm(GetForwardVector());
        glm::vec3 right = glm::normalize(glm::cross(fwd, BasisUpHint(fwd)));
        glm::vec3 up = glm::normalize(glm::cross(right, fwd));
        float32 r = glm::radians(m_Roll);
        return ToEngine(glm::normalize(up * std::cos(r) - right * std::sin(r)));
    }

    void EditorCamera::ScreenToRay(float ndcX, float ndcY, Vec3& outOrigin,
                                   Vec3& outDirection) const {
        const glm::vec3 forward = ToGlm(GetForwardVector());
        const glm::vec3 right = ToGlm(GetRightVector());
        const glm::vec3 up = ToGlm(GetUpVector());
        const glm::vec3 eye = ToGlm(m_Position);
        if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) {
            outOrigin = m_Position;
            const glm::vec3 safe = glm::normalize(forward);
            outDirection = ToEngine(safe);
            return;
        }
        const float aspect = m_ViewportHeight > 1e-5f
                                 ? m_ViewportWidth / m_ViewportHeight
                                 : 1.0f;
        if (m_ProjectionType == CameraProjectionType::Orthographic) {
            const float halfHeight = m_OrthographicSize;
            const float halfWidth = halfHeight * aspect;
            const glm::vec3 origin =
                eye + right * (ndcX * halfWidth) + up * (ndcY * halfHeight);
            outOrigin = ToEngine(origin);
            outDirection = ToEngine(glm::normalize(forward));
            return;
        }
        const float tanHalf =
            std::tan(glm::radians(m_FieldOfView) * 0.5f);
        const glm::vec3 direction = glm::normalize(
            forward + right * (ndcX * aspect * tanHalf) +
            up * (ndcY * tanHalf));
        outOrigin = ToEngine(eye);
        outDirection = ToEngine(direction);
    }

    void EditorCamera::SetStandardView(StandardView view) {
        // Y-up world; forward is the direction the camera looks.
        // Front sees the XY plane from +Z, Right sees YZ from +X, Top
        // looks straight down. Focus point and distance are preserved
        // so presets re-orient around what the user is looking at.
        switch (view) {
            case StandardView::Front:  m_Yaw = -90.0f; m_Pitch = 0.0f;   break;
            case StandardView::Back:   m_Yaw =  90.0f; m_Pitch = 0.0f;   break;
            case StandardView::Left:   m_Yaw =   0.0f; m_Pitch = 0.0f;   break;
            case StandardView::Right:  m_Yaw = 180.0f; m_Pitch = 0.0f;   break;
            case StandardView::Top:    m_Pitch = -90.0f;                 break;
            case StandardView::Bottom: m_Pitch =  90.0f;                 break;
        }
        // Canonical axis views are upright: cancel any previous camera roll.
        m_Roll = 0.0f;
        m_Dirty = true;
        RecalculateMatrices();
    }

    void EditorCamera::OrbitBy(float32 yawDeltaDegrees, float32 pitchDeltaDegrees) {
        if (!std::isfinite(yawDeltaDegrees) || !std::isfinite(pitchDeltaDegrees))
            return;
        m_Yaw = std::fmod(m_Yaw + yawDeltaDegrees + 180.0f, 360.0f) - 180.0f;
        m_Pitch = std::clamp(m_Pitch + pitchDeltaDegrees, -89.0f, 89.0f);
        m_Dirty = true;
        RecalculateMatrices();
    }

    void EditorCamera::SetRoll(float32 roll) {
        if (!std::isfinite(roll)) return;
        roll = std::fmod(roll, 360.0f);
        if (roll > 180.0f) roll -= 360.0f;
        if (roll < -180.0f) roll += 360.0f;
        m_Roll = roll;
        m_Dirty = true;
    }

    Vec3 EditorCamera::SnapToGrid(const Vec3& position) const {
        if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
            !std::isfinite(position.z) || !std::isfinite(m_GridSnapSize) ||
            m_GridSnapSize <= 0.0f)
            return position;
        const Vec3 snapped(std::round(position.x / m_GridSnapSize) *
                               m_GridSnapSize,
                           std::round(position.y / m_GridSnapSize) *
                               m_GridSnapSize,
                           std::round(position.z / m_GridSnapSize) *
                               m_GridSnapSize);
        if (!std::isfinite(snapped.x) || !std::isfinite(snapped.y) ||
            !std::isfinite(snapped.z))
            return position;
        return snapped;
    }

    float32 EditorCamera::SnapAngle(float32 degrees) const {
        if (!std::isfinite(degrees)) return degrees;
        const float32 snapped = std::round(degrees);
        return std::isfinite(snapped) ? snapped : degrees;
    }

    // ═══════════════════════════════════════════════════════════════
    // 核心交互输入（完全基于 ImGui，焦点驱动数学模型）
    // ═══════════════════════════════════════════════════════════════
    void EditorCamera::ProcessInput(float32 dt) {
        if (!m_Active) return;

        float deltaX, deltaY, scroll;
        bool rightDown, middleDown, leftDown, altHeld, shiftHeld;
        bool keyW, keyS, keyA, keyD, keyE, keyQ;
        bool keyUp, keyDown, keyLeft, keyRight;

        if (m_ExternalInput) {
            // Phase 7: Use external input from Bridge/Avalonia
            const auto& ext = m_ExternalInputState;
            deltaX = ext.mouseDeltaX;
            deltaY = ext.mouseDeltaY;
            scroll = ext.mouseWheel;
            rightDown = ext.rightDown;
            middleDown = ext.middleDown;
            leftDown = ext.leftDown;
            altHeld = ext.altHeld;
            shiftHeld = ext.shiftHeld;
            keyW = ext.keyW; keyS = ext.keyS;
            keyA = ext.keyA; keyD = ext.keyD;
            keyE = ext.keyE; keyQ = ext.keyQ;
            keyUp = ext.keyUp; keyDown = ext.keyDown;
            keyLeft = ext.keyLeft; keyRight = ext.keyRight;
        } else {
            // Legacy: Read from ImGui
            ImGuiIO& io = ImGui::GetIO();
            deltaX = io.MouseDelta.x;
            deltaY = io.MouseDelta.y;
            scroll = io.MouseWheel;
            rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
            middleDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle);
            leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
            altHeld = io.KeyAlt;
            shiftHeld = io.KeyShift;
            keyW = ImGui::IsKeyDown(ImGuiKey_W);
            keyS = ImGui::IsKeyDown(ImGuiKey_S);
            keyA = ImGui::IsKeyDown(ImGuiKey_A);
            keyD = ImGui::IsKeyDown(ImGuiKey_D);
            keyE = ImGui::IsKeyDown(ImGuiKey_E);
            keyQ = ImGui::IsKeyDown(ImGuiKey_Q);
            keyUp = ImGui::IsKeyDown(ImGuiKey_UpArrow);
            keyDown = ImGui::IsKeyDown(ImGuiKey_DownArrow);
            keyLeft = ImGui::IsKeyDown(ImGuiKey_LeftArrow);
            keyRight = ImGui::IsKeyDown(ImGuiKey_RightArrow);
        }

        // User mouse sensitivity / Y inversion (1.0/false = legacy feel;
        // applied to both external and ImGui delta sources, not to scroll).
        deltaX *= m_MouseSensitivity;
        deltaY *= m_MouseSensitivity * (m_InvertY ? -1.0f : 1.0f);

        // ── 计算当前相机的局部方向系（基于欧拉角） ──
        float yawRad = glm::radians(m_Yaw);
        float pitchRad = glm::radians(m_Pitch);
        glm::vec3 forward = glm::normalize(glm::vec3(
            cos(pitchRad) * cos(yawRad),
            sin(pitchRad),
            cos(pitchRad) * sin(yawRad)));
        glm::vec3 right = ToGlm(GetRightVector());
        glm::vec3 up = ToGlm(GetUpVector());

        // ── 1. 滚轮缩放（修改平滑目标值，避免与 Distance 死锁） ──
        if (scroll != 0.0f) {
            if (m_ProjectionType == CameraProjectionType::Orthographic) {
                // Orthographic scale is independent of the eye distance; the
                // old code changed only Distance, so wheel zoom was a no-op.
                m_SmoothOrthographicSize -=
                    scroll * m_SmoothOrthographicSize * 0.2f;
                m_SmoothOrthographicSize =
                    std::clamp(m_SmoothOrthographicSize, 0.01f, 10000.0f);
            } else {
                m_SmoothZoom -= scroll * m_SmoothZoom * 0.2f;
                m_SmoothZoom = std::clamp(m_SmoothZoom, 0.1f, 10000.0f);
            }
            m_Dirty = true;
        }

        // ── 2. 中键平移 (Pan) — 移动 FocusPoint ──
        if (middleDown) {
            float panSpeed = m_Distance * 0.0015f;
            glm::vec3 panDelta = -right * (deltaX * panSpeed) + up * (deltaY * panSpeed);
            m_FocusPoint = ToEngine(ToGlm(m_FocusPoint) + panDelta);
            m_Dirty = true;
        }

        // ── 3. 右键漫游 (Fly Mode: 旋转 + WASD + 方向键) ──
        if (rightDown && !altHeld) {
            // 鼠标旋转
            if (!m_RotationLocked) {
                m_Yaw += deltaX * 0.2f;
                m_Pitch -= deltaY * 0.2f;
                m_Pitch = std::clamp(m_Pitch, -89.0f, 89.0f);
            }

            // 键盘移动（WASD + 方向键），焦点同步移动
            glm::vec3 move(0.0f);
            if (keyW || keyUp)    move += forward;
            if (keyS || keyDown)  move -= forward;
            if (keyA || keyLeft)  move -= right;
            if (keyD || keyRight) move += right;
            if (keyE) move += glm::vec3(0.0f, 1.0f, 0.0f);
            if (keyQ) move -= glm::vec3(0.0f, 1.0f, 0.0f);

            if (glm::length(move) > 0.0f) {
                float speed = m_FlySpeed * dt;
                if (shiftHeld) speed *= 3.0f;
                glm::vec3 moveDelta = glm::normalize(move) * speed;
                m_FocusPoint = ToEngine(ToGlm(m_FocusPoint) + moveDelta);
            }
            m_Dirty = true;
        }

        // ── 4. Alt + 左键（轨道旋转 Orbit） ──
        if (altHeld && leftDown && !m_RotationLocked) {
            m_Yaw += deltaX * 0.3f;
            m_Pitch -= deltaY * 0.3f;
            m_Pitch = std::clamp(m_Pitch, -89.0f, 89.0f);
            m_Dirty = true;
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // 更新与矩阵重算
    // ═══════════════════════════════════════════════════════════════
    void EditorCamera::OnUpdate(float32 dt) {
        // ── 缩放阻尼平滑过渡（指数衰减，防止回弹锁死） ──
        if (m_ProjectionType == CameraProjectionType::Orthographic) {
            if (std::abs(m_SmoothOrthographicSize - m_OrthographicSize) > 0.0001f) {
                m_OrthographicSize +=
                    (m_SmoothOrthographicSize - m_OrthographicSize) *
                    (1.0f - std::exp(-15.0f * dt));
                m_Dirty = true;
            }
        } else if (std::abs(m_SmoothZoom - m_Distance) > 0.001f) {
            m_Distance += (m_SmoothZoom - m_Distance) * (1.0f - std::exp(-15.0f * dt));
            m_Dirty = true;
        }

        if (m_Dirty) {
            BumpStateRevision();
            RecalculateMatrices();
            m_Dirty = false;
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // 矩阵重算（焦点驱动：eye = focus - forward * distance）
    // ═══════════════════════════════════════════════════════════════
    void EditorCamera::RecalculateMatrices() {
        // 1. 投影矩阵
        float32 aspect = m_ViewportWidth / m_ViewportHeight;
        glm::mat4 proj;
        if (m_ProjectionType == CameraProjectionType::Orthographic) {
            const float32 halfHeight = m_OrthographicSize;
            proj = glm::ortho(-halfHeight * aspect, halfHeight * aspect,
                              -halfHeight, halfHeight,
                              m_NearPlane, m_FarPlane);
        } else {
            proj = glm::perspective(glm::radians(m_FieldOfView), aspect,
                                    m_NearPlane, m_FarPlane);
        }
        StoreGlm(proj, m_ProjectionMatrix);

        // 2. 视图矩阵（焦点驱动：相机位置 = 焦点 - 前方向量 × 距离）
        float32 yawRad   = glm::radians(m_Yaw);
        float32 pitchRad = glm::radians(m_Pitch);

        glm::vec3 forward = glm::normalize(glm::vec3(
            cos(pitchRad) * cos(yawRad),
            sin(pitchRad),
            cos(pitchRad) * sin(yawRad)));

        glm::vec3 focus = ToGlm(m_FocusPoint);
        glm::vec3 eye = focus - forward * m_Distance;

        m_Position = ToEngine(eye);
        glm::vec3 up = ToGlm(GetUpVector());
        glm::mat4 view = glm::lookAt(eye, focus, up);
        StoreGlm(view, m_ViewMatrix);

        glm::mat4 vp = proj * view;
        StoreGlm(vp, m_ViewProjectionMatrix);
    }


} // namespace Engine