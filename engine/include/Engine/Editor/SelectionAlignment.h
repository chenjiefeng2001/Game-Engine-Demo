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

    /// Copy @p reference's world scale magnitude/axes to every object while
    /// keeping each object's world position and rotation. Invalid/empty input
    /// or non-finite scale returns an empty plan.
    std::vector<AlignmentUpdate> PlanSelectionScaleAlign(
        const std::vector<GameObject*>& objects,
        GameObject& reference);

    /// Moves every selected object's world origin onto the reference
    /// object's world origin (mainstream "Selection to Active" snap).
    /// Objects already at the target are omitted from the plan; empty or
    /// missing-reference input returns an empty plan.
    std::vector<AlignmentUpdate> PlanSelectionSnapToActive(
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

    /// Plans one translation per object so the combined selection AABB
    /// minimum lands on @p floorY (object-mode drop to floor). Returns an
    /// empty plan for invalid/empty input or when already on the floor.
    std::vector<AlignmentUpdate> PlanSelectionDropToFloor(
        const std::vector<GameObject*>& objects, float floorY);

    /// Plans per-object translations snapping each world origin to the
    /// nearest grid intersection (finite positive @p gridSize). Objects
    /// already on the grid are omitted.
    std::vector<AlignmentUpdate> PlanSelectionSnapToGrid(
        const std::vector<GameObject*>& objects, float gridSize);

    /// Plans per-object downward drops onto the first mesh surface found
    /// below each object's world-bounds center among @p surfaceObjects
    /// (selected roots and their descendants are excluded as targets).
    /// Objects already touching a surface or without a hit are omitted.
    /// Invalid maxDistance/empty input returns an empty plan.
    std::vector<AlignmentUpdate> PlanSelectionDropToSurface(
        const std::vector<GameObject*>& objects,
        const std::vector<GameObject*>& surfaceObjects,
        float maxDistance = 1000.0f);

    // ── Object-mode proportional editing (9.334) ──
    enum class ProportionalFalloff : uint8 {
        Constant = 0,
        Linear = 1,
        Sharp = 2,
        Sphere = 3,
        Root = 4,
        Smooth = 5,
    };
    enum class ProportionalTool : uint8 {
        Translate = 0,
        Rotate = 1,
        Scale = 2,
    };

    /// Neighbor weight by distance from pivot; distances at/outside radius,
    /// negative/non-finite distances and non-positive/non-finite radii = 0.
    float ComputeProportionalWeight(float distance, float radius,
                                    ProportionalFalloff falloff);

    struct ProportionalNeighbor {
        GameObject* object = nullptr;
        float weight = 0.0f;
    };

    /// Collect unrelated, effectively-active objects inside @p radius of
    /// @p pivot. Selected roots, their descendants and ancestors are excluded
    /// so parent/child pairs are never transformed twice.
    std::vector<ProportionalNeighbor> CollectProportionalNeighbors(
        const std::vector<GameObject*>& allObjects,
        const std::vector<GameObject*>& selectedRoots,
        const Vec3& pivot, float radius, ProportionalFalloff falloff);

    /// Convert the selection's world drag delta into the weighted delta for
    /// one neighbor around @p pivot: translation scaled by weight, rotation
    /// slerped toward identity, scale linear part blended toward identity.
    /// Returns false on non-finite input (outDelta is identity); weight <= 0
    /// returns true with identity.
    bool BuildProportionalNeighborDelta(const Mat4& dragDelta,
                                        ProportionalTool tool,
                                        const Vec3& pivot,
                                        float weight,
                                        Mat4& outDelta);

} // namespace Engine
