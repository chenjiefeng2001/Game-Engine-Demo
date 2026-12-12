#include "AssetImport/MeshAssetReader.h"
#include "AssetImport/MeshAssetWriter.h"
#include "AssetImport/MeshImportIR.h"

#include <gtest/gtest.h>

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
