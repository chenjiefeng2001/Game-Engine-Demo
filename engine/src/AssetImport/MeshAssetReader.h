#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Engine::AssetImport {

// P6-1B B5-G1: CPU-only reader for the Mesh asset JSON emitted by the B3/B4
// writer (`MeshAssetWriter` formatVersion 1). Input is asset bytes; the
// reader never touches GL, caches, components, or the asset registry.
//
// Vertex validity flags are preserved in a dedicated CPU field; they are NOT
// mapped into the 60-byte Vertex3D layout (runtime mapping is a later gate).

struct MeshAssetVertex
{
    float position[3] = {0, 0, 0};
    float normal[3] = {0, 0, 0};
    float uv0[2] = {0, 0};
    float tangent[3] = {0, 0, 0};
    uint32_t boneIndices[4] = {0, 0, 0, 0}; // v2 skinning (zero when absent)
    float boneWeights[4] = {0, 0, 0, 0};
    float color[4] = {1, 1, 1, 1}; // v2 vertex color (white when absent)
    float uv1[2] = {0, 0}; // second UV set (zero when absent)
    float uv2[2] = {0, 0}; // third UV set (zero when absent)
    uint8_t flags = 0; // kVertexFlag* bits (MeshImportIR.h); unknown bits rejected
};

struct MeshAssetSpan
{
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    uint32_t materialIndex = 0xFFFFFFFFu; // 0xFFFFFFFF = unspecified
    std::string nodeName;
    float sourceTransform[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct MeshAssetImageRef
{
    std::string uri;
    std::string mimeType;
};

struct MeshAssetBone
{
    std::string name;
    int32_t parent = -1;
    float bindWorld[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float inverseBind[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

struct MeshAssetAnimationTrack
{
    int32_t bone = -1;
    std::string property;
    int32_t interpolation = 0; // 0=Linear, 1=Step
    struct Key {
        float time = 0.0f;
        float value[3] = {0, 0, 0};
    };
    std::vector<Key> keys;
};

struct MeshAssetMorphTrack
{
    int32_t target = 0;
    int32_t interpolation = 0; // 0=Linear, 1=Step
    struct Key {
        float time = 0.0f;
        float value = 0.0f;
    };
    std::vector<Key> keys;
};

struct MeshAssetAnimation
{
    std::string name;
    float duration = 0.0f;
    std::vector<MeshAssetAnimationTrack> tracks;
    std::vector<MeshAssetMorphTrack> morphTracks;
};

struct MeshAssetMorphTarget
{
    std::vector<std::array<float, 3>> deltas; // per-vertex, vertex-aligned
    std::vector<std::array<float, 3>> normalDeltas; // empty = none
    std::vector<std::array<float, 3>> tangentDeltas; // empty = none
};

struct MeshAsset
{
    uint32_t formatVersion = 0;
    std::string sourceFile;
    std::vector<MeshAssetVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<MeshAssetSpan> primitives;
    std::vector<MeshAssetBone> bones; // v2 skeleton (empty = unskinned)
    std::vector<MeshAssetAnimation> animations; // v2 clips (empty = none)
    std::vector<MeshAssetMorphTarget> morphTargets; // dynamic morphs
    std::vector<float> morphDefaultWeights;
    std::vector<std::string> materialNames;
    std::vector<MeshAssetImageRef> images;
};

struct MeshAssetReadResult
{
    bool ok = false;
    std::string error; // "<CODE>: detail"
    MeshAsset mesh;    // only meaningful when ok == true
};

// Fail-closed: any parse/type/range/overflow violation returns ok=false with
// a stable error code; no partially usable mesh is returned.
MeshAssetReadResult ReadMeshAssetJson(const std::vector<uint8_t>& bytes);

} // namespace Engine::AssetImport
