#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Engine::AssetImport {

// P6-1B B5-G3: CPU-only reader for the B3/B4 Material asset JSON (formatVersion 1).
// Texture references carry the B4-resolved `assetPath` (texture asset path);
// the reader does not touch GL or the registry.

struct MaterialTextureRef
{
    bool present = false;
    uint32_t imageIndex = 0xFFFFFFFFu;
    uint32_t texCoord = 0; // UV set index (0 or 1)
    std::string assetPath; // empty when absent; binding requires it when present
    bool hasUvTransform = false;
    float uvOffset[2] = {0, 0};
    float uvScale[2] = {1, 1};
    float uvRotation = 0.0f;
    float uvCenter[2] = {0, 0};
};

struct MaterialAsset
{
    uint32_t formatVersion = 0;
    uint32_t slot = 0;
    std::string name;
    float baseColorFactor[4] = {1, 1, 1, 1};
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    float emissiveFactor[3] = {0, 0, 0};
    bool unlit = false;
    float specularFactor = 1.0f;
    float specularColorFactor[3] = {1, 1, 1};
    MaterialTextureRef specularTexture;
    MaterialTextureRef specularColorTexture;
    float emissiveStrength = 1.0f;
    float ior = 1.5f;
    float clearcoatFactor = 0.0f;
    float clearcoatRoughnessFactor = 0.0f;
    float clearcoatNormalScale = 1.0f;
    MaterialTextureRef clearcoatTexture;
    MaterialTextureRef clearcoatRoughnessTexture;
    MaterialTextureRef clearcoatNormalTexture;
    float sheenColorFactor[3] = {0, 0, 0};
    float sheenRoughnessFactor = 0.0f;
    MaterialTextureRef sheenColorTexture;
    MaterialTextureRef sheenRoughnessTexture;
    float anisotropyStrength = 0.0f;
    float anisotropyRotation = 0.0f;
    MaterialTextureRef anisotropyTexture;
    float iridescenceFactor = 0.0f;
    float iridescenceIor = 1.3f;
    float iridescenceThicknessMinimum = 100.0f;
    float iridescenceThicknessMaximum = 400.0f;
    MaterialTextureRef iridescenceTexture;
    MaterialTextureRef iridescenceThicknessTexture;
    float transmissionFactor = 0.0f;
    MaterialTextureRef transmissionTexture;
    float thicknessFactor = 0.0f;
    MaterialTextureRef thicknessTexture;
    float attenuationColor[3] = {1, 1, 1};
    float attenuationDistance = std::numeric_limits<float>::infinity();
    bool doubleSided = false;
    float alphaCutoff = 0.5f;
    uint8_t alphaMode = 0; // 0=OPAQUE 1=MASK 2=BLEND
    MaterialTextureRef baseColor;
    MaterialTextureRef normal;
    MaterialTextureRef occlusion;
    MaterialTextureRef emissive;
    MaterialTextureRef metallicRoughness;
};

struct MaterialAssetReadResult
{
    bool ok = false;
    std::string error;
    MaterialAsset material;
};

MaterialAssetReadResult ReadMaterialAssetJson(const std::vector<uint8_t>& bytes);

} // namespace Engine::AssetImport
