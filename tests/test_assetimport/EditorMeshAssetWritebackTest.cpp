#include "Engine/Editor/EditorMeshAsset.h"
#include "Engine/Editor/EditorMeshEdit.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "AssetImport/MeshAssetReader.h"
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
