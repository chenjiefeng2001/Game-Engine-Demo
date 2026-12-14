#include "TestSupport.h"

#include "AssetImport/MeshAssetReader.h"
#include "AssetImport/MeshAssetWriter.h"

#include <gtest/gtest.h>

namespace {

using namespace AssetImportTest;
using namespace Engine::AssetImport;

static BuiltDoc MakeDefaultTriangle(bool embedded) {
    TriangleData d;
    return MakeTriangleGltf(d, embedded);
}

TEST(GltfParserTest, MinimalExternalGltfTriangleParses) {
    BuiltDoc built = MakeDefaultTriangle(/*embedded*/ false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());

    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " @ " + dg.location + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_EQ(result.mesh.vertices.size(), 3u);
    ASSERT_EQ(result.mesh.indices.size(), 3u);
    EXPECT_EQ(result.mesh.indices[0], 0u);
    EXPECT_EQ(result.mesh.indices[1], 1u);
    EXPECT_EQ(result.mesh.indices[2], 2u);
    ASSERT_EQ(result.mesh.primitives.size(), 1u);
    EXPECT_EQ(result.mesh.primitives[0].firstIndex, 0u);
    EXPECT_EQ(result.mesh.primitives[0].indexCount, 3u);
    EXPECT_EQ(result.mesh.primitives[0].materialIndex, 0u);
    EXPECT_EQ(result.mesh.primitives[0].nodeName, std::string("nodes[0]"));

    EXPECT_NEAR(result.mesh.vertices[0].position[0], -0.5f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[1].position[0], 0.5f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[2].position[1], 0.5f, 1e-6f);
}

TEST(GltfParserTest, UvFlipSingleConversionPoint) {
    BuiltDoc built = MakeDefaultTriangle(false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    // source (0,0) -> (0,1); (1,0) -> (1,1); (0.5,1) -> (0.5,0)
    EXPECT_NEAR(result.mesh.vertices[0].uv0[1], 1.0f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[1].uv0[1], 1.0f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[2].uv0[1], 0.0f, 1e-6f);
    for (const auto& v : result.mesh.vertices)
        EXPECT_TRUE(v.flags & kVertexFlagUvValid);
}

TEST(GltfParserTest, NormalsPreservedUnderIdentity) {
    BuiltDoc built = MakeDefaultTriangle(false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    for (const auto& v : result.mesh.vertices) {
        EXPECT_TRUE(v.flags & kVertexFlagNormalValid);
        EXPECT_NEAR(v.normal[2], 1.0f, 1e-6f);
    }
}

TEST(GltfParserTest, NodeTransformBakeParentTranslationChildScale) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["nodes"] = Json::array(
        {Json::object({{"translation", Json::array({1.0, 0.0, 0.0})},
                       {"children", Json::array({1})}}),
         Json::object({{"scale", Json::array({2.0, 1.0, 1.0})}, {"mesh", 0}})});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());

    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    // vertex (0.5,0,0) -> child scale (1,0,0) -> parent translate (2,0,0)
    EXPECT_NEAR(result.mesh.vertices[1].position[0], 2.0f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[1].position[1], -0.5f, 1e-6f);
}

TEST(GltfParserTest, NodeRotationQuaternionBakes) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    const double s = std::sqrt(0.5);
    ((*built.doc["nodes"].begin()))["rotation"] =
        Json::array({0.0, 0.0, s, s}); // 90 deg around +Z
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    // (0.5,-0.5,0) rotated 90deg ccw -> (0.5,0.5,0)
    EXPECT_NEAR(result.mesh.vertices[1].position[0], 0.5f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[1].position[1], 0.5f, 1e-6f);
}

TEST(GltfParserTest, NodeRotationAlsoBakesTangents) {
    TriangleData d;
    d.hasTangents = true; // tangent (1,0,0,1) per vertex
    BuiltDoc built = MakeTriangleGltf(d, false);
    const double s = std::sqrt(0.5);
    ((*built.doc["nodes"].begin()))["rotation"] =
        Json::array({0.0, 0.0, s, s}); // 90 deg around +Z
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    // Tangent (1,0,0) rotated 90deg ccw -> (0,1,0), like positions.
    for (const auto& v : result.mesh.vertices) {
        EXPECT_TRUE(v.flags & kVertexFlagTangentValid);
        EXPECT_NEAR(v.tangent[0], 0.0f, 1e-6f);
        EXPECT_NEAR(v.tangent[1], 1.0f, 1e-6f);
        EXPECT_NEAR(v.tangent[2], 0.0f, 1e-6f);
        EXPECT_EQ(v.flags & kVertexFlagTangentNegHanded, 0u);
    }
}

TEST(GltfParserTest, MirrorScaleFlipsTangentHandedness) {
    const auto build = [&](float w) {
        TriangleData d;
        d.hasTangents = true;
        d.tangents[3] = w;
        d.tangents[7] = w;
        d.tangents[11] = w;
        BuiltDoc built = MakeTriangleGltf(d, false);
        ((*built.doc["nodes"].begin()))["scale"] =
            Json::array({-1.0, 1.0, 1.0}); // mirrored node
        built.json = built.doc.dump();
        ScopedTempDir dir;
        dir.Write("tri.bin", built.bin.data(), built.bin.size());
        const ImportResult result =
            GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
        EXPECT_TRUE(result.ok);
        return result;
    };
    // w=+1 under a mirror: effective handedness flips positive.
    const ImportResult mirrored = build(1.0f);
    ASSERT_EQ(mirrored.mesh.vertices.size(), 3u);
    EXPECT_NEAR(mirrored.mesh.vertices[0].tangent[0], -1.0f, 1e-6f);
    EXPECT_TRUE(mirrored.mesh.vertices[0].flags &
                kVertexFlagTangentNegHanded);
    // w=-1 under a mirror: the two flips cancel.
    const ImportResult cancelled = build(-1.0f);
    ASSERT_EQ(cancelled.mesh.vertices.size(), 3u);
    EXPECT_EQ(cancelled.mesh.vertices[0].flags &
                  kVertexFlagTangentNegHanded,
              0u);
}

TEST(GltfParserTest, MultiPrimitiveMaterialSlotsPreserveOrder) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    Json& mesh = built.doc["meshes"][0];
    Json prim2 = Json::object();
    prim2["attributes"] = mesh["primitives"][0]["attributes"];
    prim2["indices"] = mesh["primitives"][0]["indices"];
    prim2["material"] = 1;
    prim2["mode"] = 4;
    mesh["primitives"].push_back(prim2);
    built.doc["materials"].push_back(Json::object({{"name", "Mat1"}}));
    built.json = built.doc.dump();
    ScopedTempDir dir;
    // Primitive 2 reuses same buffer range; indices reference same 3 verts.
    dir.Write("tri.bin", built.bin.data(), built.bin.size());

    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.primitives.size(), 2u);
    EXPECT_EQ(result.mesh.primitives[0].materialIndex, 0u);
    EXPECT_EQ(result.mesh.primitives[1].materialIndex, 1u);
    EXPECT_EQ(result.mesh.primitives[1].firstIndex, 3u);
    EXPECT_EQ(result.mesh.primitives[1].indexCount, 3u);
    EXPECT_EQ(result.mesh.materials.size(), 2u);
    EXPECT_EQ(result.mesh.materials[1].name, std::string("Mat1"));
}

TEST(GltfParserTest, NonIndexedPrimitiveGeneratesSequentialIndices) {
    TriangleData d;
    d.hasIndices = false;
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.mesh.indices.size(), 3u);
    EXPECT_EQ(result.mesh.primitives[0].indexCount, 3u);
    EXPECT_EQ(result.mesh.indices[2], 2u);
}

TEST(GltfParserTest, TriangleStripExpandsWithAlternatingWinding) {
    TriangleData d;
    d.mode = 5; // TRIANGLE_STRIP
    d.positionCount = 4;
    d.normalCount = 4;
    d.uvCount = 4;
    d.indexCount = 4;
    const float pos[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    const float nrm[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    for (int i = 0; i < 12; ++i) {
        d.positions[i] = pos[i];
        d.normals[i] = nrm[i];
    }
    for (int i = 0; i < 8; ++i) d.uvs[i] = uv[i];
    d.indices[0] = 0;
    d.indices[1] = 1;
    d.indices[2] = 2;
    d.indices[3] = 3;
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    // Strip (0,1,2,3): even tri (0,1,2), odd tri swaps first two
    // -> (2,1,3), preserving winding.
    EXPECT_EQ(result.mesh.indices,
              (std::vector<uint32_t>{0, 1, 2, 2, 1, 3}));
    EXPECT_EQ(result.mesh.primitives[0].indexCount, 6u);
}

TEST(GltfParserTest, TriangleFanExpandsAroundFirstVertex) {
    TriangleData d;
    d.mode = 6; // TRIANGLE_FAN
    d.positionCount = 4;
    d.normalCount = 4;
    d.uvCount = 4;
    d.indexCount = 4;
    const float pos[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, -1, 0, 0};
    const float nrm[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv[8] = {0.5f, 0.5f, 1, 0.5f, 0.5f, 1, 0, 0.5f};
    for (int i = 0; i < 12; ++i) {
        d.positions[i] = pos[i];
        d.normals[i] = nrm[i];
    }
    for (int i = 0; i < 8; ++i) d.uvs[i] = uv[i];
    d.indices[0] = 0;
    d.indices[1] = 1;
    d.indices[2] = 2;
    d.indices[3] = 3;
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.mesh.indices,
              (std::vector<uint32_t>{0, 1, 2, 0, 2, 3}));
    EXPECT_EQ(result.mesh.primitives[0].indexCount, 6u);
}

TEST(GltfParserTest, NonIndexedStripExpandsSequentially) {
    TriangleData d;
    d.mode = 5;
    d.hasIndices = false;
    d.positionCount = 4;
    d.normalCount = 4;
    d.uvCount = 4;
    const float pos[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    const float nrm[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const float uv[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    for (int i = 0; i < 12; ++i) {
        d.positions[i] = pos[i];
        d.normals[i] = nrm[i];
    }
    for (int i = 0; i < 8; ++i) d.uvs[i] = uv[i];
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_EQ(result.mesh.indices,
              (std::vector<uint32_t>{0, 1, 2, 2, 1, 3}));
}

TEST(GltfParserTest, MissingNormalAttributeGeneratesSmoothNormals) {
    TriangleData d;
    d.hasNormals = false;
    d.positionCount = 4;
    d.uvCount = 4;
    d.indexCount = 6;
    const float pos[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
    const float uv[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    for (int i = 0; i < 12; ++i) d.positions[i] = pos[i];
    for (int i = 0; i < 8; ++i) d.uvs[i] = uv[i];
    const uint16_t idx[6] = {0, 1, 2, 1, 0, 3};
    for (int i = 0; i < 6; ++i) d.indices[i] = idx[i];
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.vertices.size(), 4u);
    // Face normals +Z and +Y; shared-edge vertices average them.
    for (const auto& v : result.mesh.vertices)
        EXPECT_TRUE(v.flags & kVertexFlagNormalValid);
    EXPECT_NEAR(result.mesh.vertices[0].normal[0], 0.0f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[0].normal[1], 0.70710678f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[0].normal[2], 0.70710678f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[2].normal[2], 1.0f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[3].normal[1], 1.0f, 1e-6f);
}

TEST(GltfParserTest, MissingNormalOnStripUsesConvertedIndices) {
    TriangleData d;
    d.mode = 5; // TRIANGLE_STRIP
    d.hasNormals = false;
    d.positionCount = 4;
    d.uvCount = 4;
    d.indexCount = 4;
    const float pos[12] = {0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    const float uv[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    for (int i = 0; i < 12; ++i) d.positions[i] = pos[i];
    for (int i = 0; i < 8; ++i) d.uvs[i] = uv[i];
    d.indices[0] = 0;
    d.indices[1] = 1;
    d.indices[2] = 2;
    d.indices[3] = 3;
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    for (const auto& v : result.mesh.vertices) {
        EXPECT_TRUE(v.flags & kVertexFlagNormalValid);
        EXPECT_NEAR(v.normal[2], 1.0f, 1e-6f);
    }
}

TEST(GltfParserTest, MissingNormalDegenerateOnlyFallsBackToPlusZ) {
    TriangleData d;
    d.hasNormals = false;
    d.positionCount = 3;
    d.uvCount = 3;
    d.indexCount = 3;
    const float pos[9] = {0, 0, 0, 1, 0, 0, 2, 0, 0};
    const float uv[6] = {0, 0, 1, 0, 0.5f, 1};
    for (int i = 0; i < 9; ++i) d.positions[i] = pos[i];
    for (int i = 0; i < 6; ++i) d.uvs[i] = uv[i];
    d.indices[0] = 0;
    d.indices[1] = 1;
    d.indices[2] = 2;
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    for (const auto& v : result.mesh.vertices) {
        EXPECT_TRUE(v.flags & kVertexFlagNormalValid);
        EXPECT_NEAR(v.normal[2], 1.0f, 1e-6f);
    }
}

TEST(GltfParserTest, StripWithTooFewVerticesFailsClosed) {
    TriangleData d;
    d.mode = 5;
    d.positionCount = 2;
    d.normalCount = 2;
    d.uvCount = 2;
    d.indexCount = 2;
    d.indices[0] = 0;
    d.indices[1] = 1;
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    EXPECT_FALSE(result.ok);
    EXPECT_TRUE(HasDiag(result, kCodeValueInvalid));
}

TEST(GltfParserTest, GlbEmbeddedTriangleAndBufferViewImage) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    // image bufferView: [binLen..binLen+16) zeros at the tail
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["materials"][0]["pbrMetallicRoughness"] =
        Json::object({{"baseColorTexture", Json::object({{"index", 0}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);

    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_EQ(result.mesh.materials.size(), 1u);
    EXPECT_TRUE(result.mesh.materials[0].baseColor.present);
    EXPECT_EQ(result.mesh.materials[0].baseColor.imageIndex, 0u);
    ASSERT_EQ(result.mesh.images.size(), 1u);
    EXPECT_EQ(result.mesh.images[0].mimeType, std::string("image/png"));
    EXPECT_EQ(result.mesh.images[0].uri, std::string(""));
}

TEST(GltfParserTest, KhrTextureTransformParsesIntoReference) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["extensionsUsed"] =
        Json::array({"KHR_texture_transform"});
    built.doc["materials"][0]["pbrMetallicRoughness"] = Json::object(
        {{"baseColorTexture",
          Json::object({
              {"index", 0},
              {"texCoord", 0},
              {"extensions",
               Json::object({{"KHR_texture_transform",
                              Json::object({
                                  {"offset", Json::array({0.25, 0.5})},
                                  {"rotation", 1.5708},
                                  {"scale", Json::array({2.0, 3.0})},
                                  {"center", Json::array({0.5, 0.5})}})}})}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);

    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok);
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& ref = result.mesh.materials[0].baseColor;
    ASSERT_TRUE(ref.present);
    ASSERT_TRUE(ref.hasUvTransform);
    EXPECT_FLOAT_EQ(ref.uvOffset[0], 0.25f);
    EXPECT_FLOAT_EQ(ref.uvOffset[1], 0.5f);
    EXPECT_FLOAT_EQ(ref.uvScale[0], 2.0f);
    EXPECT_FLOAT_EQ(ref.uvScale[1], 3.0f);
    EXPECT_NEAR(ref.uvRotation, 1.5708f, 1e-5f);
    EXPECT_FLOAT_EQ(ref.uvCenter[0], 0.5f);
}

TEST(GltfParserTest, TexCoordBeyond2DropsWithWarningInsteadOfRejecting) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["materials"][0]["pbrMetallicRoughness"] = Json::object(
        {{"baseColorTexture",
          Json::object({{"index", 0}, {"texCoord", 3}})}});
    // A third UV attribute set rides along on the primitive (supported).
    auto& attrs = built.doc["meshes"][0]["primitives"][0]["attributes"];
    attrs["TEXCOORD_2"] = attrs["TEXCOORD_0"];
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);

    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_TRUE(HasDiag(result, kCodeTexCoordSetUnsupported));
    EXPECT_EQ(result.mesh.vertices.size(), 3u);
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    EXPECT_FALSE(result.mesh.materials[0].baseColor.present)
        << "texture referencing UV set 3 must drop, not clamp or reject";
    // TEXCOORD_2 itself parses (same accessor as _0): V-flipped copy.
    EXPECT_TRUE(result.mesh.vertices[0].flags & kVertexFlagUv3Valid);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].uv2[0], 0.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].uv2[1], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].uv2[0], 0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].uv2[1], 0.0f);
}

TEST(GltfParserTest, TexCoord2RefAndAttributeAccepted) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["materials"][0]["pbrMetallicRoughness"] = Json::object(
        {{"baseColorTexture",
          Json::object({{"index", 0}, {"texCoord", 2}})}});
    auto& attrs = built.doc["meshes"][0]["primitives"][0]["attributes"];
    attrs["TEXCOORD_2"] = attrs["TEXCOORD_0"];
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);

    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok);
    EXPECT_FALSE(HasDiag(result, kCodeTexCoordSetUnsupported));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& ref = result.mesh.materials[0].baseColor;
    ASSERT_TRUE(ref.present);
    EXPECT_EQ(ref.texCoord, 2u);
    EXPECT_TRUE(result.mesh.vertices[1].flags & kVertexFlagUv3Valid);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].uv2[0], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].uv2[1], 1.0f);
}

TEST(GltfParserTest, KhrMaterialsUnlitParsesAndIsAcceptedAsRequired) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["extensionsUsed"] =
        Json::array({"KHR_materials_unlit"});
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_unlit"});
    built.doc["materials"][0] = Json::object(
        {{"name", "unlit-mat"},
         {"extensions",
          Json::object({{"KHR_materials_unlit", Json::object()}})}});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    EXPECT_TRUE(result.mesh.materials[0].unlit);
}

TEST(GltfParserTest, KhrMaterialsSpecularFactorAndColorParse) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_specular"});
    built.doc["materials"][0] = Json::object(
        {{"name", "spec-mat"},
         {"extensions",
          Json::object({{"KHR_materials_specular",
                         Json::object({{"specularFactor", 0.25},
                                       {"specularColorFactor",
                                        Json::array({1.0, 0.5, 0.25})}})}})}});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    EXPECT_FLOAT_EQ(result.mesh.materials[0].specularFactor, 0.25f);
    EXPECT_FLOAT_EQ(result.mesh.materials[0].specularColorFactor[0], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.materials[0].specularColorFactor[1], 0.5f);
    EXPECT_FLOAT_EQ(result.mesh.materials[0].specularColorFactor[2], 0.25f);
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
}

TEST(GltfParserTest, KhrMaterialsSpecularTexturesParse) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["extensionsUsed"] =
        Json::array({"KHR_materials_specular"});
    built.doc["materials"][0]["extensions"] = Json::object(
        {{"KHR_materials_specular",
          Json::object({
              {"specularTexture",
               Json::object({{"index", 0}, {"texCoord", 1}})},
              {"specularColorTexture", Json::object({{"index", 0}})}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);
    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& mat = result.mesh.materials[0];
    EXPECT_TRUE(mat.specularTexture.present);
    EXPECT_EQ(mat.specularTexture.texCoord, 1u);
    EXPECT_TRUE(mat.specularColorTexture.present);
    EXPECT_EQ(mat.specularColorTexture.texCoord, 0u);
}

TEST(GltfParserTest, KhrMaterialsEmissiveStrengthParses) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_emissive_strength"});
    built.doc["materials"][0] = Json::object(
        {{"name", "emissive-mat"},
         {"emissiveFactor", Json::array({1.0, 0.5, 0.25})},
         {"extensions",
          Json::object({{"KHR_materials_emissive_strength",
                         Json::object({{"emissiveStrength", 2.5}})}})}});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    EXPECT_FLOAT_EQ(result.mesh.materials[0].emissiveStrength, 2.5f);
    EXPECT_FLOAT_EQ(result.mesh.materials[0].emissiveFactor[1], 0.5f);
}

TEST(GltfParserTest, KhrMaterialsIorParses) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_ior"});
    built.doc["materials"][0] = Json::object(
        {{"name", "ior-mat"}, {"ior", 1.33}});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    EXPECT_FLOAT_EQ(result.mesh.materials[0].ior, 1.33f);
}

TEST(GltfParserTest, KhrMaterialsClearcoatParses) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_clearcoat"});
    built.doc["materials"][0]["extensions"] = Json::object(
        {{"KHR_materials_clearcoat",
          Json::object({
              {"clearcoatFactor", 0.75},
              {"clearcoatRoughnessFactor", 0.4},
              {"clearcoatNormalScale", 1.5},
              {"clearcoatTexture", Json::object({{"index", 0}})},
              {"clearcoatRoughnessTexture",
               Json::object({{"index", 0}, {"texCoord", 1}})},
              {"clearcoatNormalTexture", Json::object({{"index", 0}})}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);
    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& mat = result.mesh.materials[0];
    EXPECT_FLOAT_EQ(mat.clearcoatFactor, 0.75f);
    EXPECT_FLOAT_EQ(mat.clearcoatRoughnessFactor, 0.4f);
    EXPECT_FLOAT_EQ(mat.clearcoatNormalScale, 1.5f);
    EXPECT_TRUE(mat.clearcoatTexture.present);
    EXPECT_TRUE(mat.clearcoatRoughnessTexture.present);
    EXPECT_EQ(mat.clearcoatRoughnessTexture.texCoord, 1u);
    EXPECT_TRUE(mat.clearcoatNormalTexture.present);
}

TEST(GltfParserTest, KhrMaterialsSpecGlossScalarConversion) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_pbrSpecGloss"});
    built.doc["materials"][0] = Json::object(
        {{"name", "specgloss-mat"},
         {"extensions",
          Json::object({{"KHR_materials_pbrSpecGloss",
                         Json::object({
                             {"diffuseFactor",
                              Json::array({0.8, 0.6, 0.4, 1.0})},
                             {"specularFactor",
                              Json::array({0.9, 0.7, 0.5})},
                             {"glossinessFactor", 0.25},
                             {"diffuseTexture",
                              Json::object({{"index", 0}})}})}})}});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& mat = result.mesh.materials[0];
    EXPECT_FLOAT_EQ(mat.baseColorFactor[0], 0.8f);
    EXPECT_FLOAT_EQ(mat.baseColorFactor[3], 1.0f);
    EXPECT_FLOAT_EQ(mat.specularColorFactor[0], 0.9f);
    EXPECT_FLOAT_EQ(mat.specularColorFactor[2], 0.5f);
    EXPECT_FLOAT_EQ(mat.roughnessFactor, 0.75f)
        << "roughness = 1 - glossiness";
    EXPECT_FLOAT_EQ(mat.metallicFactor, 0.0f);
    EXPECT_TRUE(HasDiag(result, kCodeExtensionIgnored))
        << "spec-gloss textures warn (scalar conversion only)";
}

TEST(GltfParserTest, DoubleSidedParsesWithDefaultFalse) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["materials"][0] = Json::object(
        {{"name", "ds-mat"}, {"doubleSided", true}});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    EXPECT_TRUE(result.mesh.materials[0].doubleSided);

    BuiltDoc built2 = MakeTriangleGltf(d, false);
    built2.json = built2.doc.dump();
    ScopedTempDir dir2;
    dir2.Write("tri.bin", built2.bin.data(), built2.bin.size());
    const ImportResult result2 =
        GltfParser::ParseGltfJson(ToBytes(built2.json), dir2.Path());
    ASSERT_TRUE(result2.ok);
    ASSERT_EQ(result2.mesh.materials.size(), 1u);
    EXPECT_FALSE(result2.mesh.materials[0].doubleSided);
}

TEST(GltfParserTest, KhrMaterialsSheenParses) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_sheen"});
    built.doc["materials"][0]["extensions"] = Json::object(
        {{"KHR_materials_sheen",
          Json::object({
              {"sheenColorFactor", Json::array({0.9, 0.8, 0.7})},
              {"sheenRoughnessFactor", 0.6},
              {"sheenColorTexture", Json::object({{"index", 0}})},
              {"sheenRoughnessTexture",
               Json::object({{"index", 0}, {"texCoord", 1}})}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);
    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& mat = result.mesh.materials[0];
    EXPECT_FLOAT_EQ(mat.sheenColorFactor[0], 0.9f);
    EXPECT_FLOAT_EQ(mat.sheenColorFactor[2], 0.7f);
    EXPECT_FLOAT_EQ(mat.sheenRoughnessFactor, 0.6f);
    EXPECT_TRUE(mat.sheenColorTexture.present);
    EXPECT_TRUE(mat.sheenRoughnessTexture.present);
    EXPECT_EQ(mat.sheenRoughnessTexture.texCoord, 1u);
}

TEST(GltfParserTest, KhrMaterialsAnisotropyParses) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_anisotropy"});
    built.doc["materials"][0]["extensions"] = Json::object(
        {{"KHR_materials_anisotropy",
          Json::object({
              {"anisotropyStrength", 0.6},
              {"anisotropyRotation", 1.57},
              {"anisotropyTexture",
               Json::object({{"index", 0}, {"texCoord", 1}})}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);
    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& mat = result.mesh.materials[0];
    EXPECT_FLOAT_EQ(mat.anisotropyStrength, 0.6f);
    EXPECT_FLOAT_EQ(mat.anisotropyRotation, 1.57f);
    EXPECT_TRUE(mat.anisotropyTexture.present);
    EXPECT_EQ(mat.anisotropyTexture.texCoord, 1u);
}

TEST(GltfParserTest, KhrMaterialsIridescenceParses) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_iridescence"});
    built.doc["materials"][0]["extensions"] = Json::object(
        {{"KHR_materials_iridescence",
          Json::object({
              {"iridescenceFactor", 0.8},
              {"iridescenceIor", 1.6},
              {"iridescenceThicknessMinimum", 200.0},
              {"iridescenceThicknessMaximum", 800.0},
              {"iridescenceTexture", Json::object({{"index", 0}})},
              {"iridescenceThicknessTexture",
               Json::object({{"index", 0}, {"texCoord", 1}})}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);
    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& mat = result.mesh.materials[0];
    EXPECT_FLOAT_EQ(mat.iridescenceFactor, 0.8f);
    EXPECT_FLOAT_EQ(mat.iridescenceIor, 1.6f);
    EXPECT_FLOAT_EQ(mat.iridescenceThicknessMinimum, 200.0f);
    EXPECT_FLOAT_EQ(mat.iridescenceThicknessMaximum, 800.0f);
    EXPECT_TRUE(mat.iridescenceTexture.present);
    EXPECT_TRUE(mat.iridescenceThicknessTexture.present);
    EXPECT_EQ(mat.iridescenceThicknessTexture.texCoord, 1u);
}

TEST(GltfParserTest, KhrMaterialsTransmissionAndVolumeParse) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, /*embedded*/ true);
    built.doc["images"] = Json::array({Json::object(
        {{"bufferView", built.doc["bufferViews"].size()},
         {"mimeType", "image/png"}})});
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0},
         {"byteOffset", static_cast<uint32_t>(built.bin.size())},
         {"byteLength", 16}}));
    built.doc["textures"] =
        Json::array({Json::object({{"source", 0}})});
    built.doc["extensionsRequired"] =
        Json::array({"KHR_materials_transmission"});
    built.doc["extensionsUsed"] =
        Json::array({"KHR_materials_transmission", "KHR_materials_volume"});
    built.doc["materials"][0]["extensions"] = Json::object(
        {{"KHR_materials_transmission",
          Json::object({
              {"transmissionFactor", 0.9},
              {"transmissionTexture", Json::object({{"index", 0}})}})},
         {"KHR_materials_volume",
          Json::object({
              {"thicknessFactor", 2.5},
              {"thicknessTexture",
               Json::object({{"index", 0}, {"texCoord", 1}})},
              {"attenuationColor", Json::array({0.9, 0.8, 0.7})},
              {"attenuationDistance", 1.5}})}});
    built.json = built.doc.dump();
    std::vector<uint8_t> binAndImage = built.bin;
    for (int i = 0; i < 16; ++i) binAndImage.push_back(0xFF);
    const std::vector<uint8_t> glb = MakeGlb(built.json, binAndImage);
    const ImportResult result = GltfParser::ParseGlb(glb, "");
    ASSERT_TRUE(result.ok) << [&] {
        std::string msg;
        for (const auto& dg : result.diagnostics)
            msg += std::string(dg.code) + " : " + dg.message + "\n";
        return msg;
    }();
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.materials.size(), 1u);
    const auto& mat = result.mesh.materials[0];
    EXPECT_FLOAT_EQ(mat.transmissionFactor, 0.9f);
    EXPECT_TRUE(mat.transmissionTexture.present);
    EXPECT_FLOAT_EQ(mat.thicknessFactor, 2.5f);
    EXPECT_TRUE(mat.thicknessTexture.present);
    EXPECT_EQ(mat.thicknessTexture.texCoord, 1u);
    EXPECT_FLOAT_EQ(mat.attenuationColor[0], 0.9f);
    EXPECT_FLOAT_EQ(mat.attenuationColor[2], 0.7f);
    EXPECT_FLOAT_EQ(mat.attenuationDistance, 1.5f);
}

TEST(GltfParserTest, MaterialDefaultsAndAlphaModes) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["materials"][0] = Json::object(
        {{"name", "mask-mat"}, {"alphaMode", "MASK"}});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    const MaterialIR& mat = result.mesh.materials[0];
    EXPECT_EQ(mat.name, std::string("mask-mat"));
    EXPECT_EQ(mat.alphaMode, AlphaModeIR::Mask);
    EXPECT_NEAR(mat.baseColorFactor[0], 1.0f, 1e-6f);
    EXPECT_NEAR(mat.metallicFactor, 1.0f, 1e-6f);
    EXPECT_NEAR(mat.roughnessFactor, 1.0f, 1e-6f);
    EXPECT_NEAR(mat.alphaCutoff, 0.5f, 1e-6f);
}

TEST(GltfParserTest, TANGENTParsedWithWWarning) {
    TriangleData d;
    d.hasTangents = true;
    d.tangents[3] = 0.25f;
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_NEAR(result.mesh.vertices[0].tangent[0], 1.0f, 1e-6f);
    EXPECT_TRUE(HasDiag(result, kCodeTangentW));
    // w=0.25 is positive: no negative-handedness flag.
    EXPECT_EQ(result.mesh.vertices[0].flags & kVertexFlagTangentNegHanded,
              0u);
}

TEST(GltfParserTest, TangentNegativeWParsesHandednessAndRoundTrips) {
    TriangleData d;
    d.hasTangents = true;
    d.tangents[3] = -1.0f; // vertex 0 mirrored chart
    BuiltDoc built = MakeTriangleGltf(d, false);
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_FALSE(HasDiag(result, kCodeTangentW));
    EXPECT_TRUE(result.mesh.vertices[0].flags &
                kVertexFlagTangentNegHanded);
    EXPECT_EQ(result.mesh.vertices[1].flags & kVertexFlagTangentNegHanded,
              0u);
    // Flag survives the .mesh v2 round-trip (bit 7 is in known-flags).
    const MeshAssetReadResult read = ReadMeshAssetJson(
        ToBytes(SerializeMeshAssetJson(result.mesh)));
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_TRUE(read.mesh.vertices[0].flags &
                kVertexFlagTangentNegHanded);
    const MeshImportIR back = MeshAssetToImportIR(read.mesh);
    EXPECT_TRUE(back.vertices[0].flags & kVertexFlagTangentNegHanded);
}

TEST(GltfParserTest, CameraNodeAndMultipleScenesProduceWarnings) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["cameras"] = Json::array({Json::object()});
    Json camNode;
    camNode["camera"] = 0;
    camNode["name"] = "Cam";
    built.doc["nodes"].push_back(camNode);
    Json& scene = built.doc["scenes"][0];
    Json& nodes = scene["nodes"];
    nodes.push_back(nodes.size());   // size_t -> unsigned int in nlohmann
    built.doc["scenes"].push_back(Json::object({{"nodes", Json::array()}}));
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_TRUE(HasDiag(result, kCodeNodeSkipped));
    EXPECT_TRUE(HasDiag(result, kCodeSceneIgnored));
}

TEST(GltfParserTest, JointAndWeightAttributesPopulateSkinData) {
    // Custom doc: positions + ubyte JOINTS_0 + float WEIGHTS_0.
    BuiltDoc built;
    std::vector<uint8_t>& bin = built.bin;
    const float positions[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    for (float f : positions) AppendFloat(bin, f);
    const uint32_t jointsOffset = static_cast<uint32_t>(bin.size());
    const uint8_t joints[12] = {0, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0};
    bin.insert(bin.end(), joints, joints + 12);
    const uint32_t weightsOffset = static_cast<uint32_t>(bin.size());
    const float weights[12] = {0.25f, 0.75f, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0};
    for (float f : weights) AppendFloat(bin, f);
    const uint32_t indicesOffset = static_cast<uint32_t>(bin.size());
    AppendU16(bin, 0);
    AppendU16(bin, 1);
    AppendU16(bin, 2);

    Json& doc = built.doc;
    doc["asset"] = {{"version", "2.0"}};
    doc["buffers"] = Json::array(
        {Json::object({{"uri", "skin.bin"},
                       {"byteLength", static_cast<uint32_t>(bin.size())}})});
    doc["bufferViews"] = Json::array({
        Json::object({{"buffer", 0}, {"byteOffset", 0}, {"byteLength", 36}}),
        Json::object({{"buffer", 0}, {"byteOffset", jointsOffset}, {"byteLength", 12}}),
        Json::object({{"buffer", 0}, {"byteOffset", weightsOffset}, {"byteLength", 48}}),
        Json::object({{"buffer", 0}, {"byteOffset", indicesOffset}, {"byteLength", 6}}),
    });
    doc["accessors"] = Json::array({
        Json::object({{"bufferView", 0}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}),
        Json::object({{"bufferView", 1}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}),
        Json::object({{"bufferView", 2}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}}),
        Json::object({{"bufferView", 3}, {"componentType", 5123}, {"count", 3}, {"type", "SCALAR"}}),
    });
    Json prim = {{"mode", 4},
                 {"attributes", {{"POSITION", 0}, {"JOINTS_0", 1}, {"WEIGHTS_0", 2}}},
                 {"indices", 3}};
    Json meshJson;
    meshJson["primitives"] = Json::array({prim});
    doc["meshes"] = Json::array({meshJson});
    doc["nodes"] = Json::array({Json::object({{"mesh", 0}, {"name", "Root"}})});
    doc["scenes"] = Json::array({Json::object({{"nodes", Json::array({0})}})});
    doc["scene"] = 0;
    built.json = doc.dump();

    ScopedTempDir dir;
    dir.Write("skin.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << (result.diagnostics.empty()
                                   ? ""
                                   : result.diagnostics[0].message);
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    const auto& v0 = result.mesh.vertices[0];
    EXPECT_TRUE(v0.flags & kVertexFlagSkinValid);
    EXPECT_EQ(v0.boneIndices[0], 0u);
    EXPECT_EQ(v0.boneIndices[1], 1u);
    EXPECT_FLOAT_EQ(v0.boneWeights[0], 0.25f);
    EXPECT_FLOAT_EQ(v0.boneWeights[1], 0.75f);
    const auto& v1 = result.mesh.vertices[1];
    EXPECT_TRUE(v1.flags & kVertexFlagSkinValid);
    EXPECT_EQ(v1.boneIndices[0], 2u);
    // Raw weights (2,0,0,0) renormalize to a single full influence.
    EXPECT_FLOAT_EQ(v1.boneWeights[0], 1.0f);
    // All-zero weights: no skin flag, no fabricated influence.
    const auto& v2 = result.mesh.vertices[2];
    EXPECT_EQ(v2.flags & kVertexFlagSkinValid, 0u);
}

TEST(GltfParserTest, QuantizedAttributesDequantize) {
    // KHR_mesh_quantization: ubyte POSITION, ushort NORMAL, sbyte UV.
    BuiltDoc built;
    std::vector<uint8_t>& bin = built.bin;
    const uint32_t posOffset = 0;
    const uint8_t positions[9] = {0, 128, 255, 255, 0, 0, 0, 255, 0};
    bin.insert(bin.end(), positions, positions + 9);
    while (bin.size() % 2 != 0) bin.push_back(0);
    const uint32_t nrmOffset = static_cast<uint32_t>(bin.size());
    const uint16_t normals[9] = {0, 0, 65535, 0, 0, 65535, 0, 0, 65535};
    for (uint16_t v : normals) AppendU16(bin, v);
    const uint32_t uvOffset = static_cast<uint32_t>(bin.size());
    const int8_t uvs[6] = {127, -128, 0, 0, -128, 127};
    for (int8_t v : uvs) bin.push_back(static_cast<uint8_t>(v));
    const uint32_t indicesOffset = static_cast<uint32_t>(bin.size());
    AppendU16(bin, 0);
    AppendU16(bin, 1);
    AppendU16(bin, 2);

    Json& doc = built.doc;
    doc["asset"] = {{"version", "2.0"}};
    doc["extensionsUsed"] = Json::array({"KHR_mesh_quantization"});
    doc["extensionsRequired"] = Json::array({"KHR_mesh_quantization"});
    doc["buffers"] = Json::array(
        {Json::object({{"uri", "quant.bin"},
                       {"byteLength", static_cast<uint32_t>(bin.size())}})});
    doc["bufferViews"] = Json::array({
        Json::object({{"buffer", 0}, {"byteOffset", posOffset}, {"byteLength", 9}}),
        Json::object({{"buffer", 0}, {"byteOffset", nrmOffset}, {"byteLength", 18}}),
        Json::object({{"buffer", 0}, {"byteOffset", uvOffset}, {"byteLength", 6}}),
        Json::object({{"buffer", 0}, {"byteOffset", indicesOffset}, {"byteLength", 6}}),
    });
    doc["accessors"] = Json::array({
        Json::object({{"bufferView", 0}, {"componentType", 5121}, {"count", 3}, {"type", "VEC3"}, {"normalized", true}}),
        Json::object({{"bufferView", 1}, {"componentType", 5123}, {"count", 3}, {"type", "VEC3"}, {"normalized", true}}),
        Json::object({{"bufferView", 2}, {"componentType", 5120}, {"count", 3}, {"type", "VEC2"}, {"normalized", true}}),
        Json::object({{"bufferView", 3}, {"componentType", 5123}, {"count", 3}, {"type", "SCALAR"}}),
    });
    Json prim = {{"mode", 4},
                 {"attributes",
                  {{"POSITION", 0}, {"NORMAL", 1}, {"TEXCOORD_0", 2}}},
                 {"indices", 3}};
    Json meshJson;
    meshJson["primitives"] = Json::array({prim});
    doc["meshes"] = Json::array({meshJson});
    doc["nodes"] = Json::array({Json::object({{"mesh", 0}, {"name", "Root"}})});
    doc["scenes"] = Json::array({Json::object({{"nodes", Json::array({0})}})});
    doc["scene"] = 0;
    built.json = doc.dump();

    ScopedTempDir dir;
    dir.Write("quant.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << (result.diagnostics.empty()
                                   ? ""
                                   : result.diagnostics[0].message);
    EXPECT_FALSE(HasDiag(result, kCodeExtensionIgnored));
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    const auto& v0 = result.mesh.vertices[0];
    EXPECT_FLOAT_EQ(v0.position[0], 0.0f);
    EXPECT_NEAR(v0.position[1], 128.0f / 255.0f, 1e-6f);
    EXPECT_FLOAT_EQ(v0.position[2], 1.0f);
    EXPECT_FLOAT_EQ(v0.normal[2], 1.0f);
    // sbyte (127,-128) -> (1,-1), V flipped -> (1, 2).
    EXPECT_FLOAT_EQ(v0.uv0[0], 1.0f);
    EXPECT_FLOAT_EQ(v0.uv0[1], 2.0f);
    const auto& v2 = result.mesh.vertices[2];
    EXPECT_FLOAT_EQ(v2.position[0], 0.0f);
    EXPECT_FLOAT_EQ(v2.position[1], 1.0f);
    EXPECT_FLOAT_EQ(v2.uv0[0], -1.0f);
    EXPECT_FLOAT_EQ(v2.uv0[1], 0.0f); // 1 - (127/127)
}

TEST(GltfParserTest, SecondSkinSetMergesTop4Influences) {
    // Custom doc: POSITION + JOINTS_0/WEIGHTS_0 + JOINTS_1/WEIGHTS_1.
    // v0: set0 joints {0,1,2,3} w {.1,.1,.1,.1}; set1 joints {4,..}
    // w {.6,0,0,0} -> merged top4 {4:.6, 0:.1, 1:.1, 2:.1} /0.9.
    // v1: joint 7 in both sets (.2+.3=.5), 1 (.2), 2 (.1) -> top3.
    BuiltDoc built;
    std::vector<uint8_t>& bin = built.bin;
    const float positions[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    for (float f : positions) AppendFloat(bin, f);
    const uint32_t j0Offset = static_cast<uint32_t>(bin.size());
    const uint8_t j0[12] = {0, 1, 2, 3, 7, 1, 0, 0, 0, 0, 0, 0};
    bin.insert(bin.end(), j0, j0 + 12);
    const uint32_t w0Offset = static_cast<uint32_t>(bin.size());
    const float w0[12] = {0.1f, 0.1f, 0.1f, 0.1f, 0.2f, 0.2f, 0, 0, 0, 0, 0, 0};
    for (float f : w0) AppendFloat(bin, f);
    const uint32_t j1Offset = static_cast<uint32_t>(bin.size());
    const uint8_t j1[12] = {4, 5, 6, 7, 7, 2, 0, 0, 0, 0, 0, 0};
    bin.insert(bin.end(), j1, j1 + 12);
    const uint32_t w1Offset = static_cast<uint32_t>(bin.size());
    const float w1[12] = {0.6f, 0, 0, 0, 0.3f, 0.1f, 0, 0, 0, 0, 0, 0};
    for (float f : w1) AppendFloat(bin, f);
    const uint32_t indicesOffset = static_cast<uint32_t>(bin.size());
    AppendU16(bin, 0);
    AppendU16(bin, 1);
    AppendU16(bin, 2);

    Json& doc = built.doc;
    doc["asset"] = {{"version", "2.0"}};
    doc["buffers"] = Json::array(
        {Json::object({{"uri", "skin2.bin"},
                       {"byteLength", static_cast<uint32_t>(bin.size())}})});
    doc["bufferViews"] = Json::array({
        Json::object({{"buffer", 0}, {"byteOffset", 0}, {"byteLength", 36}}),
        Json::object({{"buffer", 0}, {"byteOffset", j0Offset}, {"byteLength", 12}}),
        Json::object({{"buffer", 0}, {"byteOffset", w0Offset}, {"byteLength", 48}}),
        Json::object({{"buffer", 0}, {"byteOffset", j1Offset}, {"byteLength", 12}}),
        Json::object({{"buffer", 0}, {"byteOffset", w1Offset}, {"byteLength", 48}}),
        Json::object({{"buffer", 0}, {"byteOffset", indicesOffset}, {"byteLength", 6}}),
    });
    doc["accessors"] = Json::array({
        Json::object({{"bufferView", 0}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}),
        Json::object({{"bufferView", 1}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}),
        Json::object({{"bufferView", 2}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}}),
        Json::object({{"bufferView", 3}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}),
        Json::object({{"bufferView", 4}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}}),
        Json::object({{"bufferView", 5}, {"componentType", 5123}, {"count", 3}, {"type", "SCALAR"}}),
    });
    Json prim = {{"mode", 4},
                 {"attributes",
                  {{"POSITION", 0},
                   {"JOINTS_0", 1},
                   {"WEIGHTS_0", 2},
                   {"JOINTS_1", 3},
                   {"WEIGHTS_1", 4}}},
                 {"indices", 5}};
    Json meshJson;
    meshJson["primitives"] = Json::array({prim});
    doc["meshes"] = Json::array({meshJson});
    doc["nodes"] = Json::array({Json::object({{"mesh", 0}, {"name", "Root"}})});
    doc["scenes"] = Json::array({Json::object({{"nodes", Json::array({0})}})});
    doc["scene"] = 0;
    built.json = doc.dump();

    ScopedTempDir dir;
    dir.Write("skin2.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << (result.diagnostics.empty()
                                   ? ""
                                   : result.diagnostics[0].message);
    EXPECT_FALSE(HasDiag(result, kCodeSkinWeightsDropped));
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    const auto& v0 = result.mesh.vertices[0];
    EXPECT_TRUE(v0.flags & kVertexFlagSkinValid);
    EXPECT_EQ(v0.boneIndices[0], 4u);
    EXPECT_EQ(v0.boneIndices[1], 0u);
    EXPECT_EQ(v0.boneIndices[2], 1u);
    EXPECT_EQ(v0.boneIndices[3], 2u);
    EXPECT_NEAR(v0.boneWeights[0], 0.6f / 0.9f, 1e-6f);
    EXPECT_NEAR(v0.boneWeights[1], 0.1f / 0.9f, 1e-6f);
    const auto& v1 = result.mesh.vertices[1];
    EXPECT_TRUE(v1.flags & kVertexFlagSkinValid);
    // Joint 7 summed across sets (.2+.3=.5), then 1 (.2), then 2 (.1).
    EXPECT_EQ(v1.boneIndices[0], 7u);
    EXPECT_EQ(v1.boneIndices[1], 1u);
    EXPECT_EQ(v1.boneIndices[2], 2u);
    EXPECT_NEAR(v1.boneWeights[0], 0.5f / 0.8f, 1e-6f);
    EXPECT_NEAR(v1.boneWeights[1], 0.2f / 0.8f, 1e-6f);
    EXPECT_NEAR(v1.boneWeights[2], 0.1f / 0.8f, 1e-6f);
    EXPECT_FLOAT_EQ(v1.boneWeights[3], 0.0f);
}

TEST(GltfParserTest, UnpairedSecondSkinSetDroppedWithWarning) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t j1Offset = static_cast<uint32_t>(bin.size());
    const uint8_t zeros[12] = {};
    bin.insert(bin.end(), zeros, zeros + 12);
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0}, {"byteOffset", j1Offset}, {"byteLength", 12}}));
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}));
    // JOINTS_1 without WEIGHTS_1 (and no _0 set): dropped with warning.
    built.doc["meshes"][0]["primitives"][0]["attributes"]["JOINTS_1"] =
        accIndex;
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_TRUE(HasDiag(result, kCodeSkinWeightsDropped));
    for (const auto& v : result.mesh.vertices)
        EXPECT_EQ(v.flags & kVertexFlagSkinValid, 0u);
}

TEST(GltfParserTest, SkinJointsBuildSkeletonFromNodeHierarchy) {
    BuiltDoc built = MakeDefaultTriangle(false);
    // Append JOINTS_0/WEIGHTS_0 accessors + a joint node hierarchy + skin.
    // Default triangle buffer layout is recomputed here from the builder:
    // positions(36) normals(36) uvs(24) indices(6) = 102 bytes.
    auto& bin = built.bin;
    const uint32_t jointsOffset = static_cast<uint32_t>(bin.size());
    const uint8_t joints[12] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    bin.insert(bin.end(), joints, joints + 12);
    while (bin.size() % 4 != 0) bin.push_back(0); // float alignment
    const uint32_t weightsOffset = static_cast<uint32_t>(bin.size());
    const float weights[12] = {1, 0, 0, 0, 0.5f, 0.5f, 0, 0, 0, 0, 0, 1};
    for (float f : weights) AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0},
                      {"byteOffset", jointsOffset},
                      {"byteLength", 12}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0},
                      {"byteOffset", weightsOffset},
                      {"byteLength", 48}}));
    const uint32_t jointsAcc =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", 4}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}));
    const uint32_t weightsAcc = jointsAcc + 1;
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", 5}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}}));
    auto& attrs = built.doc["meshes"][0]["primitives"][0]["attributes"];
    attrs["JOINTS_0"] = jointsAcc;
    attrs["WEIGHTS_0"] = weightsAcc;
    // Hierarchy: root mesh node -> Hips (translated +5y) -> Spine.
    built.doc["nodes"][0]["children"] = Json::array({1});
    built.doc["nodes"].push_back(
        Json::object({{"name", "Hips"},
                      {"translation", Json::array({0.0, 5.0, 0.0})},
                      {"children", Json::array({2})}}));
    built.doc["nodes"].push_back(
        Json::object({{"name", "Spine"},
                      {"translation", Json::array({0.0, 1.0, 0.0})}}));
    built.doc["skins"] = Json::array(
        {Json::object({{"joints", Json::array({1, 2})}, {"skeleton", 1}})});
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << (result.diagnostics.empty()
                                   ? ""
                                   : result.diagnostics[0].message);
    ASSERT_EQ(result.mesh.bones.size(), 2u);
    EXPECT_EQ(result.mesh.bones[0].name, "Hips");
    EXPECT_EQ(result.mesh.bones[0].parent, -1);
    EXPECT_EQ(result.mesh.bones[1].name, "Spine");
    EXPECT_EQ(result.mesh.bones[1].parent, 0);
    // Hips world = translation (0,5,0); Spine world = (0,6,0).
    EXPECT_FLOAT_EQ(result.mesh.bones[0].bindWorld[13], 5.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[1].bindWorld[13], 6.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[1].inverseBind[13], -6.0f);
    // Vertex weights still landed.
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_TRUE(result.mesh.vertices[1].flags & kVertexFlagSkinValid);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].boneWeights[0], 0.5f);
}

TEST(GltfParserTest, SkinUnderTranslatedArmatureStaysExactAtBind) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    const uint32_t jointsOffset = static_cast<uint32_t>(bin.size());
    const uint8_t joints[12] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    bin.insert(bin.end(), joints, joints + 12);
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t weightsOffset = static_cast<uint32_t>(bin.size());
    const float weights[12] = {1, 0, 0, 0, 0.5f, 0.5f, 0, 0, 0, 0, 0, 1};
    for (float f : weights) AppendFloat(bin, f);
    const uint32_t ibmOffset = static_cast<uint32_t>(bin.size());
    // IBMs: inverse of joint globals hips=T(10,5,0), spine=T(10,6,0)
    // (mesh/armature node0 carries the +10X ancestor translation).
    const float ibms[32] = {
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -10, -5, 0, 1,
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -10, -6, 0, 1};
    for (float f : ibms) AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvBase =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", jointsOffset}, {"byteLength", 12}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", weightsOffset}, {"byteLength", 48}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", ibmOffset}, {"byteLength", 128}}));
    const uint32_t accBase =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 1}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 2}, {"componentType", 5126}, {"count", 2}, {"type", "MAT4"}}));
    const uint32_t ibmAcc = accBase + 2;
    auto& attrs = built.doc["meshes"][0]["primitives"][0]["attributes"];
    attrs["JOINTS_0"] = accBase;
    attrs["WEIGHTS_0"] = accBase + 1;
    // Mesh node0 itself carries the armature translation +10X.
    built.doc["nodes"][0]["translation"] = Json::array({10.0, 0.0, 0.0});
    built.doc["nodes"][0]["children"] = Json::array({1});
    built.doc["nodes"].push_back(
        Json::object({{"name", "Hips"},
                      {"translation", Json::array({0.0, 5.0, 0.0})},
                      {"children", Json::array({2})}}));
    built.doc["nodes"].push_back(
        Json::object({{"name", "Spine"},
                      {"translation", Json::array({0.0, 1.0, 0.0})}}));
    built.doc["skins"] = Json::array({Json::object(
        {{"joints", Json::array({1, 2})},
         {"skeleton", 1},
         {"inverseBindMatrices", ibmAcc}})});
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string all;
        for (const auto& d : result.diagnostics)
            all += d.code + ": " + d.message + "; ";
        return all;
    }();
    ASSERT_EQ(result.mesh.bones.size(), 2u);
    // Evaluator space: the +10X ancestor is folded out, so bind worlds
    // are the joint-local chains (hips T(0,5,0), spine T(0,6,0)) and
    // bind pose skinning stays identity on baked vertices.
    EXPECT_FLOAT_EQ(result.mesh.bones[0].bindWorld[12], 0.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[0].bindWorld[13], 5.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[0].inverseBind[12], 0.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[0].inverseBind[13], -5.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[1].bindWorld[12], 0.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[1].bindWorld[13], 6.0f);
    EXPECT_FLOAT_EQ(result.mesh.bones[1].inverseBind[13], -6.0f);
}

TEST(GltfParserTest, AnimationsBuildClipsFromChannels) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    // Skin attributes (same shape as SkinJointsBuildSkeletonFromNodeHierarchy).
    const uint32_t jointsOffset = static_cast<uint32_t>(bin.size());
    const uint8_t joints[12] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    bin.insert(bin.end(), joints, joints + 12);
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t weightsOffset = static_cast<uint32_t>(bin.size());
    const float weights[12] = {1, 0, 0, 0, 0.5f, 0.5f, 0, 0, 0, 0, 0, 1};
    for (float f : weights) AppendFloat(bin, f);
    // Animation sampler data: times {0,1}, translations, rotations.
    const uint32_t timesOffset = static_cast<uint32_t>(bin.size());
    AppendFloat(bin, 0.0f);
    AppendFloat(bin, 1.0f);
    const uint32_t transOffset = static_cast<uint32_t>(bin.size());
    for (float f : {0.0f, 5.0f, 0.0f, 0.0f, 6.0f, 0.0f}) AppendFloat(bin, f);
    const uint32_t rotOffset = static_cast<uint32_t>(bin.size());
    const float s45 = 0.70710678f;
    for (float f : {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, s45, s45})
        AppendFloat(bin, f);
    const uint32_t cubicOffset = static_cast<uint32_t>(bin.size());
    // CUBICSPLINE triplets (in, value, out) per key: p0=(0,5,0) out=(8,0,0);
    // key1 in=(0,0,0) p1=(0,5,0). Hermite midpoint x = 0.125*8 = 1.
    for (float f : {0.0f, 0.0f, 0.0f, 0.0f, 5.0f, 0.0f, 8.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, 0.0f, 0.0f, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f})
        AppendFloat(bin, f);
    const uint32_t cubicRotOffset = static_cast<uint32_t>(bin.size());
    // Rotation CUBICSPLINE triplets (xyzw): identity keys, out-tangent
    // z=2 on key0 -> Hermite midpoint quat (0,0,0.25,1) normalized,
    // i.e. 2*atan(0.25) ~= 28.07 degrees about Z.
    for (float f : {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
                    0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                    0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f})
        AppendFloat(bin, f);
    const uint32_t morphDeltaOffset = static_cast<uint32_t>(bin.size());
    for (float f : {1.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 0.0f, 3.0f})
        AppendFloat(bin, f);
    const uint32_t morphWeightsOffset = static_cast<uint32_t>(bin.size());
    AppendFloat(bin, 0.25f);
    AppendFloat(bin, 1.0f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvBase =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", jointsOffset}, {"byteLength", 12}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", weightsOffset}, {"byteLength", 48}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", timesOffset}, {"byteLength", 8}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", transOffset}, {"byteLength", 24}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", rotOffset}, {"byteLength", 32}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", cubicOffset}, {"byteLength", 72}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", morphDeltaOffset}, {"byteLength", 36}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", morphWeightsOffset}, {"byteLength", 8}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", cubicRotOffset}, {"byteLength", 96}}));
    const uint32_t accBase =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 1}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 2}, {"componentType", 5126}, {"count", 2}, {"type", "SCALAR"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 3}, {"componentType", 5126}, {"count", 2}, {"type", "VEC3"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 4}, {"componentType", 5126}, {"count", 2}, {"type", "VEC4"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 5}, {"componentType", 5126}, {"count", 6}, {"type", "VEC3"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 6}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 7}, {"componentType", 5126}, {"count", 2}, {"type", "SCALAR"}}));
    const uint32_t weightsAcc = accBase + 1;
    const uint32_t timesAcc = accBase + 2;
    const uint32_t transAcc = accBase + 3;
    const uint32_t rotAcc = accBase + 4;
    const uint32_t cubicAcc = accBase + 5;
    const uint32_t morphDeltaAcc = accBase + 6;
    const uint32_t morphWeightsAcc = accBase + 7;
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvBase + 8}, {"componentType", 5126}, {"count", 6}, {"type", "VEC4"}}));
    const uint32_t cubicRotAcc = accBase + 8;
    auto& attrs = built.doc["meshes"][0]["primitives"][0]["attributes"];
    attrs["JOINTS_0"] = accBase;
    attrs["WEIGHTS_0"] = weightsAcc;
    built.doc["meshes"][0]["primitives"][0]["targets"] =
        Json::array({Json::object({{"POSITION", morphDeltaAcc}})});
    built.doc["meshes"][0]["weights"] = Json::array({0.25});
    built.doc["nodes"][0]["children"] = Json::array({1});
    built.doc["nodes"].push_back(
        Json::object({{"name", "Hips"},
                      {"translation", Json::array({0.0, 5.0, 0.0})},
                      {"children", Json::array({2})}}));
    built.doc["nodes"].push_back(
        Json::object({{"name", "Spine"},
                      {"translation", Json::array({0.0, 1.0, 0.0})}}));
    built.doc["skins"] = Json::array(
        {Json::object({{"joints", Json::array({1, 2})}, {"skeleton", 1}})});
    Json liftClip = Json::object({
        {"name", "Lift"},
        {"channels",
         Json::array({
             Json::object({{"sampler", 0},
                           {"target", Json::object({{"node", 1},
                                                    {"path", "translation"}})}}),
             Json::object({{"sampler", 1},
                           {"target", Json::object({{"node", 2},
                                                    {"path", "rotation"}})}})})},
        {"samplers",
         Json::array({
             Json::object({{"input", timesAcc}, {"output", transAcc}}),
             Json::object({{"input", timesAcc},
                           {"output", rotAcc},
                           {"interpolation", "STEP"}})})}});
    Json cubicClip = Json::object({
        {"name", "Cubic"},
        {"channels",
         Json::array({
             Json::object({{"sampler", 0},
                           {"target", Json::object({{"node", 1},
                                                    {"path", "translation"}})}}),
             Json::object({{"sampler", 1},
                           {"target", Json::object({{"node", 0},
                                                    {"path", "weights"}})}}),
             Json::object({{"sampler", 2},
                           {"target", Json::object({{"node", 2},
                                                    {"path", "rotation"}})}})})},
        {"samplers",
         Json::array({
             Json::object({{"input", timesAcc},
                           {"output", cubicAcc},
                           {"interpolation", "CUBICSPLINE"}}),
             Json::object({{"input", timesAcc},
                           {"output", morphWeightsAcc}}),
             Json::object({{"input", timesAcc},
                           {"output", cubicRotAcc},
                           {"interpolation", "CUBICSPLINE"}})})}});
    built.doc["animations"] = Json::array({liftClip, cubicClip});
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << (result.diagnostics.empty()
                                   ? ""
                                   : result.diagnostics[0].message);
    ASSERT_EQ(result.mesh.bones.size(), 2u);
    ASSERT_EQ(result.mesh.animations.size(), 2u);
    // Dynamic morph storage (skinned primitive): deltas kept, base not baked.
    ASSERT_EQ(result.mesh.morphTargets.size(), 1u);
    ASSERT_EQ(result.mesh.morphTargets[0].positionDeltas.size(), 3u);
    EXPECT_FLOAT_EQ(result.mesh.morphTargets[0].positionDeltas[1][1], 2.0f);
    EXPECT_FLOAT_EQ(result.mesh.morphDefaultWeights[0], 0.25f);
    EXPECT_NEAR(result.mesh.vertices[0].position[1], -0.5f, 1e-6f)
        << "skinned morph deltas must not bake into base positions";
    const AnimationClipIR& clip = result.mesh.animations[0];
    EXPECT_EQ(clip.name, "Lift");
    EXPECT_FLOAT_EQ(clip.duration, 1.0f);
    ASSERT_EQ(clip.tracks.size(), 2u);
    EXPECT_EQ(clip.tracks[0].bone, 0);
    EXPECT_EQ(clip.tracks[0].property, "position");
    ASSERT_EQ(clip.tracks[0].keys.size(), 2u);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[0].value[1], 5.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[1].value[1], 6.0f);
    EXPECT_EQ(clip.tracks[1].bone, 1);
    EXPECT_EQ(clip.tracks[1].property, "rotation");
    ASSERT_EQ(clip.tracks[1].keys.size(), 2u);
    EXPECT_NEAR(clip.tracks[1].keys[1].value[2], 90.0f, 1e-2f);
    EXPECT_NEAR(clip.tracks[1].keys[1].value[0], 0.0f, 1e-2f);
    EXPECT_EQ(clip.tracks[1].interpolation, 1) << "STEP sampler must map";

    ASSERT_EQ(result.mesh.animations[1].morphTracks.size(), 1u);
    EXPECT_EQ(result.mesh.animations[1].morphTracks[0].target, 0);
    ASSERT_EQ(result.mesh.animations[1].morphTracks[0].keys.size(), 2u);
    EXPECT_FLOAT_EQ(
        result.mesh.animations[1].morphTracks[0].keys[0].value, 0.25f);
    EXPECT_FLOAT_EQ(
        result.mesh.animations[1].morphTracks[0].keys[1].value, 1.0f);
    const AnimationClipIR& cubic = result.mesh.animations[1];
    EXPECT_EQ(cubic.name, "Cubic");
    ASSERT_EQ(cubic.tracks.size(), 2u);
    EXPECT_EQ(cubic.tracks[1].property, "rotation");
    ASSERT_GE(cubic.tracks[1].keys.size(), 9u);
    EXPECT_NEAR(cubic.tracks[1].keys[4].value[2], 28.07f, 0.05f);
    EXPECT_NEAR(cubic.tracks[1].keys[4].value[0], 0.0f, 1e-3f);
    EXPECT_EQ(cubic.tracks[0].interpolation, 0) << "resampled cubic is linear";
    ASSERT_GE(cubic.tracks[0].keys.size(), 9u);
    const auto& mid = cubic.tracks[0].keys[4];
    EXPECT_FLOAT_EQ(mid.time, 0.5f);
    EXPECT_NEAR(mid.value[0], 1.0f, 1e-4f);
    EXPECT_FLOAT_EQ(mid.value[1], 5.0f);
    EXPECT_FLOAT_EQ(cubic.tracks[0].keys.back().time, 1.0f);
}

TEST(GltfParserTest, InterleavedPositionsDeinterleave) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t offset = static_cast<uint32_t>(bin.size());
    // stride 24: position xyz + padding xyz per vertex.
    const float interleaved[18] = {
        -0.5f, -0.5f, 0.0f, 9.0f, 9.0f, 9.0f,
        0.5f, -0.5f, 0.0f, 9.0f, 9.0f, 9.0f,
        0.0f, 0.5f, 0.0f, 9.0f, 9.0f, 9.0f};
    for (float f : interleaved) AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0}, {"byteOffset", offset}, {"byteLength", 72}, {"byteStride", 24}}));
    built.doc["accessors"][0]["bufferView"] = bvIndex;
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].position[0], -0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].position[0], 0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].position[1], 0.5f);
}

TEST(GltfParserTest, SparseOverlayReplacesOnePosition) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t indexOffset = static_cast<uint32_t>(bin.size());
    AppendU16(bin, 1);
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t valueOffset = static_cast<uint32_t>(bin.size());
    for (float f : {9.0f, 9.0f, 9.0f}) AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t indexBv =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0}, {"byteOffset", indexOffset}, {"byteLength", 2}}));
    const uint32_t valueBv =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0}, {"byteOffset", valueOffset}, {"byteLength", 12}}));
    built.doc["accessors"][0]["sparse"] = Json::object({
        {"count", 1},
        {"indices",
         Json::object({{"bufferView", indexBv}, {"componentType", 5123}})},
        {"values", Json::object({{"bufferView", valueBv}})}});
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].position[0], -0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].position[0], 9.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].position[1], 9.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].position[1], 0.5f);
}

TEST(GltfParserTest, ColorZeroFloatVec3ParsesIntoIr) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t colorOffset = static_cast<uint32_t>(bin.size());
    for (float f : {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", colorOffset}, {"byteLength", 36}}));
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    built.doc["meshes"][0]["primitives"][0]["attributes"]["COLOR_0"] = accIndex;
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_FALSE(HasDiag(result, kCodeVertexColorDropped));
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_TRUE(result.mesh.vertices[0].flags & kVertexFlagColorValid);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[0], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].color[1], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].color[2], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].color[3], 1.0f);
}

TEST(GltfParserTest, ColorOnePromotedWhenColorZeroAbsent) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t colorOffset = static_cast<uint32_t>(bin.size());
    for (float f : {0.25f, 0.5f, 0.75f, 0.5f, 0.25f, 0.0f, 1.0f, 1.0f, 0.5f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", colorOffset}, {"byteLength", 36}}));
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    auto& attrs = built.doc["meshes"][0]["primitives"][0]["attributes"];
    attrs["COLOR_1"] = accIndex;
    attrs["COLOR_2"] = accIndex; // beyond _1: still warns + drops
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_TRUE(HasDiag(result, kCodeVertexColorDropped))
        << "COLOR_2 must still warn";
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_TRUE(result.mesh.vertices[0].flags & kVertexFlagColorValid);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[0], 0.25f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[1], 0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[2], 0.75f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[3], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].color[0], 0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].color[0], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].color[2], 0.5f);
}

TEST(GltfParserTest, ColorZeroAndOneMultiply) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t c0Offset = static_cast<uint32_t>(bin.size());
    for (float f : {1.0f, 0.5f, 0.25f, 0.5f, 1.0f, 0.5f, 0.25f, 0.25f, 1.0f})
        AppendFloat(bin, f);
    const uint32_t c1Offset = static_cast<uint32_t>(bin.size());
    for (float f : {0.5f, 0.5f, 1.0f, 1.0f, 0.25f, 0.5f, 0.5f, 1.0f, 0.5f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", c0Offset}, {"byteLength", 36}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", c1Offset}, {"byteLength", 36}}));
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex + 1}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    auto& attrs = built.doc["meshes"][0]["primitives"][0]["attributes"];
    attrs["COLOR_0"] = accIndex;
    attrs["COLOR_1"] = accIndex + 1;
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_FALSE(HasDiag(result, kCodeVertexColorDropped));
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    // Component-wise product: v0 (1,.5,.25)x(.5,.5,1) = (.5,.25,.25).
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[0], 0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[1], 0.25f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].color[2], 0.25f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].color[1], 0.25f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].color[0], 0.125f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].color[2], 0.5f);
}

TEST(GltfParserTest, TexCoordOneParsesIntoUv1) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t uv1Offset = static_cast<uint32_t>(bin.size());
    for (float f : {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", uv1Offset}, {"byteLength", 24}}));
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC2"}}));
    built.doc["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_1"] =
        accIndex;
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_TRUE(result.mesh.vertices[0].flags & kVertexFlagUv2Valid);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].uv1[0], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].uv1[1], 1.0f); // v flipped 1-0
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].uv1[1], 0.0f);  // v flipped 1-1
}

TEST(GltfParserTest, TexCoordTwoParsesAndRoundTripsThroughMeshAsset) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0);
    const uint32_t uv2Offset = static_cast<uint32_t>(bin.size());
    for (float f : {0.25f, 0.75f, 0.5f, 0.25f, 1.0f, 1.0f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", uv2Offset}, {"byteLength", 24}}));
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC2"}}));
    built.doc["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_2"] =
        accIndex;
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    EXPECT_TRUE(result.mesh.vertices[0].flags & kVertexFlagUv3Valid);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].uv2[0], 0.25f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[0].uv2[1], 0.25f); // flipped
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].uv2[0], 0.5f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[1].uv2[1], 0.75f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].uv2[0], 1.0f);
    EXPECT_FLOAT_EQ(result.mesh.vertices[2].uv2[1], 0.0f);

    // .mesh v2 round-trip preserves the third set + flag.
    const MeshAssetReadResult read = ReadMeshAssetJson(
        ToBytes(SerializeMeshAssetJson(result.mesh)));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.mesh.vertices.size(), 3u);
    EXPECT_TRUE(read.mesh.vertices[1].flags & kVertexFlagUv3Valid);
    EXPECT_FLOAT_EQ(read.mesh.vertices[1].uv2[0], 0.5f);
    EXPECT_FLOAT_EQ(read.mesh.vertices[1].uv2[1], 0.75f);
    const MeshImportIR back = MeshAssetToImportIR(read.mesh);
    EXPECT_FLOAT_EQ(back.vertices[2].uv2[0], 1.0f);
    EXPECT_FLOAT_EQ(back.vertices[2].uv2[1], 0.0f);
}

TEST(GltfParserTest, MorphTargetsStoredDynamicWhenUnskinned) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0); // float alignment
    const uint32_t deltaOffset = static_cast<uint32_t>(bin.size());
    // Deltas: v0 +2Y, v1 +4Y, v2 +2X; weight 0.5 via mesh.weights.
    for (float f : {0.0f, 2.0f, 0.0f, 0.0f, 4.0f, 0.0f, 2.0f, 0.0f, 0.0f})
        AppendFloat(bin, f);
    const uint32_t normalDeltaOffset = static_cast<uint32_t>(bin.size());
    for (float f : {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", deltaOffset}, {"byteLength", 36}}));
    const uint32_t normalBvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(Json::object(
        {{"buffer", 0}, {"byteOffset", normalDeltaOffset}, {"byteLength", 36}}));
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", normalBvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    built.doc["meshes"][0]["weights"] = Json::array({0.5});
    built.doc["meshes"][0]["primitives"][0]["targets"] = Json::array(
        {Json::object({{"POSITION", accIndex}, {"NORMAL", accIndex + 1}})});
    // Morph-only animation: weights channel on the mesh node (no skin).
    const uint32_t timesOffset2 = static_cast<uint32_t>(bin.size());
    AppendFloat(bin, 0.0f);
    AppendFloat(bin, 1.0f);
    const uint32_t weightsOffset2 = static_cast<uint32_t>(bin.size());
    AppendFloat(bin, 0.25f);
    AppendFloat(bin, 1.0f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bv2 = static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", timesOffset2}, {"byteLength", 8}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", weightsOffset2}, {"byteLength", 8}}));
    const uint32_t timesAcc2 =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bv2}, {"componentType", 5126}, {"count", 2}, {"type", "SCALAR"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bv2 + 1}, {"componentType", 5126}, {"count", 2}, {"type", "SCALAR"}}));
    built.doc["animations"] = Json::array({Json::object({
        {"name", "MorphOnly"},
        {"channels",
         Json::array({Json::object(
             {{"sampler", 0},
              {"target", Json::object({{"node", 0}, {"path", "weights"}})}})})},
        {"samplers",
         Json::array({Json::object({{"input", timesAcc2},
                                    {"output", timesAcc2 + 1}})})}})});
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok) << [&] {
        std::string all;
        for (const auto& d : result.diagnostics)
            all += d.code + ": " + d.message + "; ";
        return all;
    }();
    ASSERT_EQ(result.mesh.vertices.size(), 3u);
    // Dynamic storage: base positions untouched, deltas kept.
    ASSERT_EQ(result.mesh.morphTargets.size(), 1u);
    ASSERT_EQ(result.mesh.morphTargets[0].positionDeltas.size(), 3u);
    EXPECT_FLOAT_EQ(result.mesh.morphTargets[0].positionDeltas[1][1], 4.0f);
    ASSERT_EQ(result.mesh.morphTargets[0].normalDeltas.size(), 3u);
    EXPECT_FLOAT_EQ(result.mesh.morphTargets[0].normalDeltas[1][0], 1.0f);
    EXPECT_NEAR(result.mesh.vertices[1].normal[0], 0.0f, 1e-6f)
        << "normal deltas must not bake into base normals";
    EXPECT_NEAR(result.mesh.vertices[0].position[1], -0.5f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[1].position[1], -0.5f, 1e-6f);
    EXPECT_NEAR(result.mesh.vertices[2].position[0], 0.0f, 1e-6f);
    EXPECT_FLOAT_EQ(result.mesh.morphDefaultWeights[0], 0.5f);
    // Morph-only clip built without any skin.
    ASSERT_EQ(result.mesh.animations.size(), 1u);
    ASSERT_EQ(result.mesh.animations[0].morphTracks.size(), 1u);
    ASSERT_EQ(result.mesh.animations[0].morphTracks[0].keys.size(), 2u);
    EXPECT_FLOAT_EQ(
        result.mesh.animations[0].morphTracks[0].keys[1].value, 1.0f);
}

TEST(GltfParserTest, MorphTangentDeltaBakesBeyondDynamicCapOnly) {
    // Base tangents (1,0,0,1) per vertex; tangent delta (0,1,0) on v0.
    // At target index 8 (beyond the dynamic cap) with weight 0.5 the
    // delta bakes into base tangents; at index 0 it is dropped with a
    // warning and base tangents stay untouched.
    const auto build = [&](int tangentTarget, bool expectBaked) {
        TriangleData d;
        d.hasTangents = true;
        BuiltDoc built = MakeTriangleGltf(d, false);
        auto& bin = built.bin;
        while (bin.size() % 4 != 0) bin.push_back(0);
        const uint32_t zeroOffset = static_cast<uint32_t>(bin.size());
        for (int i = 0; i < 9; ++i) AppendFloat(bin, 0.0f);
        const uint32_t tanOffset = static_cast<uint32_t>(bin.size());
        for (float f : {0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f})
            AppendFloat(bin, f);
        built.doc["buffers"][0]["byteLength"] =
            static_cast<uint32_t>(bin.size());
        const uint32_t zeroAcc =
            static_cast<uint32_t>(built.doc["accessors"].size());
        built.doc["bufferViews"].push_back(Json::object(
            {{"buffer", 0}, {"byteOffset", zeroOffset}, {"byteLength", 36}}));
        built.doc["bufferViews"].push_back(Json::object(
            {{"buffer", 0}, {"byteOffset", tanOffset}, {"byteLength", 36}}));
        built.doc["accessors"].push_back(Json::object(
            {{"bufferView", static_cast<uint32_t>(
                                built.doc["bufferViews"].size()) - 2},
             {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
        built.doc["accessors"].push_back(Json::object(
            {{"bufferView", static_cast<uint32_t>(
                                built.doc["bufferViews"].size()) - 1},
             {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
        Json targets = Json::array();
        Json weights = Json::array();
        for (int t = 0; t < 9; ++t) {
            Json target = Json::object({{"POSITION", zeroAcc}});
            if (t == tangentTarget) target["TANGENT"] = zeroAcc + 1;
            targets.push_back(target);
            weights.push_back(t == 8 ? 0.5 : 0.0);
        }
        built.doc["meshes"][0]["primitives"][0]["targets"] = targets;
        built.doc["meshes"][0]["weights"] = weights;
        built.json = built.doc.dump();
        ScopedTempDir dir;
        dir.Write("tri.bin", built.bin.data(), built.bin.size());
        const ImportResult result =
            GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
        ASSERT_TRUE(result.ok);
        ASSERT_EQ(result.mesh.vertices.size(), 3u);
        bool tangentIgnored = false;
        for (const auto& dg : result.diagnostics)
            if (dg.message.find("tangent deltas ignored") !=
                std::string::npos)
                tangentIgnored = true;
        EXPECT_FALSE(tangentIgnored)
            << "dynamic-range tangent deltas are stored, beyond-cap "
               "ones baked; neither warns anymore";
        if (!expectBaked) {
            // ti=0: stored dynamically, base tangent untouched.
            ASSERT_EQ(result.mesh.morphTargets.size(), 8u);
            ASSERT_EQ(result.mesh.morphTargets[0].tangentDeltas.size(), 3u);
            EXPECT_FLOAT_EQ(result.mesh.morphTargets[0].tangentDeltas[0][1],
                            1.0f);
        }
        // Baked (1,0.5,0) is normalized like the normal path.
        EXPECT_NEAR(result.mesh.vertices[0].tangent[0],
                    expectBaked ? 0.89442719f : 1.0f, 1e-6f);
        EXPECT_NEAR(result.mesh.vertices[0].tangent[1],
                    expectBaked ? 0.4472136f : 0.0f, 1e-6f);
        EXPECT_FLOAT_EQ(result.mesh.vertices[0].tangent[2], 0.0f);
        EXPECT_TRUE(result.mesh.vertices[0].flags &
                    kVertexFlagTangentValid);
    };
    build(8, true);
    build(0, false);
}

TEST(GltfParserTest, CubicSplineWeightsResampledToLinearKeys) {
    BuiltDoc built = MakeDefaultTriangle(false);
    auto& bin = built.bin;
    while (bin.size() % 4 != 0) bin.push_back(0); // float alignment
    const uint32_t deltaOffset = static_cast<uint32_t>(bin.size());
    for (float f : {0.0f, 2.0f, 0.0f, 0.0f, 4.0f, 0.0f, 2.0f, 0.0f, 0.0f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bvIndex =
        static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", deltaOffset}, {"byteLength", 36}}));
    const uint32_t accIndex =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bvIndex}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}}));
    built.doc["meshes"][0]["weights"] = Json::array({0.0});
    built.doc["meshes"][0]["primitives"][0]["targets"] = Json::array(
        {Json::object({{"POSITION", accIndex}})});
    // CUBICSPLINE weights: per key [inTangent, value, outTangent] x1 target.
    // key0: in=0, value=0, out=2 (slope); key1: in=2, value=1, out=0.
    const uint32_t timesOffset = static_cast<uint32_t>(bin.size());
    AppendFloat(bin, 0.0f);
    AppendFloat(bin, 1.0f);
    const uint32_t weightsOffset = static_cast<uint32_t>(bin.size());
    for (float f : {0.0f, 0.0f, 2.0f, 2.0f, 1.0f, 0.0f})
        AppendFloat(bin, f);
    built.doc["buffers"][0]["byteLength"] = static_cast<uint32_t>(bin.size());
    const uint32_t bv = static_cast<uint32_t>(built.doc["bufferViews"].size());
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", timesOffset}, {"byteLength", 8}}));
    built.doc["bufferViews"].push_back(
        Json::object({{"buffer", 0}, {"byteOffset", weightsOffset}, {"byteLength", 24}}));
    const uint32_t timesAcc =
        static_cast<uint32_t>(built.doc["accessors"].size());
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bv}, {"componentType", 5126}, {"count", 2}, {"type", "SCALAR"}}));
    built.doc["accessors"].push_back(Json::object(
        {{"bufferView", bv + 1}, {"componentType", 5126}, {"count", 6}, {"type", "SCALAR"}}));
    built.doc["animations"] = Json::array({Json::object({
        {"name", "CubicWeights"},
        {"channels",
         Json::array({Json::object(
             {{"sampler", 0},
              {"target", Json::object({{"node", 0}, {"path", "weights"}})}})})},
        {"samplers",
         Json::array({Json::object({{"input", timesAcc},
                                    {"output", timesAcc + 1},
                                    {"interpolation", "CUBICSPLINE"}})})}})});
    built.json = built.doc.dump();

    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(result.mesh.animations.size(), 1u);
    const auto& mtrack = result.mesh.animations[0].morphTracks.at(0);
    EXPECT_EQ(mtrack.interpolation, 0) << "resampled to LINEAR keys";
    ASSERT_EQ(mtrack.keys.size(), 9u) << "8 steps per segment + final key";
    EXPECT_FLOAT_EQ(mtrack.keys.front().value, 0.0f);
    // u=0.25 Hermite: 0.140625*2 + 0.15625*1 - 0.046875*2 = 0.34375
    EXPECT_NEAR(mtrack.keys[2].time, 0.25f, 1e-6f);
    EXPECT_NEAR(mtrack.keys[2].value, 0.34375f, 1e-5f);
    EXPECT_FLOAT_EQ(mtrack.keys.back().value, 1.0f);
}

TEST(GltfParserTest, UnpairedSkinAttributesAreDroppedWithWarning) {
    BuiltDoc built = MakeDefaultTriangle(false);
    built.doc["meshes"][0]["primitives"][0]["attributes"]["JOINTS_0"] = 0;
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_TRUE(HasDiag(result, kCodeSkinWeightsDropped));
    for (const auto& v : result.mesh.vertices)
        EXPECT_EQ(v.flags & kVertexFlagSkinValid, 0u);
}

TEST(GltfParserTest, UnusedExtensionsUsedProducesWarningOnly) {
    TriangleData d;
    BuiltDoc built = MakeTriangleGltf(d, false);
    built.doc["extensionsUsed"] =
        Json::array({"KHR_texture_basisu"});
    built.json = built.doc.dump();
    ScopedTempDir dir;
    dir.Write("tri.bin", built.bin.data(), built.bin.size());
    const ImportResult result =
        GltfParser::ParseGltfJson(ToBytes(built.json), dir.Path());
    ASSERT_TRUE(result.ok);
    EXPECT_TRUE(HasDiag(result, kCodeExtensionIgnored));
}

} // namespace
