#pragma once

#include "MeshImportIR.h"

#include <cstdint>
#include <vector>

namespace Engine::AssetImport {

// Binary FBX static-geometry parser feeding the shared MeshImportIR.
// v1 scope (recorded in docs/Viewport-Implementation-and-3D-Tool-Comparison.md
// 9.54): binary files only (ASCII FBX is rejected with
// FBX_UNSUPPORTED_V1), Geometry vertices/normals/UVs with polygon-index
// triangulation and per-corner dedupe, uncompressed or zlib-compressed
// arrays. Model node transforms are NOT evaluated (geometry is taken as
// authored) and no materials are produced (primitives carry the
// unspecified-material sentinel).
class FbxParser
{
public:
    FbxParser() = delete;
    static ImportResult ParseFbx(std::vector<uint8_t> bytes);
};

} // namespace Engine::AssetImport
