#include "Engine/Editor/SelectionAlignment.h"
#include "Engine/Editor/EditorMeshSnap.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/SpriteComponent.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/GameObject/CameraComponent.h"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <functional>
#include <unordered_set>

namespace Engine {
namespace {

    inline float ClampAxis(const Vec3& v, int axis) {
        return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
    }

    Vec3 AxisDelta(int axis, float value) {
        if (axis == 0) return Vec3(value, 0.0f, 0.0f);
        if (axis == 1) return Vec3(0.0f, value, 0.0f);
        return Vec3(0.0f, 0.0f, value);
    }

    AlignmentUpdate TranslationUpdate(GameObject* object, const Vec3& delta) {
        AlignmentUpdate update;
        update.object = object;
        update.worldDelta.data[12] = delta.x;
        update.worldDelta.data[13] = delta.y;
        update.worldDelta.data[14] = delta.z;
        return update;
    }

    bool BoundsFromLocalBox(GameObject& object, const Vec3& localMin,
                            const Vec3& localMax, WorldBounds& out) {
        glm::mat4 world = glm::make_mat4(
            object.GetTransform().GetWorldMatrix().Data());
        Vec3 lo(std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max(),
                std::numeric_limits<float>::max());
        Vec3 hi(std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest(),
                std::numeric_limits<float>::lowest());
        for (int i = 0; i < 8; ++i) {
            const Vec3 local(
                (i & 1) ? localMax.x : localMin.x,
                (i & 2) ? localMax.y : localMin.y,
                (i & 4) ? localMax.z : localMin.z);
            const glm::vec4 p = world * glm::vec4(local.x, local.y, local.z, 1.0f);
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
                return false;
            lo.x = (std::min)(lo.x, p.x);
            lo.y = (std::min)(lo.y, p.y);
            lo.z = (std::min)(lo.z, p.z);
            hi.x = (std::max)(hi.x, p.x);
            hi.y = (std::max)(hi.y, p.y);
            hi.z = (std::max)(hi.z, p.z);
        }
        out.min = lo;
        out.max = hi;
        out.valid = true;
        return true;
    }

    Vec3 MetadataHalfExtents(const GameObject& object) {
        if (const auto* collider = object.GetComponent<ColliderComponent>()) {
            switch (collider->GetShape()) {
            case ColliderShape::Circle:
            case ColliderShape::Sphere3D: {
                const float r = std::fabs(collider->GetRadius());
                return Vec3(r, r, r);
            }
            case ColliderShape::Box3D:
                return Vec3(std::fabs(collider->GetHalfExtentsX()),
                            std::fabs(collider->GetHalfExtentsY()),
                            std::fabs(collider->GetHalfExtentsZ()));
            case ColliderShape::Capsule3D: {
                const float r = std::fabs(collider->GetRadius());
                const float halfH =
                    (std::max)(r, std::fabs(collider->GetCapsuleHeight()) * 0.5f);
                return Vec3(r, halfH, r);
            }
            case ColliderShape::Box:
            default:
                return Vec3(std::fabs(collider->GetHalfExtentsX()),
                            std::fabs(collider->GetHalfExtentsY()),
                            std::fabs(collider->GetHalfExtentsY()));
            }
        }
        if (object.GetComponent<SpriteComponent>())
            return Vec3(0.5f, 0.5f, 0.0f);
        if (object.GetComponent<CameraComponent>())
            return Vec3(0.25f, 0.2f, 0.3f);
        if (object.GetComponent<LightComponent>())
            return Vec3(0.25f, 0.25f, 0.25f);
        return Vec3(0.5f, 0.5f, 0.5f);
    }

} // namespace

WorldBounds ComputeObjectWorldBounds(GameObject& object) {
    WorldBounds bounds;
    if (const auto* mc = object.GetComponent<MeshComponent>();
        mc && mc->HasMesh()) {
        const auto& vertices = mc->GetMesh()->GetVertices();
        if (!vertices.empty()) {
            Vec3 lo = vertices.front().position;
            Vec3 hi = lo;
            for (const auto& v : vertices) {
                lo.x = (std::min)(lo.x, v.position.x);
                lo.y = (std::min)(lo.y, v.position.y);
                lo.z = (std::min)(lo.z, v.position.z);
                hi.x = (std::max)(hi.x, v.position.x);
                hi.y = (std::max)(hi.y, v.position.y);
                hi.z = (std::max)(hi.z, v.position.z);
            }
            if (BoundsFromLocalBox(object, lo, hi, bounds))
                return bounds;
        }
    }
    const Vec3 half = MetadataHalfExtents(object);
    if (BoundsFromLocalBox(object, Vec3(-half.x, -half.y, -half.z), half, bounds))
        return bounds;
    bounds.valid = false;
    return bounds;
}

bool ComputeSelectionWorldBounds(const std::vector<GameObject*>& objects,
                                 WorldBounds& outBounds) {
    bool any = false;
    WorldBounds total;
    for (GameObject* object : objects) {
        if (!object) continue;
        const WorldBounds b = ComputeObjectWorldBounds(*object);
        if (!b.valid) continue;
        if (!any) {
            total = b;
            any = true;
        } else {
            total.min.x = (std::min)(total.min.x, b.min.x);
            total.min.y = (std::min)(total.min.y, b.min.y);
            total.min.z = (std::min)(total.min.z, b.min.z);
            total.max.x = (std::max)(total.max.x, b.max.x);
            total.max.y = (std::max)(total.max.y, b.max.y);
            total.max.z = (std::max)(total.max.z, b.max.z);
        }
    }
    if (!any) return false;
    total.valid = true;
    outBounds = total;
    return true;
}

std::vector<AlignmentUpdate> PlanSelectionAlign(
    const std::vector<GameObject*>& objects,
    SelectionAlignAxis axis, SelectionAlignMode mode, GameObject* reference) {
    std::vector<AlignmentUpdate> result;
    if (objects.empty()) return result;
    const int axisIndex = static_cast<int>(axis);
    struct Entry {
        GameObject* object = nullptr;
        WorldBounds bounds;
    };
    std::vector<Entry> entries;
    entries.reserve(objects.size());
    int referenceIndex = -1;
    for (size_t i = 0; i < objects.size(); ++i) {
        GameObject* object = objects[i];
        if (!object) return {};
        WorldBounds bounds = ComputeObjectWorldBounds(*object);
        if (!bounds.valid) return {};
        if (reference && object == reference)
            referenceIndex = static_cast<int>(i);
        entries.push_back({object, bounds});
    }
    if (reference && referenceIndex < 0) return result;

    auto edge = [&](const WorldBounds& b, SelectionAlignMode m) {
        if (m == SelectionAlignMode::Min) return ClampAxis(b.min, axisIndex);
        if (m == SelectionAlignMode::Max) return ClampAxis(b.max, axisIndex);
        return ClampAxis(b.Center(), axisIndex);
    };
    WorldBounds combined;
    if (!ComputeSelectionWorldBounds(objects, combined)) return result;

    float target = 0.0f;
    if (referenceIndex >= 0) {
        target = edge(entries[static_cast<size_t>(referenceIndex)].bounds, mode);
    } else if (mode == SelectionAlignMode::Min) {
        target = ClampAxis(combined.min, axisIndex);
    } else if (mode == SelectionAlignMode::Max) {
        target = ClampAxis(combined.max, axisIndex);
    } else {
        target = ClampAxis(combined.Center(), axisIndex);
    }

    result.reserve(entries.size());
    for (const Entry& entry : entries) {
        const float delta = target - edge(entry.bounds, mode);
        result.push_back(TranslationUpdate(entry.object, AxisDelta(axisIndex, delta)));
    }
    return result;
}

std::vector<AlignmentUpdate> PlanSelectionRotationAlign(
    const std::vector<GameObject*>& objects, GameObject& reference) {
    std::vector<AlignmentUpdate> result;
    if (objects.empty()) return result;
    bool hasReference = false;
    for (GameObject* object : objects)
        if (object == &reference) hasReference = true;
    if (!hasReference) return result;

    const glm::mat4 refWorld =
        glm::make_mat4(reference.GetTransform().GetWorldMatrix().Data());
    glm::vec3 refScale, refSkew, refPos;
    glm::quat refRotation;
    glm::vec4 refPerspective;
    glm::decompose(refWorld, refScale, refRotation, refPos, refSkew, refPerspective);
    if (!std::isfinite(refRotation.w) || !std::isfinite(refRotation.x) ||
        !std::isfinite(refRotation.y) || !std::isfinite(refRotation.z))
        return result;

    result.reserve(objects.size());
    for (GameObject* object : objects) {
        if (!object) return {};
        const glm::mat4 oldWorld =
            glm::make_mat4(object->GetTransform().GetWorldMatrix().Data());
        glm::vec3 scale, skew, pos;
        glm::quat rotation;
        glm::vec4 perspective;
        glm::decompose(oldWorld, scale, rotation, pos, skew, perspective);
        if (!std::isfinite(pos.x) || !std::isfinite(pos.y) ||
            !std::isfinite(pos.z) || !std::isfinite(scale.x) ||
            !std::isfinite(scale.y) || !std::isfinite(scale.z))
            return {};
        const glm::mat4 newWorld =
            glm::translate(glm::mat4(1.0f), pos) *
            glm::mat4_cast(refRotation) *
            glm::scale(glm::mat4(1.0f), scale);
        const glm::mat4 delta = newWorld * glm::inverse(oldWorld);
        AlignmentUpdate update;
        update.object = object;
        Mat4Copy(glm::value_ptr(delta), update.worldDelta);
        result.push_back(update);
    }
    return result;
}

std::vector<AlignmentUpdate> PlanSelectionScaleAlign(
    const std::vector<GameObject*>& objects, GameObject& reference) {
    std::vector<AlignmentUpdate> result;
    if (objects.empty()) return result;
    bool hasReference = false;
    for (GameObject* object : objects)
        if (object == &reference) hasReference = true;
    if (!hasReference) return result;
    const glm::mat4 refWorld =
        glm::make_mat4(reference.GetTransform().GetWorldMatrix().Data());
    glm::vec3 refScale(1.0f), refSkew(0.0f), refPos(0.0f);
    glm::quat refRotation;
    glm::vec4 refPerspective;
    if (!glm::decompose(refWorld, refScale, refRotation, refPos, refSkew,
                        refPerspective))
        return result;
    if (!std::isfinite(refScale.x) || !std::isfinite(refScale.y) ||
        !std::isfinite(refScale.z) || std::fabs(refScale.x) <= 1e-8f ||
        std::fabs(refScale.y) <= 1e-8f || std::fabs(refScale.z) <= 1e-8f)
        return result;
    result.reserve(objects.size());
    for (GameObject* object : objects) {
        if (!object) return {};
        const glm::mat4 oldWorld =
            glm::make_mat4(object->GetTransform().GetWorldMatrix().Data());
        glm::vec3 scale(1.0f), skew(0.0f), pos(0.0f);
        glm::quat rotation;
        glm::vec4 perspective;
        if (!glm::decompose(oldWorld, scale, rotation, pos, skew,
                            perspective))
            return {};
        if (!std::isfinite(pos.x) || !std::isfinite(pos.y) ||
            !std::isfinite(pos.z) || !std::isfinite(scale.x) ||
            !std::isfinite(scale.y) || !std::isfinite(scale.z))
            return {};
        glm::mat4 newWorld = glm::translate(glm::mat4(1.0f), pos) *
                             glm::mat4_cast(rotation) *
                             glm::scale(glm::mat4(1.0f), refScale);
        const glm::mat4 delta = newWorld * glm::inverse(oldWorld);
        AlignmentUpdate update;
        update.object = object;
        Mat4Copy(glm::value_ptr(delta), update.worldDelta);
        result.push_back(update);
    }
    return result;
}

std::vector<AlignmentUpdate> PlanSelectionSnapToActive(
    const std::vector<GameObject*>& objects, GameObject& reference) {
    std::vector<AlignmentUpdate> result;
    if (objects.empty()) return result;
    bool hasReference = false;
    for (GameObject* object : objects)
        if (object == &reference) hasReference = true;
    if (!hasReference) return result;
    const Mat4& refWorldRaw = reference.GetTransform().GetWorldMatrix();
    const Vec3 refOrigin(refWorldRaw.data[12], refWorldRaw.data[13],
                         refWorldRaw.data[14]);
    if (!std::isfinite(refOrigin.x) || !std::isfinite(refOrigin.y) ||
        !std::isfinite(refOrigin.z))
        return result;
    result.reserve(objects.size());
    for (GameObject* object : objects) {
        if (!object) return {};
        if (object == &reference) continue; // the active object already sits
        const Mat4& world = object->GetTransform().GetWorldMatrix();
        const Vec3 origin(world.data[12], world.data[13], world.data[14]);
        if (!std::isfinite(origin.x) || !std::isfinite(origin.y) ||
            !std::isfinite(origin.z))
            return {};
        const Vec3 delta(refOrigin.x - origin.x, refOrigin.y - origin.y,
                         refOrigin.z - origin.z);
        if (std::fabs(delta.x) <= 1e-6f && std::fabs(delta.y) <= 1e-6f &&
            std::fabs(delta.z) <= 1e-6f)
            continue; // already snapped: omit so a repeat call is a no-op
        Mat4 worldDelta;
        worldDelta.data[12] = delta.x;
        worldDelta.data[13] = delta.y;
        worldDelta.data[14] = delta.z;
        AlignmentUpdate update;
        update.object = object;
        update.worldDelta = worldDelta;
        result.push_back(update);
    }
    return result;
}

std::vector<AlignmentUpdate> PlanSelectionDistribute(
    const std::vector<GameObject*>& objects,
    SelectionAlignAxis axis, SelectionDistributeMode mode) {
    std::vector<AlignmentUpdate> result;
    if (objects.size() < 3) return result;
    const int axisIndex = static_cast<int>(axis);
    struct Entry {
        GameObject* object = nullptr;
        WorldBounds bounds;
        float min = 0.0f;
        float max = 0.0f;
        float center = 0.0f;
        float width = 0.0f;
        size_t order = 0;
    };
    std::vector<Entry> entries;
    entries.reserve(objects.size());
    for (size_t i = 0; i < objects.size(); ++i) {
        GameObject* object = objects[i];
        if (!object) return result;
        WorldBounds bounds = ComputeObjectWorldBounds(*object);
        if (!bounds.valid) return result;
        Entry e;
        e.object = object;
        e.bounds = bounds;
        e.min = ClampAxis(bounds.min, axisIndex);
        e.max = ClampAxis(bounds.max, axisIndex);
        e.center = ClampAxis(bounds.Center(), axisIndex);
        e.width = e.max - e.min;
        e.order = i;
        entries.push_back(e);
    }
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) {
                  if (a.center != b.center) return a.center < b.center;
                  return a.order < b.order;
              });

    std::vector<float> targets(entries.size(),
                               entries.front().center);
    if (mode == SelectionDistributeMode::Centers) {
        const float first = entries.front().center;
        const float last = entries.back().center;
        for (size_t i = 1; i + 1 < entries.size(); ++i) {
            const float t = static_cast<float>(i) /
                            static_cast<float>(entries.size() - 1);
            targets[i] = first + (last - first) * t;
        }
    } else {
        float occupied = 0.0f;
        for (size_t i = 1; i + 1 < entries.size(); ++i)
            occupied += entries[i].width;
        const float gaps = static_cast<float>(entries.size() - 1);
        const float gap =
            (entries.back().min - entries.front().max - occupied) / gaps;
        float cursor = entries.front().max;
        for (size_t i = 1; i + 1 < entries.size(); ++i) {
            cursor += gap;
            targets[i] = cursor + entries[i].width * 0.5f;
            cursor += entries[i].width;
        }
    }

    result.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        const float delta = (i == 0 || i + 1 == entries.size())
                                ? 0.0f
                                : targets[i] - entries[i].center;
        result.push_back(
            TranslationUpdate(entries[i].object, AxisDelta(axisIndex, delta)));
    }
    return result;
}

std::vector<AlignmentUpdate> PlanSelectionToCursor(
    const std::vector<GameObject*>& objects, const Vec3& cursor) {
    std::vector<AlignmentUpdate> result;
    if (objects.empty()) return result;
    if (!std::isfinite(cursor.x) || !std::isfinite(cursor.y) ||
        !std::isfinite(cursor.z))
        return result;
    WorldBounds bounds;
    if (!ComputeSelectionWorldBounds(objects, bounds)) return result;
    const Vec3 center = bounds.Center();
    const Vec3 delta(cursor.x - center.x, cursor.y - center.y,
                     cursor.z - center.z);
    result.reserve(objects.size());
    for (GameObject* object : objects) {
        if (!object) return {};
        result.push_back(TranslationUpdate(object, delta));
    }
    return result;
}

Vec3 SnapCursorToGrid(const Vec3& cursor, float gridCellSize) {
    if (!std::isfinite(gridCellSize) || gridCellSize <= 0.0f)
        return cursor;
    if (!std::isfinite(cursor.x) || !std::isfinite(cursor.y) ||
        !std::isfinite(cursor.z))
        return cursor;
    const auto snap = [gridCellSize](float v) {
        return std::round(v / gridCellSize) * gridCellSize;
    };
    return Vec3(snap(cursor.x), snap(cursor.y), snap(cursor.z));
}


float ComputeProportionalWeight(float distance, float radius,
                                ProportionalFalloff falloff) {
    if (!std::isfinite(distance) || distance < 0.0f) return 0.0f;
    if (!std::isfinite(radius) || radius <= 0.0f) return 0.0f;
    const float t = distance / radius;
    if (!std::isfinite(t) || t >= 1.0f) return 0.0f;
    switch (falloff) {
        case ProportionalFalloff::Constant:
            return 1.0f;
        case ProportionalFalloff::Linear:
            return 1.0f - t;
        case ProportionalFalloff::Sharp:
            return (1.0f - t) * (1.0f - t);
        case ProportionalFalloff::Sphere:
            return std::sqrt((std::max)(0.0f, 1.0f - t * t));
        case ProportionalFalloff::Root:
            return std::sqrt((std::max)(0.0f, 1.0f - t));
        case ProportionalFalloff::Smooth:
        default:
            return 1.0f - (3.0f * t * t - 2.0f * t * t * t);
    }
}

std::vector<ProportionalNeighbor> CollectProportionalNeighbors(
    const std::vector<GameObject*>& allObjects,
    const std::vector<GameObject*>& selectedRoots,
    const Vec3& pivot, float radius, ProportionalFalloff falloff) {
    std::vector<ProportionalNeighbor> result;
    if (!std::isfinite(pivot.x) || !std::isfinite(pivot.y) ||
        !std::isfinite(pivot.z) || !std::isfinite(radius) || radius <= 0.0f)
        return result;

    std::unordered_set<GameObject*> excluded;
    std::function<void(GameObject*)> addDescendants = [&](GameObject* node) {
        if (!node) return;
        excluded.insert(node);
        for (const auto& child : node->GetChildren())
            addDescendants(child.get());
    };
    for (GameObject* root : selectedRoots) {
        if (!root) continue;
        addDescendants(root);
        for (GameObject* parent = root->GetParent(); parent;
             parent = parent->GetParent()) {
            excluded.insert(parent);
        }
    }

    std::unordered_set<GameObject*> seen;
    for (GameObject* object : allObjects) {
        if (!object) continue;
        if (!seen.insert(object).second) continue;
        if (excluded.count(object) != 0) continue;
        if (!object->IsActiveInHierarchy()) continue;
        const Mat4& world = object->GetTransform().GetWorldMatrix();
        const Vec3 origin(world.data[12], world.data[13], world.data[14]);
        const float distance =
            Vec3::Length(Vec3(origin.x - pivot.x, origin.y - pivot.y,
                              origin.z - pivot.z));
        const float weight = ComputeProportionalWeight(distance, radius, falloff);
        if (weight > 0.0f) result.push_back({object, weight});
    }
    return result;
}

bool BuildProportionalNeighborDelta(const Mat4& dragDelta,
                                    ProportionalTool tool,
                                    const Vec3& pivot,
                                    float weight,
                                    Mat4& outDelta) {
    outDelta.Identity();
    if (!std::isfinite(pivot.x) || !std::isfinite(pivot.y) ||
        !std::isfinite(pivot.z) || !std::isfinite(weight))
        return false;
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(dragDelta.data[i])) return false;
    }
    if (weight <= 0.0f) return true;
    const float w = (std::min)(1.0f, weight);
    const glm::mat4 drag = glm::make_mat4(dragDelta.data);
    const glm::vec3 p(pivot.x, pivot.y, pivot.z);
    const glm::mat4 toPivot = glm::translate(glm::mat4(1.0f), p);
    const glm::mat4 fromPivot = glm::translate(glm::mat4(1.0f), -p);
    glm::mat4 result(1.0f);
    switch (tool) {
        case ProportionalTool::Translate: {
            const glm::vec3 translation(drag[3]);
            result = glm::translate(glm::mat4(1.0f), translation * w);
            break;
        }
        case ProportionalTool::Rotate: {
            const glm::mat3 linear(drag);
            const float det = glm::determinant(linear);
            if (!std::isfinite(det) || det <= 1e-8f) return false;
            glm::quat q = glm::quat_cast(linear);
            if (!std::isfinite(q.w) || !std::isfinite(q.x) ||
                !std::isfinite(q.y) || !std::isfinite(q.z))
                return false;
            const float qlen = glm::dot(q, q);
            if (!std::isfinite(qlen) || qlen <= 1e-12f) return false;
            q = glm::normalize(q);
            const glm::quat weighted =
                glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), q, w);
            result = toPivot * glm::mat4_cast(weighted) * fromPivot;
            break;
        }
        case ProportionalTool::Scale: {
            const glm::mat3 identity(1.0f);
            const glm::mat3 linear(drag);
            const glm::mat3 weighted = identity + (linear - identity) * w;
            result = toPivot * glm::mat4(weighted) * fromPivot;
            break;
        }
    }
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(glm::value_ptr(result)[i])) return false;
    }
    Mat4Copy(glm::value_ptr(result), outDelta);
    return true;
}

    std::vector<AlignmentUpdate> PlanSelectionDropToFloor(
        const std::vector<GameObject*>& objects, float floorY) {
        std::vector<AlignmentUpdate> updates;
        if (objects.empty() || !std::isfinite(floorY)) return updates;
        std::unordered_set<GameObject*> seen;
        std::vector<GameObject*> unique;
        for (GameObject* object : objects) {
            if (!object || !seen.insert(object).second) continue;
            unique.push_back(object);
        }
        if (unique.empty()) return updates;
        WorldBounds bounds;
        if (!ComputeSelectionWorldBounds(unique, bounds)) return updates;
        const float deltaY = floorY - bounds.min.y;
        if (!std::isfinite(deltaY) || std::fabs(deltaY) <= 1e-6f)
            return updates;
        Mat4 delta;
        delta.data[13] = deltaY;
        updates.reserve(unique.size());
        for (GameObject* object : unique)
            updates.push_back({object, delta});
        return updates;
    }

    std::vector<AlignmentUpdate> PlanSelectionSnapToGrid(
        const std::vector<GameObject*>& objects, float gridSize) {
        std::vector<AlignmentUpdate> updates;
        if (objects.empty() || !std::isfinite(gridSize) || gridSize <= 0.0f)
            return updates;
        std::unordered_set<GameObject*> seen;
        for (GameObject* object : objects) {
            if (!object || !seen.insert(object).second) continue;
            const Mat4& world = object->GetTransform().GetWorldMatrix();
            for (float value : world.data) {
                if (!std::isfinite(value)) return {};
            }
            const float originX = world.data[12];
            const float originY = world.data[13];
            const float originZ = world.data[14];
            const float snappedX = std::round(originX / gridSize) * gridSize;
            const float snappedY = std::round(originY / gridSize) * gridSize;
            const float snappedZ = std::round(originZ / gridSize) * gridSize;
            const float dx = snappedX - originX;
            const float dy = snappedY - originY;
            const float dz = snappedZ - originZ;
            if (!std::isfinite(dx) || !std::isfinite(dy) ||
                !std::isfinite(dz))
                return {};
            if (std::fabs(dx) <= 1e-6f && std::fabs(dy) <= 1e-6f &&
                std::fabs(dz) <= 1e-6f)
                continue;
            Mat4 delta;
            delta.data[12] = dx;
            delta.data[13] = dy;
            delta.data[14] = dz;
            updates.push_back({object, delta});
        }
        return updates;
    }

    std::vector<AlignmentUpdate> PlanSelectionDropToSurface(
        const std::vector<GameObject*>& objects,
        const std::vector<GameObject*>& surfaceObjects, float maxDistance) {
        std::vector<AlignmentUpdate> updates;
        if (objects.empty() || surfaceObjects.empty() ||
            !std::isfinite(maxDistance) || maxDistance <= 0.0f)
            return updates;
        std::unordered_set<GameObject*> excluded;
        std::vector<GameObject*> selected;
        std::function<void(GameObject*)> addDescendants = [&](GameObject* node) {
            if (!node) return;
            excluded.insert(node);
            for (const auto& child : node->GetChildren())
                addDescendants(child.get());
        };
        for (GameObject* object : objects) {
            if (!object || !excluded.insert(object).second) continue;
            selected.push_back(object);
            for (const auto& child : object->GetChildren())
                addDescendants(child.get());
        }
        if (selected.empty()) return updates;
        std::vector<GameObject*> targets;
        std::unordered_set<GameObject*> seenTargets;
        for (GameObject* target : surfaceObjects) {
            if (!target || !seenTargets.insert(target).second) continue;
            if (excluded.count(target) != 0) continue;
            if (!target->IsActiveInHierarchy()) continue;
            if (!target->GetComponent<MeshComponent>()) continue;
            targets.push_back(target);
        }
        if (targets.empty()) return updates;
        for (GameObject* object : selected) {
            if (!object) continue;
            WorldBounds bounds = ComputeObjectWorldBounds(*object);
            if (!bounds.valid) continue;
            const Vec3 center = bounds.Center();
            const Vec3 rayOrigin(center.x, bounds.min.y, center.z);
            const Vec3 rayDirection(0.0f, -1.0f, 0.0f);
            bool found = false;
            float bestDistance = maxDistance;
            Vec3 bestPoint(0.0f, 0.0f, 0.0f);
            for (GameObject* target : targets) {
                auto* mc = target->GetComponent<MeshComponent>();
                if (!mc || !mc->HasMesh()) continue;
                const auto mesh = mc->GetMesh();
                if (!mesh || !mesh->IsValid()) continue;
                MeshSnapHit hit;
                if (!RaycastMesh(*mesh, target->GetTransform().GetWorldMatrix(),
                                 rayOrigin, rayDirection, hit, maxDistance))
                    continue;
                if (!found || hit.distance < bestDistance) {
                    found = true;
                    bestDistance = hit.distance;
                    bestPoint = hit.point;
                }
            }
            if (!found) continue;
            const float deltaY = bestPoint.y - bounds.min.y;
            if (!std::isfinite(deltaY) || std::fabs(deltaY) <= 1e-6f)
                continue;
            Mat4 delta;
            delta.data[13] = deltaY;
            updates.push_back({object, delta});
        }
        return updates;
    }

} // namespace Engine
