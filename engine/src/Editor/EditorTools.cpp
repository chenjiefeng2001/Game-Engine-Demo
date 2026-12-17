#include "Engine/Editor/EditorTools.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/SpriteComponent.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/GameObject/CameraComponent.h"
#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/Audio/AudioSourceComponent.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>

namespace Engine {

    // ═══════════════════════════════════════════════════════════════
    // 1. 增强工具栏 — 高级变换 + 吸附 + 选择过滤 + 孤立模式
    // ═══════════════════════════════════════════════════════════════

    /** 在工具栏中绘制高级变换工具组（Gizmo 模式/空间/轴心） */
    // ═══════════════════════════════════════════════════════════════
    // 2. 相机书签管理
    // ═══════════════════════════════════════════════════════════════

    class CameraBookmarkManager {
    public:
        static constexpr int kMaxBookmarks = 10;

        CameraBookmarkManager() {
            for (int i = 0; i < kMaxBookmarks; ++i) {
                m_Bookmarks[i].name = "Bookmark " + std::to_string(i + 1);
            }
        }

        /** 保存当前相机状态到书签索引 */
        void SaveBookmark(int index, const EditorCamera& camera) {
            if (index < 0 || index >= kMaxBookmarks) return;
            auto& bm = m_Bookmarks[index];
            bm.position   = camera.GetPosition();
            bm.focusPoint = camera.GetFocusPoint();
            bm.distance   = camera.GetDistance();
            bm.pitch      = 0.0f;   // EditorCamera 不直接暴露 pitch/yaw
            bm.yaw        = 0.0f;
            ENGINE_LOG_INFO("CameraBookmark", "Saved bookmark {}: '{}'", index + 1, bm.name);
        }

        /** 加载书签状态到相机 */
        void LoadBookmark(int index, EditorCamera& camera) {
            if (index < 0 || index >= kMaxBookmarks) return;
            const auto& bm = m_Bookmarks[index];
            camera.SetPosition(bm.position);
            camera.SetFocusPoint(bm.focusPoint);
            camera.SetDistance(bm.distance);
            ENGINE_LOG_INFO("CameraBookmark", "Loaded bookmark {}: '{}'", index + 1, bm.name);
        }

        /** 重命名书签 */
        void RenameBookmark(int index, const std::string& name) {
            if (index < 0 || index >= kMaxBookmarks) return;
            m_Bookmarks[index].name = name;
        }

        const CameraBookmark& GetBookmark(int index) const {
            return m_Bookmarks[index];
        }

        int GetCount() const { return kMaxBookmarks; }

        /** 处理快捷键（外部调用） */
        bool HandleShortcuts(EditorCamera& camera) {
            IInput* input = Input::Get();
            if (!input) return false;

            bool ctrl = input->IsKeyDown(KeyCode::LeftCtrl) ||
                        input->IsKeyDown(KeyCode::RightCtrl);

            for (int i = 0; i < kMaxBookmarks; ++i) {
                KeyCode numKey = static_cast<KeyCode>(static_cast<int>(KeyCode::Num0) + (i + 1) % 10);
                if (input->IsKeyPressed(numKey)) {
                    if (ctrl) {
                        SaveBookmark(i, camera);
                    } else {
                        LoadBookmark(i, camera);
                    }
                    return true;
                }
            }
            return false;
        }

    private:
        CameraBookmark m_Bookmarks[kMaxBookmarks];
    };

    // 全局书签管理器实例
    static CameraBookmarkManager s_BookmarkManager;

    // ═══════════════════════════════════════════════════════════════
    // 3. 选择过滤与孤立模式（真实效果：拾取门控 / 视口局部视图）
    // ═══════════════════════════════════════════════════════════════

    SceneObjectCategory ClassifySceneObject(const GameObject& object) {
        // Most specific component wins: a light with a collider is a
        // light, a camera with a mesh is a camera, etc.
        if (object.HasComponent<LightComponent>()) return SceneObjectCategory::Lights;
        if (object.HasComponent<AudioSourceComponent>()) return SceneObjectCategory::Audio;
        if (object.HasComponent<CameraComponent>()) return SceneObjectCategory::Cameras;
        if (object.HasComponent<ColliderComponent>()) {
            return object.GetComponent<ColliderComponent>()->IsSensor()
                       ? SceneObjectCategory::Triggers
                       : SceneObjectCategory::Colliders;
        }
        // No particle component exists yet; the category stays reserved.
        return SceneObjectCategory::Geometry;
    }

    bool PassesSelectionFilter(const GameObject& object,
                               const SelectionMask& mask) {
        switch (ClassifySceneObject(object)) {
            case SceneObjectCategory::Geometry:  return mask.allowGeometry;
            case SceneObjectCategory::Lights:    return mask.allowLights;
            case SceneObjectCategory::Audio:     return mask.allowAudio;
            case SceneObjectCategory::Triggers:  return mask.allowTriggers;
            case SceneObjectCategory::Particles: return mask.allowParticles;
            case SceneObjectCategory::Cameras:   return mask.allowCameras;
            case SceneObjectCategory::Colliders: return mask.allowColliders;
        }
        return true;
    }

    uint32 ApplyIsolationToScene(Scene& scene, IsolationState& isolation) {
        if (!isolation.active) return 0;
        GameObject* isolated = scene.FindByEntityId(isolation.isolatedObjectId);
        if (!isolated) {
            // Stale target: refuse instead of hiding the whole scene.
            isolation.active = false;
            isolation.savedMeshVisibility.clear();
            return 0;
        }

        // The isolated subtree stays visible, everything else is hidden.
        std::unordered_map<uint64, bool> keep;
        std::function<void(GameObject*)> collect = [&](GameObject* node) {
            if (!node) return;
            keep[node->GetSceneEntityId()] = true;
            for (const auto& child : node->GetChildren()) collect(child.get());
        };
        collect(isolated);

        isolation.savedMeshVisibility.clear();
        uint32 hidden = 0;
        std::function<void(GameObject*)> visit = [&](GameObject* node) {
            if (!node) return;
            const uint64 id = node->GetSceneEntityId();
            if (auto* meshComp = node->GetComponent<MeshComponent>()) {
                isolation.savedMeshVisibility.push_back({id, meshComp->m_Visible});
                if (keep.find(id) == keep.end() && meshComp->m_Visible) {
                    meshComp->m_Visible = false;
                    ++hidden;
                }
            }
            for (const auto& child : node->GetChildren()) visit(child.get());
        };
        for (const auto& root : scene.GetObjects()) visit(root.get());
        return hidden;
    }

    void RestoreIsolationFromScene(Scene& scene, IsolationState& isolation) {
        for (const auto& [id, visible] : isolation.savedMeshVisibility) {
            GameObject* obj = scene.FindByEntityId(id);
            if (!obj) continue; // deleted while isolated
            if (auto* meshComp = obj->GetComponent<MeshComponent>())
                meshComp->m_Visible = visible;
        }
        isolation.savedMeshVisibility.clear();
        isolation.active = false;
    }

    // ═══════════════════════════════════════════════════════════════
    // 7. 摄像机聚焦实现
    // ═══════════════════════════════════════════════════════════════

    void FocusCameraOnObject(EditorCamera& camera, const Vec3& targetPos, float radius) {
        camera.SetFocusPoint(targetPos);
        camera.SetDistance(radius * 2.5f);
        ENGINE_LOG_INFO("Editor", "Camera focused on position (%.1f, %.1f, %.1f), dist=%.1f",
                        targetPos.x, targetPos.y, targetPos.z, radius * 2.5f);
    }

    bool HandleCameraBookmarkShortcuts(EditorCamera& camera) {
        return s_BookmarkManager.HandleShortcuts(camera);
    }

} // namespace Engine