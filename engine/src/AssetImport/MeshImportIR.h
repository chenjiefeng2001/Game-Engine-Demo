#pragma once

#include "ImportDiagnostic.h"

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Engine::AssetImport {

// P6-P1A contract section 2 Canonical Import IR (parser layer only; no
// RevisionStore / asset-registry writes happen here).
//
// Conventions frozen by the contract and upheld by the parser:
//   - right-handed, +Y up, meters (glTF -> engine identity mapping)
//   - CCW front faces preserved from source
//   - node transforms baked into vertices at import (single conversion point)
//   - UV v flipped (v' = 1 - v) to compensate the engine runtime's
//     stbi_set_flip_vertically_on_load(true) (see C-3 note, B0 map U-3)

struct ImportVertex
{
    float position[3] = {0, 0, 0};
    float normal[3] = {0, 0, 0};
    float uv0[2] = {0, 0};
    float tangent[3] = {0, 0, 0};
    // Skinning (S1 data plumbing): up to 4 bone influences, weights
    // renormalized to sum 1 when kVertexFlagSkinValid is set. Bone indices
    // are only meaningful together with a skeleton (S2); bind-pose renders
    // ignore them.
    uint32_t boneIndices[4] = {0, 0, 0, 0};
    float boneWeights[4] = {0, 0, 0, 0};
    float color[4] = {1, 1, 1, 1}; // vertex color (kVertexFlagColorValid)
    float uv1[2] = {0, 0}; // second UV set (kVertexFlagUv2Valid)
    float uv2[2] = {0, 0}; // third UV set (kVertexFlagUv3Valid)
    uint8_t flags = 0;
};

inline constexpr uint8_t kVertexFlagNormalValid = 1 << 0;
inline constexpr uint8_t kVertexFlagTangentValid = 1 << 1;
inline constexpr uint8_t kVertexFlagUvValid = 1 << 2;
inline constexpr uint8_t kVertexFlagSkinValid = 1 << 3;
inline constexpr uint8_t kVertexFlagColorValid = 1 << 4;
inline constexpr uint8_t kVertexFlagUv2Valid = 1 << 5;
inline constexpr uint8_t kVertexFlagUv3Valid = 1 << 6;
// Tangent handedness is negative (glTF TANGENT.w == -1, or FBX binormal
// opposite cross(normal, tangent)): bitangent = cross(N, T) * -1.
inline constexpr uint8_t kVertexFlagTangentNegHanded = 1 << 7;

struct MeshPrimitiveIR
{
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    uint32_t materialIndex = 0xFFFFFFFFu; // unspecified material -> sentinel
    float sourceTransform[16] = {};       // column-major: data[col*4+row]
    std::string nodeName;
};

enum class AlphaModeIR : uint8_t { Opaque = 0, Mask = 1, Blend = 2 };

struct TextureReferenceIR { uint32_t imageIndex = 0xFFFFFFFFu; bool present = false;
    uint32_t texCoord = 0; // UV set index (0, 1 or 2 supported)
    // B4: committed texture asset path filled by the model-import commit flow
    // before material serialization; empty in raw parser output.
    std::string resolvedAssetPath;
    // Optional UV transform (glTF KHR_texture_transform / FBX texture
    // placement): uv' = offset + center + R(rotation)*(scale*uv - center).
    bool hasUvTransform = false;
    float uvOffset[2] = {0, 0};
    float uvScale[2] = {1, 1};
    float uvRotation = 0.0f;
    float uvCenter[2] = {0, 0}; };

struct MaterialIR
{
    std::string name;
    float baseColorFactor[4] = {1, 1, 1, 1};
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    float emissiveFactor[3] = {0, 0, 0};
    bool unlit = false; // KHR_materials_unlit
    float specularFactor = 1.0f; // KHR_materials_specular
    float specularColorFactor[3] = {1, 1, 1};
    TextureReferenceIR specularTexture;
    TextureReferenceIR specularColorTexture;
    float emissiveStrength = 1.0f; // KHR_materials_emissive_strength
    float ior = 1.5f; // KHR_materials_ior
    // KHR_materials_clearcoat (direct specular coat layer only).
    float clearcoatFactor = 0.0f;
    float clearcoatRoughnessFactor = 0.0f;
    float clearcoatNormalScale = 1.0f;
    TextureReferenceIR clearcoatTexture;
    TextureReferenceIR clearcoatRoughnessTexture;
    TextureReferenceIR clearcoatNormalTexture;
    // KHR_materials_sheen (direct Charlie term only).
    float sheenColorFactor[3] = {0, 0, 0};
    float sheenRoughnessFactor = 0.0f;
    TextureReferenceIR sheenColorTexture;
    TextureReferenceIR sheenRoughnessTexture;
    // KHR_materials_anisotropy (direct anisotropic GGX only).
    float anisotropyStrength = 0.0f;
    float anisotropyRotation = 0.0f;
    TextureReferenceIR anisotropyTexture;
    // KHR_materials_iridescence (thin-film Fresnel).
    float iridescenceFactor = 0.0f;
    float iridescenceIor = 1.3f;
    float iridescenceThicknessMinimum = 100.0f;
    float iridescenceThicknessMaximum = 400.0f;
    TextureReferenceIR iridescenceTexture;
    TextureReferenceIR iridescenceThicknessTexture;
    // KHR_materials_transmission + KHR_materials_volume.
    float transmissionFactor = 0.0f;
    TextureReferenceIR transmissionTexture;
    float thicknessFactor = 0.0f;
    TextureReferenceIR thicknessTexture;
    float attenuationColor[3] = {1, 1, 1};
    float attenuationDistance = std::numeric_limits<float>::infinity();
    bool doubleSided = false;
    float alphaCutoff = 0.5f;
    AlphaModeIR alphaMode = AlphaModeIR::Opaque;
    TextureReferenceIR baseColor;
    TextureReferenceIR normal;
    TextureReferenceIR occlusion;
    TextureReferenceIR emissive;
    TextureReferenceIR metallicRoughness;
};

struct TextureImageIR
{
    std::string uri;         // non-empty when file-backed
    uint32_t bufferViewIndex = 0xFFFFFFFFu; // valid when embedded in GLB BIN
    std::string mimeType;
    uint32_t sourceImageIndex = 0xFFFFFFFFu; // document images[] position
};

// One skeleton bone in bind space (S2): bindWorld maps bone-local points
// to the baked vertex space the weights were authored against;
// inverseBind is its inverse. Parent indexes into MeshImportIR::bones.
struct BoneIR
{
    std::string name;
    int32_t parent = -1;
    float bindWorld[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float inverseBind[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

// One animation track (S4): bone-indexed, euler-degrees rotation values
// (the runtime pose evaluator consumes Vec3 euler tracks directly).
struct AnimationTrackIR
{
    int32_t bone = -1;
    std::string property; // "position" | "rotation" | "scale"
    int32_t interpolation = 0; // 0=Linear, 1=Step
    struct Key {
        float time = 0.0f;
        float value[3] = {0, 0, 0};
    };
    std::vector<Key> keys;
};

struct AnimationClipIR
{
    std::string name;
    float duration = 0.0f;
    std::vector<AnimationTrackIR> tracks;
    std::vector<struct MorphTrackIR> morphTracks;
};

// Dynamic morph weight track (glTF "weights" channel): scalar keys for
// one morph target index.
struct MorphTrackIR
{
    int32_t target = 0;
    int32_t interpolation = 0; // 0=Linear, 1=Step
    struct Key {
        float time = 0.0f;
        float value = 0.0f;
    };
    std::vector<Key> keys;
};

// One morph target's per-vertex position deltas in local (pre-world)
// space, aligned 1:1 with MeshImportIR::vertices (zeros where a
// primitive does not carry this target). Only populated for skinned
// primitives; unskinned morphs bake statically at import instead.
struct MorphTargetIR
{
    std::vector<std::array<float, 3>> positionDeltas;
    // Normal deltas, kept vertex-aligned with positionDeltas (zeros
    // where the source target carries no NORMAL attribute).
    std::vector<std::array<float, 3>> normalDeltas;
    // Tangent deltas, same alignment (empty when the source carried
    // no dynamic tangent deltas; statically baked beyond the cap).
    std::vector<std::array<float, 3>> tangentDeltas;
};

struct MeshImportIR
{
    std::string sourceFile;
    std::vector<ImportVertex> vertices;          // world-space baked, CCW preserved
    std::vector<uint32_t> indices;
    std::vector<MeshPrimitiveIR> primitives;     // source/traversal order preserved
    std::vector<BoneIR> bones;                   // S2: empty unless skinning data present
    std::vector<AnimationClipIR> animations;     // S4: clips in source order
    std::vector<MorphTargetIR> morphTargets;     // dynamic morphs (skinned only)
    std::vector<float> morphDefaultWeights;      // per-target static weights
    std::vector<MaterialIR> materials;           // source material slot order preserved
    std::vector<TextureImageIR> images;          // only images referenced by materials
    // B4: parallel to images[] by index; non-empty = GLB bufferView-embedded
    // image bytes (exact bufferView range). Empty = external URI texture.
    std::vector<std::vector<uint8_t>> imageBytes;
    // Dependency files actually READ during parsing (mtllib for OBJ; external
    // buffer URIs for glTF). URI strings as validated; NOT included: texture
    // image files (decode is B4 scope).
    std::vector<std::string> dependencyFiles;
};

struct ImportResult
{
    bool ok = false;
    MeshImportIR mesh;
    std::vector<ImportDiagnostic> diagnostics;
};

} // namespace Engine::AssetImport
