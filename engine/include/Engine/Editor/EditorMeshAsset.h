#pragma once

/**
 * @file EditorMeshAsset.h
 * @brief Native runtime-mesh writeback to the committed .mesh asset format (9.344).
 *
 * The managed editor preserves imported asset metadata in its retained
 * MeshAsset and writes edits back through the bridge. The native viewport has
 * only the runtime Mesh; this helper serializes that geometry as a valid
 * committed .mesh JSON document (single material-less primitive) and publishes
 * it through the atomic file primitive. Material slots/names and source
 * metadata beyond sourceFile are not reconstructible from runtime geometry.
 */

#include "Engine/Types.h"

#include <string>

namespace Engine {

class Mesh;

/// Serializes @p mesh and atomically writes @p absolutePath.
/// Rejects empty meshes, invalid topology, non-finite vertex attributes and
/// file I/O failures; the previous file is untouched on failure.
/// If @p absolutePath already contains a valid mesh asset, its sourceFile
/// (when @p sourceFile is empty), material names, image metadata and
/// per-primitive node/transform are preserved; otherwise primitives stay
/// material-less with identity transforms. Existing assets with
/// skinning/morph data are rejected (runtime Mesh cannot represent them).
/// When the runtime Mesh carries spans, one asset primitive is emitted per
/// span (validated non-overlapping, triangle-aligned, bounded), preserving
/// material slots that name an available material and matching existing
/// primitive metadata; an empty span list falls back to one primitive
/// covering the contiguous index stream.
bool WriteRuntimeMeshAssetFile(const Mesh& mesh,
                               const std::string& absolutePath,
                               const std::string& sourceFile = {},
                               std::string* outError = nullptr);

} // namespace Engine
