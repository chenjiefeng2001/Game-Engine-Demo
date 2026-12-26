#pragma once

/**
 * @file EditorDockspaceLayoutTools.h
 * @brief Pure layout math for DockspaceBuilder (9.594).
 *
 * EditorLayoutSpec.h says *which* window belongs to which zone and *how big*
 * each zone is, but until now nothing turned those fractions into concrete
 * rectangles: DockspaceBuilder::SetupDefaultLayout() was an empty stub whose
 * comments claimed ImGui had no DockBuilder API. That claim is false
 * (third_party/imgui/imgui_internal.h exposes DockBuilderAddNode /
 * SplitNode / DockWindow / Finish), and the stub meant the "traditional"
 * workbench path (Application::Run with m_UseEngineEditorDockspace == false)
 * started with every panel floating.
 *
 * This header is the single place where the split arithmetic lives, so the
 * rectangles the builder applies can be asserted in tests without ImGui.
 * Every entry point is fail-closed: invalid extents or fractions produce a
 * layout with valid == false and empty rectangles rather than garbage.
 */

#include "Engine/Editor/EditorLayoutSpec.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace Engine {

/// Axis-aligned rectangle in work-area space (origin top-left, Y down).
struct EditorDockspaceRect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;

    float Area() const {
        return (width > 0.0f && height > 0.0f) ? width * height : 0.0f;
    }

    bool IsEmpty() const { return width <= 0.0f || height <= 0.0f; }
};

/// Rectangle assigned to one canonical docking zone.
struct EditorDockspaceZoneBox {
    EditorDockZone zone = EditorDockZone::Center;
    EditorDockspaceRect rect;
};

/// Result of splitting a work area into the canonical zones.
struct EditorDockspaceLayout {
    bool valid = false;
    EditorDockspaceRect bounds;
    EditorDockspaceZoneBox zones[kEditorZoneCount];

    /// Rectangle for @p zone; nullptr when the layout is invalid.
    const EditorDockspaceRect* Find(EditorDockZone zone) const {
        if (!valid) return nullptr;
        for (int i = 0; i < kEditorZoneCount; ++i) {
            if (zones[i].zone == zone) return &zones[i].rect;
        }
        return nullptr;
    }

    /// Summed area of all zones; equals bounds.Area() for a valid layout.
    float CoveredArea() const {
        if (!valid) return 0.0f;
        float total = 0.0f;
        for (int i = 0; i < kEditorZoneCount; ++i) total += zones[i].rect.Area();
        return total;
    }
};

/// A work area must be finite and non-degenerate to be split.
inline bool IsValidEditorDockspaceExtent(float width, float height) {
    if (!std::isfinite(width) || !std::isfinite(height)) return false;
    return width > 0.0f && height > 0.0f;
}

/// Zone fractions must stay strictly inside (0, 1) so no zone collapses.
inline bool IsValidEditorDockFraction(float fraction) {
    if (!std::isfinite(fraction)) return false;
    return fraction > 0.0f && fraction < 1.0f;
}

/// Zone ordinal used for array indexing; out-of-range values clamp to Center.
inline int EditorDockZoneIndex(EditorDockZone zone) {
    const int index = static_cast<int>(zone);
    if (index < 0 || index >= kEditorZoneCount) return static_cast<int>(EditorDockZone::Center);
    return index;
}

/// True when two non-empty rectangles share interior area.
inline bool EditorDockspaceRectsOverlap(const EditorDockspaceRect& a,
                                        const EditorDockspaceRect& b) {
    if (a.IsEmpty() || b.IsEmpty()) return false;
    return a.x < b.x + b.width && b.x < a.x + a.width &&
           a.y < b.y + b.height && b.y < a.y + a.height;
}

/**
 * Splits @p width x @p height into the canonical zones.
 *
 * The split order mirrors what DockBuilderSplitNode does at runtime, so the
 * fractions are relative to *the remaining node*, not to the whole area:
 *   Bottom      <- BottomFraction of the full height (bottom strip)
 *   Right       <- RightFraction of the width left after the bottom strip
 *   Left        <- LeftFraction of the width left after Right was taken
 *   Center      <- whatever remains
 *   RightTop    <- Right zone above  (1 - RightBottomFraction)
 *   RightBottom <- Right zone below  RightBottomFraction
 */
inline EditorDockspaceLayout ComputeEditorDockspaceLayout(
    float width, float height,
    float bottomFraction = kLayoutBottomFraction,
    float rightFraction = kLayoutRightFraction,
    float leftFraction = kLayoutLeftFraction,
    float rightBottomFraction = kLayoutRightBottomFraction) {
    EditorDockspaceLayout layout;
    for (int i = 0; i < kEditorZoneCount; ++i) {
        layout.zones[i].zone = static_cast<EditorDockZone>(i);
        layout.zones[i].rect = EditorDockspaceRect{};
    }

    if (!IsValidEditorDockspaceExtent(width, height)) return layout;
    if (!IsValidEditorDockFraction(bottomFraction) ||
        !IsValidEditorDockFraction(rightFraction) ||
        !IsValidEditorDockFraction(leftFraction) ||
        !IsValidEditorDockFraction(rightBottomFraction)) {
        return layout;
    }

    const float bottomHeight = height * bottomFraction;
    const float upperHeight = height - bottomHeight;
    const float rightWidth = width * rightFraction;
    const float remainingWidth = width - rightWidth;
    const float leftWidth = remainingWidth * leftFraction;
    const float centerWidth = remainingWidth - leftWidth;
    const float rightTopHeight = upperHeight * (1.0f - rightBottomFraction);
    const float rightBottomHeight = upperHeight - rightTopHeight;

    // Fail-closed: degenerate slices (subnormal extents, rounding to zero)
    // would otherwise dock windows into zero-sized nodes.
    if (bottomHeight <= 0.0f || upperHeight <= 0.0f || rightWidth <= 0.0f ||
        leftWidth <= 0.0f || centerWidth <= 0.0f || rightTopHeight <= 0.0f ||
        rightBottomHeight <= 0.0f) {
        return layout;
    }

    layout.bounds = EditorDockspaceRect{0.0f, 0.0f, width, height};

    auto setZone = [&layout](EditorDockZone zone, const EditorDockspaceRect& rect) {
        layout.zones[EditorDockZoneIndex(zone)].rect = rect;
    };

    setZone(EditorDockZone::Bottom,
            EditorDockspaceRect{0.0f, upperHeight, width, bottomHeight});
    setZone(EditorDockZone::Left,
            EditorDockspaceRect{0.0f, 0.0f, leftWidth, upperHeight});
    setZone(EditorDockZone::Center,
            EditorDockspaceRect{leftWidth, 0.0f, centerWidth, upperHeight});
    setZone(EditorDockZone::RightTop,
            EditorDockspaceRect{width - rightWidth, 0.0f, rightWidth, rightTopHeight});
    setZone(EditorDockZone::RightBottom,
            EditorDockspaceRect{width - rightWidth, rightTopHeight, rightWidth,
                                rightBottomHeight});

    layout.valid = true;
    return layout;
}

/**
 * Resolves a window title to its canonical zone via EditorLayoutSpec.
 * Returns false for null/empty/unregistered titles so callers can skip the
 * window instead of silently docking it into the wrong node.
 */
inline bool ResolveEditorDockZone(const char* windowTitle, EditorDockZone* outZone) {
    if (!windowTitle || *windowTitle == '\0') return false;
    const EditorDockEntry* entry = FindEditorDockEntry(windowTitle);
    if (!entry) return false;
    if (outZone) *outZone = entry->Zone;
    return true;
}

}  // namespace Engine
