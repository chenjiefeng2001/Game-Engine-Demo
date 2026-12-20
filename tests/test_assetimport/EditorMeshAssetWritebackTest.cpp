#include "Engine/Editor/EditorMeshAsset.h"
#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "AssetImport/ImportLimits.h"
#include "AssetImport/MeshAssetReader.h"
#include "AssetImport/MeshAssetWriter.h"
#include "AssetImport/MeshUploadAdapter.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace {

struct ScopedTempFile {
    std::filesystem::path path;
    explicit ScopedTempFile(const std::string& tag) {
        path = std::filesystem::temp_directory_path() /
               ("nova_editor_mesh_asset_" + tag + ".mesh");
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    ~ScopedTempFile() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

std::vector<uint8_t> ReadBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in),
                                std::istreambuf_iterator<char>());
}

} // namespace

TEST(EditorMeshAssetWriteback, RuntimeMeshRoundTripsThroughAssetReader) {
    Engine::Mesh mesh = Engine::Mesh::CreateCube(1.0f);
    const Engine::Vec3 original = mesh.GetVertices()[0].position;
    ASSERT_TRUE(Engine::MoveMeshVertices(mesh, {0},
                                         Engine::Vec3(0.125f, -0.25f, 0.5f)));
    const Engine::Vec3 moved = mesh.GetVertices()[0].position;
    EXPECT_NE(original.x, moved.x);

    ScopedTempFile file("roundtrip");
    std::string error;
    ASSERT_TRUE(Engine::WriteRuntimeMeshAssetFile(
        mesh, file.path.string(), "runtime_cube", &error)) << error;
    const std::vector<uint8_t> bytes = ReadBytes(file.path);
    ASSERT_FALSE(bytes.empty());

    const Engine::AssetImport::MeshAssetReadResult read =
        Engine::AssetImport::ReadMeshAssetJson(bytes);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.mesh.formatVersion, 2u)
        << "colored/uv-multiset runtime attributes serialize as v2";
    EXPECT_EQ(read.mesh.sourceFile, "runtime_cube");
    ASSERT_EQ(read.mesh.vertices.size(), mesh.GetVertexCount());
    ASSERT_EQ(read.mesh.indices, mesh.GetIndices());
    ASSERT_EQ(read.mesh.primitives.size(), 1u);
    EXPECT_EQ(read.mesh.primitives[0].firstIndex, 0u);
    EXPECT_EQ(read.mesh.primitives[0].indexCount,
              static_cast<uint32_t>(mesh.GetIndexCount()));
    EXPECT_EQ(read.mesh.primitives[0].materialIndex, 0xFFFFFFFFu);

    const Engine::Vertex3D& src = mesh.GetVertices()[0];
    const Engine::AssetImport::MeshAssetVertex& dst = read.mesh.vertices[0];
    EXPECT_FLOAT_EQ(dst.position[0], src.position.x);
    EXPECT_FLOAT_EQ(dst.position[1], src.position.y);
    EXPECT_FLOAT_EQ(dst.position[2], src.position.z);
    EXPECT_FLOAT_EQ(dst.normal[0], src.normal.x);
    EXPECT_FLOAT_EQ(dst.normal[2], src.normal.z);
    EXPECT_FLOAT_EQ(dst.uv0[0], src.texCoord.x);
    EXPECT_FLOAT_EQ(dst.uv0[1], src.texCoord.y);
    EXPECT_FLOAT_EQ(dst.tangent[0], src.tangent.x);
    EXPECT_FLOAT_EQ(dst.color[0], src.color.x);
    EXPECT_FLOAT_EQ(dst.uv1[0], src.uv1.x);
    EXPECT_FLOAT_EQ(dst.uv2[1], src.uv2.y);
    EXPECT_NE(dst.flags & Engine::AssetImport::kVertexFlagColorValid, 0u);
    EXPECT_NE(dst.flags & Engine::AssetImport::kVertexFlagUv2Valid, 0u);
    EXPECT_NE(dst.flags & Engine::AssetImport::kVertexFlagUv3Valid, 0u);
    EXPECT_EQ(dst.flags & Engine::AssetImport::kVertexFlagSkinValid, 0u);

    const Engine::AssetImport::MeshUploadInputResult upload =
        Engine::AssetImport::BuildMeshUploadInput(read.mesh);
    EXPECT_TRUE(upload.ok) << upload.error;
    ASSERT_EQ(upload.input.vertices.size(), mesh.GetVertexCount());
    ASSERT_EQ(upload.input.spans.size(), 1u);
    EXPECT_EQ(upload.input.spans[0].indexCount,
              static_cast<uint32_t>(mesh.GetIndexCount()));
    EXPECT_FLOAT_EQ(upload.input.vertices[0].position.x, moved.x);
}

TEST(EditorMeshAssetWriteback, PreservesExistingMaterialAndImageMetadata) {
    ScopedTempFile file("preserve");
    Engine::AssetImport::MeshImportIR seed;
    seed.sourceFile = "art/cube.obj";
    for (int i = 0; i < 3; ++i) {
        Engine::AssetImport::ImportVertex v;
        v.position[0] = static_cast<float>(i);
        v.normal[2] = 1.0f;
        v.flags = Engine::AssetImport::kVertexFlagNormalValid |
                  Engine::AssetImport::kVertexFlagUvValid;
        seed.vertices.push_back(v);
    }
    seed.indices = {0, 1, 2};
    Engine::AssetImport::MeshPrimitiveIR prim;
    prim.firstIndex = 0;
    prim.indexCount = 3;
    prim.materialIndex = 1;
    prim.nodeName = "CubeNode";
    for (int i = 0; i < 16; ++i)
        prim.sourceTransform[i] = (i % 5 == 0) ? 2.0f : 0.0f;
    seed.primitives.push_back(prim);
    for (const char* name : {"skin", "metal"}) {
        Engine::AssetImport::MaterialIR mat;
        mat.name = name;
        seed.materials.push_back(mat);
    }
    Engine::AssetImport::TextureImageIR image;
    image.uri = "textures/albedo.png";
    image.mimeType = "image/png";
    seed.images.push_back(image);
    {
        const std::string seedJson =
            Engine::AssetImport::SerializeMeshAssetJson(seed);
        std::ofstream out(file.path, std::ios::binary | std::ios::trunc);
        out.write(seedJson.data(),
                  static_cast<std::streamsize>(seedJson.size()));
    }

    Engine::Mesh cube = Engine::Mesh::CreateCube(1.0f);
    std::string error;
    ASSERT_TRUE(Engine::WriteRuntimeMeshAssetFile(
        cube, file.path.string(), {}, &error)) << error;
    const auto read =
        Engine::AssetImport::ReadMeshAssetJson(ReadBytes(file.path));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.mesh.sourceFile, "art/cube.obj");
    ASSERT_EQ(read.mesh.materialNames.size(), 2u);
    EXPECT_EQ(read.mesh.materialNames[0], "skin");
    EXPECT_EQ(read.mesh.materialNames[1], "metal");
    ASSERT_EQ(read.mesh.images.size(), 1u);
    EXPECT_EQ(read.mesh.images[0].uri, "textures/albedo.png");
    EXPECT_EQ(read.mesh.images[0].mimeType, "image/png");
    ASSERT_EQ(read.mesh.primitives.size(), 1u);
    EXPECT_EQ(read.mesh.primitives[0].materialIndex, 1u);
    EXPECT_EQ(read.mesh.primitives[0].nodeName, "CubeNode");
    EXPECT_FLOAT_EQ(read.mesh.primitives[0].sourceTransform[0], 2.0f);
    EXPECT_EQ(read.mesh.primitives[0].indexCount, 36u);
    EXPECT_EQ(read.mesh.vertices.size(), 24u);
}

TEST(EditorMeshAssetWriteback, PreservesMultipleSpansAndPrimitiveMetadata) {
    ScopedTempFile file("multi_span");
    Engine::AssetImport::MeshImportIR seed;
    seed.sourceFile = "art/two_parts.gltf";
    for (int i = 0; i < 4; ++i) {
        Engine::AssetImport::ImportVertex v;
        v.position[0] = static_cast<float>(i);
        v.normal[2] = 1.0f;
        v.flags = Engine::AssetImport::kVertexFlagNormalValid |
                  Engine::AssetImport::kVertexFlagUvValid;
        seed.vertices.push_back(v);
    }
    seed.indices = {0, 1, 2, 1, 2, 3};
    for (int i = 0; i < 2; ++i) {
        Engine::AssetImport::MeshPrimitiveIR prim;
        prim.firstIndex = static_cast<uint32_t>(i * 3);
        prim.indexCount = 3;
        prim.materialIndex = static_cast<uint32_t>(i);
        prim.nodeName = i == 0 ? "PartA" : "PartB";
        for (int k = 0; k < 16; ++k)
            prim.sourceTransform[k] = (k % 5 == 0) ? 1.0f : 0.0f;
        prim.sourceTransform[12] = static_cast<float>(i + 1);
        seed.primitives.push_back(prim);
    }
    for (const char* name : {"red", "blue"}) {
        Engine::AssetImport::MaterialIR mat;
        mat.name = name;
        seed.materials.push_back(mat);
    }
    Engine::AssetImport::TextureImageIR image;
    image.uri = "textures/palette.png";
    image.mimeType = "image/png";
    seed.images.push_back(image);
    {
        const std::string seedJson =
            Engine::AssetImport::SerializeMeshAssetJson(seed);
        std::ofstream out(file.path, std::ios::binary | std::ios::trunc);
        out.write(seedJson.data(),
                  static_cast<std::streamsize>(seedJson.size()));
    }

    std::vector<Engine::Vertex3D> vertices(4);
    for (int i = 0; i < 4; ++i) {
        vertices[i].position = Engine::Vec3(static_cast<float>(i), 0.0f, 0.0f);
        vertices[i].normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    }
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});
    mesh.SetSpans({{0, 3, 0}, {3, 3, 1}});

    std::string error;
    ASSERT_TRUE(Engine::WriteRuntimeMeshAssetFile(
        mesh, file.path.string(), {}, &error)) << error;
    const auto read =
        Engine::AssetImport::ReadMeshAssetJson(ReadBytes(file.path));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.mesh.sourceFile, "art/two_parts.gltf");
    ASSERT_EQ(read.mesh.materialNames.size(), 2u);
    ASSERT_EQ(read.mesh.images.size(), 1u);
    EXPECT_EQ(read.mesh.images[0].uri, "textures/palette.png");
    ASSERT_EQ(read.mesh.primitives.size(), 2u);
    EXPECT_EQ(read.mesh.primitives[0].firstIndex, 0u);
    EXPECT_EQ(read.mesh.primitives[0].indexCount, 3u);
    EXPECT_EQ(read.mesh.primitives[0].materialIndex, 0u);
    EXPECT_EQ(read.mesh.primitives[0].nodeName, "PartA");
    EXPECT_FLOAT_EQ(read.mesh.primitives[0].sourceTransform[12], 1.0f);
    EXPECT_EQ(read.mesh.primitives[1].firstIndex, 3u);
    EXPECT_EQ(read.mesh.primitives[1].indexCount, 3u);
    EXPECT_EQ(read.mesh.primitives[1].materialIndex, 1u);
    EXPECT_EQ(read.mesh.primitives[1].nodeName, "PartB");
    EXPECT_FLOAT_EQ(read.mesh.primitives[1].sourceTransform[12], 2.0f);

    const auto upload = Engine::AssetImport::BuildMeshUploadInput(read.mesh);
    ASSERT_TRUE(upload.ok) << upload.error;
    ASSERT_EQ(upload.input.spans.size(), 2u);
    EXPECT_EQ(upload.input.spans[0].materialIndex, 0u);
    EXPECT_EQ(upload.input.spans[1].firstIndex, 3u);
    EXPECT_EQ(upload.input.spans[1].materialIndex, 1u);
}

TEST(EditorMeshAssetWriteback, SpanWritebackWithoutExistingAssetStaysMaterialLess) {
    ScopedTempFile file("span_no_meta");
    std::vector<Engine::Vertex3D> vertices(4);
    for (int i = 0; i < 4; ++i) {
        vertices[i].position = Engine::Vec3(static_cast<float>(i), 0.0f, 0.0f);
        vertices[i].normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    }
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});
    mesh.SetSpans({{0, 3, 1}, {3, 3, 0xFFFFFFFFu}});
    std::string error;
    ASSERT_TRUE(Engine::WriteRuntimeMeshAssetFile(
        mesh, file.path.string(), "fresh", &error)) << error;
    const auto read =
        Engine::AssetImport::ReadMeshAssetJson(ReadBytes(file.path));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_TRUE(read.mesh.materialNames.empty());
    ASSERT_EQ(read.mesh.primitives.size(), 2u);
    EXPECT_EQ(read.mesh.primitives[0].firstIndex, 0u);
    EXPECT_EQ(read.mesh.primitives[0].indexCount, 3u);
    EXPECT_EQ(read.mesh.primitives[0].materialIndex, 0xFFFFFFFFu);
    EXPECT_EQ(read.mesh.primitives[1].firstIndex, 3u);
    EXPECT_EQ(read.mesh.primitives[1].indexCount, 3u);
    EXPECT_EQ(read.mesh.primitives[1].materialIndex, 0xFFFFFFFFu);
    EXPECT_TRUE(read.mesh.primitives[0].nodeName.empty());
    EXPECT_FLOAT_EQ(read.mesh.primitives[1].sourceTransform[0], 1.0f);
    EXPECT_FLOAT_EQ(read.mesh.primitives[1].sourceTransform[5], 1.0f);
}

TEST(EditorMeshAssetWriteback, PreservesRuntimeSpanMetadataAfterTopologyEdit) {
    ScopedTempFile file("runtime_span_meta");
    Engine::AssetImport::MeshImportIR seed;
    seed.sourceFile = "art/source.gltf";
    for (int i = 0; i < 3; ++i) {
        Engine::AssetImport::ImportVertex v;
        v.position[0] = static_cast<float>(i);
        v.normal[2] = 1.0f;
        v.flags = Engine::AssetImport::kVertexFlagNormalValid |
                  Engine::AssetImport::kVertexFlagUvValid;
        seed.vertices.push_back(v);
    }
    seed.indices = {0, 1, 2};
    Engine::AssetImport::MeshPrimitiveIR oldPrim;
    oldPrim.indexCount = 3;
    oldPrim.materialIndex = 0;
    oldPrim.nodeName = "OldNode";
    for (int k = 0; k < 16; ++k)
        oldPrim.sourceTransform[k] = (k % 5 == 0) ? 1.0f : 0.0f;
    oldPrim.sourceTransform[12] = 9.0f;
    seed.primitives.push_back(oldPrim);
    for (const char* name : {"red", "blue"}) {
        Engine::AssetImport::MaterialIR mat;
        mat.name = name;
        seed.materials.push_back(mat);
    }
    {
        const std::string seedJson =
            Engine::AssetImport::SerializeMeshAssetJson(seed);
        std::ofstream out(file.path, std::ios::binary | std::ios::trunc);
        out.write(seedJson.data(),
                  static_cast<std::streamsize>(seedJson.size()));
    }

    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    vertices[3].position = Engine::Vec3(1.0f, 1.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2, 1, 2, 3});
    Engine::MeshSpan a;
    a.firstIndex = 0;
    a.indexCount = 3;
    a.materialIndex = 0;
    a.nodeName = "PartA";
    a.sourceTransform[12] = 5.0f;
    Engine::MeshSpan b;
    b.firstIndex = 3;
    b.indexCount = 3;
    b.materialIndex = 1;
    b.nodeName = "PartB";
    b.sourceTransform[12] = -3.0f;
    mesh.SetSpans({a, b});
    ASSERT_TRUE(Engine::ExtrudeMeshFaces(mesh, {0},
                                         Engine::Vec3(0.0f, 0.0f, 1.0f)));

    std::string error;
    ASSERT_TRUE(Engine::WriteRuntimeMeshAssetFile(
        mesh, file.path.string(), {}, &error)) << error;
    const auto read =
        Engine::AssetImport::ReadMeshAssetJson(ReadBytes(file.path));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.mesh.sourceFile, "art/source.gltf");
    ASSERT_EQ(read.mesh.materialNames.size(), 2u);
    ASSERT_EQ(read.mesh.primitives.size(), 3u);
    EXPECT_EQ(read.mesh.primitives[0].materialIndex, 0u);
    EXPECT_EQ(read.mesh.primitives[0].nodeName, "PartA");
    EXPECT_EQ(read.mesh.primitives[0].indexCount, 3u);
    EXPECT_FLOAT_EQ(read.mesh.primitives[0].sourceTransform[12], 5.0f);
    EXPECT_EQ(read.mesh.primitives[1].materialIndex, 1u);
    EXPECT_EQ(read.mesh.primitives[1].nodeName, "PartB");
    EXPECT_EQ(read.mesh.primitives[1].indexCount, 3u);
    EXPECT_FLOAT_EQ(read.mesh.primitives[1].sourceTransform[12], -3.0f);
    EXPECT_EQ(read.mesh.primitives[2].materialIndex, 0u);
    EXPECT_EQ(read.mesh.primitives[2].nodeName, "PartA");
    EXPECT_EQ(read.mesh.primitives[2].indexCount, 21u);
    EXPECT_FLOAT_EQ(read.mesh.primitives[2].sourceTransform[12], 5.0f);
}

TEST(EditorMeshAssetWriteback, RejectsInvalidRuntimeSpansAtomically) {
    ScopedTempFile file("invalid_spans");
    Engine::Mesh cube = Engine::Mesh::CreateCube(1.0f);
    const auto expectReject = [&](const std::vector<Engine::MeshSpan>& spans) {
        cube.SetSpans(spans);
        std::string error;
        EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
            cube, file.path.string(), "bad", &error));
        EXPECT_NE(error.find("span"), std::string::npos) << error;
        EXPECT_FALSE(std::filesystem::exists(file.path))
            << "a rejected span write must not create the target";
    };
    expectReject({{0, 0, 0}});
    expectReject({{0, 6, 0}, {3, 3, 0}});
    expectReject({{0, 36, 0}, {36, 3, 0}});
    expectReject({{0, 2, 0}});

    std::vector<Engine::MeshSpan> badMetadata(1);
    badMetadata[0].firstIndex = 0;
    badMetadata[0].indexCount = 36;
    badMetadata[0].sourceTransform[12] =
        std::numeric_limits<float>::quiet_NaN();
    expectReject(badMetadata);

    // Span cap uses ImportLimits::kMaxPrimitives.
    std::vector<Engine::Vertex3D> vertices(3);
    std::vector<uint32> indices;
    std::vector<Engine::MeshSpan> spans;
    for (uint32 i = 0; i < Engine::AssetImport::kMaxPrimitives + 1; ++i) {
        indices.push_back(0);
        indices.push_back(1);
        indices.push_back(2);
        spans.push_back({i * 3, 3, 0});
    }
    Engine::Mesh huge(vertices, indices);
    huge.SetSpans(spans);
    std::string error;
    EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
        huge, file.path.string(), "bad", &error));
    EXPECT_NE(error.find("span"), std::string::npos) << error;
}

TEST(EditorMeshAssetWriteback, PreservesSkinnedMorphAndAnimationData) {
    ScopedTempFile file("preserve_authoring");
    Engine::AssetImport::MeshImportIR seed;
    seed.sourceFile = "art/rigged.gltf";
    for (int i = 0; i < 3; ++i) {
        Engine::AssetImport::ImportVertex v;
        v.position[0] = static_cast<float>(i);
        v.normal[2] = 1.0f;
        v.flags = Engine::AssetImport::kVertexFlagNormalValid |
                  Engine::AssetImport::kVertexFlagUvValid |
                  Engine::AssetImport::kVertexFlagSkinValid;
        v.boneIndices[0] = static_cast<uint32_t>(i % 2);
        v.boneWeights[0] = 1.0f;
        seed.vertices.push_back(v);
    }
    seed.indices = {0, 1, 2};
    Engine::AssetImport::MeshPrimitiveIR prim;
    prim.indexCount = 3;
    prim.materialIndex = 0;
    prim.nodeName = "RigRoot";
    seed.primitives.push_back(prim);
    Engine::AssetImport::MaterialIR mat;
    mat.name = "Skin";
    seed.materials.push_back(mat);
    Engine::AssetImport::BoneIR hips;
    hips.name = "Hips";
    hips.parent = -1;
    hips.bindWorld[13] = 1.5f;
    Engine::AssetImport::BoneIR spine;
    spine.name = "Spine";
    spine.parent = 0;
    spine.inverseBind[13] = -2.0f;
    seed.bones = {hips, spine};
    Engine::AssetImport::MorphTargetIR morph;
    morph.positionDeltas = {{0.0f, 1.0f, 0.0f},
                            {0.0f, 2.0f, 0.0f},
                            {0.0f, 3.0f, 0.0f}};
    seed.morphTargets.push_back(morph);
    seed.morphDefaultWeights = {0.35f};
    Engine::AssetImport::AnimationClipIR clip;
    clip.name = "Lift";
    clip.duration = 1.25f;
    Engine::AssetImport::AnimationTrackIR track;
    track.bone = 1;
    track.property = "position";
    track.interpolation = 1;
    track.keys.push_back({0.0f, {0.0f, 0.0f, 0.0f}});
    track.keys.push_back({1.25f, {0.0f, 4.0f, 0.0f}});
    clip.tracks.push_back(track);
    seed.animations.push_back(clip);
    {
        const std::string seedJson =
            Engine::AssetImport::SerializeMeshAssetJson(seed);
        std::ofstream out(file.path, std::ios::binary | std::ios::trunc);
        out.write(seedJson.data(),
                  static_cast<std::streamsize>(seedJson.size()));
    }

    std::vector<Engine::Vertex3D> vertices(3);
    vertices[0].position = Engine::Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Engine::Vec3(1.0f, 0.0f, 0.0f);
    vertices[2].position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    for (auto& v : vertices) v.normal = Engine::Vec3(0.0f, 0.0f, 1.0f);
    Engine::Mesh mesh(vertices, {0, 1, 2});
    std::string error;
    ASSERT_TRUE(Engine::WriteRuntimeMeshAssetFile(
        mesh, file.path.string(), {}, &error)) << error;

    const auto read =
        Engine::AssetImport::ReadMeshAssetJson(ReadBytes(file.path));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.mesh.formatVersion, 2u);
    ASSERT_EQ(read.mesh.vertices.size(), 3u);
    ASSERT_EQ(read.mesh.bones.size(), 2u);
    EXPECT_EQ(read.mesh.bones[0].name, "Hips");
    EXPECT_FLOAT_EQ(read.mesh.bones[0].bindWorld[13], 1.5f);
    EXPECT_EQ(read.mesh.bones[1].parent, 0);
    EXPECT_FLOAT_EQ(read.mesh.bones[1].inverseBind[13], -2.0f);
    ASSERT_EQ(read.mesh.animations.size(), 1u);
    ASSERT_EQ(read.mesh.animations[0].name, "Lift");
    EXPECT_FLOAT_EQ(read.mesh.animations[0].duration, 1.25f);
    ASSERT_EQ(read.mesh.animations[0].tracks.size(), 1u);
    EXPECT_EQ(read.mesh.animations[0].tracks[0].bone, 1);
    ASSERT_EQ(read.mesh.animations[0].tracks[0].keys.size(), 2u);
    EXPECT_FLOAT_EQ(read.mesh.animations[0].tracks[0].keys[1].value[1], 4.0f);
    ASSERT_EQ(read.mesh.morphTargets.size(), 1u);
    ASSERT_EQ(read.mesh.morphTargets[0].deltas.size(), 3u);
    EXPECT_FLOAT_EQ(read.mesh.morphTargets[0].deltas[2][1], 3.0f);
    ASSERT_EQ(read.mesh.morphDefaultWeights.size(), 1u);
    EXPECT_FLOAT_EQ(read.mesh.morphDefaultWeights[0], 0.35f);
    for (int i = 0; i < 3; ++i) {
        EXPECT_NE(read.mesh.vertices[i].flags &
                      Engine::AssetImport::kVertexFlagSkinValid,
                  0u);
        EXPECT_EQ(read.mesh.vertices[i].boneIndices[0],
                  static_cast<uint32_t>(i % 2));
        EXPECT_FLOAT_EQ(read.mesh.vertices[i].boneWeights[0], 1.0f);
    }
    EXPECT_FLOAT_EQ(read.mesh.vertices[2].position[1], 2.0f)
        << "runtime geometry edits are written while authoring data survives";
}

TEST(EditorMeshAssetWriteback, RejectsInvalidExistingAndSkinnedAssets) {
    ScopedTempFile invalid("invalid_existing");
    {
        std::ofstream out(invalid.path, std::ios::binary | std::ios::trunc);
        out << "not a mesh";
    }
    Engine::Mesh cube = Engine::Mesh::CreateCube(1.0f);
    std::string error;
    EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
        cube, invalid.path.string(), {}, &error));
    EXPECT_FALSE(error.empty());
    std::ifstream in(invalid.path, std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
    EXPECT_EQ(content, "not a mesh");

    ScopedTempFile skinned("skinned_existing");
    Engine::AssetImport::MeshImportIR seed;
    seed.sourceFile = "art/rig.obj";
    Engine::AssetImport::ImportVertex v;
    v.position[0] = 0.0f;
    v.normal[2] = 1.0f;
    v.flags = Engine::AssetImport::kVertexFlagSkinValid;
    v.boneWeights[0] = 1.0f;
    seed.vertices.push_back(v);
    seed.indices = {0, 0, 0};
    Engine::AssetImport::MeshPrimitiveIR prim;
    prim.indexCount = 3;
    seed.primitives.push_back(prim);
    {
        const std::string seedJson =
            Engine::AssetImport::SerializeMeshAssetJson(seed);
        std::ofstream out(skinned.path, std::ios::binary | std::ios::trunc);
        out.write(seedJson.data(),
                  static_cast<std::streamsize>(seedJson.size()));
    }
    error.clear();
    EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
        cube, skinned.path.string(), {}, &error));
    EXPECT_NE(error.find("skinning"), std::string::npos);
    const auto preserved =
        Engine::AssetImport::ReadMeshAssetJson(ReadBytes(skinned.path));
    ASSERT_TRUE(preserved.ok) << preserved.error;
    EXPECT_EQ(preserved.mesh.sourceFile, "art/rig.obj");
}

TEST(EditorMeshAssetWriteback, RejectsInvalidGeometryAndLeavesTargetUntouched) {
    ScopedTempFile file("invalid");
    {
        std::ofstream out(file.path, std::ios::binary | std::ios::trunc);
        out << "original";
    }

    std::string error;
    Engine::Mesh badIndices = Engine::Mesh::CreateCube(1.0f);
    badIndices.SetIndices({0, 1, 999});
    EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
        badIndices, file.path.string(), "bad", &error));
    EXPECT_FALSE(error.empty());

    Engine::Mesh empty;
    error.clear();
    EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
        empty, file.path.string(), "empty", &error));
    EXPECT_FALSE(error.empty());

    Engine::Mesh nonFinite = Engine::Mesh::CreateCube(1.0f);
    nonFinite.SetVertices([&]() {
        auto vertices = nonFinite.GetVertices();
        vertices[0].position.x = std::numeric_limits<float>::quiet_NaN();
        return vertices;
    }());
    error.clear();
    EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
        nonFinite, file.path.string(), "nan", &error));
    EXPECT_FALSE(error.empty());

    // Failure must leave the prior target contents untouched.
    std::ifstream in(file.path, std::ios::binary);
    const std::string content((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
    EXPECT_EQ(content, "original");

    Engine::Mesh cube = Engine::Mesh::CreateCube(1.0f);
    const std::filesystem::path missingDir =
        std::filesystem::temp_directory_path() /
        "nova_missing_mesh_dir_9344" / "out.mesh";
    error.clear();
    EXPECT_FALSE(Engine::WriteRuntimeMeshAssetFile(
        cube, missingDir.string(), "cube", &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(std::filesystem::exists(missingDir));
}
