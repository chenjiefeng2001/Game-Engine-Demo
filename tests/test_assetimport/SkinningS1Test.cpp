#include "AssetImport/MaterialAssetReader.h"
#include "AssetImport/MeshAssetReader.h"
#include "AssetImport/MeshAssetWriter.h"
#include "AssetImport/MeshImportIR.h"

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

namespace {

using namespace Engine::AssetImport;

std::vector<uint8_t> ToBytes(const std::string& s) {
    return std::vector<uint8_t>(s.begin(), s.end());
}

MeshImportIR MakeSkinnedIr() {
    MeshImportIR ir;
    ir.sourceFile = "skin_tri.fbx";
    ImportVertex a;
    a.position[0] = 0.0f;
    a.normal[2] = 1.0f;
    a.boneIndices[0] = 0;
    a.boneIndices[1] = 2;
    a.boneWeights[0] = 0.25f;
    a.boneWeights[1] = 0.75f;
    a.flags |= kVertexFlagNormalValid | kVertexFlagSkinValid;
    ImportVertex b;
    b.position[0] = 1.0f;
    b.normal[2] = 1.0f;
    b.boneIndices[0] = 1;
    b.boneWeights[0] = 1.0f;
    b.flags |= kVertexFlagNormalValid | kVertexFlagSkinValid;
    ImportVertex c;
    c.position[1] = 1.0f;
    c.normal[2] = 1.0f;
    c.flags |= kVertexFlagNormalValid;
    ir.vertices = {a, b, c};
    ir.indices = {0, 1, 2};
    MeshPrimitiveIR prim;
    prim.firstIndex = 0;
    prim.indexCount = 3;
    prim.nodeName = "Root";
    for (int i = 0; i < 16; ++i) prim.sourceTransform[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    ir.primitives.push_back(prim);
    return ir;
}

TEST(SkinningS1Test, SkinnedMeshSerializesAsV2AndRoundTrips) {
    const std::string text = SerializeMeshAssetJson(MakeSkinnedIr());
    EXPECT_NE(text.find("\"formatVersion\":2"), std::string::npos);
    EXPECT_NE(text.find("\"boneIndices\""), std::string::npos);
    EXPECT_NE(text.find("\"boneWeights\""), std::string::npos);

    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.mesh.vertices.size(), 3u);
    const MeshAssetVertex& v0 = read.mesh.vertices[0];
    EXPECT_EQ(v0.boneIndices[0], 0u);
    EXPECT_EQ(v0.boneIndices[1], 2u);
    EXPECT_FLOAT_EQ(v0.boneWeights[0], 0.25f);
    EXPECT_FLOAT_EQ(v0.boneWeights[1], 0.75f);
    EXPECT_TRUE(v0.flags & kVertexFlagSkinValid);
    const MeshAssetVertex& v2 = read.mesh.vertices[2];
    EXPECT_EQ(v2.flags & kVertexFlagSkinValid, 0u);
    EXPECT_FLOAT_EQ(v2.boneWeights[0], 0.0f);
}

TEST(SkinningS1Test, UnskinnedMeshStaysV1ByteIdenticalShape) {
    MeshImportIR ir = MakeSkinnedIr();
    for (auto& v : ir.vertices) {
        v.flags = static_cast<uint8_t>(v.flags & ~kVertexFlagSkinValid);
        v.boneWeights[0] = v.boneWeights[1] = 0.0f;
    }
    const std::string text = SerializeMeshAssetJson(ir);
    EXPECT_NE(text.find("\"formatVersion\":1"), std::string::npos);
    EXPECT_EQ(text.find("boneIndices"), std::string::npos);

    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.mesh.formatVersion, 1u);
    EXPECT_EQ(read.mesh.vertices[0].boneIndices[0], 0u);
}

TEST(SkinningS1Test, V1ReaderRejectsSkinFlagWithoutBoneArrays) {
    std::string text = SerializeMeshAssetJson(MakeSkinnedIr());
    // Downgrade to a v1-shaped payload that still claims skinning.
    const std::string from = "\"formatVersion\":2";
    text.replace(text.find(from), from.size(), "\"formatVersion\":1");
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    // Arrays are present in this payload, so v1 reading them is tolerated
    // only when well-formed; stripping arrays must instead fail closed.
    ASSERT_TRUE(read.ok) << read.error;

    std::string stripped = text;
    const size_t start = stripped.find("\"boneIndices\"");
    ASSERT_NE(start, std::string::npos);
    const size_t end = stripped.find("]}", start);
    ASSERT_NE(end, std::string::npos);
    stripped.erase(start, end + 2 - start);
    const size_t startW = stripped.find("\"boneWeights\"");
    ASSERT_NE(startW, std::string::npos);
    const size_t endW = stripped.find("]}", startW);
    ASSERT_NE(endW, std::string::npos);
    stripped.erase(startW, endW + 2 - startW);
    const MeshAssetReadResult rejected = ReadMeshAssetJson(ToBytes(stripped));
    EXPECT_FALSE(rejected.ok)
        << "skin flag without bone arrays must be rejected, got: " << rejected.error;
}

TEST(SkinningS1Test, BonesRoundTripThroughV2) {
    MeshImportIR ir = MakeSkinnedIr();
    BoneIR root;
    root.name = "Hips";
    root.parent = -1;
    BoneIR child;
    child.name = "Spine";
    child.parent = 0;
    child.bindWorld[13] = 1.0f;      // translation y=1 (column-major)
    child.inverseBind[13] = -1.0f;
    ir.bones = {root, child};

    const std::string text = SerializeMeshAssetJson(ir);
    EXPECT_NE(text.find("\"bones\""), std::string::npos);
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.mesh.bones.size(), 2u);
    EXPECT_EQ(read.mesh.bones[0].name, "Hips");
    EXPECT_EQ(read.mesh.bones[0].parent, -1);
    EXPECT_EQ(read.mesh.bones[1].name, "Spine");
    EXPECT_EQ(read.mesh.bones[1].parent, 0);
    EXPECT_FLOAT_EQ(read.mesh.bones[1].bindWorld[13], 1.0f);
    EXPECT_FLOAT_EQ(read.mesh.bones[1].inverseBind[13], -1.0f);
}

TEST(SkinningS1Test, BonesRequireV2AndValidParents) {
    MeshImportIR ir = MakeSkinnedIr();
    BoneIR bone;
    bone.name = "Bad";
    bone.parent = 7; // out of range
    ir.bones = {bone};
    const std::string text = SerializeMeshAssetJson(ir);
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    EXPECT_FALSE(read.ok);
}

TEST(SkinningS1Test, AnimationsRoundTripThroughV2) {
    MeshImportIR ir = MakeSkinnedIr();
    BoneIR root;
    root.name = "Hips";
    BoneIR child;
    child.name = "Spine";
    child.parent = 0;
    ir.bones = {root, child};

    AnimationClipIR clip;
    clip.name = "Walk";
    clip.duration = 1.5f;
    AnimationTrackIR pos;
    pos.bone = 0;
    pos.property = "position";
    pos.keys.push_back(AnimationTrackIR::Key{0.0f, {0.0f, 0.0f, 0.0f}});
    pos.keys.push_back(AnimationTrackIR::Key{1.5f, {0.0f, 2.0f, 0.0f}});
    AnimationTrackIR rot;
    rot.bone = 1;
    rot.property = "rotation";
    rot.interpolation = 1; // Step
    rot.keys.push_back(AnimationTrackIR::Key{0.5f, {0.0f, 0.0f, 90.0f}});
    clip.tracks = {pos, rot};
    ir.animations = {clip};

    const std::string text = SerializeMeshAssetJson(ir);
    EXPECT_NE(text.find("\"animations\""), std::string::npos);
    EXPECT_NE(text.find("\"formatVersion\":2"), std::string::npos);
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.mesh.animations.size(), 1u);
    const MeshAssetAnimation& got = read.mesh.animations[0];
    EXPECT_EQ(got.name, "Walk");
    EXPECT_FLOAT_EQ(got.duration, 1.5f);
    ASSERT_EQ(got.tracks.size(), 2u);
    EXPECT_EQ(got.tracks[0].bone, 0);
    EXPECT_EQ(got.tracks[0].property, "position");
    ASSERT_EQ(got.tracks[0].keys.size(), 2u);
    EXPECT_FLOAT_EQ(got.tracks[0].keys[1].time, 1.5f);
    EXPECT_FLOAT_EQ(got.tracks[0].keys[1].value[1], 2.0f);
    EXPECT_EQ(got.tracks[1].bone, 1);
    EXPECT_EQ(got.tracks[1].property, "rotation");
    EXPECT_EQ(got.tracks[1].interpolation, 1);
    EXPECT_EQ(got.tracks[0].interpolation, 0);
    ASSERT_EQ(got.tracks[1].keys.size(), 1u);
    EXPECT_FLOAT_EQ(got.tracks[1].keys[0].value[2], 90.0f);
}

TEST(SkinningS1Test, UvTransformRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "Mat";
    mat.baseColor.present = true;
    mat.baseColor.imageIndex = 0;
    mat.baseColor.resolvedAssetPath = "textures/wood.png";
    mat.baseColor.hasUvTransform = true;
    mat.baseColor.texCoord = 1;
    mat.baseColor.uvOffset[0] = 0.25f;
    mat.baseColor.uvOffset[1] = 0.5f;
    mat.baseColor.uvScale[0] = 2.0f;
    mat.baseColor.uvScale[1] = 3.0f;
    mat.baseColor.uvRotation = 1.5708f;
    mat.baseColor.uvCenter[0] = 0.5f;
    mat.baseColor.uvCenter[1] = 0.5f;

    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"uvTransform\""), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_TRUE(read.material.baseColor.hasUvTransform);
    EXPECT_FLOAT_EQ(read.material.baseColor.uvOffset[0], 0.25f);
    EXPECT_FLOAT_EQ(read.material.baseColor.uvScale[1], 3.0f);
    EXPECT_NEAR(read.material.baseColor.uvRotation, 1.5708f, 1e-6f);
    EXPECT_FLOAT_EQ(read.material.baseColor.uvCenter[1], 0.5f);
    EXPECT_FALSE(read.material.normal.hasUvTransform);
    EXPECT_EQ(read.material.baseColor.texCoord, 1u);
}

TEST(SkinningS1Test, UnlitFlagRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "UnlitMat";
    mat.unlit = true;

    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"unlit\":true"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_TRUE(read.material.unlit);

    MaterialIR lit;
    lit.name = "LitMat";
    const std::string litText = SerializeMaterialAssetJson(lit, 0);
    EXPECT_EQ(litText.find("\"unlit\""), std::string::npos);
    const auto litRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(litText.begin(), litText.end()));
    ASSERT_TRUE(litRead.ok) << litRead.error;
    EXPECT_FALSE(litRead.material.unlit);
}

TEST(SkinningS1Test, SpecularFactorRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "SpecMat";
    mat.specularFactor = 0.25f;
    mat.specularColorFactor[0] = 0.9f;
    mat.specularColorFactor[1] = 0.8f;
    mat.specularColorFactor[2] = 0.7f;
    mat.specularTexture.present = true;
    mat.specularTexture.imageIndex = 0;
    mat.specularTexture.resolvedAssetPath = "textures/spec.png";
    mat.specularTexture.texCoord = 1;
    mat.specularColorTexture.present = true;
    mat.specularColorTexture.imageIndex = 0;
    mat.specularColorTexture.resolvedAssetPath = "textures/speccolor.png";
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"specularFactor\":0.25"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.specularFactor, 0.25f);
    EXPECT_FLOAT_EQ(read.material.specularColorFactor[0], 0.9f);
    EXPECT_FLOAT_EQ(read.material.specularColorFactor[1], 0.8f);
    EXPECT_FLOAT_EQ(read.material.specularColorFactor[2], 0.7f);
    ASSERT_TRUE(read.material.specularTexture.present);
    EXPECT_EQ(read.material.specularTexture.assetPath,
              std::string("textures/spec.png"));
    EXPECT_EQ(read.material.specularTexture.texCoord, 1u);
    ASSERT_TRUE(read.material.specularColorTexture.present);
    EXPECT_EQ(read.material.specularColorTexture.assetPath,
              std::string("textures/speccolor.png"));

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("specularFactor"), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FLOAT_EQ(plainRead.material.specularFactor, 1.0f);
}

TEST(SkinningS1Test, EmissiveStrengthRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "EmissiveMat";
    mat.emissiveStrength = 2.5f;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"emissiveStrength\":2.5"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.emissiveStrength, 2.5f);

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("emissiveStrength"), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FLOAT_EQ(plainRead.material.emissiveStrength, 1.0f);
}

TEST(SkinningS1Test, IorRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "IorMat";
    mat.ior = 1.33f;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"ior\":1.33"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.ior, 1.33f);

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("\"ior\""), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FLOAT_EQ(plainRead.material.ior, 1.5f);
}

TEST(SkinningS1Test, ClearcoatRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "CoatMat";
    mat.clearcoatFactor = 0.75f;
    mat.clearcoatRoughnessFactor = 0.4f;
    mat.clearcoatNormalScale = 1.5f;
    mat.clearcoatTexture.present = true;
    mat.clearcoatTexture.imageIndex = 0;
    mat.clearcoatTexture.resolvedAssetPath = "textures/coat.png";
    mat.clearcoatNormalTexture.present = true;
    mat.clearcoatNormalTexture.imageIndex = 0;
    mat.clearcoatNormalTexture.resolvedAssetPath = "textures/coatn.png";
    mat.clearcoatNormalTexture.texCoord = 1;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"clearcoatFactor\":0.75"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.clearcoatFactor, 0.75f);
    EXPECT_FLOAT_EQ(read.material.clearcoatRoughnessFactor, 0.4f);
    EXPECT_FLOAT_EQ(read.material.clearcoatNormalScale, 1.5f);
    ASSERT_TRUE(read.material.clearcoatTexture.present);
    EXPECT_EQ(read.material.clearcoatTexture.assetPath,
              std::string("textures/coat.png"));
    ASSERT_TRUE(read.material.clearcoatNormalTexture.present);
    EXPECT_EQ(read.material.clearcoatNormalTexture.texCoord, 1u);
    EXPECT_FALSE(read.material.clearcoatRoughnessTexture.present);
}

TEST(SkinningS1Test, DoubleSidedRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "DsMat";
    mat.doubleSided = true;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"doubleSided\":true"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_TRUE(read.material.doubleSided);

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("doubleSided"), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FALSE(plainRead.material.doubleSided);
}

TEST(SkinningS1Test, SheenRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "SheenMat";
    mat.sheenColorFactor[0] = 0.9f;
    mat.sheenColorFactor[1] = 0.8f;
    mat.sheenColorFactor[2] = 0.7f;
    mat.sheenRoughnessFactor = 0.6f;
    mat.sheenColorTexture.present = true;
    mat.sheenColorTexture.imageIndex = 0;
    mat.sheenColorTexture.resolvedAssetPath = "textures/sheenc.png";
    mat.sheenRoughnessTexture.present = true;
    mat.sheenRoughnessTexture.imageIndex = 0;
    mat.sheenRoughnessTexture.resolvedAssetPath = "textures/sheenr.png";
    mat.sheenRoughnessTexture.texCoord = 1;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"sheenColorFactor\""), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.sheenColorFactor[1], 0.8f);
    EXPECT_FLOAT_EQ(read.material.sheenRoughnessFactor, 0.6f);
    ASSERT_TRUE(read.material.sheenColorTexture.present);
    EXPECT_EQ(read.material.sheenColorTexture.assetPath,
              std::string("textures/sheenc.png"));
    ASSERT_TRUE(read.material.sheenRoughnessTexture.present);
    EXPECT_EQ(read.material.sheenRoughnessTexture.texCoord, 1u);

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("sheenColorFactor"), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FLOAT_EQ(plainRead.material.sheenRoughnessFactor, 0.0f);
}

TEST(SkinningS1Test, AnisotropyRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "AnisoMat";
    mat.anisotropyStrength = 0.6f;
    mat.anisotropyRotation = 1.57f;
    mat.anisotropyTexture.present = true;
    mat.anisotropyTexture.imageIndex = 0;
    mat.anisotropyTexture.resolvedAssetPath = "textures/aniso.png";
    mat.anisotropyTexture.texCoord = 1;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"anisotropyStrength\":0.6"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.anisotropyStrength, 0.6f);
    EXPECT_FLOAT_EQ(read.material.anisotropyRotation, 1.57f);
    ASSERT_TRUE(read.material.anisotropyTexture.present);
    EXPECT_EQ(read.material.anisotropyTexture.assetPath,
              std::string("textures/aniso.png"));
    EXPECT_EQ(read.material.anisotropyTexture.texCoord, 1u);

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("anisotropyStrength"), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FLOAT_EQ(plainRead.material.anisotropyStrength, 0.0f);
}

TEST(SkinningS1Test, IridescenceRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "IridMat";
    mat.iridescenceFactor = 0.8f;
    mat.iridescenceIor = 1.6f;
    mat.iridescenceThicknessMinimum = 200.0f;
    mat.iridescenceThicknessMaximum = 800.0f;
    mat.iridescenceTexture.present = true;
    mat.iridescenceTexture.imageIndex = 0;
    mat.iridescenceTexture.resolvedAssetPath = "textures/irid.png";
    mat.iridescenceThicknessTexture.present = true;
    mat.iridescenceThicknessTexture.imageIndex = 0;
    mat.iridescenceThicknessTexture.resolvedAssetPath = "textures/thick.png";
    mat.iridescenceThicknessTexture.texCoord = 1;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    EXPECT_NE(text.find("\"iridescenceFactor\":0.8"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.iridescenceFactor, 0.8f);
    EXPECT_FLOAT_EQ(read.material.iridescenceIor, 1.6f);
    EXPECT_FLOAT_EQ(read.material.iridescenceThicknessMinimum, 200.0f);
    EXPECT_FLOAT_EQ(read.material.iridescenceThicknessMaximum, 800.0f);
    ASSERT_TRUE(read.material.iridescenceTexture.present);
    EXPECT_EQ(read.material.iridescenceTexture.assetPath,
              std::string("textures/irid.png"));
    ASSERT_TRUE(read.material.iridescenceThicknessTexture.present);
    EXPECT_EQ(read.material.iridescenceThicknessTexture.texCoord, 1u);

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("iridescenceFactor"), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FLOAT_EQ(plainRead.material.iridescenceIor, 1.3f);
}

TEST(SkinningS1Test, TransmissionRoundTripsThroughMaterialAsset) {
    MaterialIR mat;
    mat.name = "TransMat";
    mat.transmissionFactor = 0.9f;
    mat.thicknessFactor = 2.5f;
    mat.attenuationColor[0] = 0.9f;
    mat.attenuationColor[1] = 0.8f;
    mat.attenuationColor[2] = 0.7f;
    mat.attenuationDistance = 1.5f;
    mat.transmissionTexture.present = true;
    mat.transmissionTexture.imageIndex = 0;
    mat.transmissionTexture.resolvedAssetPath = "textures/trans.png";
    mat.thicknessTexture.present = true;
    mat.thicknessTexture.imageIndex = 0;
    mat.thicknessTexture.resolvedAssetPath = "textures/thick.png";
    mat.thicknessTexture.texCoord = 1;
    const std::string text = SerializeMaterialAssetJson(mat, 0);
    // float 0.9 dumps as 0.8999999761581421; match its stable prefix.
    EXPECT_NE(text.find("\"transmissionFactor\":0.89"), std::string::npos);
    const auto read = ReadMaterialAssetJson(
        std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_FLOAT_EQ(read.material.transmissionFactor, 0.9f);
    EXPECT_FLOAT_EQ(read.material.thicknessFactor, 2.5f);
    EXPECT_FLOAT_EQ(read.material.attenuationColor[1], 0.8f);
    EXPECT_FLOAT_EQ(read.material.attenuationDistance, 1.5f);
    ASSERT_TRUE(read.material.transmissionTexture.present);
    EXPECT_EQ(read.material.transmissionTexture.assetPath,
              std::string("textures/trans.png"));
    ASSERT_TRUE(read.material.thicknessTexture.present);
    EXPECT_EQ(read.material.thicknessTexture.texCoord, 1u);

    MaterialIR plain;
    plain.name = "PlainMat";
    const std::string plainText = SerializeMaterialAssetJson(plain, 0);
    EXPECT_EQ(plainText.find("transmissionFactor"), std::string::npos);
    const auto plainRead = ReadMaterialAssetJson(
        std::vector<uint8_t>(plainText.begin(), plainText.end()));
    ASSERT_TRUE(plainRead.ok) << plainRead.error;
    EXPECT_FLOAT_EQ(plainRead.material.transmissionFactor, 0.0f);
    EXPECT_TRUE(std::isinf(plainRead.material.attenuationDistance));
}

TEST(SkinningS1Test, VertexColorsRoundTripThroughV2) {
    MeshImportIR ir = MakeSkinnedIr();
    ir.vertices[0].color[0] = 1.0f;
    ir.vertices[0].color[1] = 0.0f;
    ir.vertices[0].color[2] = 0.0f;
    ir.vertices[0].color[3] = 1.0f;
    ir.vertices[0].flags |= kVertexFlagColorValid;
    ir.vertices[1].color[1] = 1.0f;
    ir.vertices[1].flags |= kVertexFlagColorValid;

    const std::string text = SerializeMeshAssetJson(ir);
    EXPECT_NE(text.find("\"color\""), std::string::npos);
    EXPECT_NE(text.find("\"formatVersion\":2"), std::string::npos);
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.mesh.vertices.size(), 3u);
    EXPECT_TRUE(read.mesh.vertices[0].flags & kVertexFlagColorValid);
    EXPECT_FLOAT_EQ(read.mesh.vertices[0].color[0], 1.0f);
    EXPECT_FLOAT_EQ(read.mesh.vertices[0].color[1], 0.0f);
    EXPECT_FLOAT_EQ(read.mesh.vertices[1].color[1], 1.0f);
    EXPECT_EQ(read.mesh.vertices[2].flags & kVertexFlagColorValid, 0u);
    EXPECT_FLOAT_EQ(read.mesh.vertices[2].color[0], 1.0f);
}

TEST(SkinningS1Test, MorphTargetsAndTracksRoundTripThroughV2) {
    MeshImportIR ir = MakeSkinnedIr();
    BoneIR root;
    root.name = "Hips";
    ir.bones = {root};
    MorphTargetIR target;
    target.positionDeltas = {{0.0f, 1.0f, 0.0f},
                             {0.0f, 2.0f, 0.0f},
                             {3.0f, 0.0f, 0.0f}};
    target.normalDeltas = {{0.0f, 0.0f, 1.0f},
                           {0.0f, 1.0f, 0.0f},
                           {1.0f, 0.0f, 0.0f}};
    ir.morphTargets = {target};
    ir.morphDefaultWeights = {0.25f};

    AnimationClipIR clip;
    clip.name = "Morph";
    clip.duration = 1.0f;
    MorphTrackIR mtrack;
    mtrack.target = 0;
    mtrack.keys.push_back(MorphTrackIR::Key{0.0f, 0.25f});
    mtrack.keys.push_back(MorphTrackIR::Key{1.0f, 1.0f});
    clip.morphTracks = {mtrack};
    ir.animations = {clip};

    const std::string text = SerializeMeshAssetJson(ir);
    EXPECT_NE(text.find("\"morphTargets\""), std::string::npos);
    EXPECT_NE(text.find("\"morphTracks\""), std::string::npos);
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.mesh.morphTargets.size(), 1u);
    ASSERT_EQ(read.mesh.morphTargets[0].deltas.size(), 3u);
    EXPECT_FLOAT_EQ(read.mesh.morphTargets[0].deltas[1][1], 2.0f);
    ASSERT_EQ(read.mesh.morphTargets[0].normalDeltas.size(), 3u);
    EXPECT_FLOAT_EQ(read.mesh.morphTargets[0].normalDeltas[1][1], 1.0f);
    ASSERT_EQ(read.mesh.morphDefaultWeights.size(), 1u);
    EXPECT_FLOAT_EQ(read.mesh.morphDefaultWeights[0], 0.25f);
    ASSERT_EQ(read.mesh.animations.size(), 1u);
    ASSERT_EQ(read.mesh.animations[0].morphTracks.size(), 1u);
    EXPECT_EQ(read.mesh.animations[0].morphTracks[0].target, 0);
    ASSERT_EQ(read.mesh.animations[0].morphTracks[0].keys.size(), 2u);
    EXPECT_FLOAT_EQ(read.mesh.animations[0].morphTracks[0].keys[1].value,
                    1.0f);
}

TEST(SkinningS1Test, MisalignedMorphDeltasAreRejected) {
    MeshImportIR ir = MakeSkinnedIr();
    MorphTargetIR target;
    target.positionDeltas = {{0.0f, 1.0f, 0.0f}}; // 1 delta, 3 vertices
    ir.morphTargets = {target};
    const std::string text = SerializeMeshAssetJson(ir);
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    EXPECT_FALSE(read.ok);
}

TEST(SkinningS1Test, UnknownInterpolationIsRejected) {
    MeshImportIR ir = MakeSkinnedIr();
    BoneIR root;
    root.name = "Hips";
    ir.bones = {root};
    AnimationClipIR clip;
    clip.name = "Bad";
    clip.duration = 1.0f;
    AnimationTrackIR track;
    track.bone = 0;
    track.property = "position";
    track.interpolation = 1;
    track.keys.push_back(AnimationTrackIR::Key{0.0f, {0.0f, 0.0f, 0.0f}});
    clip.tracks = {track};
    ir.animations = {clip};

    std::string text = SerializeMeshAssetJson(ir);
    const std::string from = "\"STEP\"";
    const size_t at = text.find(from);
    ASSERT_NE(at, std::string::npos);
    text.replace(at, from.size(), "\"CUBIC\"");
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    EXPECT_FALSE(read.ok);
}

TEST(SkinningS1Test, AnimationTrackBoneOutOfRangeIsRejected) {
    MeshImportIR ir = MakeSkinnedIr();
    BoneIR root;
    root.name = "Hips";
    ir.bones = {root};
    AnimationClipIR clip;
    clip.name = "Bad";
    clip.duration = 1.0f;
    AnimationTrackIR track;
    track.bone = 7;
    track.property = "position";
    track.keys.push_back(AnimationTrackIR::Key{0.0f, {0.0f, 0.0f, 0.0f}});
    clip.tracks = {track};
    ir.animations = {clip};

    const std::string text = SerializeMeshAssetJson(ir);
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    EXPECT_FALSE(read.ok) << "bone index 7 with 1 bone must be rejected";
}

TEST(SkinningS1Test, ShortBoneArraysAreRejected) {
    std::string text = SerializeMeshAssetJson(MakeSkinnedIr());
    const std::string from = "[0,2,0,0]";
    const size_t at = text.find(from);
    ASSERT_NE(at, std::string::npos);
    text.replace(at, from.size(), "[0,2,0]");
    const MeshAssetReadResult read = ReadMeshAssetJson(ToBytes(text));
    EXPECT_FALSE(read.ok);
}

} // namespace
