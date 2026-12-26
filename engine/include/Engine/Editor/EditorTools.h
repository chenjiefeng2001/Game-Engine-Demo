#pragma once

/**
 * @file EditorTools.h
 * @brief 编辑器增强工具集 — 书签快捷键、选择过滤、孤立模式、聚焦
 *
 * 9.302 清理后仅保留有真实效果或仍有活跃调用方的工具：
 *   1. 相机书签快捷键 (Ctrl+1-9 保存, 1-9 加载)
 *   2. 选择过滤掩码 (视口拾取门控)
 *   3. 孤立模式 / 局部视图 (Local View)
 *   4. 摄像机聚焦辅助
 *
 * 已删除：高级变换工具面板、选择过滤面板、层级可见性面板、
 * 性能统计悬浮窗、书签 UI 面板与"高级设置"组合窗口（全部零调用方，
 * 功能已在工具栏/右键菜单/快捷键/性能窗口中可达）。
 */

#include "Engine/Types.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Core/RHI/MathTypes.h"
#include <string>

namespace Engine {

    class Scene;      // ApplyIsolationToScene / RestoreIsolationFromScene
    class GameObject; // ClassifySceneObject / PassesSelectionFilter

    // ═══════════════════════════════════════════════════════════════
    // 1. 相机书签快捷键
    // ═══════════════════════════════════════════════════════════════

    /** 处理书签快捷键 (Ctrl+1-9 保存, 1-9 加载)，返回 true 如果消费了按键 */
    bool HandleCameraBookmarkShortcuts(EditorCamera& camera);

    /// Captures the full camera view state (focus point, distance, Euler
    /// yaw/pitch, roll, projection mode, FOV, orthographic size and clip
    /// planes) into @p outBookmark. The existing name is preserved and
    /// `valid` is set. Returns false and leaves @p outBookmark untouched when
    /// any field is non-finite or outside its valid range.
    bool CaptureCameraBookmark(const EditorCamera& camera,
                               CameraBookmark& outBookmark);

    /// Applies a captured/valid bookmark to @p camera, restoring the full
    /// orientation, roll, projection and lens/clip settings as well as the
    /// focus point and distance. Validates every field first; invalid
    /// bookmarks leave the camera untouched and return false.
    bool ApplyCameraBookmark(const CameraBookmark& bookmark,
                             EditorCamera& camera);

    /// Managed bookmark slots (0..9, matching Ctrl+1..0 / 1..0 shortcuts).
    bool SaveCameraBookmark(int index, const EditorCamera& camera);
    bool LoadCameraBookmark(int index, EditorCamera& camera);
    bool HasCameraBookmark(int index);

    /// Bookmark file persistence (9.599). When a non-empty storage path is
    /// configured the manager lazily loads it on first access and writes it
    /// after every successful save. Empty path keeps bookmarks in memory only.
    bool SaveCameraBookmarksToFile(const std::string& path);
    bool LoadCameraBookmarksFromFile(const std::string& path);
    void SetCameraBookmarkStoragePath(const std::string& path);
    const std::string& GetCameraBookmarkStoragePath();

    // ═══════════════════════════════════════════════════════════════
    // 2. 选择过滤（视口拾取门控）
    // ═══════════════════════════════════════════════════════════════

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
    // 3. 孤立模式（局部视图）
    // ═══════════════════════════════════════════════════════════════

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

    /**
     * @brief 隐藏给定对象及其所有后代
     *
     * 首次隐藏时对 MeshComponent 可见性做快照（再次隐藏同一对象不会重复记录），
     * 返回本次实际由可见变为隐藏的网格数。
     */
    uint32 HideObjectsInScene(Scene& scene,
                              const std::vector<GameObject*>& targets,
                              HideState& hide);

    /**
     * @brief 恢复所有被 HideObjectsInScene 隐藏的网格可见性
     *
     * 对象在隐藏期间被删除时跳过（快照按实体 ID 查找）；快照被清空。
     */
    void UnhideAllInScene(Scene& scene, HideState& hide);

    // ══════════════════════════════════════════════════════════════
    // 4. CPU 射线拾取辅助（测量/工具，9.335）
    // ══════════════════════════════════════════════════════════════

    /// Cast a world-space ray against one object: real mesh triangles when a
    /// runtime mesh is bound, otherwise the conservative world AABB. Returns
    /// the nearest hit along the normalized direction (mesh misses fall back
    /// to bounds only when no mesh hit existed). Inactive objects reject.
    bool TryRaycastObject(GameObject& object, const Vec3& rayOrigin,
                          const Vec3& rayDirection, Vec3& outHit,
                          float* outDistance = nullptr);

} // namespace Engine
