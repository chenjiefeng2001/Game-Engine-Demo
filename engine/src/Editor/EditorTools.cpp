#include "Engine/Editor/EditorTools.h"
#include "Engine/Editor/SelectionAlignment.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/EditorCameraBookmarkTools.h"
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
#include <filesystem>
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <limits>

namespace Engine {

    // ═══════════════════════════════════════════════════════════════
    // 1. 增强工具栏 — 高级变换 + 吸附 + 选择过滤 + 孤立模式
    // ═══════════════════════════════════════════════════════════════

    /** 在工具栏中绘制高级变换工具组（Gizmo 模式/空间/轴心） */
    // ═══════════════════════════════════════════════════════════════
    // 2. 相机书签管理
    // ═══════════════════════════════════════════════════════════════

    bool CaptureCameraBookmark(const EditorCamera& camera,
                               CameraBookmark& outBookmark) {
        CameraBookmark bm;
        bm.name = outBookmark.name;
        bm.position = camera.GetPosition();
        bm.focusPoint = camera.GetFocusPoint();
        bm.distance = camera.GetDistance();
        bm.yaw = camera.GetYaw();
        bm.pitch = camera.GetPitch();
        bm.roll = camera.GetRoll();
        bm.fieldOfView = camera.GetFieldOfView();
        bm.orthographicSize = camera.GetOrthographicSize();
        bm.nearPlane = camera.GetNearPlane();
        bm.farPlane = camera.GetFarPlane();
        bm.orthographic =
            camera.GetProjectionType() == CameraProjectionType::Orthographic;
        bm.valid = true;
        if (!IsValidCameraBookmark(bm)) return false;
        outBookmark = std::move(bm);
        return true;
    }

    bool ApplyCameraBookmark(const CameraBookmark& bookmark,
                             EditorCamera& camera) {
        if (!IsValidCameraBookmark(bookmark)) return false;
        camera.SetProjectionType(bookmark.orthographic
                                     ? CameraProjectionType::Orthographic
                                     : CameraProjectionType::Perspective);
        camera.SetFieldOfView(bookmark.fieldOfView);
        camera.SetOrthographicSize(bookmark.orthographicSize);
        camera.SetClipPlanes(bookmark.nearPlane, bookmark.farPlane);
        camera.SetFocusPoint(bookmark.focusPoint);
        camera.SetDistance(bookmark.distance);
        camera.SetYaw(bookmark.yaw);
        camera.SetPitch(bookmark.pitch);
        camera.SetRoll(bookmark.roll);
        return true;
    }

    class CameraBookmarkManager {
    public:
        static constexpr int kMaxBookmarks = kCameraBookmarkSlotCount;

        CameraBookmarkManager()
            : m_Bookmarks(MakeDefaultCameraBookmarkTable()) {}

        void SetStoragePath(const std::string& path) {
            m_StoragePath = path;
            m_Bookmarks = MakeDefaultCameraBookmarkTable();
            // 非空路径下次访问时惰性装载；空路径保持纯内存模式。
            m_Loaded = m_StoragePath.empty();
        }

        const std::string& StoragePath() const { return m_StoragePath; }

        bool SaveToFile(const std::string& path) {
            if (path.empty()) return false;
            EnsureLoaded();
            return SaveCameraBookmarkTableToFile(m_Bookmarks, path);
        }

        bool LoadFromFile(const std::string& path) {
            CameraBookmarkTable loaded;
            if (!LoadCameraBookmarkTableFromFile(path, loaded)) return false;
            m_Bookmarks = std::move(loaded);
            m_Loaded = true;
            return true;
        }

        bool SaveBookmark(int index, const EditorCamera& camera) {
            if (index < 0 || index >= kMaxBookmarks) return false;
            EnsureLoaded();
            CameraBookmark captured;
            captured.name = m_Bookmarks[index].name;
            if (!CaptureCameraBookmark(camera, captured)) return false;
            m_Bookmarks[index] = std::move(captured);
            Persist();
            ENGINE_LOG_INFO("CameraBookmark", "Saved bookmark {}: '{}'",
                            index + 1, m_Bookmarks[index].name);
            return true;
        }

        bool LoadBookmark(int index, EditorCamera& camera) {
            if (index < 0 || index >= kMaxBookmarks) return false;
            EnsureLoaded();
            const auto& bm = m_Bookmarks[index];
            if (!ApplyCameraBookmark(bm, camera)) return false;
            ENGINE_LOG_INFO("CameraBookmark", "Loaded bookmark {}: '{}'",
                            index + 1, bm.name);
            return true;
        }

        bool HasBookmark(int index) {
            if (index < 0 || index >= kMaxBookmarks) return false;
            EnsureLoaded();
            return m_Bookmarks[index].valid;
        }

        bool HandleShortcuts(EditorCamera& camera) {
            IInput* input = Input::Get();
            if (!input) return false;
            EnsureLoaded();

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
        void EnsureLoaded() {
            if (m_Loaded) return;
            m_Loaded = true;
            if (m_StoragePath.empty()) return;
            CameraBookmarkTable loaded;
            if (LoadCameraBookmarkTableFromFile(m_StoragePath, loaded))
                m_Bookmarks = std::move(loaded);
        }

        void Persist() {
            if (m_StoragePath.empty()) return;
            std::error_code ec;
            const std::filesystem::path storagePath(m_StoragePath);
            const std::filesystem::path parent = storagePath.parent_path();
            if (!parent.empty())
                std::filesystem::create_directories(parent, ec);
            if (!SaveCameraBookmarkTableToFile(m_Bookmarks, m_StoragePath)) {
                ENGINE_LOG_WARN("CameraBookmark",
                                "Failed to persist bookmarks: {}",
                                m_StoragePath);
            }
        }

        CameraBookmarkTable m_Bookmarks;
        std::string m_StoragePath;
        bool m_Loaded = true;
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

    uint32 HideObjectsInScene(Scene& scene,
                              const std::vector<GameObject*>& targets,
                              HideState& hide) {
        std::unordered_map<uint64, bool> snapshotted;
        for (const auto& [id, visible] : hide.savedMeshVisibility)
            snapshotted[id] = visible;

        uint32 hidden = 0;
        std::function<void(GameObject*)> visit = [&](GameObject* node) {
            if (!node) return;
            const uint64 id = node->GetSceneEntityId();
            if (auto* meshComp = node->GetComponent<MeshComponent>()) {
                if (snapshotted.find(id) == snapshotted.end()) {
                    hide.savedMeshVisibility.push_back(
                        {id, meshComp->m_Visible});
                    snapshotted[id] = meshComp->m_Visible;
                }
                if (meshComp->m_Visible) {
                    meshComp->m_Visible = false;
                    ++hidden;
                }
            }
            for (const auto& child : node->GetChildren()) visit(child.get());
        };
        for (GameObject* target : targets) visit(target);
        return hidden;
    }

    void UnhideAllInScene(Scene& scene, HideState& hide) {
        for (const auto& [id, visible] : hide.savedMeshVisibility) {
            GameObject* obj = scene.FindByEntityId(id);
            if (!obj) continue; // deleted while hidden
            if (auto* meshComp = obj->GetComponent<MeshComponent>())
                meshComp->m_Visible = visible;
        }
        hide.savedMeshVisibility.clear();
    }

    // ═══════════════════════════════════════════════════════════════
    // 书签快捷键对外入口
    // ═══════════════════════════════════════════════════════════════

    bool HandleCameraBookmarkShortcuts(EditorCamera& camera) {
        return s_BookmarkManager.HandleShortcuts(camera);
    }

    bool SaveCameraBookmark(int index, const EditorCamera& camera) {
        return s_BookmarkManager.SaveBookmark(index, camera);
    }

    bool LoadCameraBookmark(int index, EditorCamera& camera) {
        return s_BookmarkManager.LoadBookmark(index, camera);
    }

    bool HasCameraBookmark(int index) {
        return s_BookmarkManager.HasBookmark(index);
    }

    bool SaveCameraBookmarksToFile(const std::string& path) {
        return s_BookmarkManager.SaveToFile(path);
    }

    bool LoadCameraBookmarksFromFile(const std::string& path) {
        return s_BookmarkManager.LoadFromFile(path);
    }

    void SetCameraBookmarkStoragePath(const std::string& path) {
        s_BookmarkManager.SetStoragePath(path);
    }

    const std::string& GetCameraBookmarkStoragePath() {
        return s_BookmarkManager.StoragePath();
    }


bool TryRaycastObject(GameObject& object, const Vec3& rayOrigin,
                      const Vec3& rayDirection, Vec3& outHit,
                      float* outDistance) {
    if (!object.IsActiveInHierarchy()) return false;
    const float lenSq = rayDirection.x * rayDirection.x +
                        rayDirection.y * rayDirection.y +
                        rayDirection.z * rayDirection.z;
    if (!std::isfinite(rayOrigin.x) || !std::isfinite(rayOrigin.y) ||
        !std::isfinite(rayOrigin.z) || !std::isfinite(lenSq) ||
        lenSq <= 1e-12f)
        return false;
    const Vec3 dir(rayDirection.x / std::sqrt(lenSq),
                   rayDirection.y / std::sqrt(lenSq),
                   rayDirection.z / std::sqrt(lenSq));
    const glm::vec3 origin(rayOrigin.x, rayOrigin.y, rayOrigin.z);
    const glm::vec3 worldDir(dir.x, dir.y, dir.z);
    const glm::mat4 world =
        glm::make_mat4(object.GetTransform().GetWorldMatrix().Data());

    bool found = false;
    float best = std::numeric_limits<float>::max();
    glm::vec3 bestLocalHit(0.0f);

    auto* meshComp = object.GetComponent<MeshComponent>();
    if (meshComp && meshComp->HasMesh()) {
        const auto& mesh = *meshComp->GetMesh();
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        if (!vertices.empty()) {
            const float detWorld = glm::determinant(glm::mat3(world));
            if (std::isfinite(detWorld) && std::abs(detWorld) > 1e-10f) {
                const glm::mat4 inv = glm::inverse(world);
                const glm::vec3 localOrigin =
                    glm::vec3(inv * glm::vec4(origin, 1.0f));
                const glm::vec3 localDir =
                    glm::mat3(inv) * worldDir;
                const auto triVertex = [&](size_t tri, size_t corner) -> uint32 {
                    if (indices.empty())
                        return static_cast<uint32>(tri * 3 + corner);
                    return indices[tri * 3 + corner];
                };
                const size_t triCount = indices.empty()
                                            ? vertices.size() / 3
                                            : indices.size() / 3;
                for (size_t tri = 0; tri < triCount; ++tri) {
                    const uint32 i0 = triVertex(tri, 0);
                    const uint32 i1 = triVertex(tri, 1);
                    const uint32 i2 = triVertex(tri, 2);
                    if (i0 >= vertices.size() || i1 >= vertices.size() ||
                        i2 >= vertices.size())
                        continue;
                    const auto toVec = [](const Vec3& p) {
                        return glm::vec3(p.x, p.y, p.z);
                    };
                    const glm::vec3 a = toVec(vertices[i0].position);
                    const glm::vec3 b = toVec(vertices[i1].position);
                    const glm::vec3 c = toVec(vertices[i2].position);
                    const glm::vec3 e1 = b - a;
                    const glm::vec3 e2 = c - a;
                    const glm::vec3 pvec = glm::cross(localDir, e2);
                    const float det = glm::dot(e1, pvec);
                    if (std::abs(det) < 1e-8f) continue;
                    const float invDet = 1.0f / det;
                    const glm::vec3 tvec = localOrigin - a;
                    const float u = glm::dot(tvec, pvec) * invDet;
                    if (u < -1e-5f || u > 1.0f + 1e-5f) continue;
                    const glm::vec3 qvec = glm::cross(tvec, e1);
                    const float v = glm::dot(localDir, qvec) * invDet;
                    if (v < -1e-5f || u + v > 1.0f + 1e-5f) continue;
                    const float t = glm::dot(e2, qvec) * invDet;
                    if (!std::isfinite(t) || t <= 1e-5f || t >= best)
                        continue;
                    best = t;
                    bestLocalHit = localOrigin + localDir * t;
                    found = true;
                }
            }
        }
    }

    if (found) {
        const glm::vec3 worldHit =
            glm::vec3(world * glm::vec4(bestLocalHit, 1.0f));
        outHit = Vec3(worldHit.x, worldHit.y, worldHit.z);
        if (outDistance) *outDistance = glm::dot(worldDir, worldHit - origin);
        return true;
    }

    // Fallback: world-space AABB slabs (metadata-based bounds).
    WorldBounds bounds = ComputeObjectWorldBounds(object);
    if (!bounds.valid) return false;
    const float minA[3] = {bounds.min.x, bounds.min.y, bounds.min.z};
    const float maxA[3] = {bounds.max.x, bounds.max.y, bounds.max.z};
    const float org[3] = {origin.x, origin.y, origin.z};
    const float d[3] = {worldDir.x, worldDir.y, worldDir.z};
    float tNear = -std::numeric_limits<float>::max();
    float tFar = std::numeric_limits<float>::max();
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(d[axis]) < 1e-8f) {
            if (org[axis] < minA[axis] || org[axis] > maxA[axis])
                return false;
            continue;
        }
        const float invD = 1.0f / d[axis];
        float t1 = (minA[axis] - org[axis]) * invD;
        float t2 = (maxA[axis] - org[axis]) * invD;
        if (t1 > t2) std::swap(t1, t2);
        tNear = (std::max)(tNear, t1);
        tFar = (std::min)(tFar, t2);
        if (tNear > tFar) return false;
    }
    const float t = tNear >= 0.0f ? tNear : 0.0f;
    if (tFar < 0.0f) return false;
    const glm::vec3 hit = origin + worldDir * t;
    if (!std::isfinite(hit.x) || !std::isfinite(hit.y) ||
        !std::isfinite(hit.z))
        return false;
    outHit = Vec3(hit.x, hit.y, hit.z);
    if (outDistance) *outDistance = t;
    return true;
}

} // namespace Engine