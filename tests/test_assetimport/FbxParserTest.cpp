#include "AssetImport/FbxParser.h"
#include "AssetImport/ImportDiagnostic.h"
#include "FbxInflateVectors.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

using Engine::AssetImport::FbxParser;
using Engine::AssetImport::ImportResult;

void AppendU32(std::vector<uint8_t>* out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out->push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void AppendU64(std::vector<uint8_t>* out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out->push_back(static_cast<uint8_t>(v >> (8 * i)));
}
void AppendI64(std::vector<uint8_t>* out, int64_t v) {
    AppendU64(out, static_cast<uint64_t>(v));
}
void AppendF64(std::vector<uint8_t>* out, double v) {
    uint64_t bits = 0;
    std::memcpy(&bits, &v, 8);
    AppendU64(out, bits);
}
void AppendF32(std::vector<uint8_t>* out, float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    AppendU32(out, bits);
}

std::vector<uint8_t> StringProp(const std::string& value) {
    std::vector<uint8_t> out;
    out.push_back('S');
    AppendU32(&out, static_cast<uint32_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
    return out;
}

std::vector<uint8_t> DoubleScalarProp(double value) {
    std::vector<uint8_t> out;
    out.push_back('D');
    AppendF64(&out, value);
    return out;
}

std::vector<uint8_t> Int64Prop(int64_t value) {
    std::vector<uint8_t> out;
    out.push_back('L');
    AppendI64(&out, value);
    return out;
}

std::vector<uint8_t> DoubleArrayProp(const std::vector<double>& values) {
    std::vector<uint8_t> out;
    out.push_back('d');
    AppendU32(&out, static_cast<uint32_t>(values.size()));
    AppendU32(&out, 0);
    AppendU32(&out, static_cast<uint32_t>(values.size() * 8));
    for (double v : values) AppendF64(&out, v);
    return out;
}

std::vector<uint8_t> FloatArrayProp(const std::vector<float>& values) {
    std::vector<uint8_t> out;
    out.push_back('f');
    AppendU32(&out, static_cast<uint32_t>(values.size()));
    AppendU32(&out, 0);
    AppendU32(&out, static_cast<uint32_t>(values.size() * 4));
    for (float v : values) AppendF32(&out, v);
    return out;
}

std::vector<uint8_t> CompressedDoubleArrayProp(const uint8_t* zlibBytes,
                                               size_t zlibSize,
                                               uint32_t count) {
    std::vector<uint8_t> out;
    out.push_back('d');
    AppendU32(&out, count);
    AppendU32(&out, 1);
    AppendU32(&out, static_cast<uint32_t>(zlibSize));
    out.insert(out.end(), zlibBytes, zlibBytes + zlibSize);
    return out;
}

std::vector<uint8_t> CompressedFloatArrayProp(const uint8_t* zlibBytes,
                                              size_t zlibSize, uint32_t count) {
    std::vector<uint8_t> out;
    out.push_back('f');
    AppendU32(&out, count);
    AppendU32(&out, 1);
    AppendU32(&out, static_cast<uint32_t>(zlibSize));
    out.insert(out.end(), zlibBytes, zlibBytes + zlibSize);
    return out;
}

std::vector<uint8_t> Int64ArrayProp(const std::vector<int64_t>& values) {
    std::vector<uint8_t> out;
    out.push_back('l');
    AppendU32(&out, static_cast<uint32_t>(values.size()));
    AppendU32(&out, 0);
    AppendU32(&out, static_cast<uint32_t>(values.size() * 8));
    for (int64_t v : values) AppendI64(&out, v);
    return out;
}

std::vector<uint8_t> IntArrayProp(const std::vector<int32_t>& values) {
    std::vector<uint8_t> out;
    out.push_back('i');
    AppendU32(&out, static_cast<uint32_t>(values.size()));
    AppendU32(&out, 0);
    AppendU32(&out, static_cast<uint32_t>(values.size() * 4));
    for (int32_t v : values) AppendU32(&out, static_cast<uint32_t>(v));
    return out;
}

struct NodeSpec {
    std::string name;
    std::vector<std::vector<uint8_t>> props;
    std::vector<NodeSpec> children;
};

size_t NodeSize(const NodeSpec& node, bool wide) {
    size_t size = (wide ? 25 : 13) + node.name.size();
    for (const auto& p : node.props) size += p.size();
    for (const auto& c : node.children) size += NodeSize(c, wide);
    return size + (wide ? 25 : 13);
}

void WriteHeader(std::vector<uint8_t>* out, bool wide, uint64_t end,
                 uint64_t numProps, uint64_t propLen, uint8_t nameLen) {
    if (wide) {
        AppendU64(out, end);
        AppendU64(out, numProps);
        AppendU64(out, propLen);
    } else {
        AppendU32(out, static_cast<uint32_t>(end));
        AppendU32(out, static_cast<uint32_t>(numProps));
        AppendU32(out, static_cast<uint32_t>(propLen));
    }
    out->push_back(nameLen);
}

void WriteNode(std::vector<uint8_t>* out, const NodeSpec& node, bool wide) {
    const size_t start = out->size();
    uint64_t propLen = 0;
    for (const auto& p : node.props) propLen += p.size();
    WriteHeader(out, wide, start + NodeSize(node, wide), node.props.size(),
                propLen, static_cast<uint8_t>(node.name.size()));
    out->insert(out->end(), node.name.begin(), node.name.end());
    for (const auto& p : node.props) out->insert(out->end(), p.begin(), p.end());
    for (const auto& child : node.children) WriteNode(out, child, wide);
    WriteHeader(out, wide, 0, 0, 0, 0);
}

std::vector<uint8_t> BuildFbx(bool wide, uint32_t version,
                              const std::vector<NodeSpec>& roots) {
    std::vector<uint8_t> out;
    const std::string magic = "Kaydara FBX Binary  ";
    out.insert(out.end(), magic.begin(), magic.end());
    out.push_back(0);
    out.push_back(0x1A);
    out.push_back(0);
    AppendU32(&out, version);
    for (const auto& root : roots) WriteNode(&out, root, wide);
    WriteHeader(&out, wide, 0, 0, 0, 0);
    return out;
}

NodeSpec GeometryNode(std::vector<uint8_t> verticesProp,
                      std::vector<int32_t> polygonIndex,
                      const NodeSpec* normalLayer = nullptr,
                      const NodeSpec* uvLayer = nullptr) {
    NodeSpec geom;
    geom.name = "Geometry";
    std::string named = "Mesh";
    named.push_back('\0');
    named.push_back('\x01');
    named += "Geometry";
    geom.props = {StringProp(named), Int64Prop(12345)};
    geom.children.push_back(
        NodeSpec{"Vertices", {std::move(verticesProp)}, {}});
    geom.children.push_back(
        NodeSpec{"PolygonVertexIndex", {IntArrayProp(polygonIndex)}, {}});
    if (normalLayer) geom.children.push_back(*normalLayer);
    if (uvLayer) geom.children.push_back(*uvLayer);
    return geom;
}

ImportResult Parse(std::vector<uint8_t> bytes) {
    return FbxParser::ParseFbx(std::move(bytes));
}

bool HasCode(const ImportResult& r, const char* code) {
    for (const auto& d : r.diagnostics)
        if (d.code == code) return true;
    return false;
}

// One-bone skin plus a single X translation curve with the given
// AnimationCurve children; shared by the KeyAttr curve tests below.
std::vector<uint8_t> BuildBoneAnimFbx(
    const std::vector<NodeSpec>& curveChildren) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec skin{"Deformer", {Int64Prop(900), StringProp("Skin")}, {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Lcl Translation"),
                             StringProp("Lcl Translation"), StringProp("A"),
                             DoubleScalarProp(0), DoubleScalarProp(2),
                             DoubleScalarProp(5)},
                            {}}}}}};
    NodeSpec curveX{"AnimationCurve",
                    {Int64Prop(931), StringProp("AnimCurve")},
                    curveChildren};
    NodeSpec transNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {curveX}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345), conn("OO", 901, 900),
         conn("OP", 910, 901, "TransformLink"), conn("OO", 921, 920),
         conn("OO", 930, 921), conn("OP", 930, 910, "Lcl Translation"),
         conn("OP", 931, 930, "d|X")}};
    return BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                  {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                {0, 1, -3}),
                   skin, clusterBone0, boneModel0, stack, layer, transNode}},
         connections});
}

// Two-axis variant of BuildBoneAnimFbx: X and Y translation curves on
// the same bone. The union of both axes' key times drives baking, so
// giving Y keys outside X's range samples X through its extrapolation.
std::vector<uint8_t> BuildTwoAxisAnimFbx(
    const std::vector<NodeSpec>& curveXChildren,
    const std::vector<NodeSpec>& curveYChildren) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec skin{"Deformer", {Int64Prop(900), StringProp("Skin")}, {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Lcl Translation"),
                             StringProp("Lcl Translation"), StringProp("A"),
                             DoubleScalarProp(0), DoubleScalarProp(2),
                             DoubleScalarProp(5)},
                            {}}}}}};
    NodeSpec curveX{"AnimationCurve",
                    {Int64Prop(931), StringProp("AnimCurve")},
                    curveXChildren};
    NodeSpec curveY{"AnimationCurve",
                    {Int64Prop(932), StringProp("AnimCurve")},
                    curveYChildren};
    NodeSpec transNodeX{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {curveX}};
    NodeSpec transNodeY{
        "AnimationCurveNode",
        {Int64Prop(933), StringProp("AnimCurveNode")},
        {curveY}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345), conn("OO", 901, 900),
         conn("OP", 910, 901, "TransformLink"), conn("OO", 921, 920),
         conn("OO", 930, 921), conn("OO", 933, 921),
         conn("OP", 930, 910, "Lcl Translation"),
         conn("OP", 933, 910, "Lcl Translation"),
         conn("OP", 931, 930, "d|X"), conn("OP", 932, 933, "d|Y")}};
    return BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                  {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                {0, 1, -3}),
                   skin, clusterBone0, boneModel0, stack, layer,
                   transNodeX, transNodeY}},
         connections});
}

// KeyAttrDataFloat weight packing: low 16 bits right weight, high 16
// bits next-left weight, each in 1/10000 units, reinterpreted as float.
float PackedWeightFloat(uint32_t rightW, uint32_t nextLeftW) {
    const uint32_t bits = (nextLeftW << 16) | rightW;
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

uint32_t FloatBits(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

} // namespace

TEST(FbxParserTest, BinaryV7400RawDoublesTriangle) {
    auto bytes = BuildFbx(false, 7400,
                          {NodeSpec{"Objects", {},
                                    {GeometryNode(
                                        DoubleArrayProp({-1, 0, 0, 2, 1, 0, 0,
                                                         -2, 3}),
                                        {0, 1, -3})}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].code + " " +
                                    r.diagnostics[0].message + " @" +
                                    r.diagnostics[0].location);
    ASSERT_EQ(r.mesh.vertices.size(), 3u);
    EXPECT_EQ(r.mesh.indices.size(), 3u);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].position[0], -1.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[1].position[0], 2.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[2].position[1], -2.0f);
    EXPECT_EQ(r.mesh.primitives.size(), 1u);
    EXPECT_EQ(r.mesh.primitives[0].nodeName, "Mesh");
}

TEST(FbxParserTest, BinaryV7500CompressedFloatsAndQuadFan) {
    NodeSpec normalLayer{"LayerElementNormal", {},
                         {NodeSpec{"Normals",
                                   {FloatArrayProp({0, 0, 1, 0, 0, 1, 0, 0, 1,
                                                   0, 0, 1})},
                                   {}},
                          NodeSpec{"NormalIndex", {IntArrayProp({0, 1, 2, 3})},
                                   {}}}};
    NodeSpec uvLayer{"LayerElementUV", {},
                     {NodeSpec{"UV",
                               {FloatArrayProp({0, 0, 1, 0, 1, 1, 0, 1})}, {}},
                      NodeSpec{"UVIndex", {IntArrayProp({0, 1, 2, 3})}, {}}}};
    auto quad = GeometryNode(FloatArrayProp({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}),
                             {0, 1, 2, -4}, &normalLayer, &uvLayer);
    auto compressed = GeometryNode(
        CompressedDoubleArrayProp(kFbxVecDoublesZlib,
                                  sizeof(kFbxVecDoublesZlib), 9),
        {0, 1, -3});
    auto bytes = BuildFbx(true, 7500,
                          {NodeSpec{"Objects", {}, {quad, compressed}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].code + " " +
                                    r.diagnostics[0].message + " @" +
                                    r.diagnostics[0].location);
    // Quad dedupes to 4 vertices with 6 indices; compressed triangle adds 3.
    ASSERT_GE(r.mesh.vertices.size(), 7u);
    EXPECT_EQ(r.mesh.primitives.size(), 2u);
    EXPECT_EQ(r.mesh.primitives[0].indexCount, 6u);
    // UV flipped (v' = 1 - v): corner 2 uv (1,1) -> (1,0).
    bool sawFlippedUv = false;
    int normalFlagged = 0;
    for (const auto& v : r.mesh.vertices) {
        if (v.flags & Engine::AssetImport::kVertexFlagUvValid &&
            std::abs(v.uv0[0] - 1.0f) < 1e-6f &&
            std::abs(v.uv0[1]) < 1e-6f)
            sawFlippedUv = true;
        if (v.flags & Engine::AssetImport::kVertexFlagNormalValid)
            ++normalFlagged;
    }
    // Quad corners carry source normals; the compressed triangle has none
    // (computed flat normals are emitted without the valid flag).
    EXPECT_GE(normalFlagged, 4);
    EXPECT_TRUE(sawFlippedUv);
}

TEST(FbxParserTest, CompressedRandomFloatsRoundTripThroughInflate) {
    auto geom = GeometryNode(
        CompressedFloatArrayProp(kFbxVecFloatsZlib,
                                 sizeof(kFbxVecFloatsZlib), 300),
        [&] {
            std::vector<int32_t> idx;
            for (int32_t i = 0; i < 99; ++i) idx.push_back(i);
            idx.push_back(-100);
            return idx;
        }());
    auto bytes = BuildFbx(true, 7500, {NodeSpec{"Objects", {}, {geom}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].code + " " +
                                    r.diagnostics[0].message + " @" +
                                    r.diagnostics[0].location);
    ASSERT_FALSE(r.mesh.vertices.empty());
    EXPECT_NEAR(r.mesh.vertices[0].position[0], 2.788536f, 1e-3f);
    EXPECT_NEAR(r.mesh.vertices[0].position[1], -9.499785f, 1e-3f);
}

TEST(FbxParserTest, AsciiFbxGeometryAndMaterialParse) {
    const std::string text =
        "; FBX 7.4.0 project file\n"
        "FBXHeaderExtension:  {\n"
        "}\n"
        "Objects:  {\n"
        "    Geometry: 123, \"Mesh\", \"Mesh\" {\n"
        "        Vertices: *12 {\n"
        "            a: 0,0,0,1,0,0,1,1,0,0,1,0\n"
        "        }\n"
        "        PolygonVertexIndex: *4 {\n"
        "            a: 0,1,2,-4\n"
        "        }\n"
        "        LayerElementNormal: 0 {\n"
        "            Normals: *12 {\n"
        "                a: 0,0,1,0,0,1,0,0,1,0,0,1\n"
        "            }\n"
        "            NormalIndex: *4 {\n"
        "                a: 0,1,2,3\n"
        "            }\n"
        "        }\n"
        "    }\n"
        "    Material: 777, \"MatRed\", \"\" {\n"
        "        Properties70:  {\n"
        "            P: \"DiffuseColor\", \"ColorRGB\", \"Color\", 1,0,0\n"
        "            P: \"Opacity\", \"double\", \"Number\", 0.5\n"
        "        }\n"
        "    }\n"
        "}\n"
        "Connections:  {\n"
        "    C: \"OP\",777,123, \"Material::\"\n"
        "}\n";
    const ImportResult r =
        Parse(std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.vertices.size(), 4u);
    EXPECT_EQ(r.mesh.indices.size(), 6u);
    ASSERT_EQ(r.mesh.materials.size(), 1u);
    EXPECT_EQ(r.mesh.materials[0].name, "MatRed");
    EXPECT_FLOAT_EQ(r.mesh.materials[0].baseColorFactor[0], 1.0f);
    EXPECT_FLOAT_EQ(r.mesh.materials[0].baseColorFactor[3], 0.5f);
    EXPECT_EQ(r.mesh.materials[0].alphaMode,
              Engine::AssetImport::AlphaModeIR::Blend);
    ASSERT_EQ(r.mesh.primitives.size(), 1u);
    EXPECT_EQ(r.mesh.primitives[0].materialIndex, 0u);
}

TEST(FbxParserTest, NonFbxBytesAreRejected) {
    const std::string text = "this is not an fbx file at all";
    const ImportResult r =
        Parse(std::vector<uint8_t>(text.begin(), text.end()));
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(HasCode(r, Engine::AssetImport::kCodeFbxBadMagic));
}

TEST(FbxParserTest, BinaryMaterialsConnectToGeometry) {
    NodeSpec material{"Material",
                      {StringProp(std::string("MatBlue") + '\0' + '\x01' +
                                      "Material"),
                       Int64Prop(777)},
                      {NodeSpec{"Properties70", {},
                                {NodeSpec{"P",
                                           {StringProp("DiffuseColor"),
                                            StringProp("ColorRGB"),
                                            StringProp("Color"),
                                            DoubleScalarProp(0),
                                            DoubleScalarProp(0),
                                            DoubleScalarProp(1)},
                                           {}},
                                 NodeSpec{"P",
                                           {StringProp("Metallic"),
                                            StringProp("double"),
                                            StringProp("Number"),
                                            DoubleScalarProp(0.25)},
                                           {}}}}}};
    NodeSpec connections{"Connections", {},
                         {NodeSpec{"C",
                                    {StringProp("OP"), Int64Prop(777),
                                     Int64Prop(12345),
                                     StringProp("Material::")},
                                    {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                  {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                {0, 1, -3}),
                   material}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.materials.size(), 1u);
    EXPECT_EQ(r.mesh.materials[0].name, "MatBlue");
    EXPECT_FLOAT_EQ(r.mesh.materials[0].baseColorFactor[2], 1.0f);
    EXPECT_FLOAT_EQ(r.mesh.materials[0].metallicFactor, 0.25f);
    ASSERT_EQ(r.mesh.primitives.size(), 1u);
    EXPECT_EQ(r.mesh.primitives[0].materialIndex, 0u);
}

TEST(FbxParserTest, BinaryTextureReferenceFillsBaseColorSlot) {
    NodeSpec material{"Material",
                      {StringProp(std::string("MatBlue") + '\0' + '\x01' +
                                      "Material"),
                       Int64Prop(777)},
                      {}};
    NodeSpec texture{"Texture",
                     {Int64Prop(555),
                      StringProp(std::string("wood") + '\0' + '\x01' +
                                  "Texture")},
                     {NodeSpec{"FileName",
                               {StringProp("textures\\wood.png")}, {}},
                      NodeSpec{"Properties70", {},
                               {NodeSpec{"P",
                                         {StringProp("UVTranslation"),
                                          StringProp("UVTranslation"),
                                          StringProp("A"),
                                          DoubleScalarProp(0.25),
                                          DoubleScalarProp(0.5)},
                                         {}},
                                NodeSpec{"P",
                                         {StringProp("UVScaling"),
                                          StringProp("UVScaling"),
                                          StringProp("A"),
                                          DoubleScalarProp(2.0),
                                          DoubleScalarProp(3.0)},
                                         {}}}}}};
    NodeSpec connections{"Connections", {},
                         {NodeSpec{"C",
                                  {StringProp("OP"), Int64Prop(777),
                                   Int64Prop(12345), StringProp("Material::")},
                                  {}},
                          NodeSpec{"C",
                                   {StringProp("OP"), Int64Prop(555),
                                    Int64Prop(777),
                                    StringProp("DiffuseColor")},
                                   {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                  {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                {0, 1, -3}),
                   material, texture}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.materials.size(), 1u);
    EXPECT_TRUE(r.mesh.materials[0].baseColor.present);
    EXPECT_EQ(r.mesh.materials[0].baseColor.imageIndex, 0u);
    // FBX placement converted into engine UV space (V-flip aware):
    // offset=(tx, 1-sy-ty)=(0.25,-2.5), scale=(2,3).
    ASSERT_TRUE(r.mesh.materials[0].baseColor.hasUvTransform);
    EXPECT_FLOAT_EQ(r.mesh.materials[0].baseColor.uvOffset[0], 0.25f);
    EXPECT_FLOAT_EQ(r.mesh.materials[0].baseColor.uvOffset[1], -2.5f);
    EXPECT_FLOAT_EQ(r.mesh.materials[0].baseColor.uvScale[0], 2.0f);
    EXPECT_FLOAT_EQ(r.mesh.materials[0].baseColor.uvScale[1], 3.0f);
    // Raw parser output leaves resolvedAssetPath to the commit flow.
    EXPECT_TRUE(r.mesh.materials[0].baseColor.resolvedAssetPath.empty());
    ASSERT_EQ(r.mesh.images.size(), 1u);
    EXPECT_EQ(r.mesh.images[0].uri, "textures/wood.png");
    ASSERT_EQ(r.mesh.primitives.size(), 1u);
    EXPECT_EQ(r.mesh.primitives[0].materialIndex, 0u);
}

TEST(FbxParserTest, BinarySecondUvLayerFillsUv1) {
    NodeSpec uvLayer1{"LayerElementUV", {},
                      {NodeSpec{"UV",
                                {FloatArrayProp({0, 0, 1, 0, 1, 1, 0, 1})}, {}},
                       NodeSpec{"UVIndex", {IntArrayProp({0, 1, 2, 3})}, {}}}};
    NodeSpec uvLayer2{"LayerElementUV", {},
                      {NodeSpec{"UV",
                                {FloatArrayProp({0, 1, 1, 1, 0, 0, 0, 0})}, {}},
                       NodeSpec{"UVIndex", {IntArrayProp({3, 2, 1, 0})}, {}}}};
    auto quad = GeometryNode(FloatArrayProp({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}),
                             {0, 1, 2, -4}, nullptr, &uvLayer1);
    quad.children.push_back(uvLayer2);
    auto bytes = BuildFbx(false, 7400,
                          {NodeSpec{"Objects", {}, {quad}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].code + " " +
                                    r.diagnostics[0].message);
    ASSERT_GE(r.mesh.vertices.size(), 4u);
    bool sawUv1 = false;
    for (const auto& v : r.mesh.vertices) {
        EXPECT_TRUE(v.flags & Engine::AssetImport::kVertexFlagUvValid);
        if (v.flags & Engine::AssetImport::kVertexFlagUv2Valid) {
            sawUv1 = true;
            // Second layer values are corners of the unit square; any
            // emitted vertex must carry one of them (V-flipped).
            EXPECT_LE(v.uv1[0], 1.0f);
            EXPECT_LE(v.uv1[1], 1.0f);
        }
    }
    EXPECT_TRUE(sawUv1);
    // Corner 0 uses uv1 index 3 -> source (0,0) -> flipped (0,1).
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].uv1[0], 0.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].uv1[1], 1.0f);
}

TEST(FbxParserTest, BinaryThirdUvLayerFillsUv2) {
    NodeSpec uvLayer1{"LayerElementUV", {},
                      {NodeSpec{"UV",
                                {FloatArrayProp({0, 0, 1, 0, 1, 1, 0, 1})}, {}},
                       NodeSpec{"UVIndex", {IntArrayProp({0, 1, 2, 3})}, {}}}};
    NodeSpec uvLayer2{"LayerElementUV", {},
                      {NodeSpec{"UV",
                                {FloatArrayProp({0, 1, 1, 1, 0, 0, 0, 0})}, {}},
                       NodeSpec{"UVIndex", {IntArrayProp({3, 2, 1, 0})}, {}}}};
    NodeSpec uvLayer3{"LayerElementUV", {},
                      {NodeSpec{"UV",
                                {FloatArrayProp(
                                    {0, 0, 0.5f, 0.5f, 0.25f, 0.75f, 1, 0})},
                                {}},
                       NodeSpec{"UVIndex", {IntArrayProp({2, 1, 0, 3})}, {}}}};
    auto quad = GeometryNode(FloatArrayProp({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}),
                             {0, 1, 2, -4}, nullptr, &uvLayer1);
    quad.children.push_back(uvLayer2);
    quad.children.push_back(uvLayer3);
    auto bytes = BuildFbx(false, 7400,
                          {NodeSpec{"Objects", {}, {quad}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].code + " " +
                                    r.diagnostics[0].message);
    ASSERT_GE(r.mesh.vertices.size(), 4u);
    bool sawUv2 = false;
    for (const auto& v : r.mesh.vertices)
        if (v.flags & Engine::AssetImport::kVertexFlagUv3Valid) sawUv2 = true;
    EXPECT_TRUE(sawUv2);
    // Corner 0 uses third-layer index 2 -> (0.25,0.75) -> flipped (0.25,0.25).
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].uv2[0], 0.25f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].uv2[1], 0.25f);
    // The second layer still fills uv1 on the same vertex.
    EXPECT_TRUE(r.mesh.vertices[0].flags &
                Engine::AssetImport::kVertexFlagUv2Valid);
}

TEST(FbxParserTest, BinaryTangentBinormalLayersFillTangentAndHandedness) {
    NodeSpec normalLayer{"LayerElementNormal", {},
                         {NodeSpec{"Normals",
                                  {FloatArrayProp({0, 0, 1})}, {}},
                          NodeSpec{"NormalIndex",
                                   {IntArrayProp({0, 0, 0, 0})}, {}}}};
    NodeSpec tangentLayer{"LayerElementTangent", {},
                          {NodeSpec{"Tangents",
                                   {FloatArrayProp({1, 0, 0})}, {}},
                           NodeSpec{"TangentIndex",
                                    {IntArrayProp({0, 0, 0, 0})}, {}}}};
    // Binormal 0 = (0,-1,0) opposes cross(N,T)=(0,1,0): negative
    // handedness. Binormal 1 = (0,1,0): positive.
    NodeSpec binormalLayer{"LayerElementBinormal", {},
                           {NodeSpec{"Binormals",
                                    {FloatArrayProp({0, -1, 0, 0, 1, 0})}, {}},
                            NodeSpec{"BinormalIndex",
                                     {IntArrayProp({0, 1, 0, 1})}, {}}}};
    auto quad = GeometryNode(FloatArrayProp({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}),
                             {0, 1, 2, -4}, &normalLayer);
    quad.children.push_back(tangentLayer);
    quad.children.push_back(binormalLayer);
    auto bytes = BuildFbx(false, 7400,
                          {NodeSpec{"Objects", {}, {quad}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].code + " " +
                                    r.diagnostics[0].message);
    ASSERT_GE(r.mesh.vertices.size(), 4u);
    const auto& v0 = r.mesh.vertices[0];
    EXPECT_TRUE(v0.flags & Engine::AssetImport::kVertexFlagTangentValid);
    EXPECT_FLOAT_EQ(v0.tangent[0], 1.0f);
    EXPECT_FLOAT_EQ(v0.tangent[1], 0.0f);
    EXPECT_FLOAT_EQ(v0.tangent[2], 0.0f);
    EXPECT_FLOAT_EQ(v0.normal[2], 1.0f);
    EXPECT_TRUE(v0.flags &
                Engine::AssetImport::kVertexFlagTangentNegHanded);
    const auto& v1 = r.mesh.vertices[1];
    EXPECT_TRUE(v1.flags & Engine::AssetImport::kVertexFlagTangentValid);
    EXPECT_EQ(v1.flags & Engine::AssetImport::kVertexFlagTangentNegHanded,
              0u);
}

TEST(FbxParserTest, AsciiVideoTextureReferenceFillsNormalSlot) {
    const std::string text =
        "; FBX 7.4.0 project file\n"
        "Objects:  {\n"
        "    Geometry: 123, \"Mesh\", \"Mesh\" {\n"
        "        Vertices: *9 {\n"
        "            a: 0,0,0,1,0,0,0,1,0\n"
        "        }\n"
        "        PolygonVertexIndex: *3 {\n"
        "            a: 0,1,-3\n"
        "        }\n"
        "    }\n"
        "    Material: 777, \"Mat\", \"\" {\n"
        "    }\n"
        "    Texture: 555, \"nrm\", \"\" {\n"
        "    }\n"
        "    Video: 556, \"vid\", \"\" {\n"
        "        Type: \"Video\"\n"
        "        FileName: \"textures/nrm.png\"\n"
        "    }\n"
        "}\n"
        "Connections:  {\n"
        "    C: \"OO\",556,555\n"
        "    C: \"OP\",555,777, \"NormalMap\"\n"
        "    C: \"OP\",777,123, \"Material::\"\n"
        "}\n";
    const ImportResult r =
        Parse(std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.materials.size(), 1u);
    EXPECT_TRUE(r.mesh.materials[0].normal.present);
    EXPECT_EQ(r.mesh.materials[0].normal.imageIndex, 0u);
    ASSERT_EQ(r.mesh.images.size(), 1u);
    EXPECT_EQ(r.mesh.images[0].uri, "textures/nrm.png");
}

TEST(FbxParserTest, EmbeddedVideoMediaWarnsAndStaysUntextured) {
    NodeSpec material{"Material",
                      {StringProp(std::string("Mat") + '\0' + '\x01' +
                                      "Material"),
                       Int64Prop(777)},
                      {}};
    NodeSpec texture{"Texture",
                     {Int64Prop(555),
                      StringProp(std::string("tex") + '\0' + '\x01' +
                                  "Texture")},
                     {}};
    NodeSpec video{"Video",
                   {Int64Prop(556),
                    StringProp(std::string("vid") + '\0' + '\x01' + "Video")},
                   {NodeSpec{"Content", {}, {}}}};
    NodeSpec connections{"Connections", {},
                         {NodeSpec{"C",
                                  {StringProp("OO"), Int64Prop(556),
                                   Int64Prop(555)},
                                  {}},
                          NodeSpec{"C",
                                   {StringProp("OP"), Int64Prop(555),
                                    Int64Prop(777),
                                    StringProp("DiffuseColor")},
                                   {}},
                          NodeSpec{"C",
                                   {StringProp("OP"), Int64Prop(777),
                                    Int64Prop(12345),
                                    StringProp("Material::")},
                                   {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                  {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                {0, 1, -3}),
                   material, texture, video}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    EXPECT_TRUE(HasCode(r, Engine::AssetImport::kCodeFbxUnsupported));
    ASSERT_EQ(r.mesh.materials.size(), 1u);
    EXPECT_FALSE(r.mesh.materials[0].baseColor.present);
    EXPECT_TRUE(r.mesh.images.empty());
}

TEST(FbxParserTest, EmbeddedVideoMediaBytesBecomeImage) {
    NodeSpec material{"Material",
                      {StringProp(std::string("Mat") + '\0' + '\x01' +
                                      "Material"),
                       Int64Prop(777)},
                      {}};
    NodeSpec texture{"Texture",
                     {Int64Prop(555),
                      StringProp(std::string("tex") + '\0' + '\x01' +
                                  "Texture")},
                     {}};
    // 'c' array prop: header (count, encoding=0, byteLength) + payload
    // (PNG magic + marker bytes).
    const std::vector<uint8_t> payload = {0x89, 0x50, 0x4E, 0x47,
                                          0x0D, 0x0A, 0x1A, 0x0A,
                                          0xDE, 0xAD, 0xBE, 0xEF};
    std::vector<uint8_t> contentProp;
    contentProp.push_back('c');
    AppendU32(&contentProp, static_cast<uint32_t>(payload.size()));
    AppendU32(&contentProp, 0);
    AppendU32(&contentProp, static_cast<uint32_t>(payload.size()));
    contentProp.insert(contentProp.end(), payload.begin(), payload.end());
    NodeSpec video{"Video",
                   {Int64Prop(556),
                    StringProp(std::string("vid") + '\0' + '\x01' + "Video")},
                   {NodeSpec{"FileName",
                             {StringProp("textures/diffuse.png")}, {}},
                    NodeSpec{"Content", {contentProp}, {}}}};
    NodeSpec connections{"Connections", {},
                         {NodeSpec{"C",
                                  {StringProp("OO"), Int64Prop(556),
                                   Int64Prop(555)},
                                  {}},
                          NodeSpec{"C",
                                   {StringProp("OP"), Int64Prop(555),
                                    Int64Prop(777),
                                    StringProp("DiffuseColor")},
                                   {}},
                          NodeSpec{"C",
                                   {StringProp("OP"), Int64Prop(777),
                                    Int64Prop(12345),
                                    StringProp("Material::")},
                                   {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    material, texture, video}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    EXPECT_FALSE(HasCode(r, Engine::AssetImport::kCodeFbxUnsupported));
    ASSERT_EQ(r.mesh.materials.size(), 1u);
    EXPECT_TRUE(r.mesh.materials[0].baseColor.present);
    ASSERT_EQ(r.mesh.images.size(), 1u);
    EXPECT_TRUE(r.mesh.images[0].uri.empty());
    EXPECT_EQ(r.mesh.images[0].mimeType, "image/png");
    ASSERT_EQ(r.mesh.imageBytes.size(), 1u);
    EXPECT_EQ(r.mesh.imageBytes[0], payload);
}

TEST(FbxParserTest, CompressedEmbeddedVideoMediaInflates) {
    NodeSpec material{"Material",
                      {StringProp(std::string("Mat") + '\0' + '\x01' +
                                      "Material"),
                       Int64Prop(777)},
                      {}};
    NodeSpec texture{"Texture",
                     {Int64Prop(555),
                      StringProp(std::string("tex") + '\0' + '\x01' +
                                  "Texture")},
                     {}};
    const std::vector<uint8_t> payload = {0x89, 0x50, 0x4E, 0x47,
                                          0x0D, 0x0A, 0x1A, 0x0A,
                                          0xDE, 0xAD, 0xBE, 0xEF};
    // Minimal zlib stream: header + one final stored block + Adler32.
    std::vector<uint8_t> zlibBytes = {0x78, 0x01, 0x01};
    const uint16_t len = static_cast<uint16_t>(payload.size());
    const uint16_t nlen = static_cast<uint16_t>(~len);
    for (int i = 0; i < 2; ++i)
        zlibBytes.push_back(static_cast<uint8_t>(len >> (8 * i)));
    for (int i = 0; i < 2; ++i)
        zlibBytes.push_back(static_cast<uint8_t>(nlen >> (8 * i)));
    zlibBytes.insert(zlibBytes.end(), payload.begin(), payload.end());
    uint32_t a = 1, b = 0;
    for (uint8_t byte : payload) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    const uint32_t adler = (b << 16) | a;
    for (int i = 3; i >= 0; --i)
        zlibBytes.push_back(static_cast<uint8_t>(adler >> (8 * i)));
    std::vector<uint8_t> contentProp;
    contentProp.push_back('c');
    AppendU32(&contentProp, static_cast<uint32_t>(payload.size()));
    AppendU32(&contentProp, 1);
    AppendU32(&contentProp, static_cast<uint32_t>(zlibBytes.size()));
    contentProp.insert(contentProp.end(), zlibBytes.begin(), zlibBytes.end());
    NodeSpec video{"Video",
                   {Int64Prop(556),
                    StringProp(std::string("vid") + '\0' + '\x01' + "Video")},
                   {NodeSpec{"Content", {contentProp}, {}}}};
    NodeSpec connections{"Connections", {},
                         {NodeSpec{"C",
                                  {StringProp("OO"), Int64Prop(556),
                                   Int64Prop(555)},
                                  {}},
                          NodeSpec{"C",
                                   {StringProp("OP"), Int64Prop(555),
                                    Int64Prop(777),
                                    StringProp("DiffuseColor")},
                                   {}},
                          NodeSpec{"C",
                                   {StringProp("OP"), Int64Prop(777),
                                    Int64Prop(12345),
                                    StringProp("Material::")},
                                   {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    material, texture, video}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    EXPECT_FALSE(HasCode(r, Engine::AssetImport::kCodeFbxUnsupported));
    ASSERT_EQ(r.mesh.materials.size(), 1u);
    EXPECT_TRUE(r.mesh.materials[0].baseColor.present);
    ASSERT_EQ(r.mesh.imageBytes.size(), 1u);
    EXPECT_EQ(r.mesh.imageBytes[0], payload);
}

TEST(FbxParserTest, BinaryBlendShapeBecomesStaticMorphTarget) {
    NodeSpec blend{
        "Deformer",
        {Int64Prop(950),
         StringProp(std::string("BS") + '\0' + '\x01' + "BlendShape")},
        {}};
    NodeSpec shape{
        "Deformer",
        {Int64Prop(951),
         StringProp(std::string("Smile") + '\0' + '\x01' + "Shape")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1, 2})}, {}},
         NodeSpec{"Vertices",
                  {DoubleArrayProp({0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                    2.0})},
                  {}},
         NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Weight"), StringProp("Weight"),
                             StringProp("A"), StringProp(""),
                             DoubleScalarProp(50.0)},
                            {}}}}}};
    NodeSpec connections{"Connections", {},
                         {NodeSpec{"C",
                                  {StringProp("OO"), Int64Prop(951),
                                   Int64Prop(950)},
                                  {}},
                          NodeSpec{"C",
                                   {StringProp("OO"), Int64Prop(950),
                                    Int64Prop(12345)},
                                   {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    blend, shape}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.morphTargets.size(), 1u);
    const auto& deltas = r.mesh.morphTargets[0].positionDeltas;
    ASSERT_EQ(deltas.size(), r.mesh.vertices.size());
    ASSERT_EQ(deltas.size(), 3u);
    EXPECT_FLOAT_EQ(deltas[0][0], 0.0f);
    EXPECT_FLOAT_EQ(deltas[0][1], 1.0f);
    EXPECT_FLOAT_EQ(deltas[0][2], 0.0f);
    EXPECT_FLOAT_EQ(deltas[1][0], 0.0f);
    EXPECT_FLOAT_EQ(deltas[1][1], 0.0f);
    EXPECT_FLOAT_EQ(deltas[2][1], -1.0f);
    EXPECT_FLOAT_EQ(deltas[2][2], 2.0f);
    ASSERT_EQ(r.mesh.morphDefaultWeights.size(), 1u);
    EXPECT_FLOAT_EQ(r.mesh.morphDefaultWeights[0], 0.5f);
}

TEST(FbxParserTest, BinaryModernBlendChannelAnimatesWeight) {
    constexpr int64_t kSec = 46186158000LL;
    NodeSpec shapeGeo{
        "Geometry",
        {StringProp(std::string("Smile") + '\0' + '\x01' + "Shape"),
         Int64Prop(960)},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1, 2})}, {}},
         NodeSpec{"Vertices",
                  {DoubleArrayProp({0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                    2.0})},
                  {}}}};
    NodeSpec channel{
        "Deformer",
        {Int64Prop(961),
         StringProp(std::string("Chan") + '\0' + '\x01' +
                    "BlendShapeChannel")},
        {NodeSpec{"FullWeights", {DoubleArrayProp({100.0})}, {}},
         NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("DeformPercent"),
                             StringProp("DeformPercent"), StringProp("A"),
                             StringProp(""), DoubleScalarProp(25.0)},
                            {}}}}}};
    NodeSpec blend{
        "Deformer",
        {Int64Prop(962),
         StringProp(std::string("BS") + '\0' + '\x01' + "BlendShape")},
        {}};
    NodeSpec curveNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {NodeSpec{"AnimationCurve",
                  {Int64Prop(931), StringProp("AnimCurve")},
                  {NodeSpec{"KeyTimeValues",
                            {Int64ArrayProp({0, kSec})}, {}},
                   NodeSpec{"KeyValueFloat",
                            {DoubleArrayProp({0.0, 100.0})}, {}}}}}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections", {},
        {conn("OO", 960, 961), conn("OO", 961, 962),
         conn("OO", 962, 12345), conn("OO", 921, 920),
         conn("OO", 930, 921), conn("OP", 930, 961, "DeformPercent"),
         conn("OP", 931, 930, "d")}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    shapeGeo, channel, blend, stack, layer, curveNode}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    // The Shape geometry must not become a second mesh primitive.
    ASSERT_EQ(r.mesh.vertices.size(), 3u);
    ASSERT_EQ(r.mesh.primitives.size(), 1u);
    ASSERT_EQ(r.mesh.morphTargets.size(), 1u);
    EXPECT_FLOAT_EQ(r.mesh.morphTargets[0].positionDeltas[0][1], 1.0f);
    ASSERT_EQ(r.mesh.morphDefaultWeights.size(), 1u);
    EXPECT_FLOAT_EQ(r.mesh.morphDefaultWeights[0], 0.25f);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& clip = r.mesh.animations[0];
    EXPECT_FLOAT_EQ(clip.duration, 1.0f);
    ASSERT_EQ(clip.morphTracks.size(), 1u);
    const auto& mtrack = clip.morphTracks[0];
    EXPECT_EQ(mtrack.target, 0);
    ASSERT_EQ(mtrack.keys.size(), 2u);
    EXPECT_FLOAT_EQ(mtrack.keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(mtrack.keys[0].value, 0.0f);
    EXPECT_FLOAT_EQ(mtrack.keys[1].time, 1.0f);
    EXPECT_FLOAT_EQ(mtrack.keys[1].value, 1.0f);
}

TEST(FbxParserTest, BinaryBlendShapeNormalsBecomeNormalDeltas) {
    NodeSpec shapeGeo{
        "Geometry",
        {StringProp(std::string("Smile") + '\0' + '\x01' + "Shape"),
         Int64Prop(960)},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1, 2})}, {}},
         NodeSpec{"Vertices",
                  {DoubleArrayProp({0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                    2.0})},
                  {}},
         NodeSpec{"Normals",
                  {DoubleArrayProp({1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0,
                                    1.0})},
                  {}}}};
    NodeSpec channel{
        "Deformer",
        {Int64Prop(961),
         StringProp(std::string("Chan") + '\0' + '\x01' +
                    "BlendShapeChannel")},
        {NodeSpec{"FullWeights", {DoubleArrayProp({100.0})}, {}}}};
    NodeSpec blend{
        "Deformer",
        {Int64Prop(962),
         StringProp(std::string("BS") + '\0' + '\x01' + "BlendShape")},
        {}};
    NodeSpec connections{
        "Connections", {},
        {NodeSpec{"C",
                  {StringProp("OO"), Int64Prop(960), Int64Prop(961)}, {}},
         NodeSpec{"C",
                  {StringProp("OO"), Int64Prop(961), Int64Prop(962)}, {}},
         NodeSpec{"C",
                  {StringProp("OO"), Int64Prop(962), Int64Prop(12345)},
                  {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    shapeGeo, channel, blend}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.morphTargets.size(), 1u);
    const auto& target = r.mesh.morphTargets[0];
    ASSERT_EQ(target.positionDeltas.size(), 3u);
    ASSERT_EQ(target.normalDeltas.size(), 3u);
    // Base flat normals are (0,0,1); deltas are shape minus base.
    EXPECT_FLOAT_EQ(target.normalDeltas[0][0], 1.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[0][1], 0.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[0][2], -1.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[1][0], 0.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[1][1], 1.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[1][2], -1.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[2][0], 0.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[2][1], 0.0f);
    EXPECT_FLOAT_EQ(target.normalDeltas[2][2], 0.0f);
}

TEST(FbxParserTest, BinaryBlendShapeTangentsBecomeTangentDeltas) {
    NodeSpec shapeGeo{
        "Geometry",
        {StringProp(std::string("Smile") + '\0' + '\x01' + "Shape"),
         Int64Prop(960)},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1, 2})}, {}},
         NodeSpec{"Vertices",
                  {DoubleArrayProp({0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                    2.0})},
                  {}},
         NodeSpec{"Tangents",
                  {DoubleArrayProp({0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 1.0, 0.0,
                                    0.0})},
                  {}}}};
    NodeSpec channel{
        "Deformer",
        {Int64Prop(961),
         StringProp(std::string("Chan") + '\0' + '\x01' +
                    "BlendShapeChannel")},
        {NodeSpec{"FullWeights", {DoubleArrayProp({100.0})}, {}}}};
    NodeSpec blend{
        "Deformer",
        {Int64Prop(962),
         StringProp(std::string("BS") + '\0' + '\x01' + "BlendShape")},
        {}};
    NodeSpec connections{
        "Connections", {},
        {NodeSpec{"C",
                  {StringProp("OO"), Int64Prop(960), Int64Prop(961)}, {}},
         NodeSpec{"C",
                  {StringProp("OO"), Int64Prop(961), Int64Prop(962)}, {}},
         NodeSpec{"C",
                  {StringProp("OO"), Int64Prop(962), Int64Prop(12345)},
                  {}}}};
    auto baseGeom = GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3});
    baseGeom.children.push_back(NodeSpec{
        "LayerElementTangent", {},
        {NodeSpec{"Tangents", {DoubleArrayProp({1.0, 0.0, 0.0})}, {}},
         NodeSpec{"TangentIndex", {IntArrayProp({0, 0, 0})}, {}}}});
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {}, {baseGeom, shapeGeo, channel, blend}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.morphTargets.size(), 1u);
    const auto& target = r.mesh.morphTargets[0];
    ASSERT_EQ(target.tangentDeltas.size(), 3u);
    // Base tangent is (1,0,0) on every vertex; deltas are shape minus base.
    EXPECT_FLOAT_EQ(target.tangentDeltas[0][0], -1.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[0][1], 1.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[0][2], 0.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[1][0], 0.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[1][1], 0.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[1][2], 0.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[2][0], 0.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[2][1], 0.0f);
    EXPECT_FLOAT_EQ(target.tangentDeltas[2][2], 0.0f);
}

TEST(FbxParserTest, BinaryProgressiveBlendChannelEffectiveWeights) {
    constexpr int64_t kSec = 46186158000LL;
    auto shapeGeo = [](int64_t id, const char* name,
                       std::vector<double> points) {
        return NodeSpec{
            "Geometry",
            {StringProp(std::string(name) + '\0' + '\x01' + "Shape"),
             Int64Prop(id)},
            {NodeSpec{"Indexes", {IntArrayProp({0, 1, 2})}, {}},
             NodeSpec{"Vertices", {DoubleArrayProp(points)}, {}}}};
    };
    NodeSpec shapeA = shapeGeo(
        960, "Half", {0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0});
    NodeSpec shapeB = shapeGeo(
        963, "Full", {0.0, 1.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 2.0});
    NodeSpec channel{
        "Deformer",
        {Int64Prop(961),
         StringProp(std::string("Chan") + '\0' + '\x01' +
                    "BlendShapeChannel")},
        {NodeSpec{"FullWeights", {DoubleArrayProp({50.0, 100.0})}, {}},
         NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("DeformPercent"),
                             StringProp("DeformPercent"), StringProp("A"),
                             StringProp(""), DoubleScalarProp(75.0)},
                            {}}}}}};
    NodeSpec blend{
        "Deformer",
        {Int64Prop(962),
         StringProp(std::string("BS") + '\0' + '\x01' + "BlendShape")},
        {}};
    NodeSpec curveNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {NodeSpec{"AnimationCurve",
                  {Int64Prop(931), StringProp("AnimCurve")},
                  {NodeSpec{"KeyTimeValues",
                            {Int64ArrayProp({0, kSec})}, {}},
                   NodeSpec{"KeyValueFloat",
                            {DoubleArrayProp({0.0, 100.0})}, {}}}}}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections", {},
        {conn("OO", 960, 961), conn("OO", 963, 961),
         conn("OO", 961, 962), conn("OO", 962, 12345),
         conn("OO", 921, 920), conn("OO", 930, 921),
         conn("OP", 930, 961, "DeformPercent"),
         conn("OP", 931, 930, "d")}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    shapeA, shapeB, channel, blend, stack, layer,
                    curveNode}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.morphTargets.size(), 2u);
    ASSERT_EQ(r.mesh.morphDefaultWeights.size(), 2u);
    // DeformPercent 75 sits halfway between the 50% and 100% targets.
    EXPECT_FLOAT_EQ(r.mesh.morphDefaultWeights[0], 0.5f);
    EXPECT_FLOAT_EQ(r.mesh.morphDefaultWeights[1], 0.5f);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& clip = r.mesh.animations[0];
    ASSERT_EQ(clip.morphTracks.size(), 2u);
    const auto& first = clip.morphTracks[0];
    const auto& second = clip.morphTracks[1];
    EXPECT_EQ(first.target, 0);
    EXPECT_EQ(second.target, 1);
    ASSERT_EQ(first.keys.size(), 3u);
    ASSERT_EQ(second.keys.size(), 3u);
    // Knot at t=0.5 where the curve crosses 50%: first target peaks,
    // second has not started.
    EXPECT_FLOAT_EQ(first.keys[1].time, 0.5f);
    EXPECT_FLOAT_EQ(first.keys[1].value, 1.0f);
    EXPECT_NEAR(second.keys[1].value, 0.0f, 1e-5f);
    EXPECT_FLOAT_EQ(first.keys[2].value, 0.0f);
    EXPECT_FLOAT_EQ(second.keys[2].value, 1.0f);
}

TEST(FbxParserTest, BinaryLegacyShapeChildAnimatesByName) {
    constexpr int64_t kSec = 46186158000LL;
    NodeSpec mesh;
    mesh.name = "Geometry";
    {
        std::string named = "Mesh";
        named.push_back('\0');
        named.push_back('\x01');
        named += "Geometry";
        mesh.props = {StringProp(named), Int64Prop(12345)};
    }
    mesh.children = {
        NodeSpec{"Vertices",
                 {DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0})}, {}},
        NodeSpec{"PolygonVertexIndex", {IntArrayProp({0, 1, -3})}, {}},
        NodeSpec{"Shape", {StringProp("Smile")},
                 {NodeSpec{"Indexes", {IntArrayProp({0, 1, 2})}, {}},
                  NodeSpec{"Vertices",
                           {DoubleArrayProp({0.0, 1.0, 0.0, 1.0, 0.0, 0.0,
                                             0.0, 0.0, 2.0})},
                           {}}}},
        NodeSpec{"Properties70", {},
                 {NodeSpec{"P",
                           {StringProp("Smile"), StringProp("Smile"),
                            StringProp("A"), StringProp(""),
                            DoubleScalarProp(50.0)},
                           {}}}}};
    NodeSpec curveNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {NodeSpec{"AnimationCurve",
                  {Int64Prop(931), StringProp("AnimCurve")},
                  {NodeSpec{"KeyTimeValues",
                            {Int64ArrayProp({0, kSec})}, {}},
                   NodeSpec{"KeyValueFloat",
                            {DoubleArrayProp({0.0, 100.0})}, {}}}}}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections", {},
        {conn("OO", 921, 920), conn("OO", 930, 921),
         conn("OP", 930, 12345, "Smile"), conn("OP", 931, 930, "d")}};
    auto bytes = BuildFbx(
        false, 7100,
        {NodeSpec{"Objects", {}, {mesh, stack, layer, curveNode}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                               ? ""
                               : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.morphTargets.size(), 1u);
    EXPECT_FLOAT_EQ(r.mesh.morphTargets[0].positionDeltas[2][2], 2.0f);
    ASSERT_EQ(r.mesh.morphDefaultWeights.size(), 1u);
    EXPECT_FLOAT_EQ(r.mesh.morphDefaultWeights[0], 0.5f);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& clip = r.mesh.animations[0];
    ASSERT_EQ(clip.morphTracks.size(), 1u);
    const auto& mtrack = clip.morphTracks[0];
    EXPECT_EQ(mtrack.target, 0);
    ASSERT_EQ(mtrack.keys.size(), 2u);
    EXPECT_FLOAT_EQ(mtrack.keys[0].value, 0.0f);
    EXPECT_FLOAT_EQ(mtrack.keys[1].value, 1.0f);
}

TEST(FbxParserTest, BinaryModelTransformsBakeIntoVertices) {
    auto lcl = [](const char* name, double x, double y, double z) {
        return NodeSpec{"P",
                        {StringProp(name), StringProp(name), StringProp("A"),
                         DoubleScalarProp(x), DoubleScalarProp(y),
                         DoubleScalarProp(z)},
                        {}};
    };
    NodeSpec model999{"Model",
                      {Int64Prop(999),
                       StringProp(std::string("Model") + '\0' + '\x01' + "Mesh")},
                      {NodeSpec{"Properties70", {},
                                {lcl("Lcl Translation", 10, 0, 0),
                                 lcl("Lcl Rotation", 0, 0, 90)}}}};
    NodeSpec model888{"Model",
                      {Int64Prop(888),
                       StringProp(std::string("Root") + '\0' + '\x01' + "Model")},
                      {NodeSpec{"Properties70", {},
                                {lcl("Lcl Translation", 1, 0, 0)}}}};
    NodeSpec connections{"Connections", {},
                         {NodeSpec{"C",
                                    {StringProp("OO"), Int64Prop(12345),
                                     Int64Prop(999)},
                                    {}},
                          NodeSpec{"C",
                                   {StringProp("OO"), Int64Prop(999),
                                    Int64Prop(888)},
                                   {}}}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                  {GeometryNode(
                       DoubleArrayProp({0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}),
                       {0, 1, 2, -4}),
                   model999, model888}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    // No source normals: flat facets keep fan-shared corners split (6 verts).
    ASSERT_EQ(r.mesh.vertices.size(), 6u);
    // (0,0,0) -> Rz90 -> +(10,0,0) -> parent +(1,0,0) = (11,0,0);
    // (1,0,0) -> (0,1,0) -> (10,1,0) -> (11,1,0).
    EXPECT_NEAR(r.mesh.vertices[0].position[0], 11.0f, 1e-3f);
    EXPECT_NEAR(r.mesh.vertices[0].position[1], 0.0f, 1e-3f);
    EXPECT_NEAR(r.mesh.vertices[1].position[0], 11.0f, 1e-3f);
    EXPECT_NEAR(r.mesh.vertices[1].position[1], 1.0f, 1e-3f);
    // Primitive records the baked world matrix (translation x = 11).
    EXPECT_NEAR(r.mesh.primitives[0].sourceTransform[12], 11.0f, 1e-3f);
}

TEST(FbxParserTest, AsciiModelTranslationBakesIntoVertices) {
    const std::string text =
        "; FBX 7.4.0 project file\n"
        "Objects:  {\n"
        "    Geometry: 123, \"Mesh\", \"Mesh\" {\n"
        "        Vertices: *12 {\n"
        "            a: 0,0,0,1,0,0,1,1,0,0,1,0\n"
        "        }\n"
        "        PolygonVertexIndex: *4 {\n"
        "            a: 0,1,2,-4\n"
        "        }\n"
        "    }\n"
        "    Model: 999, \"Mesh\", \"Mesh\" {\n"
        "        Properties70:  {\n"
        "            P: \"Lcl Translation\", \"Lcl Translation\", \"A\", 5,0,0\n"
        "        }\n"
        "    }\n"
        "}\n"
        "Connections:  {\n"
        "    C: \"OO\",123,999\n"
        "}\n";
    const ImportResult r =
        Parse(std::vector<uint8_t>(text.begin(), text.end()));
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.vertices.size(), 6u);
    EXPECT_FLOAT_EQ(r.mesh.vertices[0].position[0], 5.0f);
    EXPECT_FLOAT_EQ(r.mesh.vertices[1].position[0], 6.0f);
}

TEST(FbxParserTest, BinarySkinClustersPopulateBoneWeights) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec clusterBone1{
        "Deformer",
        {Int64Prop(902), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.75})}, {}}}};
    NodeSpec skin{"Deformer",
                  {Int64Prop(900), StringProp("Skin")},
                  {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {}};
    NodeSpec boneModel1{
        "Model",
        {Int64Prop(911),
         StringProp(std::string("BoneB") + '\0' + '\x01' + "LimbNode")},
        {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345),          // Skin <-> Geometry
         conn("OO", 901, 900),            // Cluster <-> Skin
         conn("OO", 902, 900),
         conn("OP", 910, 901, "TransformLink"),
         conn("OP", 911, 902, "TransformLink")}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                  {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                {0, 1, -3}),
                   skin, clusterBone0, clusterBone1, boneModel0, boneModel1}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty()
                              ? ""
                              : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.vertices.size(), 3u);
    const auto& v0 = r.mesh.vertices[0];
    EXPECT_TRUE(v0.flags & Engine::AssetImport::kVertexFlagSkinValid);
    // Influences are stored dominant-first (weight descending).
    EXPECT_EQ(v0.boneIndices[0], 1u);
    EXPECT_EQ(v0.boneIndices[1], 0u);
    EXPECT_FLOAT_EQ(v0.boneWeights[0], 0.75f);
    EXPECT_FLOAT_EQ(v0.boneWeights[1], 0.25f);
    const auto& v1 = r.mesh.vertices[1];
    EXPECT_TRUE(v1.flags & Engine::AssetImport::kVertexFlagSkinValid);
    EXPECT_EQ(v1.boneIndices[0], 0u);
    EXPECT_FLOAT_EQ(v1.boneWeights[0], 1.0f);
    const auto& v2 = r.mesh.vertices[2];
    EXPECT_EQ(v2.flags & Engine::AssetImport::kVertexFlagSkinValid, 0u);

    // S2 skeleton: both LimbNode models in cluster document order,
    // identity binds (no model transforms in this fixture).
    ASSERT_EQ(r.mesh.bones.size(), 2u);
    EXPECT_EQ(r.mesh.bones[0].name, "BoneA");
    EXPECT_EQ(r.mesh.bones[1].name, "BoneB");
    EXPECT_EQ(r.mesh.bones[0].parent, -1);
    EXPECT_EQ(r.mesh.bones[1].parent, -1);
    EXPECT_FLOAT_EQ(r.mesh.bones[0].bindWorld[0], 1.0f);
    EXPECT_FLOAT_EQ(r.mesh.bones[0].inverseBind[0], 1.0f);
}

TEST(FbxParserTest, BinaryAnimationStackPopulatesClips) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec clusterBone1{
        "Deformer",
        {Int64Prop(902), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.75})}, {}}}};
    NodeSpec skin{"Deformer", {Int64Prop(900), StringProp("Skin")}, {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Lcl Translation"),
                             StringProp("Lcl Translation"), StringProp("A"),
                             DoubleScalarProp(0), DoubleScalarProp(2),
                             DoubleScalarProp(5)},
                            {}}}}}};
    NodeSpec boneModel1{
        "Model",
        {Int64Prop(911),
         StringProp(std::string("BoneB") + '\0' + '\x01' + "LimbNode")},
        {}};
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    auto curve = [](int64_t id, std::vector<int64_t> times,
                    std::vector<double> values,
                    std::vector<double> tangentIn = {},
                    std::vector<double> tangentOut = {}) {
        NodeSpec node{
            "AnimationCurve",
            {Int64Prop(id), StringProp("AnimCurve")},
            {NodeSpec{"KeyTimeValues", {Int64ArrayProp(times)}, {}},
             NodeSpec{"KeyValueFloat", {DoubleArrayProp(values)}, {}}}};
        if (!tangentIn.empty())
            node.children.push_back(
                NodeSpec{"KeyTangentIn", {DoubleArrayProp(tangentIn)}, {}});
        if (!tangentOut.empty())
            node.children.push_back(
                NodeSpec{"KeyTangentOut", {DoubleArrayProp(tangentOut)}, {}});
        return node;
    };
    NodeSpec transNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {curve(931, {0, kSec}, {0.0, 2.0}, {0.0, 0.0}, {8.0, 0.0}),
         curve(932, {0, kSec / 2, kSec}, {0.0, 1.5, 3.0})}};
    NodeSpec rotNode{
        "AnimationCurveNode",
        {Int64Prop(940), StringProp("AnimCurveNode")},
        {curve(942, {0, kSec}, {0.0, 90.0})}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345), conn("OO", 901, 900), conn("OO", 902, 900),
         conn("OP", 910, 901, "TransformLink"),
         conn("OP", 911, 902, "TransformLink"),
         conn("OO", 921, 920), conn("OO", 930, 921), conn("OO", 940, 921),
         conn("OP", 930, 910, "Lcl Translation"),
         conn("OP", 940, 910, "Lcl Rotation"),
         conn("OP", 931, 930, "d|X"), conn("OP", 932, 930, "d|Y"),
         conn("OP", 942, 940, "d|X")}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    skin, clusterBone0, clusterBone1, boneModel0, boneModel1,
                    stack, layer, transNode, rotNode}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.bones.size(), 2u);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& clip = r.mesh.animations[0];
    EXPECT_EQ(clip.name, "Take1");
    EXPECT_FLOAT_EQ(clip.duration, 1.0f);
    ASSERT_EQ(clip.tracks.size(), 2u);
    // Channels map-ordered by (bone, property): position before rotation.
    EXPECT_EQ(clip.tracks[0].bone, 0);
    EXPECT_EQ(clip.tracks[0].property, "position");
    // X axis has tangents: segment subdivided 8x and Hermite-sampled.
    // Union with Y keys gives 9 keys at 0,.125,...,.5,...,1.
    ASSERT_EQ(clip.tracks[0].keys.size(), 9u);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[1].time, 0.125f);
    EXPECT_NEAR(clip.tracks[0].keys[1].value[0], 0.8515625f, 1e-4f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[4].time, 0.5f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[4].value[0], 2.0f); // Hermite mid (linear would be 1.0)
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[4].value[1], 1.5f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[4].value[2], 5.0f); // Z = bind local
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[8].value[0], 2.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[8].value[1], 3.0f);
    EXPECT_EQ(clip.tracks[1].bone, 0);
    EXPECT_EQ(clip.tracks[1].property, "rotation");
    ASSERT_EQ(clip.tracks[1].keys.size(), 2u);
    EXPECT_FLOAT_EQ(clip.tracks[1].keys[1].value[0], 90.0f);
}

TEST(FbxParserTest, BinaryAnimationPerKeyInterpConstantThenLinear) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec skin{"Deformer", {Int64Prop(900), StringProp("Skin")}, {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Lcl Translation"),
                             StringProp("Lcl Translation"), StringProp("A"),
                             DoubleScalarProp(0), DoubleScalarProp(2),
                             DoubleScalarProp(5)},
                            {}}}}}};
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // X curve: keys (0s,0) (1s,2) (2s,5); segment 0 CONSTANT, segment 1
    // LINEAR. KeyInterpValues are per-key outgoing modes.
    NodeSpec curveX{
        "AnimationCurve",
        {Int64Prop(931), StringProp("AnimCurve")},
        {NodeSpec{"KeyTimeValues",
                  {Int64ArrayProp({0, kSec, 2 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 2.0, 5.0})}, {}},
         NodeSpec{"KeyInterpValues", {IntArrayProp({0, 1, 1})}, {}}}};
    NodeSpec transNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {curveX}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345), conn("OO", 901, 900),
         conn("OP", 910, 901, "TransformLink"), conn("OO", 921, 920),
         conn("OO", 930, 921), conn("OP", 930, 910, "Lcl Translation"),
         conn("OP", 931, 930, "d|X")}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    skin, clusterBone0, boneModel0, stack, layer,
                    transNode}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& clip = r.mesh.animations[0];
    ASSERT_EQ(clip.tracks.size(), 1u);
    EXPECT_EQ(clip.tracks[0].property, "position");
    // Constant segment bakes a near-end hold sample: 0, ~0.999, 1, 2.
    ASSERT_EQ(clip.tracks[0].keys.size(), 4u);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[0].value[0], 0.0f);
    EXPECT_NEAR(clip.tracks[0].keys[1].time, 0.999f, 1e-4f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[1].value[0], 0.0f)
        << "constant segment must hold the first value";
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[2].time, 1.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[2].value[0], 2.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[3].time, 2.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[3].value[0], 5.0f);
    // Unanimated axes fall back to the bind-local translation (0,2,5).
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[0].value[1], 2.0f);
    EXPECT_FLOAT_EQ(clip.tracks[0].keys[0].value[2], 5.0f);
}

TEST(FbxParserTest, BinaryAnimationTangentModesClampAndTimeIndependent) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec skin{"Deformer", {Int64Prop(900), StringProp("Skin")}, {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Lcl Translation"),
                             StringProp("Lcl Translation"), StringProp("A"),
                             DoubleScalarProp(0), DoubleScalarProp(2),
                             DoubleScalarProp(5)},
                            {}}}}}};
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // X curve: times [0,2,3]s, values [0,2,2], all cubic.
    // Tangents out [2,2,0], in [0,0,4]. Modes: key0 TimeIndependent
    // (0x2000|0x100), key1 GenericClamp (0x1000|0x100), key2 Auto.
    NodeSpec curveX{
        "AnimationCurve",
        {Int64Prop(931), StringProp("AnimCurve")},
        {NodeSpec{"KeyTimeValues",
                  {Int64ArrayProp({0, 2 * kSec, 3 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 2.0, 2.0})}, {}},
         NodeSpec{"KeyTangentOut", {DoubleArrayProp({2.0, 2.0, 0.0})}, {}},
         NodeSpec{"KeyTangentIn", {DoubleArrayProp({0.0, 0.0, 4.0})}, {}},
         NodeSpec{"KeyInterpValues", {IntArrayProp({2, 2, 2})}, {}},
         NodeSpec{"KeyTangentMode", {IntArrayProp({8448, 4352, 256})}, {}}}};
    NodeSpec transNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {curveX}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345), conn("OO", 901, 900),
         conn("OP", 910, 901, "TransformLink"), conn("OO", 921, 920),
         conn("OO", 930, 921), conn("OP", 930, 910, "Lcl Translation"),
         conn("OP", 931, 930, "d|X")}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    skin, clusterBone0, boneModel0, stack, layer,
                    transNode}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& clip = r.mesh.animations[0];
    ASSERT_EQ(clip.tracks.size(), 1u);
    const auto& keys = clip.tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f)
                return k.value[0];
        return -999.0f;
    };
    // Seg0 midpoint (t=1): time-independent scale 1 instead of dt=2:
    // .125*1*2 + .5*2 = 1.25 (dt-scaled would be 1.5).
    EXPECT_FLOAT_EQ(valueAt(1.0f), 1.25f);
    // Seg1 midpoint (t=2.5): key1 clamp (next value equals) zeroes the
    // out slope: .5*2 + 0 + .5*2 - .125*1*4 = 1.5 (unclamped 1.75).
    EXPECT_FLOAT_EQ(valueAt(2.5f), 1.5f);
    EXPECT_FLOAT_EQ(valueAt(3.0f), 2.0f);
}

TEST(FbxParserTest, BinaryAnimationTangentModeClampProgressive) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec skin{"Deformer", {Int64Prop(900), StringProp("Skin")}, {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Lcl Translation"),
                             StringProp("Lcl Translation"), StringProp("A"),
                             DoubleScalarProp(0), DoubleScalarProp(2),
                             DoubleScalarProp(5)},
                            {}}}}}};
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // X curve: times [0,1,2]s, values [0,1,2]; key1 out-slope 10 with
    // ClampProgressive|TimeIndependent|Auto (0x6100) must clamp the
    // control point into the neighbor range [0,2]: slope -> 3.
    NodeSpec curveX{
        "AnimationCurve",
        {Int64Prop(931), StringProp("AnimCurve")},
        {NodeSpec{"KeyTimeValues",
                  {Int64ArrayProp({0, kSec, 2 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 1.0, 2.0})}, {}},
         NodeSpec{"KeyTangentOut", {DoubleArrayProp({0.0, 10.0, 0.0})}, {}},
         NodeSpec{"KeyTangentIn", {DoubleArrayProp({0.0, 0.0, 0.0})}, {}},
         NodeSpec{"KeyInterpValues", {IntArrayProp({2, 2, 2})}, {}},
         NodeSpec{"KeyTangentMode", {IntArrayProp({256, 24832, 256})}, {}}}};
    NodeSpec transNode{
        "AnimationCurveNode",
        {Int64Prop(930), StringProp("AnimCurveNode")},
        {curveX}};
    NodeSpec stack{
        "AnimationStack",
        {Int64Prop(920),
         StringProp(std::string("Take1") + '\0' + '\x01' + "AnimStack")},
        {}};
    NodeSpec layer{"AnimationLayer",
                   {Int64Prop(921), StringProp("AnimLayer")}, {}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345), conn("OO", 901, 900),
         conn("OP", 910, 901, "TransformLink"), conn("OO", 921, 920),
         conn("OO", 930, 921), conn("OP", 930, 910, "Lcl Translation"),
         conn("OP", 931, 930, "d|X")}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    skin, clusterBone0, boneModel0, stack, layer,
                    transNode}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f)
                return k.value[0];
        return -999.0f;
    };
    // Seg1 midpoint (t=1.5): clamped slope 3: .5*1 + .125*3 + .5*2 = 1.875
    // (unclamped slope 10 would overshoot to 2.25).
    EXPECT_FLOAT_EQ(valueAt(1.5f), 1.875f);
}

TEST(FbxParserTest, BinaryAnimationKeyAttrWeightedTangents) {
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // X curve: times [0,1,2]s, values [0,2,2]. Key0 entry (cubic|user|
    // weighted-right|weighted-next-left = 50332680) carries slopes
    // out=4/in-next=8 and weights 0.25/0.25; keys 1-2 share one plain
    // cubic|user entry (refs 1,2) with out-slope 6.
    auto bytes = BuildBoneAnimFbx({
        NodeSpec{"KeyTimeValues",
                 {Int64ArrayProp({0, kSec, 2 * kSec})}, {}},
        NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 2.0, 2.0})}, {}},
        NodeSpec{"KeyAttrFlags", {IntArrayProp({50332680, 1032})}, {}},
        NodeSpec{"KeyAttrDataFloat",
                 {FloatArrayProp({4.0f, 8.0f, PackedWeightFloat(2500, 2500),
                                  0.0f, 6.0f, 0.0f, 0.0f, 0.0f})},
                 {}},
        NodeSpec{"KeyAttrRefCount", {IntArrayProp({1, 2})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f)
                return k.value[0];
        return -999.0f;
    };
    // Both cubic segments subdivide 8x: 3 key times + 7 + 7 samples.
    ASSERT_EQ(keys.size(), 17u);
    EXPECT_FLOAT_EQ(valueAt(0.0f), 0.0f);
    // Weighted Bezier midpoint: control points (0.25, 1.0) and
    // (0.75, 0.0) put u=0.5 at t=0.5; y = (0 + 3*1 + 3*0 + 2)/8.
    EXPECT_FLOAT_EQ(valueAt(0.5f), 0.625f);
    EXPECT_FLOAT_EQ(valueAt(1.0f), 2.0f);
    // Segment 1 runs on the shared entry's slope 6 with default 1/3
    // weights (Bezier thirds == Hermite): .5*2 + .125*6 + .5*2 = 2.75.
    EXPECT_FLOAT_EQ(valueAt(1.5f), 2.75f);
    EXPECT_FLOAT_EQ(valueAt(2.0f), 2.0f);
}

// FBX curve extrapolation (Pre/Post-Extrapolation): X runs [0,1]s
// 0->10; Y keys extend the baked union beyond X's range so X is
// sampled outside its keys. Values follow ufbx's evaluation.
TEST(FbxParserTest, BinaryAnimationPostExtrapolationSlope) {
    constexpr int64_t kSec = 46186158000LL;
    auto bytes = BuildTwoAxisAnimFbx(
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 10.0})}, {}},
         NodeSpec{"Post-Extrapolation", {},
                  {NodeSpec{"Type", {Int64Prop('K')}, {}},
                   NodeSpec{"Repetition", {Int64Prop(-1)}, {}}}}},
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, 2 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 0.0})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f) return k.value[0];
        return -999.0f;
    };
    EXPECT_FLOAT_EQ(valueAt(0.0f), 0.0f);
    EXPECT_FLOAT_EQ(valueAt(1.0f), 10.0f);
    // Secant slope 10/s extrapolated one second past the last key.
    EXPECT_FLOAT_EQ(valueAt(2.0f), 20.0f);
}

TEST(FbxParserTest, BinaryAnimationPostExtrapolationRepeat) {
    constexpr int64_t kSec = 46186158000LL;
    // Type stored as a 1-char string (ASCII form) rather than int code.
    auto bytes = BuildTwoAxisAnimFbx(
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 10.0})}, {}},
         NodeSpec{"Post-Extrapolation", {},
                  {NodeSpec{"Type", {StringProp("R")}, {}},
                   NodeSpec{"Repetition", {Int64Prop(-1)}, {}}}}},
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, 5 * kSec / 2})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 0.0})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f) return k.value[0];
        return -999.0f;
    };
    EXPECT_FLOAT_EQ(valueAt(1.0f), 10.0f);
    // 2.5s wraps one period to 0.5s -> 5.
    EXPECT_FLOAT_EQ(valueAt(2.5f), 5.0f);
}

TEST(FbxParserTest, BinaryAnimationPostExtrapolationRepeatRelative) {
    constexpr int64_t kSec = 46186158000LL;
    auto bytes = BuildTwoAxisAnimFbx(
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 10.0})}, {}},
         NodeSpec{"Post-Extrapolation", {},
                  {NodeSpec{"Type", {Int64Prop('A')}, {}},
                   NodeSpec{"Repetition", {Int64Prop(-1)}, {}}}}},
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, 5 * kSec / 2})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 0.0})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f) return k.value[0];
        return -999.0f;
    };
    // Wrapped sample 5 plus one relative step of (last-first)=10, times
    // (repN+1)=2 -> 25... value is sample + delta*(repN+1) = 5+20.
    EXPECT_FLOAT_EQ(valueAt(2.5f), 25.0f);
}

TEST(FbxParserTest, BinaryAnimationPostExtrapolationMirror) {
    constexpr int64_t kSec = 46186158000LL;
    auto bytes = BuildTwoAxisAnimFbx(
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 10.0})}, {}},
         NodeSpec{"Post-Extrapolation", {},
                  {NodeSpec{"Type", {Int64Prop('M')}, {}},
                   NodeSpec{"Repetition", {Int64Prop(-1)}, {}}}}},
        {NodeSpec{"KeyTimeValues",
                  {Int64ArrayProp({0, 9 * kSec / 4, 13 * kSec / 4})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 0.0, 0.0})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f) return k.value[0];
        return -999.0f;
    };
    // 2.25s: first repeat, forward -> 0.25s -> 2.5.
    EXPECT_FLOAT_EQ(valueAt(2.25f), 2.5f);
    // 3.25s: second repeat, mirrored -> 3-0.25=0.75s -> 7.5.
    EXPECT_FLOAT_EQ(valueAt(3.25f), 7.5f);
}

TEST(FbxParserTest, BinaryAnimationPreExtrapolationSlope) {
    constexpr int64_t kSec = 46186158000LL;
    // X runs [1,2]s 10->20; Y supplies t=0.
    auto bytes = BuildTwoAxisAnimFbx(
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({kSec, 2 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({10.0, 20.0})}, {}},
         NodeSpec{"Pre-Extrapolation", {},
                  {NodeSpec{"Type", {Int64Prop('K')}, {}},
                   NodeSpec{"Repetition", {Int64Prop(-1)}, {}}}}},
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, 2 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 0.0})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f) return k.value[0];
        return -999.0f;
    };
    EXPECT_FLOAT_EQ(valueAt(1.0f), 10.0f);
    EXPECT_FLOAT_EQ(valueAt(2.0f), 20.0f);
    // Secant slope 10/s one second before the first key.
    EXPECT_FLOAT_EQ(valueAt(0.0f), 0.0f);
}

TEST(FbxParserTest, BinaryAnimationPreExtrapolationRepeat) {
    constexpr int64_t kSec = 46186158000LL;
    auto bytes = BuildTwoAxisAnimFbx(
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({kSec, 2 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({10.0, 20.0})}, {}},
         NodeSpec{"Pre-Extrapolation", {},
                  {NodeSpec{"Type", {Int64Prop('R')}, {}},
                   NodeSpec{"Repetition", {Int64Prop(-1)}, {}}}}},
        {NodeSpec{"KeyTimeValues", {Int64ArrayProp({kSec / 2, 2 * kSec})}, {}},
         NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 0.0})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f) return k.value[0];
        return -999.0f;
    };
    // 0.5s is half a period before the first key at 1s -> wraps to 1.5s.
    EXPECT_FLOAT_EQ(valueAt(0.5f), 15.0f);
}

TEST(FbxParserTest, BinaryAnimationExtrapolationRepeatCount) {
    constexpr int64_t kSec = 46186158000LL;
    const auto build = [&](int64_t repetitions) {
        return BuildTwoAxisAnimFbx(
            {NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, kSec})}, {}},
             NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 10.0})}, {}},
             NodeSpec{"Post-Extrapolation", {},
                      {NodeSpec{"Type", {Int64Prop('R')}, {}},
                       NodeSpec{"Repetition", {Int64Prop(repetitions)},
                               {}}}}},
            {NodeSpec{"KeyTimeValues",
                      {Int64ArrayProp({0, 5 * kSec / 2, 7 * kSec / 2})}, {}},
             NodeSpec{"KeyValueFloat",
                      {DoubleArrayProp({0.0, 0.0, 0.0})}, {}}});
    };
    const auto valueAtOf = [](const ImportResult& r, float t) {
        for (const auto& k : r.mesh.animations[0].tracks[0].keys)
            if (std::abs(k.time - t) < 1e-4f) return k.value[0];
        return -999.0f;
    };
    {
        const ImportResult r = Parse(build(2));
        ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
        ASSERT_EQ(r.mesh.animations.size(), 1u);
        // One repeat allowed: 2.5s still wraps to 0.5s.
        EXPECT_FLOAT_EQ(valueAtOf(r, 2.5f), 5.0f);
        // 3.5s needs a third cycle: clamped to the last key value.
        EXPECT_FLOAT_EQ(valueAtOf(r, 3.5f), 10.0f);
    }
    {
        const ImportResult r = Parse(build(0));
        ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
        ASSERT_EQ(r.mesh.animations.size(), 1u);
        // Zero repetitions: constant after the last key.
        EXPECT_FLOAT_EQ(valueAtOf(r, 2.5f), 10.0f);
    }
}

TEST(FbxParserTest, BinaryAnimationKeyAttrWeightedCrossingFallsBack) {
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // Weights 1.0/1.0 cross the Bezier control points (x1 > x2); the
    // segment must fall back to Hermite instead of inverting a
    // non-monotonic x(u). Attr data is int-encoded bit patterns (the
    // ASCII >= 7200 storage form), exercising that decode path too.
    auto bytes = BuildBoneAnimFbx({
        NodeSpec{"KeyTimeValues", {Int64ArrayProp({0, kSec})}, {}},
        NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 2.0})}, {}},
        NodeSpec{"KeyAttrFlags", {IntArrayProp({50332680, 1032})}, {}},
        NodeSpec{"KeyAttrDataFloat",
                 {IntArrayProp(
                     {static_cast<int32_t>(FloatBits(4.0f)),
                      static_cast<int32_t>(FloatBits(8.0f)),
                      static_cast<int32_t>(
                          FloatBits(PackedWeightFloat(10000, 10000))),
                      0, 0, 0, 0, 0})},
                 {}},
        NodeSpec{"KeyAttrRefCount", {IntArrayProp({1, 1})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f)
                return k.value[0];
        return -999.0f;
    };
    ASSERT_EQ(keys.size(), 9u);
    // Hermite midpoint: .125*4 + .5*2 - .125*8 = 0.5 (the crossing
    // Bezier would give -0.5).
    EXPECT_FLOAT_EQ(valueAt(0.5f), 0.5f);
    EXPECT_FLOAT_EQ(valueAt(1.0f), 2.0f);
}

TEST(FbxParserTest, BinaryAnimationKeyAttrTcbSolvedSlopes) {
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // All four keys share one cubic|TCB entry (520) with tension 0,
    // continuity 1, bias 0. Continuity 1 zeroes the (1-C) cross terms:
    // key1 slopes in=2/out=1, key2 in=3/out=2 (neighbor slopes halved).
    auto bytes = BuildBoneAnimFbx({
        NodeSpec{"KeyTimeValues",
                 {Int64ArrayProp({0, kSec, 2 * kSec, 3 * kSec})}, {}},
        NodeSpec{"KeyValueFloat",
                 {DoubleArrayProp({0.0, 1.0, 3.0, 6.0})}, {}},
        NodeSpec{"KeyAttrFlags", {IntArrayProp({520})}, {}},
        NodeSpec{"KeyAttrDataFloat",
                 {FloatArrayProp({0.0f, 1.0f, 0.0f, 0.0f})}, {}},
        NodeSpec{"KeyAttrRefCount", {IntArrayProp({4})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f)
                return k.value[0];
        return -999.0f;
    };
    ASSERT_EQ(keys.size(), 25u);
    // Seg0 midpoint (edge key0 out-slope 0): .5*1 - .125*2 = 0.25.
    EXPECT_FLOAT_EQ(valueAt(0.5f), 0.25f);
    // Seg1 midpoint: .5*1 + .125*1 + .5*3 - .125*3 = 1.75.
    EXPECT_FLOAT_EQ(valueAt(1.5f), 1.75f);
    // Seg2 midpoint (edge key3 in-slope 0): .5*3 + .125*2 + .5*6 = 4.75.
    EXPECT_FLOAT_EQ(valueAt(2.5f), 4.75f);
    EXPECT_FLOAT_EQ(valueAt(3.0f), 6.0f);
}

TEST(FbxParserTest, BinaryAnimationKeyAttrConstantNext) {
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // Seg0 constant-next (2|0x100): holds the NEXT value (2) from the
    // segment start. Seg1 plain constant (2): holds 2 until key2 (5).
    auto bytes = BuildBoneAnimFbx({
        NodeSpec{"KeyTimeValues",
                 {Int64ArrayProp({0, kSec, 2 * kSec})}, {}},
        NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 2.0, 5.0})}, {}},
        NodeSpec{"KeyAttrFlags", {IntArrayProp({258, 2, 4})}, {}},
        NodeSpec{"KeyAttrDataFloat",
                 {FloatArrayProp({0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                  0.0f, 0.0f, 0.0f, 0.0f, 0.0f})},
                 {}},
        NodeSpec{"KeyAttrRefCount", {IntArrayProp({1, 1, 1})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f)
                return k.value[0];
        return -999.0f;
    };
    // Key times plus one near-start (mode 3) and one near-end (mode 0)
    // bake sample.
    ASSERT_EQ(keys.size(), 5u);
    EXPECT_FLOAT_EQ(valueAt(0.0f), 0.0f);
    EXPECT_FLOAT_EQ(valueAt(0.001f), 2.0f);
    EXPECT_FLOAT_EQ(valueAt(1.0f), 2.0f);
    EXPECT_FLOAT_EQ(valueAt(1.999f), 2.0f);
    EXPECT_FLOAT_EQ(valueAt(2.0f), 5.0f);
}

TEST(FbxParserTest, BinaryAnimationKeyAttrMalformedFallsBackToLegacy) {
    constexpr int64_t kSec = 46186158000LL; // FBX ticks per second
    // RefCount sums to 2 for 3 keys: the KeyAttr triple is malformed
    // and must be ignored wholesale in favor of the legacy
    // KeyTangentIn/Out + KeyInterpValues arrays.
    auto bytes = BuildBoneAnimFbx({
        NodeSpec{"KeyTimeValues",
                 {Int64ArrayProp({0, kSec, 2 * kSec})}, {}},
        NodeSpec{"KeyValueFloat", {DoubleArrayProp({0.0, 2.0, 2.0})}, {}},
        NodeSpec{"KeyTangentOut", {DoubleArrayProp({2.0, 2.0, 0.0})}, {}},
        NodeSpec{"KeyTangentIn", {DoubleArrayProp({0.0, 0.0, 4.0})}, {}},
        NodeSpec{"KeyInterpValues", {IntArrayProp({2, 2, 2})}, {}},
        NodeSpec{"KeyAttrFlags", {IntArrayProp({8})}, {}},
        NodeSpec{"KeyAttrDataFloat",
                 {FloatArrayProp({100.0f, 100.0f, 0.0f, 0.0f})}, {}},
        NodeSpec{"KeyAttrRefCount", {IntArrayProp({2})}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& keys = r.mesh.animations[0].tracks[0].keys;
    const auto valueAt = [&](float t) {
        for (const auto& k : keys)
            if (std::abs(k.time - t) < 1e-4f)
                return k.value[0];
        return -999.0f;
    };
    ASSERT_EQ(keys.size(), 17u);
    // Seg0 midpoint from legacy slopes: .125*2 + .5*2 = 1.25.
    EXPECT_FLOAT_EQ(valueAt(0.5f), 1.25f);
    // Seg1 midpoint: .5*2 + .125*2 + .5*2 - .125*4 = 1.75.
    EXPECT_FLOAT_EQ(valueAt(1.5f), 1.75f);
}

TEST(FbxParserTest, BinaryAnimationCurveDefaultOnlyBakesConstant) {
    // Keyless X curve carrying only Default=7.5: the axis must bake a
    // constant 7.5 track (other axes keep bind-local fallback).
    auto bytes = BuildBoneAnimFbx({
        NodeSpec{"Default", {DoubleScalarProp(7.5)}, {}}});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.animations.size(), 1u);
    const auto& clip = r.mesh.animations[0];
    ASSERT_EQ(clip.tracks.size(), 1u);
    const auto& keys = clip.tracks[0].keys;
    ASSERT_EQ(keys.size(), 1u);
    EXPECT_FLOAT_EQ(keys[0].time, 0.0f);
    EXPECT_FLOAT_EQ(keys[0].value[0], 7.5f);
    EXPECT_FLOAT_EQ(keys[0].value[1], 2.0f);
    EXPECT_FLOAT_EQ(keys[0].value[2], 5.0f);
}

TEST(FbxParserTest, BinarySkinUnderTranslatedParentStaysExactAtBind) {
    NodeSpec clusterBone0{
        "Deformer",
        {Int64Prop(901), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0, 1})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.25, 1.0})}, {}}}};
    NodeSpec clusterBone1{
        "Deformer",
        {Int64Prop(902), StringProp("Cluster")},
        {NodeSpec{"Indexes", {IntArrayProp({0})}, {}},
         NodeSpec{"Weights", {DoubleArrayProp({0.75})}, {}}}};
    NodeSpec skin{"Deformer", {Int64Prop(900), StringProp("Skin")}, {}};
    NodeSpec boneModel0{
        "Model",
        {Int64Prop(910),
         StringProp(std::string("BoneA") + '\0' + '\x01' + "LimbNode")},
        {}};
    NodeSpec boneModel1{
        "Model",
        {Int64Prop(911),
         StringProp(std::string("BoneB") + '\0' + '\x01' + "LimbNode")},
        {}};
    // Non-bone armature parent carrying +10X above BoneA only.
    NodeSpec armature{
        "Model",
        {Int64Prop(950),
         StringProp(std::string("Armature") + '\0' + '\x01' + "Model")},
        {NodeSpec{"Properties70", {},
                  {NodeSpec{"P",
                            {StringProp("Lcl Translation"),
                             StringProp("Lcl Translation"), StringProp("A"),
                             DoubleScalarProp(10), DoubleScalarProp(0),
                             DoubleScalarProp(0)},
                            {}}}}}};
    auto conn = [](const char* kind, int64_t child, int64_t parent,
                   const char* prop = nullptr) {
        std::vector<std::vector<uint8_t>> props = {
            StringProp(kind), Int64Prop(child), Int64Prop(parent)};
        if (prop) props.push_back(StringProp(prop));
        return NodeSpec{"C", std::move(props), {}};
    };
    NodeSpec connections{
        "Connections",
        {},
        {conn("OO", 900, 12345), conn("OO", 901, 900), conn("OO", 902, 900),
         conn("OP", 910, 901, "TransformLink"),
         conn("OP", 911, 902, "TransformLink"), conn("OO", 910, 950)}};
    auto bytes = BuildFbx(
        false, 7400,
        {NodeSpec{"Objects", {},
                   {GeometryNode(DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                 {0, 1, -3}),
                    skin, clusterBone0, clusterBone1, boneModel0, boneModel1,
                    armature}},
         connections});
    const ImportResult r = Parse(bytes);
    ASSERT_TRUE(r.ok) << (r.diagnostics.empty() ? "" : r.diagnostics[0].message);
    ASSERT_EQ(r.mesh.bones.size(), 2u);
    // Ancestor +10X folded out of BoneA's bindWorld (evaluator space):
    // unadjusted it would carry bindWorld[12] == 10.
    EXPECT_FLOAT_EQ(r.mesh.bones[0].bindWorld[12], 0.0f);
    EXPECT_FLOAT_EQ(r.mesh.bones[0].inverseBind[12], 0.0f);
    EXPECT_FLOAT_EQ(r.mesh.bones[1].bindWorld[12], 0.0f);
}

TEST(FbxParserTest, TruncatedBinaryFailsClosed) {
    auto bytes = BuildFbx(false, 7400,
                          {NodeSpec{"Objects", {},
                                    {GeometryNode(
                                        DoubleArrayProp({0, 0, 0, 1, 0, 0, 0, 1, 0}),
                                        {0, 1, -3})}}});
    bytes.resize(bytes.size() / 2);
    const ImportResult r = Parse(std::move(bytes));
    EXPECT_FALSE(r.ok);
}
