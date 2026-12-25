#pragma once

/**
 * @file ViewportConfig.h
 * @brief 视口配置数据结构 — 将"画什么"与"怎么画"解耦
 *
 * 所有视口相关的开关、参数打包到纯数据结构中，
 * ViewportPanel 引用此配置运行，而非硬编码散落的 bool 变量。
 */

#include "Engine/Types.h"
#include "Engine/Core/ViewMode.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/ViewportMeasurement.h"
#include <string>
#include <cstdint>
#include <vector>

namespace Engine {

    // ──────────────────────────────────────────────
    // 1. 投影类型枚举
    // ──────────────────────────────────────────────
    enum class ProjectionType : uint8 {
        Perspective,   ///< 透视投影（默认）
        Orthographic   ///< 正交投影（三视图）
    };

    // ──────────────────────────────────────────────
    // 2. 相机配置
    // ──────────────────────────────────────────────
    struct CameraConfig {
        float FOV            = 60.0f;   ///< 视野角度（度）
        float NearClip       = 0.1f;    ///< 近裁剪面
        float FarClip        = 1000.0f; ///< 远裁剪面
        ProjectionType Type  = ProjectionType::Perspective;

        // 初始视口相机姿态（编辑器默认俯瞰原点）
        float PositionX = 0.0f;
        float PositionY = 5.0f;
        float PositionZ = 10.0f;
        float Pitch     = -30.0f;   ///< 俯仰角（度）
        float Yaw       = -45.0f;   ///< 偏航角（度）
        float Distance  = 10.0f;    ///< 到焦点的距离（轨道模式）
        /// 9.347: optional camera roll (degrees; omitted from JSON at 0 so
        /// legacy camera objects keep their original 10 fields).
        float Roll      = 0.0f;
        /// 9.350: optional orthographic half-height (default matches
        /// EditorCamera; omitted from JSON at default so legacy camera
        /// objects keep their original 10 fields).
        float OrthoSize = 5.0f;
    };

    // ──────────────────────────────────────────────
    // 3. 视口显示配置
    // ──────────────────────────────────────────────
    struct ViewportConfig {
        std::string Name;

        // ── 相机 ──
        CameraConfig Camera;

        // ── 显示开关 ──
        bool ShowGrid           = true;    ///< 显示参考网格
        bool ShowGizmos         = true;    ///< 显示 ImGuizmo 操作手柄
        bool ShowGridAxis       = true;    ///< 显示坐标轴指示

        // ── 渲染模式 ──
        ViewMode CurrentMode = ViewMode::Normal;

        /// ── Gizmo 空间控制 ──
        bool GizmoLocal = false;     ///< true=Local, false=World
        int  GizmoMode  = 0;         ///< 0=Translate, 1=Rotate, 2=Scale
        /// 9.351: optional authoritative active tool name
        /// ("Select"/"Hand"/"Translate"/"Rotate"/"Scale"). Empty keeps the
        /// legacy GizmoMode fallback; omitted from JSON when empty so
        /// default configs retain their 14-key shape.
        std::string ActiveTool;

        // ── 吸附 ──
        bool  SnapEnabled = false;
        float SnapValue   = 0.5f;

        /// 9.352: optional object-mode editing state (all omitted from JSON
        /// at their defaults so legacy configs keep the original 14 keys).
        int   PivotMode = 0;   ///< 0=Median,1=Active,2=Individual,3=Bounds,4=Cursor
        Vec3  CursorPosition = {0.0f, 0.0f, 0.0f}; ///< authored 3D cursor
        float RotationSnapDegrees = 45.0f;         ///< gizmo rotation snap [1,180]
        bool  ProportionalEditingEnabled = false;
        bool  ProportionalConnectedOnly = false;   ///< geodesic topology falloff
        float ProportionalRadius = 1.0f;           ///< [0.01,1000]
        int   ProportionalFalloff = 5;             ///< 0=Constant..5=Smooth

        /// 9.354: optional selection filter mask + measurement session state.
        SelectionMask SelectionFilter;
        bool MeasureEnabled = false;
        int  MeasureMode = 0; ///< 0=Distance, 1=Angle

        // ── 相机飞行速度 ──
        float CameraFlySpeed = 5.0f;

        // ── 网格配置（用于 EditorOverlay 的无限网格着色器） ──
        float GridSize        = 20.0f;    ///< 网格总尺寸
        float GridCellSize    = 1.0f;     ///< 单元格大小
        int   GridSubdivision = 1;        ///< 子网格细分（用于精确对齐）

        /// 9.346: completed ruler annotations (optional JSON field; empty
        /// omits the key so legacy configs keep the original 14 fields).
        std::vector<MeasurementSegment> Measurements;
    };

    // ──────────────────────────────────────────────
    // 4. 视口可见性层级名称（用于 UI 显示）
    // ──────────────────────────────────────────────
    namespace ViewportLayer {
        enum : uint32 {
            StaticGeometry  = 0,
            DynamicObjects  = 1,
            LightIcons      = 2,
            Particles       = 3,
            TriggerVolumes  = 4,
            CollisionDebug  = 5,
            SkeletonDebug   = 6,
            COUNT           = 7
        };

        inline const char* ToString(uint32 layer) {
            switch (layer) {
                case StaticGeometry:  return "Static Geometry";
                case DynamicObjects:  return "Dynamic Objects";
                case LightIcons:      return "Light Icons";
                case Particles:       return "Particles";
                case TriggerVolumes:  return "Trigger Volumes";
                case CollisionDebug:  return "Collision Debug";
                case SkeletonDebug:   return "Skeleton Debug";
                default:              return "Unknown";
            }
        }
    }

} // namespace Engine