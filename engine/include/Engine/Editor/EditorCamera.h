#pragma once

#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/EditorCameraInput.h"

namespace Engine {

    enum class CameraProjectionType : uint8 {
        Perspective,
        Orthographic
    };

    /// Canonical axis views (numpad-style presets in mainstream editors).
    enum class StandardView : uint8 {
        Front, Back, Left, Right, Top, Bottom
    };


    class EditorCamera {
    public:
        EditorCamera();
        ~EditorCamera() = default;

        EditorCamera(const EditorCamera&) = delete;
        EditorCamera& operator=(const EditorCamera&) = delete;

        void OnUpdate(float32 dt);
        void ProcessInput(float32 dt);

        // ── Phase 7: External input mode (Avalonia → Bridge) ──
        void SetExternalInputMode(bool enabled) { m_ExternalInput = enabled; }
        bool IsExternalInputMode() const { return m_ExternalInput; }
        void SetExternalInput(const EditorCameraInput& input) { m_ExternalInputState = input; }

        void SetActive(bool active) { m_Active = active; }
        bool IsActive() const { return m_Active; }

        void SetViewportSize(float32 width, float32 height);
        float32 GetViewportWidth() const { return m_ViewportWidth; }
        float32 GetViewportHeight() const { return m_ViewportHeight; }

        const float32* GetViewMatrixPtr() const { return m_ViewMatrix.Data(); }
        const float32* GetProjectionMatrixPtr() const { return m_ProjectionMatrix.Data(); }
        const float32* GetViewProjectionMatrixPtr() const { return m_ViewProjectionMatrix.Data(); }

        void SetFocusPoint(const Vec3& point) { m_FocusPoint = point; m_Dirty = true; }
        const Vec3& GetFocusPoint() const { return m_FocusPoint; }
        void SetPosition(const Vec3& pos) { m_Position = pos; }
        const Vec3& GetPosition() const { return m_Position; }
        float32 GetDistance() const { return m_Distance; }
        void SetDistance(float32 distance) { m_Distance = distance; m_SmoothZoom = distance; m_Dirty = true; }
        void SetFieldOfView(float32 degrees) { m_FieldOfView = degrees; m_Dirty = true; }
        float32 GetFieldOfView() const { return m_FieldOfView; }
        void SetOrthographicSize(float32 size) {
            m_OrthographicSize = size;
            m_SmoothOrthographicSize = size;
            m_Dirty = true;
        }
        float32 GetOrthographicSize() const { return m_OrthographicSize; }
        void SetClipPlanes(float32 nearPlane, float32 farPlane) {
            m_NearPlane = nearPlane; m_FarPlane = farPlane; m_Dirty = true;
        }
        float32 GetNearPlane() const { return m_NearPlane; }
        float32 GetFarPlane() const { return m_FarPlane; }
        uint32_t GetStateRevision() const { return m_StateRevision; }
        void BumpStateRevision() { ++m_StateRevision; }

        void SetProjectionType(CameraProjectionType type) {
            m_ProjectionType = type;
            m_SmoothZoom = m_Distance;
            m_SmoothOrthographicSize = m_OrthographicSize;
            m_Dirty = true;
        }
        CameraProjectionType GetProjectionType() const { return m_ProjectionType; }

        void SetPitch(float32 pitch) { m_Pitch = pitch; m_Dirty = true; }
        void SetYaw(float32 yaw) { m_Yaw = yaw; m_Dirty = true; }
        /// v1.32: camera roll in degrees, applied to the view up vector.
        void SetRoll(float32 roll);
        float32 GetPitch() const { return m_Pitch; }
        float32 GetYaw() const { return m_Yaw; }
        float32 GetRoll() const { return m_Roll; }

        /// Re-orient to a canonical axis view (keeps focus point and
        /// distance). Top/bottom are safe: the basis falls back away
        /// from the degenerate world-up when looking straight down/up.
        void SetStandardView(StandardView view);

        /// Relative orbit step (NumPad 2/4/6/8 in the viewport): yaw is
        /// wrapped to [-180,180), pitch is clamped to [-89,89] to avoid the
        /// straight-up/down degeneracy. Non-finite deltas are rejected.
        void OrbitBy(float32 yawDeltaDegrees, float32 pitchDeltaDegrees);

        void LockRotation(bool lock) { m_RotationLocked = lock; }
        bool IsRotationLocked() const { return m_RotationLocked; }

        float32 GetFlySpeed() const { return m_FlySpeed; }
        void SetFlySpeed(float32 speed) { m_FlySpeed = speed; }

        /// Mouse sensitivity multiplier on orbit/pan deltas (1.0 =
        /// legacy feel). Non-finite or non-positive values are
        /// rejected and the previous value is kept.
        void SetMouseSensitivity(float32 sensitivity);
        float32 GetMouseSensitivity() const { return m_MouseSensitivity; }
        /// Flip the sign of vertical mouse delta (pitch direction).
        void SetInvertY(bool invert) { m_InvertY = invert; }
        bool IsInvertY() const { return m_InvertY; }

        /// Default navigation speed, shared by the constructor and the ABI
        /// readback so the two can never disagree.
        static constexpr float32 kDefaultFlySpeed = 5.0f;

        // ── 吸附系统 ──
        void SetSnapMode(SnapMode mode) { m_SnapMode = mode; }
        SnapMode GetSnapMode() const { return m_SnapMode; }
        void SetGridSnapSize(float32 size) { m_GridSnapSize = (std::max)(0.01f, size); }
        float32 GetGridSnapSize() const { return m_GridSnapSize; }

        /** 将位置吸附到最近的网格点 */
        Vec3 SnapToGrid(const Vec3& position) const;
        /** 将角度吸附到最近的整数度数 */
        float32 SnapAngle(float32 degrees) const;

        // ── 空间查询 ──
        /** 获取相机方向向量 */
        Vec3 GetForwardVector() const;
        Vec3 GetRightVector() const;
        Vec3 GetUpVector() const;

        /** 从视口屏幕坐标发射射线（NDC 坐标 [-1,1]） */
        void ScreenToRay(float ndcX, float ndcY, Vec3& outOrigin, Vec3& outDirection) const;

        void Reset();

    private:
        void RecalculateMatrices();
        void ProcessFlyInput(float32 dt);
        void ProcessPanDirect(float32 deltaX, float32 deltaY);
        void ProcessOrbitInput(float32 dt);
        void ProcessPanInput(float32 dt);
        void ProcessScrollInput(float32 dt);
        void SmoothDamp(Vec3& current, const Vec3& target, Vec3& velocity,
                        float32 smoothTime, float32 dt);

        bool m_Active = false;
        CameraProjectionType m_ProjectionType = CameraProjectionType::Perspective;
        bool m_RotationLocked = false;

        float32 m_ViewportWidth  = 1280.0f;
        float32 m_ViewportHeight = 720.0f;

        Vec3   m_Position    = { 0.0f, 0.0f, 10.0f };
        float32 m_Yaw        = 0.0f;
        float32 m_Pitch      = 0.0f;
        float32 m_Roll       = 0.0f;
        float32 m_FlySpeed   = kDefaultFlySpeed;
        float32 m_MouseSensitivity = 1.0f;
        bool m_InvertY = false;

        Vec3   m_FocusPoint  = { 0.0f, 0.0f, 0.0f };
        float32 m_Distance   = 10.0f;
        float32 m_FieldOfView = 60.0f;
        float32 m_OrthographicSize = 5.0f;
        float32 m_NearPlane = 0.1f;
        float32 m_FarPlane = 1000.0f;
        uint32_t m_StateRevision = 0;
        float32 m_OrbitSpeed = 0.5f;
        float32 m_OrbitYaw   = 0.0f;
        float32 m_OrbitPitch = -20.0f;

        bool m_RightMouseDown = false;
        bool m_MiddleMouseDown = false;
        bool m_AltHeld = false;
        float32 m_LastMouseX = 0.0f;
        float32 m_LastMouseY = 0.0f;

        float32 m_OrbitVelocityYaw   = 0.0f;
        float32 m_OrbitVelocityPitch = 0.0f;
        float32 m_PanVelocityX       = 0.0f;
        float32 m_PanVelocityY       = 0.0f;

        Vec3   m_PanOffset    = { 0.0f, 0.0f, 0.0f };

        Mat4 m_ViewMatrix;
        Mat4 m_ProjectionMatrix;
        Mat4 m_ViewProjectionMatrix;

        Vec3 m_SmoothPosition;
        Vec3 m_SmoothVelocity;
        float32 m_SmoothYaw         = 0.0f;
        float32 m_SmoothPitch       = 0.0f;
        float32 m_SmoothYawVelocity = 0.0f;
        float32 m_SmoothPitchVelocity = 0.0f;
        float32 m_SmoothZoom        = 0.0f;
        float32 m_SmoothZoomVelocity = 0.0f;
        float32 m_SmoothOrthographicSize = 5.0f;
        bool    m_Dirty             = true;

        // ── Phase 7: External input ──
        bool m_ExternalInput = false;
        EditorCameraInput m_ExternalInputState;

        // ── 吸附 ──
        SnapMode m_SnapMode = SnapMode::None;
        float32  m_GridSnapSize = 0.5f;
    };

} // namespace Engine