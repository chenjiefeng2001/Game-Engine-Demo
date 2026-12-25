#pragma once

/**
 * @file EditorDefs.h
 * @brief 编辑器公共类型定义 — 变换工具、吸附、书签、过滤等
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include <string>
#include <vector>
#include <functional>

namespace Engine {

    // ═══════════════════════════════════════════════════════════════
    // 0. 面板可见性
    // ═══════════════════════════════════════════════════════════════

    struct PanelVisibility {
        // ── 基础面板 ──
        bool sceneHierarchy = true;   // 实体层级树
        bool inspector      = true;
        bool console        = true;
        bool performance    = true;
        bool contentBrowser = true;
        bool assetBrowser   = true;
        bool depGraph       = false;
        bool viewport       = true;
        bool rendererDebug  = false;

        // ── 工具面板 ──
        bool shaderGraph    = false;  // 着色器图编辑器
        bool vfxEditor      = false;  // VFX 编辑器
        bool animationEditor = false; // 动画编辑器
        bool uvEditor       = false;  // UV editor (9.411)
        bool materialGraph  = false;  // Material graph editor (9.419)
        bool animationTimeline = false; // Animation timeline editor (9.426)
        bool rigSkin           = false; // Rig and skin editor (9.433)
        bool sculpt            = false; // Sculpt editor (9.439)

        // ── 场景面板 ──
        bool sceneManager    = true;
        bool sceneViewerPanel = true;
        bool scenePanelTabbed = false;
    };

    // ═══════════════════════════════════════════════════════════════
    // 2. 选择模式 & 吸附模式
    // ═══════════════════════════════════════════════════════════════

    enum class SelectionMode : uint8 {
        Object  = 0,  ///< 选择 GameObject
        Vertex  = 1,  ///< 选择网格顶点
        Edge    = 2,  ///< 选择网格边缘
        Face    = 3   ///< 选择网格面片
    };


    enum class SnapMode : uint8 {
        None    = 0,   ///< 无吸附（新增）
        Grid    = 1,   ///< 网格吸附
        Vertex  = 2,   ///< 顶点吸附（需按住 V 键）
        Surface = 3,   ///< 表面贴合
        COUNT   = 4
    };

    inline const char* SnapModeName(SnapMode m) {
        switch (m) {
            case SnapMode::Grid:    return "Grid Snap";
            case SnapMode::Vertex:  return "Vertex Snap";
            case SnapMode::Surface: return "Surface Placement";
            default: return "Unknown";
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // 3. 选择过滤掩码
    // ═══════════════════════════════════════════════════════════════

    struct SelectionMask {
        bool allowGeometry  = true;
        bool allowLights    = true;
        bool allowAudio     = true;
        bool allowTriggers  = true;
        bool allowParticles = true;
        bool allowCameras   = true;
        bool allowColliders = false;  ///< 默认不可框选碰撞体
    };

    // ═══════════════════════════════════════════════════════════════
    // 4. 相机书签
    // ═══════════════════════════════════════════════════════════════

    struct CameraBookmark {
        std::string name;
        Vec3 position{0.0f, 0.0f, 10.0f};
        Vec3 focusPoint{0.0f, 0.0f, 0.0f};
        float distance = 10.0f;
        float yaw = 0.0f;
        float pitch = 0.0f;
        float orbitYaw = 0.0f;
        float orbitPitch = 0.0f;
        float roll = 0.0f;
        float fieldOfView = 60.0f;
        float orthographicSize = 5.0f;
        float nearPlane = 0.1f;
        float farPlane = 1000.0f;
        bool orthographic = false;
        bool valid = false;
    };

    // ═══════════════════════════════════════════════════════════════
    // 5. 孤立模式状态
    // ═══════════════════════════════════════════════════════════════

    struct IsolationState {
        bool  active = false;
        /// Scene entity ID of the isolated subtree root.
        uint64 isolatedObjectId = 0;
        std::string sceneName;
        /// Mesh visibility snapshot taken on enter (entity ID ->
        /// previous m_Visible); restored on exit (9.300).
        std::vector<std::pair<uint64, bool>> savedMeshVisibility;
    };

    /// Hidden-object state ("Hide Selected" / "Show All"): the snapshot is
    /// taken the first time an object is hidden and restored by Unhide All.
    struct HideState {
        std::vector<std::pair<uint64, bool>> savedMeshVisibility;
    };

} // namespace Engine