#pragma once

/**
 * @file SelectionAlignment.h
 * @brief World-space alignment / distribution / cursor plans for the
 *        editor multi-selection (9.324).
 *
 * Pure planning layer shared by the native viewport commands and tests.
 * The caller applies each returned world delta through
 * ViewportPanel::ApplyWorldDeltaToTransform and records undo snapshots.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include <vector>

namespace Engine {

    class GameObject;

    struct WorldBounds {
        Vec3 min = {0.0f, 0.0f, 0.0f};
        Vec3 max = {0.0f, 0.0f, 0.0f};
        bool valid = false;

        Vec3 Center() const {
            return Vec3((min.x + max.x) * 0.5f,
                        (min.y + max.y) * 0.5f,
                        (min.z + max.z) * 0.5f);
        }
    };

    enum class SelectionAlignAxis : uint8 { X = 0, Y = 1, Z = 2 };
    enum class SelectionAlignMode : uint8 { Min = 0, Center = 1, Max = 2 };
    enum class SelectionDistributeMode : uint8 { Centers = 0, Gaps = 1 };

    /// One object's world-space delta (newWorld = worldDelta * oldWorld).
    struct AlignmentUpdate {
        GameObject* object = nullptr;
        Mat4 worldDelta;
    };

    /// Conservative world AABB of one object: real mesh vertices when a
    /// mesh is bound, otherwise component metadata (collider extents,
    /// sprite quad, unit mesh cube, camera/light icon) transformed by the
    /// object's world matrix.
    WorldBounds ComputeObjectWorldBounds(GameObject& object);

    /// Combined world AABB over a set of objects; false when none valid.
    bool ComputeSelectionWorldBounds(const std::vector<GameObject*>& objects,
                                     WorldBounds& outBounds);

    /// Align each object's Min/Center/Max edge to the selection's combined
    /// edge, or to @p reference's edge when supplied (reference must be in
    /// @p objects; it stays fixed).
    std::vector<AlignmentUpdate> PlanSelectionAlign(
        const std::vector<GameObject*>& objects,
        SelectionAlignAxis axis,
        SelectionAlignMode mode,
        GameObject* reference = nullptr);

    /// Copy @p reference's world rotation to every object while keeping
    /// each object's position and scale.
    std::vector<AlignmentUpdate> PlanSelectionRotationAlign(
        const std::vector<GameObject*>& objects,
        GameObject& reference);

    /// Distribute three or more objects along an axis. First/last in
    /// axis-center order stay fixed; intermediate objects get equal center
    /// spacing (Centers) or equal empty gaps between bounds (Gaps).
    std::vector<AlignmentUpdate> PlanSelectionDistribute(
        const std::vector<GameObject*>& objects,
        SelectionAlignAxis axis,
        SelectionDistributeMode mode);

    /// Move the whole selection by one translation so its combined AABB
    /// center lands on @p cursor.
    std::vector<AlignmentUpdate> PlanSelectionToCursor(
        const std::vector<GameObject*>& objects,
        const Vec3& cursor);

    /// Round a cursor position to the visible grid cell size (finite
    /// positive step; invalid step returns the input unchanged).
    Vec3 SnapCursorToGrid(const Vec3& cursor, float gridCellSize);

} // namespace Engine
