#pragma once

#include "MeshImportIR.h"

#include <cstdint>
#include <vector>

namespace Engine::AssetImport {

// PLY (Polygon File Format) static-geometry parser feeding the shared
// MeshImportIR. Supports ASCII and binary little/big-endian files: the
// vertex element supplies positions and optional normals/UVs (s/t or u/v),
// the face element's list property is fan-triangulated. Vertex colors are
// reported dropped (the IR has no vertex-color channel). No materials are
// produced (primitives carry the unspecified-material sentinel).
class PlyParser
{
public:
    PlyParser() = delete;
    static ImportResult ParsePly(std::vector<uint8_t> bytes);
};

} // namespace Engine::AssetImport
