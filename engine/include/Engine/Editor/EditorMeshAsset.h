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
/// material-less with identity transforms. Existing assets with vertex-aligned
/// skinning/morph data are preserved when the runtime vertex count matches
/// (bones, animations, morph targets/default weights and per-vertex bone
/// indices/weights are carried through MeshAssetToImportIR); vertex-count-
/// changing edits are rejected fail-closed rather than silently dropping those
/// sections.
/// When the runtime Mesh carries spans, one asset primitive is emitted per
/// span (validated non-overlapping, triangle-aligned, bounded), preserving
/// each span's runtime nodeName/sourceTransform and material slot that names
/// an available material; ranges matching an existing primitive fall back to
/// its metadata when the runtime span carries none. An empty span list falls
/// back to one primitive covering the contiguous index stream. Runtime span
/// transforms must be finite.
bool WriteRuntimeMeshAssetFile(const Mesh& mesh,
                               const std::string& absolutePath,
                               const std::string& sourceFile = {},
                               std::string* outError = nullptr);

} // namespace Engine
