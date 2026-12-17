#pragma once

/**
 * @file EditorTools.h
 * @brief 编辑器增强工具集 — 变换操作、吸附、书签、选择过滤、统计悬浮窗
 *
 * 整合了工业级编辑器所需的进阶功能模块:
 *   1. 万向操作杆 (World/Local/Parent, Center/Pivot, 平面约束)
 *   2. 极速吸附 (Grid/Vertex/Surface)
 *   3. 相机书签系统 (Ctrl+1-9 保存, 1-9 加载)
 *   4. 选择过滤掩码 (Geometry/Lights/Audio/Triggers...)
 *   5. 层级可见性管理 + 孤立模式 (Isolation)
 *   6. 性能统计悬浮窗 (FPS/DrawCalls/VRAM)
 *   7. 摄像机聚焦
 */

#include "Engine/Types.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Core/RHI/MathTypes.h"

namespace Engine {

    class Scene;      // ApplyIsolationToScene / RestoreIsolationFromScene
    class GameObject; // ClassifySceneObject / PassesSelectionFilter

    // ═══════════════════════════════════════════════════════════════
    // 1. 高级变换工具
    // ═══════════════════════════════════════════════════════════════
    void DrawAdvancedTransformTools(GizmoOperation& currentOp,
                                     GizmoSpace& currentSpace,
                                     PivotMode& currentPivot,
                                     bool& snapEnabled,
                                     SnapConfig& snapCfg);

    // ═══════════════════════════════════════════════════════════════
    // 2. 选择过滤面板
    // ═══════════════════════════════════════════════════════════════
    void DrawSelectionFilterPanel(SelectionMask& mask);

    /// Object category for the viewport selection filter (9.301).
    enum class SceneObjectCategory : uint8 {
        Geometry = 0,
        Lights,
        Audio,
        Triggers,
        Particles,
        Cameras,
        Colliders,
    };

    /**
     * @brief 按最具体的组件给对象分类
     *
     * 优先级：Light > Audio > Camera > Trigger(传感器碰撞体) >
     * Collider > Particles > Geometry。只有 Transform 的对象归为
     * Geometry（默认允许，不因未知而不可选）。
     */
    SceneObjectCategory ClassifySceneObject(const GameObject& object);

    /// True when the object's category is allowed by the mask.
    bool PassesSelectionFilter(const GameObject& object,
                               const SelectionMask& mask);

    // ═══════════════════════════════════════════════════════════════
    // 3. 层级可见性管理 + 孤立模式
    // ═══════════════════════════════════════════════════════════════
    void DrawLayerVisibilityPanel(uint32& visibilityMask, IsolationState& isolation);

    /**
     * @brief 进入孤立模式：仅保留孤立子树可见（9.300）
     *
     * 对所有对象（含子对象）的 MeshComponent 可见性做快照，
     * 子树之外的网格隐藏。isolation.active 且 isolatedObjectId
     * 指向存在的实体；返回被隐藏的网格数（0 表示状态被拒绝）。
     */
    uint32 ApplyIsolationToScene(Scene& scene, IsolationState& isolation);

    /**
     * @brief 退出孤立模式：按快照恢复网格可见性
     *
     * 对象在孤立期间被删除时跳过（快照按实体 ID 查找）。
     */
    void RestoreIsolationFromScene(Scene& scene, IsolationState& isolation);

    // ═══════════════════════════════════════════════════════════════
    // 4. 性能统计悬浮窗
    // ═══════════════════════════════════════════════════════════════
    void DrawStatsOverlay(const StatsOverlayConfig& cfg,
                           float fps, float frameTimeMs,
                           uint32 drawCalls, uint32 verts, uint32 tris,
                           uint64 vramBytes);

    // ═══════════════════════════════════════════════════════════════
    // 5. 相机书签 UI
    // ═══════════════════════════════════════════════════════════════
    void DrawCameraBookmarksUI(EditorCamera& camera);

    /** 处理书签快捷键 (Ctrl+1-9 保存, 1-9 加载)，返回 true 如果消费了按键 */
    bool HandleCameraBookmarkShortcuts(EditorCamera& camera);

    // ═══════════════════════════════════════════════════════════════
    // 6. 摄像机聚焦
    // ═══════════════════════════════════════════════════════════════
    void FocusCameraOnObject(EditorCamera& camera, const Vec3& targetPos, float radius);

    // ═══════════════════════════════════════════════════════════════
    // 7. 高级编辑器设置面板（完整组合）
    // ═══════════════════════════════════════════════════════════════
    void DrawAdvancedEditorSettings(GizmoOperation& currentOp,
                                     GizmoSpace& currentSpace,
                                     PivotMode& currentPivot,
                                     SnapConfig& snapCfg,
                                     SelectionMask& selMask,
                                     uint32& visibilityMask,
                                     IsolationState& isolation,
                                     EditorCamera& camera,
                                     bool showPanel);

} // namespace Engine