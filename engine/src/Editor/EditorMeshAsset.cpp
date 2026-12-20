#include "Engine/Editor/EditorMeshAsset.h"

#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Content/AtomicFile.h"
#include "AssetImport/ImportLimits.h"
#include "AssetImport/MeshAssetReader.h"
#include "AssetImport/MeshAssetWriter.h"
#include "AssetImport/MeshImportIR.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace Engine {

namespace {

bool Fail(std::string* outError, std::string message) {
    if (outError) *outError = std::move(message);
    return false;
}

bool Finite2(const Vec2& v) {
    return std::isfinite(v.x) && std::isfinite(v.y);
}

bool Finite3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool Finite4(const Vec4& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) &&
           std::isfinite(v.z) && std::isfinite(v.w);
}

bool IsIdentityTransform(const std::array<float, 16>& m) {
    for (size_t i = 0; i < m.size(); ++i) {
        const float expected = (i % 5 == 0) ? 1.0f : 0.0f;
        if (m[i] != expected) return false;
    }
    return true;
}

} // namespace

bool WriteRuntimeMeshAssetFile(const Mesh& mesh,
                               const std::string& absolutePath,
                               const std::string& sourceFile,
                               std::string* outError) {
    if (absolutePath.empty())
        return Fail(outError, "mesh asset path is empty");
    const auto& vertices = mesh.GetVertices();
    const auto& indices = mesh.GetIndices();
    if (vertices.empty() || indices.empty())
        return Fail(outError, "mesh has no vertices/indices");
    if (vertices.size() > AssetImport::kMaxTotalVertices)
        return Fail(outError, "mesh vertex count exceeds asset limit");
    if (indices.size() % 3 != 0)
        return Fail(outError, "mesh index count is not a multiple of 3");

    for (uint32 index : indices) {
        if (index >= vertices.size())
            return Fail(outError, "mesh index out of vertex range");
    }

    // Merge metadata from an existing valid asset target before overwriting:
    // runtime geometry cannot reconstruct material/image/source metadata.
    AssetImport::MeshAsset existing;
    bool hasExisting = false;
    {
        std::ifstream file(absolutePath, std::ios::binary);
        if (file) {
            const std::vector<uint8_t> bytes(
                (std::istreambuf_iterator<char>(file)),
                std::istreambuf_iterator<char>());
            if (!bytes.empty()) {
                AssetImport::MeshAssetReadResult read =
                    AssetImport::ReadMeshAssetJson(bytes);
                if (!read.ok) {
                    return Fail(outError,
                                "existing mesh asset is invalid: " + read.error);
                }
                const bool hasVertexSkinning = std::any_of(
                    read.mesh.vertices.begin(), read.mesh.vertices.end(),
                    [](const AssetImport::MeshAssetVertex& v) {
                        return (v.flags & AssetImport::kVertexFlagSkinValid) != 0;
                    });
                const bool hasVertexAlignedAuthoring =
                    hasVertexSkinning || !read.mesh.morphTargets.empty();
                if (hasVertexAlignedAuthoring &&
                    read.mesh.vertices.size() != vertices.size()) {
                    return Fail(
                        outError,
                        "existing mesh asset has vertex-aligned skinning/morph "
                        "data for " +
                            std::to_string(read.mesh.vertices.size()) +
                            " vertices; writeback with " +
                            std::to_string(vertices.size()) +
                            " vertices cannot preserve it");
                }
                existing = std::move(read.mesh);
                hasExisting = true;
            }
        }
    }

    // 9.363 Wave 3: preserve the authoring layer (bones, animations, morph
    // targets/weights and per-vertex skinning) by starting from the existing
    // asset's full IR conversion, then replacing only the runtime geometry.
    // Vertex-aligned authoring data was validated above to match vertex count;
    // other metadata is preserved as-is. Fail closed on any future unknown
    // mismatch rather than silently dropping a section.
    AssetImport::MeshImportIR ir;
    if (hasExisting) {
        ir = AssetImport::MeshAssetToImportIR(existing);
        if (!sourceFile.empty()) ir.sourceFile = sourceFile;
    } else {
        ir.sourceFile = sourceFile;
    }
    ir.vertices.clear();
    ir.vertices.reserve(vertices.size());
    for (size_t i = 0; i < vertices.size(); ++i) {
        const Vertex3D& v = vertices[i];
        if (!Finite3(v.position) || !Finite3(v.normal) ||
            !Finite2(v.texCoord) || !Finite4(v.tangent) ||
            !Finite4(v.color) || !Finite2(v.uv1) || !Finite2(v.uv2)) {
            return Fail(outError, "mesh vertex " + std::to_string(i) +
                                      " has a non-finite attribute");
        }
        AssetImport::ImportVertex out;
        out.position[0] = v.position.x;
        out.position[1] = v.position.y;
        out.position[2] = v.position.z;
        out.normal[0] = v.normal.x;
        out.normal[1] = v.normal.y;
        out.normal[2] = v.normal.z;
        out.uv0[0] = v.texCoord.x;
        out.uv0[1] = v.texCoord.y;
        out.tangent[0] = v.tangent.x;
        out.tangent[1] = v.tangent.y;
        out.tangent[2] = v.tangent.z;
        out.color[0] = v.color.x;
        out.color[1] = v.color.y;
        out.color[2] = v.color.z;
        out.color[3] = v.color.w;
        out.uv1[0] = v.uv1.x;
        out.uv1[1] = v.uv1.y;
        out.uv2[0] = v.uv2.x;
        out.uv2[1] = v.uv2.y;
        out.flags = static_cast<uint8_t>(
            AssetImport::kVertexFlagNormalValid |
            AssetImport::kVertexFlagTangentValid |
            AssetImport::kVertexFlagUvValid |
            AssetImport::kVertexFlagColorValid |
            AssetImport::kVertexFlagUv2Valid |
            AssetImport::kVertexFlagUv3Valid);
        if (v.tangent.w < 0.0f)
            out.flags |= AssetImport::kVertexFlagTangentNegHanded;
        if (hasExisting && i < existing.vertices.size() &&
            (existing.vertices[i].flags &
             AssetImport::kVertexFlagSkinValid) != 0) {
            for (int c = 0; c < 4; ++c) {
                out.boneIndices[c] = existing.vertices[i].boneIndices[c];
                out.boneWeights[c] = existing.vertices[i].boneWeights[c];
            }
            out.flags |= AssetImport::kVertexFlagSkinValid;
        }
        ir.vertices.push_back(out);
    }
    ir.indices = indices;
    ir.primitives.clear();

    const auto& spans = mesh.GetSpans();
    if (!spans.empty()) {
        if (spans.size() > AssetImport::kMaxPrimitives)
            return Fail(outError, "mesh span count exceeds asset limit");
        uint64 prevEnd = 0;
        for (size_t i = 0; i < spans.size(); ++i) {
            const MeshSpan& span = spans[i];
            if (span.indexCount == 0)
                return Fail(outError, "mesh span " + std::to_string(i) +
                                          " has zero index count");
            const uint64 end =
                static_cast<uint64>(span.firstIndex) + span.indexCount;
            if (end > indices.size())
                return Fail(outError, "mesh span " + std::to_string(i) +
                                          " exceeds index range");
            if (static_cast<uint64>(span.firstIndex) < prevEnd)
                return Fail(outError, "mesh span " + std::to_string(i) +
                                          " overlaps previous span");
            if ((span.firstIndex % 3) != 0 || (span.indexCount % 3) != 0)
                return Fail(outError, "mesh span " + std::to_string(i) +
                                          " is not triangle-aligned");
            for (float value : span.sourceTransform) {
                if (!std::isfinite(value))
                    return Fail(outError, "mesh span " + std::to_string(i) +
                                              " has a non-finite source "
                                              "transform");
            }
            prevEnd = end;
        }

        ir.primitives.reserve(spans.size());
        for (size_t i = 0; i < spans.size(); ++i) {
            const MeshSpan& span = spans[i];
            AssetImport::MeshPrimitiveIR primitive;
            primitive.firstIndex = span.firstIndex;
            primitive.indexCount = span.indexCount;
            primitive.materialIndex = span.materialIndex;
            if (primitive.materialIndex != 0xFFFFFFFFu &&
                primitive.materialIndex >= ir.materials.size())
                primitive.materialIndex = 0xFFFFFFFFu;
            for (int k = 0; k < 16; ++k)
                primitive.sourceTransform[k] = (k % 5 == 0) ? 1.0f : 0.0f;
            // 9.359: runtime span metadata (loaded primitive node/transform
            // and inherited through topology edits) wins over the existing
            // asset fallback when it carries real data.
            const bool hasRuntimeMetadata =
                !span.nodeName.empty() ||
                !IsIdentityTransform(span.sourceTransform);
            if (hasRuntimeMetadata) {
                primitive.nodeName = span.nodeName;
                for (int k = 0; k < 16; ++k)
                    primitive.sourceTransform[k] =
                        span.sourceTransform[static_cast<size_t>(k)];
            } else if (hasExisting && i < existing.primitives.size() &&
                       existing.primitives[i].firstIndex == span.firstIndex &&
                       existing.primitives[i].indexCount == span.indexCount) {
                const AssetImport::MeshAssetSpan& source =
                    existing.primitives[i];
                primitive.nodeName = source.nodeName;
                for (int k = 0; k < 16; ++k)
                    primitive.sourceTransform[k] = source.sourceTransform[k];
            }
            ir.primitives.push_back(std::move(primitive));
        }
    } else {
        // No runtime spans: emit one primitive covering the contiguous index
        // stream so the asset still satisfies reader/upload span invariants.
        // Preserve the first existing material slot/node/transform if any.
        AssetImport::MeshPrimitiveIR primitive;
        primitive.firstIndex = 0;
        primitive.indexCount = static_cast<uint32>(indices.size());
        primitive.materialIndex = 0xFFFFFFFFu;
        for (int k = 0; k < 16; ++k)
            primitive.sourceTransform[k] = (k % 5 == 0) ? 1.0f : 0.0f;
        if (hasExisting && !existing.primitives.empty()) {
            const AssetImport::MeshAssetSpan& first = existing.primitives.front();
            primitive.materialIndex = first.materialIndex;
            if (primitive.materialIndex != 0xFFFFFFFFu &&
                primitive.materialIndex >= ir.materials.size())
                primitive.materialIndex = 0xFFFFFFFFu;
            primitive.nodeName = first.nodeName;
            for (int k = 0; k < 16; ++k)
                primitive.sourceTransform[k] = first.sourceTransform[k];
        }
        ir.primitives.push_back(std::move(primitive));
    }

    const std::string bytes = AssetImport::SerializeMeshAssetJson(ir);
    const Content::AtomicFileResult written =
        Content::WriteFileAtomic(absolutePath, bytes);
    if (!written.ok) {
        return Fail(outError, "mesh asset write failed: " +
                                  written.diagnostic);
    }
    return true;
}

} // namespace Engine
