#pragma once

/**
 * @file EditorMeshJoin.h
 * @brief Append one mesh into another with a local-space transform (9.488).
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <vector>

namespace Engine {

    /// Joins @p source into @p target: source vertices are transformed by
    /// @p sourceToTarget (position plus inverse-transpose normal/tangent
    /// handling via TransformMeshVertices), indices are offset, and vertex
    /// flags/face material spans are appended. The target's spans remain
    /// first; source spans are shifted by the target's index count.
    /// Rejects invalid/empty meshes, non-finite transform/attribute data,
    /// singular transforms or overflow; @p target is untouched on failure.
    inline bool JoinMeshInto(Mesh& target, const Mesh& source,
                             const Mat4& sourceToTarget) {
        if (!ValidateMeshIndices(target) || !ValidateMeshIndices(source) ||
            target.GetVertices().empty() || source.GetVertices().empty())
            return false;
        const uint64_t targetVertexCount = target.GetVertices().size();
        const uint64_t sourceVertexCount = source.GetVertices().size();
        if (targetVertexCount + sourceVertexCount >
            static_cast<uint64_t>((std::numeric_limits<uint32>::max)()))
            return false;
        for (float value : sourceToTarget.data)
            if (!std::isfinite(value)) return false;

        Mesh transformed = source;
        std::vector<uint32> allSourceVertices(
            static_cast<size_t>(sourceVertexCount));
        std::iota(allSourceVertices.begin(), allSourceVertices.end(), 0u);
        if (!TransformMeshVertices(transformed, allSourceVertices,
                                   sourceToTarget))
            return false;
        for (const Vertex3D& v : transformed.GetVertices()) {
            if (!IsFiniteVec3(v.position) || !IsFiniteVec3(v.normal) ||
                !std::isfinite(v.texCoord.x) ||
                !std::isfinite(v.texCoord.y) ||
                !std::isfinite(v.tangent.x) ||
                !std::isfinite(v.tangent.y) ||
                !std::isfinite(v.tangent.z) ||
                !std::isfinite(v.tangent.w) ||
                !std::isfinite(v.color.x) || !std::isfinite(v.color.y) ||
                !std::isfinite(v.color.z) || !std::isfinite(v.color.w) ||
                !std::isfinite(v.uv1.x) || !std::isfinite(v.uv1.y) ||
                !std::isfinite(v.uv2.x) || !std::isfinite(v.uv2.y))
                return false;
        }

        std::vector<Vertex3D> vertices = target.GetVertices();
        vertices.insert(vertices.end(), transformed.GetVertices().begin(),
                        transformed.GetVertices().end());
        const std::vector<uint32>& targetIndices = target.GetIndices();
        const std::vector<uint32>& sourceIndices = transformed.GetIndices();
        std::vector<uint32> indices = targetIndices;
        indices.reserve(targetIndices.size() + sourceIndices.size());
        for (uint32 index : sourceIndices) {
            const uint64_t shifted = static_cast<uint64_t>(index) +
                                     targetVertexCount;
            if (shifted > (std::numeric_limits<uint32>::max)()) return false;
            indices.push_back(static_cast<uint32>(shifted));
        }

        const std::vector<uint8_t>& targetFlags = target.GetVertexFlags();
        const std::vector<uint8_t>& sourceFlags = source.GetVertexFlags();
        const bool hasFlags = !targetFlags.empty() || !sourceFlags.empty();
        std::vector<uint8_t> flags;
        if (hasFlags) {
            flags.reserve(vertices.size());
            for (uint64_t i = 0; i < targetVertexCount; ++i) {
                flags.push_back(
                    i < targetFlags.size()
                        ? targetFlags[static_cast<size_t>(i)]
                        : static_cast<uint8_t>(0));
            }
            for (uint64_t i = 0; i < sourceVertexCount; ++i) {
                flags.push_back(
                    i < sourceFlags.size()
                        ? sourceFlags[static_cast<size_t>(i)]
                        : static_cast<uint8_t>(0));
            }
        }

        std::vector<MeshSpan> spans = target.GetSpans();
        const uint64_t targetIndexCount = targetIndices.size();
        for (const MeshSpan& sourceSpan : source.GetSpans()) {
            const uint64_t shifted =
                static_cast<uint64_t>(sourceSpan.firstIndex) +
                targetIndexCount;
            if (shifted > (std::numeric_limits<uint32>::max)())
                return false;
            MeshSpan span = sourceSpan;
            span.firstIndex = static_cast<uint32>(shifted);
            spans.push_back(std::move(span));
        }

        Mesh result;
        result.SetVertices(vertices);
        result.SetIndices(indices);
        if (hasFlags) result.SetVertexFlags(flags);
        result.SetSpans(spans);
        if (!ValidateMeshIndices(result)) return false;
        target = std::move(result);
        return true;
    }

} // namespace Engine
