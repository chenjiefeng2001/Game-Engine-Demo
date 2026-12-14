#include "AssetImport/ImportDiagnostic.h"
#include "AssetImport/PlyParser.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

using Engine::AssetImport::ImportResult;
using Engine::AssetImport::PlyParser;

ImportResult Parse(std::vector<uint8_t> bytes) {
    return PlyParser::ParsePly(std::move(bytes));
}

std::vector<uint8_t> BytesOf(const std::string& text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

bool HasCode(const ImportResult& r, const char* code) {
    for (const auto& d : r.diagnostics)
        if (d.code == code) return true;
    return false;
}

void AppendF32(std::vector<uint8_t>* out, float v, bool bigEndian) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    if (bigEndian) {
        for (int i = 3; i >= 0; --i)
            out->push_back(static_cast<uint8_t>(bits >> (8 * i)));
    } else {
        for (int i = 0; i < 4; ++i)
            out->push_back(static_cast<uint8_t>(bits >> (8 * i)));
    }
}

void AppendF64(std::vector<uint8_t>* out, double v, bool bigEndian) {
    uint64_t bits = 0;
    std::memcpy(&bits, &v, 8);
    if (bigEndian) {
        for (int i = 7; i >= 0; --i)
            out->push_back(static_cast<uint8_t>(bits >> (8 * i)));
    } else {
        for (int i = 0; i < 8; ++i)
            out->push_back(static_cast<uint8_t>(bits >> (8 * i)));
    }
}

void AppendU8(std::vector<uint8_t>* out, uint8_t v) { out->push_back(v); }
void AppendU32BE(std::vector<uint8_t>* out, uint32_t v) {
    for (int i = 3; i >= 0; --i)
        out->push_back(static_cast<uint8_t>(v >> (8 * i)));
}

TEST(PlyParserTest, AsciiQuadWithNormalsAndUv) {
    const std::string text =
        "ply\n"
        "format ascii 1.0\n"
        "comment test quad\n"
        "element vertex 4\n"
        "property float x\n"
        "property float y\n"
        "property float z\n"
        "property float nx\n"
        "property float ny\n"
        "property float nz\n"
        "property float s\n"
        "property float t\n"
        "element face 1\n"
        "property list uchar int vertex_indices\n"
        "end_header\n"
        "0 0 0 0 0 1 0 0\n"
        "1 0 0 0 0 1 1 0\n"
        "1 1 0 0 0 1 1 1\n"
        "0 1 0 0 0 1 0 1\n"
        "4 0 1 2 3\n";
    const ImportResult r = Parse(BytesOf(text));
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.vertices.size(), 4u);
    ASSERT_EQ(r.mesh.indices.size(), 6u);
    EXPECT_FLOAT_EQ(r.mesh.vertices[1].position[0], 1.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[2].normal[2], 1.0f);
    // UV s/t with the shared OBJ V flip.
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].uv0[0], 0.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].uv0[1], 1.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[2].uv0[1], 0.0f);
    ASSERT_EQ(r.mesh.primitives.size(), 1u);
    EXPECT_EQ(r.mesh.primitives[0].materialIndex, 0xFFFFFFFFu);
    // Fan rule: (0,1,2) then (0,2,3).
    EXPECT_EQ(r.mesh.indices[3], 0u);
    EXPECT_EQ(r.mesh.indices[4], 2u);
    EXPECT_EQ(r.mesh.indices[5], 3u);
}

TEST(PlyParserTest, AsciiWithoutNormalsGetsFlatShading) {
    const std::string text =
        "ply\n"
        "format ascii 1.0\n"
        "element vertex 3\n"
        "property float z\n"
        "property float y\n"
        "property float x\n"
        "element face 1\n"
        "property list uchar int vertex_indices\n"
        "end_header\n"
        "0 0 0\n"
        "0 0 2\n"
        "0 1 0\n"
        "3 0 1 2\n";
    const ImportResult r = Parse(BytesOf(text));
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    // Column order honored: stored rows are (z,y,x)=(0,0,0),(0,0,2),(0,1,0)
    // so world positions are (0,0,0),(2,0,0),(0,1,0) in (x,y,z).
    ASSERT_EQ(r.mesh.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(r.mesh.vertices[1].position[0], 2.0f);
    // Flat normal = normalize(cross((2,0,0),(0,1,0))) = +Z.
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].normal[2], 1.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].normal[0], 0.0f);
}

TEST(PlyParserTest, BinaryLittleEndianWithColorsParsed) {
    std::vector<uint8_t> bytes = BytesOf(
        "ply\n"
        "format binary_little_endian 1.0\n"
        "element vertex 3\n"
        "property float x\n"
        "property float y\n"
        "property float z\n"
        "property uchar red\n"
        "property uchar green\n"
        "property uchar blue\n"
        "element face 1\n"
        "property list uchar uint8 vertex_indices\n"
        "end_header\n");
    const float verts[3][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    for (const auto& v : verts) {
        AppendF32(&bytes, v[0], false);
        AppendF32(&bytes, v[1], false);
        AppendF32(&bytes, v[2], false);
        AppendU8(&bytes, 255);
        AppendU8(&bytes, 0);
        AppendU8(&bytes, 0);
    }
    AppendU8(&bytes, 3);
    AppendU8(&bytes, 0);
    AppendU8(&bytes, 1);
    AppendU8(&bytes, 2);
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    EXPECT_FALSE(HasCode(r, Engine::AssetImport::kCodeVertexColorDropped));
    ASSERT_EQ(r.mesh.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(r.mesh.vertices[1].position[0], 1.0f);
    EXPECT_TRUE(r.mesh.vertices[0].flags &
                Engine::AssetImport::kVertexFlagColorValid);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].color[0], 1.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].color[1], 0.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].color[3], 1.0f);
    EXPECT_EQ(r.mesh.indices.size(), 3u);
}

TEST(PlyParserTest, BinaryBigEndianDoublesWithExtraElement) {
    std::vector<uint8_t> bytes = BytesOf(
        "ply\r\n"
        "format binary_big_endian 1.0\n"
        "element vertex 3\n"
        "property double x\n"
        "property double y\n"
        "property double z\n"
        "element edge 2\n"
        "property int vertex1\n"
        "property int vertex2\n"
        "element face 1\n"
        "property list uchar int32 vertex_index\n"
        "end_header\n");
    const double verts[3][3] = {{0, 0, 0}, {0, 2, 0}, {0, 0, 3}};
    for (const auto& v : verts)
        for (double c : v) AppendF64(&bytes, c, true);
    // edge element (2 rows of 2 int32 BE) must be skipped correctly.
    for (int i = 0; i < 4; ++i) AppendU32BE(&bytes, static_cast<uint32_t>(i));
    AppendU8(&bytes, 3);
    AppendU32BE(&bytes, 0);
    AppendU32BE(&bytes, 1);
    AppendU32BE(&bytes, 2);
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.vertices.size(), 3u);
    EXPECT_FLOAT_EQ(r.mesh.vertices[1].position[1], 2.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[2].position[2], 3.0f);
    EXPECT_EQ(r.mesh.indices.size(), 3u);
}

TEST(PlyParserTest, BadMagicAndStructureFailClosed) {
    const ImportResult bad = Parse(BytesOf("not a ply file at all"));
    EXPECT_FALSE(bad.ok);
    EXPECT_TRUE(HasCode(bad, Engine::AssetImport::kCodePlyBadMagic));

    const ImportResult noHeader = Parse(BytesOf("ply\nformat ascii 1.0\n"));
    EXPECT_FALSE(noHeader.ok);
    EXPECT_TRUE(HasCode(noHeader, Engine::AssetImport::kCodePlyStructure));

    const ImportResult noZ = Parse(BytesOf(
        "ply\nformat ascii 1.0\nelement vertex 1\n"
        "property float x\nproperty float y\n"
        "element face 1\nproperty list uchar int vertex_indices\n"
        "end_header\n0 0\n3 0 0 0\n"));
    EXPECT_FALSE(noZ.ok);
    EXPECT_TRUE(HasCode(noZ, Engine::AssetImport::kCodePlyStructure));
}

TEST(PlyParserTest, OutOfRangeAndDegenerateFacesFailClosed) {
    const std::string head =
        "ply\nformat ascii 1.0\nelement vertex 3\n"
        "property float x\nproperty float y\nproperty float z\n"
        "element face 1\nproperty list uchar int vertex_indices\n"
        "end_header\n0 0 0\n1 0 0\n0 1 0\n";
    const ImportResult oor = Parse(BytesOf(head + "3 0 1 7\n"));
    EXPECT_FALSE(oor.ok);
    EXPECT_TRUE(HasCode(oor, Engine::AssetImport::kCodePlyIndexOutOfRange));

    const ImportResult deg = Parse(BytesOf(head + "2 0 1\n"));
    EXPECT_FALSE(deg.ok);
    EXPECT_TRUE(HasCode(deg, Engine::AssetImport::kCodePlyFaceDegenerate));
}

TEST(PlyParserTest, ZeroAreaFaceWithoutNormalsFallsBackToPlusZ) {
    // Collinear positions: 3 indices but zero area. The flat-shading
    // path must emit the +Z fallback normal (OBJ/glTF policy), not a
    // zero normal with the valid flag clear.
    const ImportResult r = Parse(BytesOf(
        "ply\nformat ascii 1.0\nelement vertex 3\n"
        "property float x\nproperty float y\nproperty float z\n"
        "element face 1\nproperty list uchar int vertex_indices\n"
        "end_header\n0 0 0\n1 0 0\n2 0 0\n3 0 1 2\n"));
    ASSERT_TRUE(r.ok);
    ASSERT_EQ(r.mesh.vertices.size(), 3u);
    for (const auto& v : r.mesh.vertices) {
        EXPECT_TRUE(v.flags &
                    Engine::AssetImport::kVertexFlagNormalValid);
        EXPECT_FLOAT_EQ(v.normal[0], 0.0f);
        EXPECT_FLOAT_EQ(v.normal[1], 0.0f);
        EXPECT_FLOAT_EQ(v.normal[2], 1.0f);
    }
}

TEST(PlyParserTest, TruncatedBinaryFailsClosed) {
    std::vector<uint8_t> bytes = BytesOf(
        "ply\nformat binary_little_endian 1.0\nelement vertex 3\n"
        "property float x\nproperty float y\nproperty float z\n"
        "element face 1\nproperty list uchar uint8 vertex_indices\n"
        "end_header\n");
    AppendF32(&bytes, 0.0f, false); // only one vertex of three
    const ImportResult r = Parse(bytes);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasCode(r, Engine::AssetImport::kCodePlyStructure));
}

} // namespace
