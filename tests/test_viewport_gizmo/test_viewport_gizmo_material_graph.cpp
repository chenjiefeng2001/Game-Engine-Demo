#include "test_viewport_gizmo_common.h"

namespace {

TEST(MaterialGraphModel, BuildsLinkedPbrGraphAndRejectsInvalidAdds) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 outputId =
        AddMaterialNode(graph, MaterialNodeKind::Output, Engine::Vec2(400, 40));
    ASSERT_NE(outputId, 0u);
    EXPECT_EQ(AddMaterialNode(graph, MaterialNodeKind::Output,
                              Engine::Vec2(500, 40)),
              0u)
        << "second output node must be rejected";
    EXPECT_EQ(AddMaterialNode(graph, MaterialNodeKind::Count,
                              Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(AddMaterialNode(graph, MaterialNodeKind::Color,
                              Engine::Vec2(0.0f, std::numeric_limits<float>::quiet_NaN())),
              0u);

    const uint32 colorId =
        AddMaterialNode(graph, MaterialNodeKind::Color, Engine::Vec2(100, 60));
    const uint32 roughId = AddMaterialNode(
        graph, MaterialNodeKind::ConstantFloat, Engine::Vec2(100, 180));
    ASSERT_NE(colorId, 0u);
    ASSERT_NE(roughId, 0u);
    EXPECT_EQ(outputId, 1u);
    EXPECT_EQ(colorId, 2u) << "rejected adds must not consume ids";
    EXPECT_EQ(roughId, 3u);

    const float colorValues[4] = {0.2f, 0.5f, 0.8f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, colorId, colorValues));
    ASSERT_TRUE(SetMaterialNodeValue(graph, roughId, 0, 0.35f));

    const uint32 baseLink =
        AddMaterialLink(graph, colorId, 0, outputId, 0);
    const uint32 roughLink =
        AddMaterialLink(graph, roughId, 0, outputId, 2);
    ASSERT_NE(baseLink, 0u);
    ASSERT_NE(roughLink, 0u);
    EXPECT_EQ(AddMaterialLink(graph, colorId, 0, outputId, 2), 0u)
        << "occupied input must fail closed";
    EXPECT_EQ(AddMaterialLink(graph, colorId, 1, outputId, 0), 0u)
        << "output pin out of range";
    EXPECT_EQ(AddMaterialLink(graph, 999, 0, outputId, 0), 0u);

    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(ValidateMaterialGraph(graph, issues));
    EXPECT_TRUE(issues.empty());

    const MaterialNodeDesc& desc = GetMaterialNodeDesc(MaterialNodeKind::Output);
    EXPECT_EQ(desc.inputs.size(), 7u);
    EXPECT_STREQ(desc.name, "Material Output");
    EXPECT_TRUE(AreMaterialTypesCompatible(MaterialValueType::Color,
                                           MaterialValueType::Float));
    EXPECT_FALSE(AreMaterialTypesCompatible(MaterialValueType::Texture2D,
                                            MaterialValueType::Vec4));

    EXPECT_TRUE(DisconnectMaterialInput(graph, outputId, 2));
    EXPECT_EQ(FindMaterialInputLink(graph, outputId, 2), nullptr);
    EXPECT_TRUE(RemoveMaterialLink(graph, baseLink));
    EXPECT_EQ(FindMaterialLink(graph, baseLink), nullptr);
    EXPECT_TRUE(RemoveMaterialNode(graph, roughId));
    EXPECT_TRUE(graph.links.empty());
    EXPECT_EQ(FindMaterialNode(graph, roughId), nullptr);
    EXPECT_TRUE(ValidateMaterialGraph(graph, issues));
}

TEST(MaterialGraphModel, RejectsCyclesAndDetectsStructuralCorruption) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 a =
        AddMaterialNode(graph, MaterialNodeKind::Add, Engine::Vec2(0, 0));
    const uint32 b =
        AddMaterialNode(graph, MaterialNodeKind::Multiply, Engine::Vec2(100, 0));
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_NE(AddMaterialLink(graph, a, 0, b, 0), 0u);
    std::string reason;
    EXPECT_FALSE(CanConnectMaterialPins(graph, b, 0, a, 0, &reason));
    EXPECT_FALSE(reason.empty());
    EXPECT_EQ(AddMaterialLink(graph, b, 0, a, 0), 0u);
    EXPECT_EQ(graph.links.size(), 1u);

    MaterialGraph corrupted = graph;
    corrupted.links.push_back({99, a, 0, b, 1});
    corrupted.links.push_back({100, a, 0, b, 1});
    corrupted.links.push_back({101, a, 5, b, 1});
    corrupted.links.push_back({102, 777, 0, b, 1});
    corrupted.nodes.push_back(corrupted.nodes[0]);
    corrupted.nodes[0].position.x = std::numeric_limits<float>::infinity();
    corrupted.links.push_back({103, a, 0, a, 0});
    std::vector<MaterialGraphIssue> issues;
    EXPECT_FALSE(ValidateMaterialGraph(corrupted, issues));
    EXPECT_TRUE(HasMaterialGraphErrors(issues));
    const auto hasCode = [&](const char* code) {
        return std::any_of(issues.begin(), issues.end(),
                           [&](const MaterialGraphIssue& issue) {
                               return issue.code == code;
                           });
    };
    EXPECT_TRUE(hasCode("link.input.occupied"));
    EXPECT_TRUE(hasCode("link.output.range"));
    EXPECT_TRUE(hasCode("link.node.missing"));
    EXPECT_TRUE(hasCode("node.id.duplicate"));
    EXPECT_TRUE(hasCode("node.params.nonfinite"));
    EXPECT_TRUE(hasCode("link.self"));

    // A manual cycle across two nodes is detected by validation.
    MaterialGraph cyclic;
    const uint32 n1 =
        AddMaterialNode(cyclic, MaterialNodeKind::Add, Engine::Vec2(0, 0));
    const uint32 n2 =
        AddMaterialNode(cyclic, MaterialNodeKind::Add, Engine::Vec2(10, 0));
    ASSERT_TRUE(AddMaterialLink(cyclic, n1, 0, n2, 0) != 0);
    cyclic.links.push_back({50, n2, 0, n1, 1});
    EXPECT_FALSE(ValidateMaterialGraph(cyclic, issues));
    EXPECT_TRUE(std::any_of(issues.begin(), issues.end(),
                            [](const MaterialGraphIssue& i) {
                                return i.code == "graph.cycle";
                            }));
}

TEST(MaterialGraphModel, CleanCloneReindexesDeterministically) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out =
        AddMaterialNode(graph, MaterialNodeKind::Output, Engine::Vec2(300, 0));
    const uint32 tex =
        AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                        Engine::Vec2(40, 0));
    const uint32 uv =
        AddMaterialNode(graph, MaterialNodeKind::UV, Engine::Vec2(-80, 0));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 1, out, 6), 0u);
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/wood.png"));

    MaterialGraph clone;
    ASSERT_TRUE(CloneMaterialGraphClean(graph, clone));
    EXPECT_EQ(clone.nodes.size(), 3u);
    EXPECT_EQ(clone.links.size(), 3u);
    EXPECT_EQ(clone.nodes[0].id, 1u);
    EXPECT_EQ(clone.nodes[1].id, 2u);
    EXPECT_EQ(clone.nodes[2].id, 3u);
    EXPECT_EQ(clone.nodes[1].texturePath, std::string("textures/wood.png"));
    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(ValidateMaterialGraph(clone, issues));

    MaterialGraph clone2;
    ASSERT_TRUE(CloneMaterialGraphClean(graph, clone2));
    ASSERT_EQ(clone.nodes.size(), clone2.nodes.size());
    ASSERT_EQ(clone.links.size(), clone2.links.size());
    for (size_t i = 0; i < clone.nodes.size(); ++i) {
        EXPECT_EQ(clone.nodes[i].id, clone2.nodes[i].id);
        EXPECT_EQ(clone.nodes[i].kind, clone2.nodes[i].kind);
        EXPECT_EQ(clone.nodes[i].values[0], clone2.nodes[i].values[0]);
    }

    EXPECT_FALSE(SetMaterialNodeTexturePath(graph, out, "x"));
    EXPECT_FALSE(SetMaterialNodeValue(graph, uv, 4, 1.0f));
    EXPECT_FALSE(SetMaterialNodePosition(graph, uv, Engine::Vec2(0.0f,
        std::numeric_limits<float>::infinity())));
    EXPECT_FALSE(SetMaterialNodeName(graph, uv, std::string(129, 'x')));
}

TEST(MaterialGraphCompiler, EvaluatesPbrSurfaceMathAndConversions) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(600, 0));
    const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    const uint32 half = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                        Engine::Vec2(0, 120));
    const uint32 rough = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                         Engine::Vec2(0, 240));
    const float colorValues[4] = {0.2f, 0.4f, 0.6f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, color, colorValues));
    ASSERT_TRUE(SetMaterialNodeValue(graph, half, 0, 0.5f));
    ASSERT_TRUE(SetMaterialNodeValue(graph, rough, 0, 0.25f));
    const uint32 multiply = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                            Engine::Vec2(250, 0));
    ASSERT_NE(AddMaterialLink(graph, color, 0, multiply, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, half, 0, multiply, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, multiply, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, multiply, 0, out, 6), 0u);
    ASSERT_NE(AddMaterialLink(graph, rough, 0, out, 2), 0u);

    // Emissive: lerp from black to warm color with alpha 0.5 via constants.
    const uint32 black = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 360));
    const uint32 warm = AddMaterialNode(graph, MaterialNodeKind::Color,
                                        Engine::Vec2(0, 480));
    const uint32 lerpT = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                         Engine::Vec2(0, 600));
    const float blackValues[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const float warmValues[4] = {1.0f, 0.5f, 0.25f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, black, blackValues));
    ASSERT_TRUE(SetMaterialNodeValues(graph, warm, warmValues));
    ASSERT_TRUE(SetMaterialNodeValue(graph, lerpT, 0, 0.5f));
    const uint32 lerp = AddMaterialNode(graph, MaterialNodeKind::Lerp,
                                        Engine::Vec2(250, 420));
    ASSERT_NE(AddMaterialLink(graph, black, 0, lerp, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, warm, 0, lerp, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, lerpT, 0, lerp, 2), 0u);
    ASSERT_NE(AddMaterialLink(graph, lerp, 0, out, 4), 0u);

    // Normal: normalize (0, 3, 4) -> (0, 0.6, 0.8).
    const uint32 vec = AddMaterialNode(graph, MaterialNodeKind::VectorParameter,
                                       Engine::Vec2(0, 720));
    const float vecValues[4] = {0.0f, 3.0f, 4.0f, 0.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, vec, vecValues));
    const uint32 normalize = AddMaterialNode(graph, MaterialNodeKind::Normalize,
                                             Engine::Vec2(250, 720));
    ASSERT_NE(AddMaterialLink(graph, vec, 0, normalize, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, normalize, 0, out, 3), 0u);

    MaterialEvaluationContext ctx;
    ctx.uv = Engine::Vec2(0.4f, 0.6f);
    ctx.time = 1.25f;
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_NEAR(surface.baseColor.x, 0.1f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.y, 0.2f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.z, 0.3f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.w, 0.5f, 1e-6f);
    EXPECT_NEAR(surface.metallic, 0.0f, 1e-6f);
    EXPECT_NEAR(surface.roughness, 0.25f, 1e-6f);
    EXPECT_NEAR(surface.emissive.x, 0.5f, 1e-6f);
    EXPECT_NEAR(surface.emissive.y, 0.25f, 1e-6f);
    EXPECT_NEAR(surface.emissive.z, 0.125f, 1e-6f);
    EXPECT_NEAR(surface.emissive.w, 1.0f, 1e-6f);
    EXPECT_NEAR(surface.alpha, 0.1f, 1e-6f);
    EXPECT_NEAR(surface.normal.x, 0.0f, 1e-6f);
    EXPECT_NEAR(surface.normal.y, 0.6f, 1e-6f);
    EXPECT_NEAR(surface.normal.z, 0.8f, 1e-6f);
    EXPECT_NEAR(surface.ao, 1.0f, 1e-6f);

    Engine::Rendering::PBRMaterialParams params;
    ApplyMaterialSurfaceToPbr(surface, params);
    EXPECT_NEAR(params.baseColor[0], 0.1f, 1e-6f);
    EXPECT_NEAR(params.metallic, 0.0f, 1e-6f);
    EXPECT_NEAR(params.roughness, 0.25f, 1e-6f);
    EXPECT_NEAR(params.emissive[0], 0.5f, 1e-6f);
    EXPECT_NEAR(params.ao, 1.0f, 1e-6f);

    // Context validation and missing Output fail closed.
    MaterialSurface untouched = surface;
    untouched.roughness = 0.123f;
    const MaterialSurface sentinel = untouched;
    MaterialEvaluationContext badCtx = ctx;
    badCtx.time = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(EvaluateMaterialGraph(graph, badCtx, untouched));
    EXPECT_FLOAT_EQ(untouched.roughness, sentinel.roughness);

    MaterialGraph empty;
    EXPECT_FALSE(EvaluateMaterialGraph(empty, ctx, untouched));
    EXPECT_FLOAT_EQ(untouched.roughness, sentinel.roughness);
}

TEST(MaterialGraphCompiler, SamplesTexturesAndFailsClosedWithoutProvider) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(500, 0));
    const uint32 uv = AddMaterialNode(graph, MaterialNodeKind::UV,
                                      Engine::Vec2(-100, 0));
    // UV scale (2, 3) + offset (0.1, -0.2)
    const float uvValues[4] = {2.0f, 3.0f, 0.1f, -0.2f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, uv, uvValues));
    const uint32 tex = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                       Engine::Vec2(100, 0));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/wood.png"));
    const float tile[4] = {1.0f, 1.0f, 0.0f, 0.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, tex, tile));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 1, out, 6), 0u);

    MaterialEvaluationContext ctx;
    ctx.uv = Engine::Vec2(0.25f, 0.5f);
    ctx.time = 3.0f;
    std::string sampledPath;
    Engine::Vec2 sampledUv;
    ctx.sampleTexture = [&](const std::string& path, const Engine::Vec2& p,
                            Engine::Vec4& rgba) {
        sampledPath = path;
        sampledUv = p;
        rgba = Engine::Vec4(p.x, p.y, 0.5f, 1.0f);
        return true;
    };
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_EQ(sampledPath, std::string("textures/wood.png"));
    EXPECT_NEAR(sampledUv.x, 0.25f * 2.0f + 0.1f, 1e-6f);
    EXPECT_NEAR(sampledUv.y, 0.5f * 3.0f - 0.2f, 1e-6f);
    EXPECT_NEAR(surface.baseColor.x, sampledUv.x, 1e-6f);
    EXPECT_NEAR(surface.baseColor.y, sampledUv.y, 1e-6f);
    EXPECT_NEAR(surface.baseColor.z, 0.5f, 1e-6f);
    EXPECT_NEAR(surface.alpha, 1.0f, 1e-6f);

    MaterialSurface untouched = surface;
    untouched.baseColor.x = 0.987f;
    MaterialEvaluationContext noProvider = ctx;
    noProvider.sampleTexture = nullptr;
    EXPECT_FALSE(EvaluateMaterialGraph(graph, noProvider, untouched));
    EXPECT_FLOAT_EQ(untouched.baseColor.x, 0.987f);

    ctx.sampleTexture = [](const std::string&, const Engine::Vec2&,
                           Engine::Vec4&) { return false; };
    EXPECT_FALSE(EvaluateMaterialGraph(graph, ctx, untouched));
    EXPECT_FLOAT_EQ(untouched.baseColor.x, 0.987f);

    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, ""));
    ctx.sampleTexture = [](const std::string&, const Engine::Vec2&,
                           Engine::Vec4&) { return true; };
    EXPECT_FALSE(EvaluateMaterialGraph(graph, ctx, untouched));
    EXPECT_FLOAT_EQ(untouched.baseColor.x, 0.987f);
}

TEST(MaterialGraphCompiler, EmitsDeterministicGlslAndTextureSlots) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(500, 0));
    const uint32 texB = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                        Engine::Vec2(100, 200));
    const uint32 texA = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                        Engine::Vec2(100, 0));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, texB, "textures/b.png"));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, texA, "textures/a.png"));
    const uint32 mult = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                        Engine::Vec2(300, 100));
    ASSERT_NE(AddMaterialLink(graph, texA, 0, mult, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, texB, 0, mult, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, mult, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, texA, 1, out, 6), 0u);

    MaterialCompiledShader compiled;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, compiled))
        << (compiled.issues.empty() ? "" : compiled.issues[0].message);
    ASSERT_EQ(compiled.textureSlots.size(), 2u);
    // Deterministic slot order follows ascending node id, not array order.
    EXPECT_EQ(compiled.textureSlots[0], std::string("textures/b.png"));
    EXPECT_EQ(compiled.textureSlots[1], std::string("textures/a.png"));
    EXPECT_NE(compiled.glsl.find("struct MaterialGraphSurface"), std::string::npos);
    EXPECT_NE(compiled.glsl.find("EvaluateMaterialGraph(vec2 vUV, float vTime)"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("uniform sampler2D uMaterialTexture0;"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("uniform sampler2D uMaterialTexture1;"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("n" + std::to_string(texA) + "_o1"),
              std::string::npos);
    EXPECT_NE(compiled.glsl.find("s.alpha = clamp("), std::string::npos);

    MaterialCompiledShader compiled2;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, compiled2));
    EXPECT_EQ(compiled.glsl, compiled2.glsl);

    // Missing texture path fails closed with a specific issue.
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, texA, ""));
    MaterialCompiledShader failed;
    EXPECT_FALSE(CompileMaterialGraphToGlsl(graph, failed));
    EXPECT_TRUE(std::any_of(failed.issues.begin(), failed.issues.end(),
                            [](const MaterialGraphIssue& issue) {
                                return issue.code ==
                                       "compile.texture.missingPath";
                            }));

    // Graph without an Output node fails closed.
    MaterialGraph noOutput;
    AddMaterialNode(noOutput, MaterialNodeKind::Color, Engine::Vec2(0, 0));
    EXPECT_FALSE(CompileMaterialGraphToGlsl(noOutput, failed));
    EXPECT_TRUE(std::any_of(failed.issues.begin(), failed.issues.end(),
                            [](const MaterialGraphIssue& issue) {
                                return issue.code == "compile.output.missing";
                            }));
}

TEST(MaterialGraphCompiler, EvaluatesNoiseAndFractNodes) {
    using namespace Engine::MaterialGraph;
    // Deterministic value noise: hash is in [0,1], lattice and midpoint values
    // are reproducible and distinct across UV/scale.
    const float32 n00 = MaterialValueNoise2D(0.0f, 0.0f);
    const float32 n11 = MaterialValueNoise2D(1.0f, 1.0f);
    const float32 nmid = MaterialValueNoise2D(0.5f, 0.5f);
    EXPECT_TRUE(std::isfinite(n00) && n00 >= 0.0f && n00 <= 1.0f);
    EXPECT_TRUE(std::isfinite(n11) && n11 >= 0.0f && n11 <= 1.0f);
    EXPECT_TRUE(std::isfinite(nmid) && nmid >= 0.0f && nmid <= 1.0f);
    EXPECT_FLOAT_EQ(MaterialValueNoise2D(0.25f, 0.75f),
                    MaterialValueNoise2D(0.25f, 0.75f));
    EXPECT_NE(MaterialValueNoise2D(0.25f, 0.75f),
              MaterialValueNoise2D(0.30f, 0.75f));
    // Out-of-range/non-finite inputs fail safely to zero.
    EXPECT_FLOAT_EQ(MaterialValueNoise2D(
                        std::numeric_limits<float>::quiet_NaN(), 0.0f),
                    0.0f);
    EXPECT_FLOAT_EQ(MaterialValueNoise2D(1.0e30f, 0.0f), 0.0f);

    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(500, 0));
    const uint32 uv = AddMaterialNode(graph, MaterialNodeKind::UV,
                                      Engine::Vec2(0, 0));
    const uint32 noise = AddMaterialNode(graph, MaterialNodeKind::Noise,
                                         Engine::Vec2(150, 0));
    ASSERT_NE(out, 0u);
    ASSERT_NE(uv, 0u);
    ASSERT_NE(noise, 0u);
    ASSERT_TRUE(SetMaterialNodeValue(graph, noise, 0, 4.0f));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, noise, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, noise, 0, out, 0), 0u);
    const uint32 vec = AddMaterialNode(graph, MaterialNodeKind::VectorParameter,
                                       Engine::Vec2(0, 200));
    const float vecValues[4] = {-0.25f, 1.25f, 2.75f, -1.5f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, vec, vecValues));
    const uint32 fract = AddMaterialNode(graph, MaterialNodeKind::Fract,
                                         Engine::Vec2(150, 200));
    ASSERT_NE(fract, 0u);
    ASSERT_NE(AddMaterialLink(graph, vec, 0, fract, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, fract, 0, out, 4), 0u);

    MaterialEvaluationContext ctx;
    ctx.uv = Engine::Vec2(0.25f, 0.75f);
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_NEAR(surface.baseColor.x,
                MaterialValueNoise2D(1.0f, 3.0f), 1e-5f);
    EXPECT_NEAR(surface.baseColor.y, surface.baseColor.x, 1e-5f);
    EXPECT_NEAR(surface.emissive.x, 0.75f, 1e-5f);
    EXPECT_NEAR(surface.emissive.y, 0.25f, 1e-5f);
    EXPECT_NEAR(surface.emissive.z, 0.75f, 1e-5f);
    EXPECT_NEAR(surface.emissive.w, 0.5f, 1e-5f);
    MaterialSurface again;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, again));
    EXPECT_FLOAT_EQ(again.baseColor.x, surface.baseColor.x);
    EXPECT_FLOAT_EQ(again.emissive.z, surface.emissive.z);

    MaterialCompiledShader shader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader));
    EXPECT_NE(shader.glsl.find("MgMaterialValueNoise"), std::string::npos);
    EXPECT_NE(shader.glsl.find("MgMaterialNoiseHash"), std::string::npos);
    EXPECT_NE(shader.glsl.find("fract("), std::string::npos);
    MaterialCompiledShader shader2;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader2));
    EXPECT_EQ(shader2.glsl, shader.glsl);

    // Serialization preserves the new node kinds through string kind names.
    nlohmann::json json;
    ASSERT_TRUE(SerializeMaterialGraphToJson(graph, json));
    MaterialGraph loaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromJson(json, loaded));
    const MaterialNode* loadedNoise =
        FindMaterialNode(loaded, noise);
    const MaterialNode* loadedFract =
        FindMaterialNode(loaded, fract);
    ASSERT_NE(loadedNoise, nullptr);
    ASSERT_NE(loadedFract, nullptr);
    EXPECT_EQ(loadedNoise->kind, MaterialNodeKind::Noise);
    EXPECT_FLOAT_EQ(loadedNoise->values[0], 4.0f);
    EXPECT_EQ(loadedFract->kind, MaterialNodeKind::Fract);
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Noise), "Noise");
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Fract), "Fract");
}

TEST(MaterialGraphCompiler, EvaluatesFresnelAndCheckerNodes) {
    using namespace Engine::MaterialGraph;
    using Engine::Vec2;
    using Engine::Vec3;
    using Engine::Vec4;
    // Checker parity helper: cell sum modulo 2 with negative-safe parity and
    // safe zero fallbacks for non-finite/out-of-range coordinates.
    EXPECT_FLOAT_EQ(MaterialCheckerValue2D(0.30f, 0.10f, 4.0f), 1.0f);
    EXPECT_FLOAT_EQ(MaterialCheckerValue2D(0.10f, 0.10f, 4.0f), 0.0f);
    EXPECT_FLOAT_EQ(MaterialCheckerValue2D(-0.25f, 0.0f, 4.0f), 1.0f);
    EXPECT_FLOAT_EQ(MaterialCheckerValue2D(
                        std::numeric_limits<float>::quiet_NaN(), 0.0f, 4.0f),
                    0.0f);
    EXPECT_FLOAT_EQ(MaterialCheckerValue2D(1.0e7f, 0.0f, 1.0f), 0.0f);
    const float32 halfSqrt = 0.70710678f;
    EXPECT_NEAR(MaterialFresnel3D(Vec3(0, 0, 1), Vec3(0, 0, 1), 5.0f),
                0.0f, 1e-6f);
    EXPECT_NEAR(MaterialFresnel3D(Vec3(1, 0, 0), Vec3(0, 0, 1), 5.0f),
                1.0f, 1e-6f);
    EXPECT_NEAR(MaterialFresnel3D(Vec3(halfSqrt, 0.0f, halfSqrt),
                                  Vec3(0, 0, 1), 2.0f),
                (1.0f - halfSqrt) * (1.0f - halfSqrt), 1e-5f);
    EXPECT_FLOAT_EQ(MaterialFresnel3D(Vec3(0, 0, 1), Vec3(0, 0, 1), 0.0f),
                    1.0f);
    EXPECT_FLOAT_EQ(MaterialFresnel3D(Vec3(0, 0, 0), Vec3(0, 0, 0), 2.0f),
                    MaterialFresnel3D(Vec3(0, 0, 1), Vec3(0, 0, 1), 2.0f));

    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Vec2(500, 0));
    const uint32 fresnel = AddMaterialNode(graph, MaterialNodeKind::Fresnel,
                                           Vec2(150, 0));
    const uint32 checker = AddMaterialNode(graph, MaterialNodeKind::Checker,
                                           Vec2(150, 200));
    ASSERT_NE(out, 0u);
    ASSERT_NE(fresnel, 0u);
    ASSERT_NE(checker, 0u);
    EXPECT_FLOAT_EQ(FindMaterialNode(graph, fresnel)->values[0], 5.0f);
    EXPECT_FLOAT_EQ(FindMaterialNode(graph, checker)->values[0], 4.0f);
    ASSERT_TRUE(SetMaterialNodeValue(graph, fresnel, 0, 2.0f));
    ASSERT_NE(AddMaterialLink(graph, checker, 1, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, checker, 0, out, 2), 0u);
    ASSERT_NE(AddMaterialLink(graph, fresnel, 0, out, 4), 0u);

    MaterialEvaluationContext ctx;
    ctx.uv = Vec2(0.30f, 0.10f);
    ctx.normal = Vec3(halfSqrt, 0.0f, halfSqrt);
    ctx.viewDirection = Vec3(0.0f, 0.0f, 1.0f);
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.roughness, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.x, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.y, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.z, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 1.0f);
    const float32 fresnelExpected = (1.0f - halfSqrt) * (1.0f - halfSqrt);
    EXPECT_NEAR(surface.emissive.x, fresnelExpected, 1e-5f);

    ctx.uv = Vec2(0.10f, 0.10f);
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.roughness, 0.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.x, 0.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 1.0f);
    ASSERT_TRUE(SetMaterialNodeValue(graph, checker, 0, 2.0f));
    ctx.uv = Vec2(0.30f, 0.10f);
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.roughness, 0.0f);
    ASSERT_TRUE(SetMaterialNodeValue(graph, checker, 0, 4.0f));

    ctx.normal = Vec3(1.0f, 0.0f, 0.0f);
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_NEAR(surface.emissive.x, 1.0f, 1e-5f);
    ctx.normal = Vec3(0.0f, 0.0f, 1.0f);
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_NEAR(surface.emissive.x, 0.0f, 1e-6f);

    surface.baseColor = Vec4(42.0f, 42.0f, 42.0f, 42.0f);
    ctx.viewDirection = Vec3(std::numeric_limits<float>::quiet_NaN(), 0.0f, 1.0f);
    EXPECT_FALSE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.baseColor.x, 42.0f);
    ctx.viewDirection = Vec3(0.0f, 0.0f, 1.0f);

    // Linked Normal input overrides the context normal.
    const uint32 normalParam = AddMaterialNode(
        graph, MaterialNodeKind::VectorParameter, Vec2(0, 400));
    const float normalValues[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, normalParam, normalValues));
    ASSERT_NE(AddMaterialLink(graph, normalParam, 0, fresnel, 0), 0u);
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_NEAR(surface.emissive.x, 1.0f, 1e-5f);

    MaterialCompiledShader shader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader));
    EXPECT_NE(shader.glsl.find("uMaterialNormal"), std::string::npos);
    EXPECT_NE(shader.glsl.find("uMaterialViewDir"), std::string::npos);
    EXPECT_NE(shader.glsl.find("MgMaterialFresnel"), std::string::npos);
    EXPECT_NE(shader.glsl.find("MgMaterialChecker"), std::string::npos);
    MaterialCompiledShader shader2;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader2));
    EXPECT_EQ(shader.glsl, shader2.glsl);

    // Graphs without Fresnel/Checker do not emit their helpers/uniforms.
    MaterialGraph simple;
    const uint32 simpleOut = AddMaterialNode(simple, MaterialNodeKind::Output,
                                             Vec2(300, 0));
    const uint32 constant = AddMaterialNode(simple,
                                            MaterialNodeKind::ConstantFloat,
                                            Vec2(0, 0));
    ASSERT_NE(AddMaterialLink(simple, constant, 0, simpleOut, 0), 0u);
    MaterialCompiledShader simpleShader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(simple, simpleShader));
    EXPECT_EQ(simpleShader.glsl.find("MgMaterialFresnel"), std::string::npos);
    EXPECT_EQ(simpleShader.glsl.find("MgMaterialChecker"), std::string::npos);
    EXPECT_EQ(simpleShader.glsl.find("uMaterialNormal"), std::string::npos);

    nlohmann::json json;
    ASSERT_TRUE(SerializeMaterialGraphToJson(graph, json));
    MaterialGraph loaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromJson(json, loaded));
    const MaterialNode* loadedFresnel = FindMaterialNode(loaded, fresnel);
    const MaterialNode* loadedChecker = FindMaterialNode(loaded, checker);
    ASSERT_NE(loadedFresnel, nullptr);
    ASSERT_NE(loadedChecker, nullptr);
    EXPECT_EQ(loadedFresnel->kind, MaterialNodeKind::Fresnel);
    EXPECT_FLOAT_EQ(loadedFresnel->values[0], 2.0f);
    EXPECT_EQ(loadedChecker->kind, MaterialNodeKind::Checker);
    EXPECT_FLOAT_EQ(loadedChecker->values[0], 4.0f);
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Fresnel), "Fresnel");
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Checker), "Checker");
}

TEST(MaterialGraphCompiler, EvaluatesAbsSaturateAndStepNodes) {
    using namespace Engine::MaterialGraph;
    using Engine::Vec2;
    using Engine::Vec4;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Vec2(500, 0));
    const uint32 vec = AddMaterialNode(graph, MaterialNodeKind::VectorParameter,
                                       Vec2(0, 0));
    const uint32 absNode = AddMaterialNode(graph, MaterialNodeKind::Abs,
                                           Vec2(150, 0));
    const uint32 satNode = AddMaterialNode(graph, MaterialNodeKind::Saturate,
                                           Vec2(300, 0));
    ASSERT_NE(out, 0u);
    ASSERT_NE(vec, 0u);
    ASSERT_NE(absNode, 0u);
    ASSERT_NE(satNode, 0u);
    const float values[4] = {-1.5f, -0.25f, 0.5f, 2.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, vec, values));
    ASSERT_NE(AddMaterialLink(graph, vec, 0, absNode, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, absNode, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, absNode, 0, satNode, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, satNode, 0, out, 4), 0u);

    MaterialEvaluationContext ctx;
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.baseColor.x, 1.5f);
    EXPECT_FLOAT_EQ(surface.baseColor.y, 0.25f);
    EXPECT_FLOAT_EQ(surface.baseColor.z, 0.5f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 2.0f);
    EXPECT_FLOAT_EQ(surface.emissive.x, 1.0f);
    EXPECT_FLOAT_EQ(surface.emissive.y, 0.25f);
    EXPECT_FLOAT_EQ(surface.emissive.z, 0.5f);
    EXPECT_FLOAT_EQ(surface.emissive.w, 1.0f);

    MaterialCompiledShader shader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader));
    EXPECT_NE(shader.glsl.find("abs("), std::string::npos);
    EXPECT_NE(shader.glsl.find("clamp("), std::string::npos);
    MaterialCompiledShader shader2;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader2));
    EXPECT_EQ(shader.glsl, shader2.glsl);

    nlohmann::json json;
    ASSERT_TRUE(SerializeMaterialGraphToJson(graph, json));
    MaterialGraph loaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromJson(json, loaded));
    ASSERT_NE(FindMaterialNode(loaded, absNode), nullptr);
    ASSERT_NE(FindMaterialNode(loaded, satNode), nullptr);
    EXPECT_EQ(FindMaterialNode(loaded, absNode)->kind, MaterialNodeKind::Abs);
    EXPECT_EQ(FindMaterialNode(loaded, satNode)->kind,
              MaterialNodeKind::Saturate);
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Abs), "Abs");
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Saturate), "Saturate");

    // Step compares each component against values[0] (default 0.5).
    MaterialGraph stepGraph;
    const uint32 stepOut = AddMaterialNode(stepGraph, MaterialNodeKind::Output,
                                           Vec2(500, 0));
    const uint32 stepVec = AddMaterialNode(
        stepGraph, MaterialNodeKind::VectorParameter, Vec2(0, 0));
    const uint32 stepNode = AddMaterialNode(stepGraph, MaterialNodeKind::Step,
                                            Vec2(150, 0));
    ASSERT_NE(stepOut, 0u);
    ASSERT_NE(stepVec, 0u);
    ASSERT_NE(stepNode, 0u);
    EXPECT_FLOAT_EQ(FindMaterialNode(stepGraph, stepNode)->values[0], 0.5f);
    const float stepValues[4] = {-1.0f, 0.25f, 0.5f, 2.0f};
    ASSERT_TRUE(SetMaterialNodeValues(stepGraph, stepVec, stepValues));
    ASSERT_NE(AddMaterialLink(stepGraph, stepVec, 0, stepNode, 0), 0u);
    ASSERT_NE(AddMaterialLink(stepGraph, stepNode, 0, stepOut, 0), 0u);
    ASSERT_TRUE(EvaluateMaterialGraph(stepGraph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.baseColor.x, 0.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.y, 0.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.z, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 1.0f);
    ASSERT_TRUE(SetMaterialNodeValue(stepGraph, stepNode, 0, -0.1f));
    ASSERT_TRUE(EvaluateMaterialGraph(stepGraph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.baseColor.x, 0.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.y, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.z, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 1.0f);
    MaterialCompiledShader stepShader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(stepGraph, stepShader));
    EXPECT_NE(stepShader.glsl.find("step(vec4(-0.1000000)"), std::string::npos);
    nlohmann::json stepJson;
    ASSERT_TRUE(SerializeMaterialGraphToJson(stepGraph, stepJson));
    MaterialGraph stepLoaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromJson(stepJson, stepLoaded));
    const MaterialNode* loadedStep = FindMaterialNode(stepLoaded, stepNode);
    ASSERT_NE(loadedStep, nullptr);
    EXPECT_EQ(loadedStep->kind, MaterialNodeKind::Step);
    EXPECT_FLOAT_EQ(loadedStep->values[0], -0.1f);
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Step), "Step");
}

TEST(MaterialGraphCompiler, EvaluatesComponentMaskAndSwizzleNodes) {
    using namespace Engine::MaterialGraph;
    using Engine::Vec2;
    using Engine::Vec4;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Vec2(600, 0));
    const uint32 vec = AddMaterialNode(graph, MaterialNodeKind::VectorParameter,
                                       Vec2(0, 0));
    const uint32 mask = AddMaterialNode(
        graph, MaterialNodeKind::ComponentMask, Vec2(150, 0));
    const uint32 swizzle = AddMaterialNode(graph, MaterialNodeKind::Swizzle,
                                           Vec2(150, 200));
    ASSERT_NE(out, 0u);
    ASSERT_NE(vec, 0u);
    ASSERT_NE(mask, 0u);
    ASSERT_NE(swizzle, 0u);
    const MaterialNode* maskNode = FindMaterialNode(graph, mask);
    const MaterialNode* swizzleNode = FindMaterialNode(graph, swizzle);
    for (uint32 channel = 0; channel < 4; ++channel)
        EXPECT_FLOAT_EQ(maskNode->values[channel], 1.0f);
    EXPECT_FLOAT_EQ(swizzleNode->values[0], 0.0f);
    EXPECT_FLOAT_EQ(swizzleNode->values[1], 1.0f);
    EXPECT_FLOAT_EQ(swizzleNode->values[2], 2.0f);
    EXPECT_FLOAT_EQ(swizzleNode->values[3], 3.0f);

    const float values[4] = {-1.0f, 2.0f, 3.0f, 4.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, vec, values));
    const float maskValues[4] = {1.0f, 0.0f, 1.0f, 0.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, mask, maskValues));
    const float swizzleValues[4] = {3.0f, 2.0f, 1.0f, 0.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, swizzle, swizzleValues));
    ASSERT_NE(AddMaterialLink(graph, vec, 0, mask, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, mask, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, vec, 0, swizzle, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, swizzle, 0, out, 4), 0u);

    MaterialEvaluationContext ctx;
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.baseColor.x, -1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.y, 0.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.z, 3.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 0.0f);
    EXPECT_FLOAT_EQ(surface.emissive.x, 4.0f);
    EXPECT_FLOAT_EQ(surface.emissive.y, 3.0f);
    EXPECT_FLOAT_EQ(surface.emissive.z, 2.0f);
    EXPECT_FLOAT_EQ(surface.emissive.w, -1.0f);

    // Out-of-range/negative swizzle selectors clamp into 0..3.
    const float clampedValues[4] = {-5.0f, 99.0f, 2.0f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, swizzle, clampedValues));
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.emissive.x, -1.0f);
    EXPECT_FLOAT_EQ(surface.emissive.y, 4.0f);
    EXPECT_FLOAT_EQ(surface.emissive.z, 3.0f);
    EXPECT_FLOAT_EQ(surface.emissive.w, 2.0f);
    ASSERT_TRUE(SetMaterialNodeValues(graph, swizzle, swizzleValues));

    MaterialCompiledShader shader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader));
    EXPECT_NE(shader.glsl.find(
                  "vec4(1.0000000, 0.0000000, 1.0000000, 0.0000000)"),
              std::string::npos);
    EXPECT_NE(shader.glsl.find(").wzyx"), std::string::npos);
    MaterialCompiledShader again;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, again));
    EXPECT_EQ(again.glsl, shader.glsl);

    nlohmann::json json;
    ASSERT_TRUE(SerializeMaterialGraphToJson(graph, json));
    MaterialGraph loaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromJson(json, loaded));
    const MaterialNode* loadedMask = FindMaterialNode(loaded, mask);
    const MaterialNode* loadedSwizzle = FindMaterialNode(loaded, swizzle);
    ASSERT_NE(loadedMask, nullptr);
    ASSERT_NE(loadedSwizzle, nullptr);
    EXPECT_EQ(loadedMask->kind, MaterialNodeKind::ComponentMask);
    EXPECT_FLOAT_EQ(loadedMask->values[1], 0.0f);
    EXPECT_EQ(loadedSwizzle->kind, MaterialNodeKind::Swizzle);
    for (uint32 channel = 0; channel < 4; ++channel)
        EXPECT_FLOAT_EQ(loadedSwizzle->values[channel],
                        swizzleValues[channel]);
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::ComponentMask),
                 "ComponentMask");
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Swizzle), "Swizzle");
}

TEST(MaterialGraphCompiler, EvaluatesMinMaxAndAppendNodes) {
    using namespace Engine::MaterialGraph;
    using Engine::Vec2;
    using Engine::Vec4;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Vec2(600, 0));
    const uint32 aNode = AddMaterialNode(
        graph, MaterialNodeKind::VectorParameter, Vec2(0, 0));
    const uint32 bNode = AddMaterialNode(
        graph, MaterialNodeKind::VectorParameter, Vec2(0, 120));
    const uint32 minNode = AddMaterialNode(graph, MaterialNodeKind::Min,
                                           Vec2(180, 0));
    const uint32 maxNode = AddMaterialNode(graph, MaterialNodeKind::Max,
                                           Vec2(180, 120));
    ASSERT_NE(out, 0u);
    ASSERT_NE(aNode, 0u);
    ASSERT_NE(bNode, 0u);
    ASSERT_NE(minNode, 0u);
    ASSERT_NE(maxNode, 0u);
    const float aValues[4] = {1.0f, 5.0f, -2.0f, 4.0f};
    const float bValues[4] = {3.0f, 2.0f, -1.0f, 8.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, aNode, aValues));
    ASSERT_TRUE(SetMaterialNodeValues(graph, bNode, bValues));
    ASSERT_NE(AddMaterialLink(graph, aNode, 0, minNode, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, bNode, 0, minNode, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, minNode, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, aNode, 0, maxNode, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, bNode, 0, maxNode, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, maxNode, 0, out, 4), 0u);

    MaterialEvaluationContext ctx;
    MaterialSurface surface;
    ASSERT_TRUE(EvaluateMaterialGraph(graph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.baseColor.x, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.y, 2.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.z, -2.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 4.0f);
    EXPECT_FLOAT_EQ(surface.emissive.x, 3.0f);
    EXPECT_FLOAT_EQ(surface.emissive.y, 5.0f);
    EXPECT_FLOAT_EQ(surface.emissive.z, -1.0f);
    EXPECT_FLOAT_EQ(surface.emissive.w, 8.0f);

    MaterialCompiledShader shader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader));
    EXPECT_NE(shader.glsl.find("min(("), std::string::npos);
    EXPECT_NE(shader.glsl.find("max(("), std::string::npos);
    MaterialCompiledShader shader2;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(graph, shader2));
    EXPECT_EQ(shader.glsl, shader2.glsl);

    nlohmann::json json;
    ASSERT_TRUE(SerializeMaterialGraphToJson(graph, json));
    MaterialGraph loaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromJson(json, loaded));
    ASSERT_NE(FindMaterialNode(loaded, minNode), nullptr);
    ASSERT_NE(FindMaterialNode(loaded, maxNode), nullptr);
    EXPECT_EQ(FindMaterialNode(loaded, minNode)->kind, MaterialNodeKind::Min);
    EXPECT_EQ(FindMaterialNode(loaded, maxNode)->kind, MaterialNodeKind::Max);
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Min), "Min");
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Max), "Max");

    // Append: Vec3 A + Float B -> Vec4(A.xyz, B.x).
    MaterialGraph appendGraph;
    const uint32 appendOut = AddMaterialNode(
        appendGraph, MaterialNodeKind::Output, Vec2(500, 0));
    const uint32 appendA = AddMaterialNode(
        appendGraph, MaterialNodeKind::VectorParameter, Vec2(0, 0));
    const uint32 appendB = AddMaterialNode(
        appendGraph, MaterialNodeKind::ConstantFloat, Vec2(0, 150));
    const uint32 appendNode = AddMaterialNode(
        appendGraph, MaterialNodeKind::Append, Vec2(180, 0));
    ASSERT_TRUE(SetMaterialNodeValues(appendGraph, appendA, aValues));
    ASSERT_TRUE(SetMaterialNodeValue(appendGraph, appendB, 0, 0.75f));
    ASSERT_NE(AddMaterialLink(appendGraph, appendA, 0, appendNode, 0), 0u);
    ASSERT_NE(AddMaterialLink(appendGraph, appendB, 0, appendNode, 1), 0u);
    ASSERT_NE(AddMaterialLink(appendGraph, appendNode, 0, appendOut, 0), 0u);
    ASSERT_TRUE(EvaluateMaterialGraph(appendGraph, ctx, surface));
    EXPECT_FLOAT_EQ(surface.baseColor.x, 1.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.y, 5.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.z, -2.0f);
    EXPECT_FLOAT_EQ(surface.baseColor.w, 0.75f);
    MaterialCompiledShader appendShader;
    ASSERT_TRUE(CompileMaterialGraphToGlsl(appendGraph, appendShader));
    EXPECT_NE(appendShader.glsl.find("vec4(("), std::string::npos);
    EXPECT_NE(appendShader.glsl.find(").xyz"), std::string::npos);
    nlohmann::json appendJson;
    ASSERT_TRUE(SerializeMaterialGraphToJson(appendGraph, appendJson));
    MaterialGraph appendLoaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromJson(appendJson, appendLoaded));
    const MaterialNode* loadedAppend = FindMaterialNode(appendLoaded, appendNode);
    ASSERT_NE(loadedAppend, nullptr);
    EXPECT_EQ(loadedAppend->kind, MaterialNodeKind::Append);
    EXPECT_STREQ(MaterialNodeKindName(MaterialNodeKind::Append), "Append");
}

TEST(MaterialGraphSerialization, RoundTripsJsonTextAndFileDeterministically) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(420, 30));
    const uint32 tex = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                       Engine::Vec2(40, 30));
    const uint32 uv = AddMaterialNode(graph, MaterialNodeKind::UV,
                                      Engine::Vec2(-120, 30));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/brick.png"));
    const float uvValues[4] = {4.0f, 2.0f, 0.5f, 0.25f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, uv, uvValues));
    ASSERT_TRUE(SetMaterialNodeEnabled(graph, uv, false));
    ASSERT_TRUE(SetMaterialNodeName(graph, tex, "Brick Albedo"));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 1, out, 6), 0u);

    std::string text;
    ASSERT_TRUE(SerializeMaterialGraphToText(graph, text));
    EXPECT_NE(text.find("\"version\": 1"), std::string::npos);
    EXPECT_NE(text.find("\"kind\": \"TextureSample\""), std::string::npos);
    EXPECT_NE(text.find("textures/brick.png"), std::string::npos);
    std::string text2;
    ASSERT_TRUE(SerializeMaterialGraphToText(graph, text2));
    EXPECT_EQ(text, text2);

    MaterialGraph loaded;
    ASSERT_TRUE(DeserializeMaterialGraphFromText(text, loaded));
    ASSERT_EQ(loaded.nodes.size(), graph.nodes.size());
    ASSERT_EQ(loaded.links.size(), graph.links.size());
    EXPECT_EQ(loaded.nextNodeId, graph.nextNodeId);
    EXPECT_EQ(loaded.nextLinkId, graph.nextLinkId);
    EXPECT_EQ(loaded.nodes[1].name, std::string("Brick Albedo"));
    EXPECT_EQ(loaded.nodes[1].texturePath, std::string("textures/brick.png"));
    EXPECT_FLOAT_EQ(loaded.nodes[2].values[0], 4.0f);
    EXPECT_FALSE(loaded.nodes[2].enabled);
    EXPECT_EQ(loaded.links[0].fromNode, loaded.nodes[2].id);
    EXPECT_EQ(loaded.links[0].toNode, loaded.nodes[1].id);
    std::string reloadedText;
    ASSERT_TRUE(SerializeMaterialGraphToText(loaded, reloadedText));
    EXPECT_EQ(text, reloadedText);

    const auto tempPath = std::filesystem::temp_directory_path() /
                          "engine_material_graph_9415.json";
    ASSERT_TRUE(SaveMaterialGraphToFile(graph, tempPath.string()));
    MaterialGraph fromFile;
    ASSERT_TRUE(LoadMaterialGraphFromFile(tempPath.string(), fromFile));
    std::string fileText;
    ASSERT_TRUE(SerializeMaterialGraphToText(fromFile, fileText));
    EXPECT_EQ(text, fileText);
    std::error_code removeError;
    std::filesystem::remove(tempPath, removeError);
    EXPECT_FALSE(LoadMaterialGraphFromFile(
        (tempPath.string() + ".missing"), fromFile));
}

TEST(MaterialGraphSerialization, RejectsMalformedJsonWithoutTouchingOutput) {
    using namespace Engine::MaterialGraph;
    MaterialGraph valid;
    AddMaterialNode(valid, MaterialNodeKind::Output, Engine::Vec2(0, 0));
    const uint32 color =
        AddMaterialNode(valid, MaterialNodeKind::Color, Engine::Vec2(50, 0));
    ASSERT_NE(AddMaterialLink(valid, color, 0, 1, 0), 0u);
    nlohmann::json base;
    ASSERT_TRUE(SerializeMaterialGraphToJson(valid, base));

    MaterialGraph sentinel;
    AddMaterialNode(sentinel, MaterialNodeKind::Color, Engine::Vec2(9, 9));
    const MaterialGraph snapshot = sentinel;

    const auto rejects = [&](const nlohmann::json& bad) {
        MaterialGraph target = snapshot;
        EXPECT_FALSE(DeserializeMaterialGraphFromJson(bad, target));
        ASSERT_EQ(target.nodes.size(), snapshot.nodes.size());
        EXPECT_EQ(target.nodes[0].id, snapshot.nodes[0].id);
        EXPECT_EQ(target.nodes[0].position.x, snapshot.nodes[0].position.x);
    };

    nlohmann::json wrongVersion = base;
    wrongVersion["version"] = 2;
    rejects(wrongVersion);

    nlohmann::json unknownKind = base;
    unknownKind["nodes"][1]["kind"] = "NotANode";
    rejects(unknownKind);

    nlohmann::json wrongType = base;
    wrongType["nodes"][0]["position"] = "oops";
    rejects(wrongType);

    nlohmann::json missingField = base;
    missingField["nodes"][0].erase("enabled");
    rejects(missingField);

    nlohmann::json badPin = base;
    badPin["links"][0]["toInput"] = 99;
    rejects(badPin);

    nlohmann::json duplicateNode = base;
    duplicateNode["nodes"].push_back(duplicateNode["nodes"][0]);
    rejects(duplicateNode);

    nlohmann::json staleCounter = base;
    staleCounter["nextNodeId"] = 1;
    rejects(staleCounter);

    MaterialGraph untouched = snapshot;
    EXPECT_FALSE(DeserializeMaterialGraphFromText("{ not json", untouched));
    EXPECT_EQ(untouched.nodes.size(), snapshot.nodes.size());
    EXPECT_FALSE(DeserializeMaterialGraphFromText("", untouched));

    MaterialGraph invalidSerialize;
    AddMaterialNode(invalidSerialize, MaterialNodeKind::Color,
                    Engine::Vec2(0, 0));
    invalidSerialize.nodes[0].position.x =
        std::numeric_limits<float>::quiet_NaN();
    std::string invalidOut = "keep";
    EXPECT_FALSE(SerializeMaterialGraphToText(invalidSerialize, invalidOut));
    EXPECT_EQ(invalidOut, std::string("keep"));
}

TEST(MaterialGraphSerialization, ClipboardCopyPasteRemapsAndRollsBack) {
    using namespace Engine::MaterialGraph;
    MaterialGraph source;
    const uint32 out = AddMaterialNode(source, MaterialNodeKind::Output,
                                       Engine::Vec2(400, 0));
    const uint32 color = AddMaterialNode(source, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    const uint32 mult = AddMaterialNode(source, MaterialNodeKind::Multiply,
                                        Engine::Vec2(200, 0));
    ASSERT_NE(AddMaterialLink(source, color, 0, mult, 0), 0u);
    ASSERT_NE(AddMaterialLink(source, mult, 0, out, 0), 0u);

    MaterialGraphClipboard clipboard;
    EXPECT_TRUE(clipboard.empty);
    EXPECT_FALSE(CopyMaterialNodesToClipboard(source, {999}, clipboard));
    EXPECT_TRUE(clipboard.empty);
    ASSERT_TRUE(CopyMaterialNodesToClipboard(source, {color, mult},
                                             clipboard));
    EXPECT_FALSE(clipboard.empty);
    ASSERT_EQ(clipboard.graph.nodes.size(), 2u);
    ASSERT_EQ(clipboard.graph.links.size(), 1u)
        << "external link to Output must not be copied";
    EXPECT_EQ(clipboard.graph.links[0].fromNode, clipboard.graph.nodes[0].id);
    EXPECT_EQ(clipboard.graph.links[0].toNode, clipboard.graph.nodes[1].id);

    MaterialGraph target = source;
    std::vector<uint32> created;
    ASSERT_TRUE(PasteMaterialGraphClipboard(clipboard, target,
                                            Engine::Vec2(15, -25), created));
    ASSERT_EQ(created.size(), 2u);
    EXPECT_GT(created[0], out);
    EXPECT_GT(created[1], created[0]);
    EXPECT_EQ(target.nodes.size(), 5u);
    EXPECT_EQ(target.links.size(), 3u);
    const MaterialNode* pastedColor = FindMaterialNode(target, created[0]);
    const MaterialNode* pastedMult = FindMaterialNode(target, created[1]);
    ASSERT_NE(pastedColor, nullptr);
    ASSERT_NE(pastedMult, nullptr);
    EXPECT_FLOAT_EQ(pastedColor->position.x, 15.0f);
    EXPECT_FLOAT_EQ(pastedColor->position.y, -25.0f);
    const MaterialLink* pastedLink = nullptr;
    for (const MaterialLink& link : target.links) {
        if (link.fromNode == created[0] && link.toNode == created[1])
            pastedLink = &link;
    }
    ASSERT_NE(pastedLink, nullptr);
    EXPECT_EQ(pastedLink->fromOutput, 0u);
    EXPECT_EQ(pastedLink->toInput, 0u);
    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(ValidateMaterialGraph(target, issues));

    // Paste a subgraph containing an Output into a graph that already has one.
    MaterialGraphClipboard outputClip;
    ASSERT_TRUE(CopyMaterialNodesToClipboard(source, {out}, outputClip));
    const MaterialGraph beforeFailedPaste = target;
    created = {777};
    EXPECT_FALSE(PasteMaterialGraphClipboard(outputClip, target,
                                             Engine::Vec2(0, 0), created));
    EXPECT_EQ(target.nodes.size(), beforeFailedPaste.nodes.size());
    EXPECT_EQ(target.links.size(), beforeFailedPaste.links.size());
    EXPECT_EQ(created, std::vector<uint32>{777})
        << "failed paste must not overwrite outputs";

    const MaterialGraph beforeInvalid = target;
    EXPECT_FALSE(PasteMaterialGraphClipboard(
        clipboard, target,
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f),
        created));
    EXPECT_EQ(target.nodes.size(), beforeInvalid.nodes.size());
    EXPECT_TRUE(PasteMaterialGraphClipboard(clipboard, source,
                                            Engine::Vec2(5, 5), created));
    std::vector<uint32> createdAgain;
    ASSERT_TRUE(PasteMaterialGraphClipboard(clipboard, source,
                                            Engine::Vec2(10, 10),
                                            createdAgain));
    EXPECT_NE(created[0], createdAgain[0]);
    EXPECT_NE(createdAgain[0], out);
    EXPECT_TRUE(ValidateMaterialGraph(source, issues));
}

TEST(MaterialGraphEditorState, CommandsUndoRedoAndBoundedHistory) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor(3);
    const uint32 out = editor.AddNode(MaterialNodeKind::Output,
                                      Engine::Vec2(400, 0));
    ASSERT_NE(out, 0u);
    EXPECT_EQ(editor.AddNode(MaterialNodeKind::Output, Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(editor.UndoDepth(), 1u);
    const uint32 color = editor.AddNode(MaterialNodeKind::Color,
                                        Engine::Vec2(0, 0));
    ASSERT_NE(color, 0u);
    const uint32 mult = editor.AddNode(MaterialNodeKind::Multiply,
                                       Engine::Vec2(200, 0));
    ASSERT_NE(mult, 0u);
    const uint32 link1 = editor.ConnectPins(color, 0, mult, 0);
    ASSERT_NE(link1, 0u);
    EXPECT_EQ(editor.ConnectPins(color, 0, mult, 0), 0u)
        << "occupied input rejected without history";
    const size_t depthBeforeBad = editor.UndoDepth();
    EXPECT_EQ(editor.ConnectPins(mult, 0, mult, 1), 0u);
    EXPECT_EQ(editor.UndoDepth(), depthBeforeBad);
    const uint32 link2 = editor.ConnectPins(mult, 0, out, 0);
    ASSERT_NE(link2, 0u);
    ASSERT_TRUE(editor.SetNodeValue(color, 0, 0.25f));
    ASSERT_FALSE(editor.SetNodeValue(color, 0, 0.25f))
        << "no-op value set must not record history";
    ASSERT_TRUE(editor.SetNodeTexturePath(color, "nope") == false);
    const size_t depthAfterEdits = editor.UndoDepth();
    EXPECT_EQ(depthAfterEdits, 3u) << "bounded history keeps newest 3";
    EXPECT_FALSE(editor.CanRedo());

    EXPECT_TRUE(editor.IsLinkSelected(link2));
    EXPECT_TRUE(editor.SelectNode(out, true));
    EXPECT_TRUE(editor.IsNodeSelected(out));
    EXPECT_TRUE(editor.Undo());
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), color)->values[0], 1.0f);
    EXPECT_TRUE(editor.CanRedo());
    EXPECT_TRUE(editor.Redo());
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), color)->values[0], 0.25f);
    const auto snapshot = editor.Graph();
    const uint32 nameId = editor.AddNode(MaterialNodeKind::Time,
                                         Engine::Vec2(10, 10));
    ASSERT_NE(nameId, 0u);
    EXPECT_FALSE(editor.CanRedo()) << "new edit clears redo stack";
    ASSERT_TRUE(editor.RemoveNode(color));
    EXPECT_EQ(FindMaterialNode(editor.Graph(), color), nullptr);
    EXPECT_EQ(editor.Graph().links.size(), 1u)
        << "removing node cascades only its incident links";
    EXPECT_FALSE(editor.IsNodeSelected(color));
    EXPECT_TRUE(editor.Undo());
    ASSERT_NE(FindMaterialNode(editor.Graph(), color), nullptr);
    EXPECT_EQ(editor.Graph().links.size(), 2u);
    (void)snapshot;

    MaterialGraph invalid = editor.Graph();
    invalid.nodes[0].id = 0;
    const MaterialGraph beforeInvalid = editor.Graph();
    EXPECT_FALSE(editor.SetGraph(invalid));
    EXPECT_EQ(editor.Graph().nodes.size(), beforeInvalid.nodes.size());
    EXPECT_EQ(editor.Graph().nodes[0].id, beforeInvalid.nodes[0].id);
}

TEST(MaterialGraphEditorState, DragPreviewCommitCancelAndGuards) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor;
    const uint32 a = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(10, 20));
    const uint32 b = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(100, 40));
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_TRUE(editor.SelectNode(a));
    ASSERT_TRUE(editor.SelectNode(b, true));
    ASSERT_TRUE(editor.BeginNodeDrag());

    // While a drag is active other mutating commands are rejected.
    EXPECT_EQ(editor.AddNode(MaterialNodeKind::Time, Engine::Vec2(0, 0)), 0u);
    EXPECT_FALSE(editor.CanUndo());
    EXPECT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(25, -5)));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 35.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 35.0f, 1e-5f);
    EXPECT_FALSE(editor.PreviewMoveSelection(
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f)));
    EXPECT_FALSE(editor.EndNodeDrag(false));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 40.0f, 1e-5f);

    ASSERT_TRUE(editor.BeginNodeDrag());
    ASSERT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(30, 10)));
    EXPECT_FALSE(editor.BeginNodeDrag());
    EXPECT_TRUE(editor.EndNodeDrag(true));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 40.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 50.0f, 1e-5f);
    const size_t depthAfterDrag = editor.UndoDepth();
    EXPECT_TRUE(editor.Undo());
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);
    EXPECT_TRUE(editor.Redo());
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.x, 130.0f, 1e-5f);
    EXPECT_EQ(editor.UndoDepth(), depthAfterDrag);

    ASSERT_TRUE(editor.SelectNode(a));
    EXPECT_TRUE(editor.MoveSelectedNodes(Engine::Vec2(-5.0f, 4.0f)));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 35.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.y, 34.0f, 1e-5f);
    const uint64 hashBefore = editor.Graph().nextNodeId;
    EXPECT_FALSE(editor.MoveSelectedNodes(Engine::Vec2(0.0f, 0.0f)));
    EXPECT_EQ(editor.Graph().nextNodeId, hashBefore);
}

TEST(MaterialGraphEditorState, DragPreviewGridSnap) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor;
    const uint32 a = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(10, 20));
    const uint32 b = editor.AddNode(MaterialNodeKind::Color,
                                    Engine::Vec2(100, 40));
    ASSERT_NE(a, 0u);
    ASSERT_NE(b, 0u);
    ASSERT_TRUE(editor.SelectNode(a));
    ASSERT_TRUE(editor.SelectNode(b, true));

    // Invalid grid sizes reject without changing the preview.
    ASSERT_TRUE(editor.BeginNodeDrag());
    EXPECT_FALSE(editor.PreviewMoveSelection(
        Engine::Vec2(25, -5),
        std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(editor.PreviewMoveSelection(Engine::Vec2(25, -5), -10.0f));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);

    // Grid 50: a (10,20)+(25,-5) = (35,15) -> (50, 0);
    //          b (100,40)+(25,-5) = (125,35) -> (150, 50).
    ASSERT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(25, -5), 50.0f));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 50.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.y, 0.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.x, 150.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 50.0f, 1e-5f);
    // Repeating the same delta/grid is idempotent (same snapped preview).
    EXPECT_TRUE(editor.PreviewMoveSelection(Engine::Vec2(25, -5), 50.0f));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 50.0f, 1e-5f);
    // Ending the drag commits the snapped positions as one undo step.
    ASSERT_TRUE(editor.EndNodeDrag(true));
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 50.0f, 1e-5f);
    ASSERT_TRUE(editor.Undo());
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), a)->position.x, 10.0f, 1e-5f);
    EXPECT_NEAR(FindMaterialNode(editor.Graph(), b)->position.y, 40.0f, 1e-5f);

    // Panel drag-snap toggle feeds the effective grid size.
    Engine::MaterialGraphPanel panel;
    EXPECT_FALSE(panel.SnapDragToGrid());
    EXPECT_FLOAT_EQ(panel.SnapDragGridSize(), 0.0f);
    panel.SetSnapDragToGrid(true);
    EXPECT_TRUE(panel.SnapDragToGrid());
    EXPECT_FLOAT_EQ(panel.SnapDragGridSize(), 50.0f);
    panel.SetSnapDragToGrid(false);
    EXPECT_FLOAT_EQ(panel.SnapDragGridSize(), 0.0f);
}

TEST(MaterialGraphEditorState, ClipboardDuplicateAndDeleteSelection) {
    using namespace Engine::MaterialGraph;
    MaterialGraphEditorState editor;
    const uint32 out = editor.AddNode(MaterialNodeKind::Output,
                                      Engine::Vec2(400, 0));
    const uint32 color = editor.AddNode(MaterialNodeKind::Color,
                                        Engine::Vec2(0, 0));
    const uint32 mult = editor.AddNode(MaterialNodeKind::Multiply,
                                       Engine::Vec2(200, 0));
    const uint32 l1 = editor.ConnectPins(color, 0, mult, 0);
    const uint32 l2 = editor.ConnectPins(mult, 0, out, 0);
    ASSERT_NE(l1, 0u);
    ASSERT_NE(l2, 0u);

    EXPECT_FALSE(editor.CopySelection()) << "no selected nodes";
    ASSERT_TRUE(editor.SelectNode(color));
    ASSERT_TRUE(editor.SelectNode(mult, true));
    ASSERT_TRUE(editor.CopySelection());
    EXPECT_TRUE(editor.HasClipboard());
    const size_t nodesBefore = editor.Graph().nodes.size();
    ASSERT_TRUE(editor.PasteClipboard(Engine::Vec2(12, 18)));
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBefore + 2);
    EXPECT_EQ(editor.SelectedNodes().size(), 2u);
    for (uint32 id : editor.SelectedNodes())
        EXPECT_NE(FindMaterialNode(editor.Graph(), id), nullptr);
    std::vector<MaterialGraphIssue> issues;
    EXPECT_TRUE(editor.Validate(issues));

    ASSERT_TRUE(editor.SelectNode(color));
    ASSERT_TRUE(editor.DuplicateSelection(Engine::Vec2(30, 0)));
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBefore + 3);
    EXPECT_TRUE(editor.Validate(issues));

    // Delete selected copied node cascades its internal link only.
    ASSERT_TRUE(editor.SelectNode(mult));
    const size_t linksBefore = editor.Graph().links.size();
    EXPECT_TRUE(editor.DeleteSelection());
    EXPECT_LT(editor.Graph().links.size(), linksBefore);
    EXPECT_TRUE(editor.SelectedNodes().empty());
    EXPECT_FALSE(editor.DeleteSelection()) << "empty selection is a no-op";
    EXPECT_EQ(FindMaterialLink(editor.Graph(), l1), nullptr);
    EXPECT_NE(FindMaterialNode(editor.Graph(), color), nullptr);
    EXPECT_TRUE(editor.Validate(issues));

    // Paste an Output-containing selection into graph with existing Output.
    ASSERT_TRUE(editor.SelectNode(out));
    ASSERT_TRUE(editor.CopySelection());
    const size_t nodesBeforeRejected = editor.Graph().nodes.size();
    EXPECT_FALSE(editor.PasteClipboard());
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBeforeRejected);
    std::vector<uint32> invalidOffsetSelection = editor.SelectedNodes();
    EXPECT_FALSE(editor.PasteClipboard(
        Engine::Vec2(std::numeric_limits<float>::quiet_NaN(), 0.0f)));
    EXPECT_EQ(editor.Graph().nodes.size(), nodesBeforeRejected);
    EXPECT_EQ(editor.SelectedNodes().size(), invalidOffsetSelection.size());

    // Clipboard survives undo/redo and remains usable.
    EXPECT_TRUE(editor.Undo());
    EXPECT_TRUE(editor.CopySelection());
    EXPECT_TRUE(editor.HasClipboard());
}

TEST(MaterialGraphPreview, RendersDeterministicCheckerAndRedSphere) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(200, 0));
    const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    const float red[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(graph, color, red));
    ASSERT_NE(AddMaterialLink(graph, color, 0, out, 0), 0u);

    MaterialPreviewSettings settings;
    settings.width = 64;
    settings.height = 64;
    settings.lightDirection = Engine::Vec3(0.0f, 0.0f, 1.0f);
    MaterialPreviewImage image;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, nullptr, image));
    ASSERT_TRUE(image.Valid());
    EXPECT_EQ(image.width, 64u);
    EXPECT_EQ(image.height, 64u);
    EXPECT_EQ(image.rgba.size(), 64u * 64u * 4u);

    // Checkerboard corners: cell 0 dark, adjacent cell light.
    const uint8* topLeft = image.Pixel(0, 0);
    ASSERT_NE(topLeft, nullptr);
    EXPECT_EQ(topLeft[0], 110u);
    EXPECT_EQ(topLeft[1], 110u);
    EXPECT_EQ(topLeft[2], 110u);
    EXPECT_EQ(topLeft[3], 255u);
    const uint8* nextCell = image.Pixel(settings.backgroundCellSize, 0);
    ASSERT_NE(nextCell, nullptr);
    EXPECT_EQ(nextCell[0], 138u);
    EXPECT_EQ(nextCell[3], 255u);

    // Center of sphere is pure red-dominant and lit.
    const uint8* center = image.Pixel(32, 32);
    ASSERT_NE(center, nullptr);
    EXPECT_GT(center[0], 180u);
    EXPECT_LT(center[1], 40u);
    EXPECT_LT(center[2], 40u);
    EXPECT_EQ(center[3], 255u);

    // Determinism.
    MaterialPreviewImage second;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, nullptr, second));
    EXPECT_EQ(image.rgba, second.rgba);

    // Sphere coverage with transparent background.
    settings.showBackground = false;
    MaterialPreviewImage onlySphere;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, nullptr,
                                           onlySphere));
    ASSERT_NE(onlySphere.Pixel(0, 0), nullptr);
    EXPECT_EQ(onlySphere.Pixel(0, 0)[3], 0u);
    uint32 covered = 0;
    for (uint32 y = 0; y < onlySphere.height; ++y) {
        for (uint32 x = 0; x < onlySphere.width; ++x) {
            if (onlySphere.Pixel(x, y)[3] == 255u) ++covered;
        }
    }
    // Expected area: pi * (0.82 * 32)^2 ~= 2164 pixels.
    EXPECT_GT(covered, 2000u);
    EXPECT_LT(covered, 2350u);
    EXPECT_EQ(image.Pixel(0, 0)[0], 110u)
        << "failed-free settings must not mutate earlier image";

    // On failure the previous image is preserved untouched.
    MaterialPreviewSettings bad = settings;
    bad.width = 0;
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    EXPECT_EQ(image.width, 64u);
    EXPECT_EQ(image.rgba, second.rgba);
    bad = settings;
    bad.lightDirection = Engine::Vec3(0.0f, 0.0f, 0.0f);
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    bad = settings;
    bad.sphereRadius = 0.0f;
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    bad = settings;
    bad.width = 4096;
    bad.height = 4096;
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, bad, nullptr, image));
    EXPECT_EQ(image.rgba, second.rgba);
}

TEST(MaterialGraphPreview, LightingRespondsToRoughnessTimeAndEmissive) {
    using namespace Engine::MaterialGraph;
    MaterialPreviewSettings settings;
    settings.width = 32;
    settings.height = 32;
    settings.lightDirection = Engine::Vec3(0.0f, 0.0f, 1.0f);
    settings.showBackground = false;

    const auto renderCenter = [&](const MaterialGraph& g,
                                  const MaterialPreviewSettings& s,
                                  uint8 outPixel[4]) {
        MaterialPreviewImage image;
        if (!RenderMaterialGraphPreview(g, s, nullptr, image)) return false;
        const uint8* p = image.Pixel(16, 16);
        if (!p) return false;
        for (int i = 0; i < 4; ++i) outPixel[i] = p[i];
        return true;
    };

    const auto makeRoughnessGraph = [](float32 roughness,
                                       float32 metallic) {
        MaterialGraph graph;
        const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                           Engine::Vec2(300, 0));
        const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                             Engine::Vec2(0, 0));
        const uint32 rough = AddMaterialNode(
            graph, MaterialNodeKind::ConstantFloat, Engine::Vec2(0, 100));
        const uint32 metal = AddMaterialNode(
            graph, MaterialNodeKind::ConstantFloat, Engine::Vec2(0, 200));
        const float white[4] = {0.8f, 0.2f, 0.2f, 1.0f};
        SetMaterialNodeValues(graph, color, white);
        SetMaterialNodeValue(graph, rough, 0, roughness);
        SetMaterialNodeValue(graph, metal, 0, metallic);
        AddMaterialLink(graph, color, 0, out, 0);
        AddMaterialLink(graph, rough, 0, out, 2);
        AddMaterialLink(graph, metal, 0, out, 1);
        return graph;
    };

    uint8 smooth[4] = {0, 0, 0, 0};
    uint8 rough[4] = {0, 0, 0, 0};
    uint8 metal[4] = {0, 0, 0, 0};
    ASSERT_TRUE(renderCenter(makeRoughnessGraph(0.0f, 0.0f), settings, smooth));
    ASSERT_TRUE(renderCenter(makeRoughnessGraph(1.0f, 0.0f), settings, rough));
    ASSERT_TRUE(renderCenter(makeRoughnessGraph(0.0f, 1.0f), settings, metal));
    EXPECT_GT(smooth[0], rough[0])
        << "smooth surface must show a stronger center specular highlight";
    EXPECT_NE(smooth[0], metal[0])
        << "metallic response must differ from dielectric response";

    // Time node into emissive: t = 0 is dark, t = 0.5 lights up red channel.
    MaterialGraph timed;
    const uint32 out = AddMaterialNode(timed, MaterialNodeKind::Output,
                                       Engine::Vec2(200, 0));
    const uint32 time = AddMaterialNode(timed, MaterialNodeKind::Time,
                                        Engine::Vec2(0, 0));
    const uint32 black = AddMaterialNode(timed, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 100));
    const float blackValues[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_TRUE(SetMaterialNodeValues(timed, black, blackValues));
    ASSERT_NE(AddMaterialLink(timed, black, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(timed, time, 0, out, 4), 0u);
    MaterialPreviewSettings darkSettings = settings;
    darkSettings.time = 0.0f;
    MaterialPreviewSettings brightSettings = settings;
    brightSettings.time = 0.5f;
    uint8 darkPixel[4] = {0, 0, 0, 0};
    uint8 brightPixel[4] = {0, 0, 0, 0};
    ASSERT_TRUE(renderCenter(timed, darkSettings, darkPixel));
    ASSERT_TRUE(renderCenter(timed, brightSettings, brightPixel));
    EXPECT_GT(brightPixel[0], darkPixel[0]);
}

TEST(MaterialGraphPreview, SamplesTexturesAndFailsClosedOnErrors) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(300, 0));
    const uint32 uv = AddMaterialNode(graph, MaterialNodeKind::UV,
                                      Engine::Vec2(-100, 0));
    const uint32 tex = AddMaterialNode(graph, MaterialNodeKind::TextureSample,
                                       Engine::Vec2(100, 0));
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, "textures/preview.png"));
    ASSERT_NE(AddMaterialLink(graph, uv, 0, tex, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, tex, 0, out, 0), 0u);

    MaterialPreviewSettings settings;
    settings.width = 32;
    settings.height = 32;
    settings.lightDirection = Engine::Vec3(0.0f, 0.0f, 1.0f);
    settings.showBackground = false;

    std::string requestedPath;
    Engine::Vec2 centerUv(9.0f, 9.0f);
    float32 bestCenterDistance = 1e9f;
    auto provider = [&](const std::string& path, const Engine::Vec2& uvSample,
                        Engine::Vec4& rgba) {
        requestedPath = path;
        const float32 dx = uvSample.x - 0.5f;
        const float32 dy = uvSample.y - 0.5f;
        const float32 distance = dx * dx + dy * dy;
        if (distance < bestCenterDistance) {
            bestCenterDistance = distance;
            centerUv = uvSample;
        }
        rgba = Engine::Vec4(0.1f, 0.8f, 0.2f, 1.0f);
        return true;
    };
    MaterialPreviewImage image;
    ASSERT_TRUE(RenderMaterialGraphPreview(graph, settings, provider, image));
    EXPECT_EQ(requestedPath, std::string("textures/preview.png"));
    EXPECT_NEAR(centerUv.x, 0.5f, 0.02f);
    EXPECT_NEAR(centerUv.y, 0.5f, 0.02f);
    const uint8* center = image.Pixel(16, 16);
    ASSERT_NE(center, nullptr);
    EXPECT_GT(center[1], center[0] + 40)
        << "green texture sample must dominate center color";
    EXPECT_EQ(center[3], 255u);

    // Missing provider fails closed and preserves previous image.
    MaterialPreviewImage sentinel = image;
    std::vector<MaterialGraphIssue> issues;
    EXPECT_FALSE(RenderMaterialGraphPreview(
        graph, settings, nullptr, image, &issues));
    EXPECT_EQ(image.rgba, sentinel.rgba);
    EXPECT_EQ(image.width, sentinel.width);

    // Provider failure fails closed.
    auto failingProvider = [](const std::string&, const Engine::Vec2&,
                              Engine::Vec4&) { return false; };
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, settings, failingProvider,
                                            image));
    EXPECT_EQ(image.rgba, sentinel.rgba);

    // Provider returning non-finite data fails closed.
    auto nanProvider = [](const std::string&, const Engine::Vec2&,
                          Engine::Vec4& rgba) {
        rgba = Engine::Vec4(std::numeric_limits<float>::quiet_NaN(), 0.0f,
                            0.0f, 1.0f);
        return true;
    };
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, settings, nanProvider,
                                            image));
    EXPECT_EQ(image.rgba, sentinel.rgba);

    // Missing texture path fails closed.
    ASSERT_TRUE(SetMaterialNodeTexturePath(graph, tex, ""));
    EXPECT_FALSE(RenderMaterialGraphPreview(graph, settings, provider, image));
    EXPECT_EQ(image.rgba, sentinel.rgba);

    // Invalid graph fails closed.
    MaterialGraph invalid;
    const uint32 color = AddMaterialNode(invalid, MaterialNodeKind::Color,
                                         Engine::Vec2(0, 0));
    invalid.links.push_back({1, color, 0, color, 0});
    EXPECT_FALSE(RenderMaterialGraphPreview(invalid, settings, provider,
                                            image, &issues));
    EXPECT_TRUE(HasMaterialGraphErrors(issues));
    EXPECT_EQ(image.rgba, sentinel.rgba);
}

TEST(MaterialGraphLayout, CatalogSearchIsCaseInsensitiveAndDeterministic) {
    using namespace Engine::MaterialGraph;
    const auto& catalog = MaterialNodeCatalog();
    EXPECT_EQ(catalog.size(),
              static_cast<size_t>(MaterialNodeKind::Count));
    EXPECT_EQ(catalog.front().kind, MaterialNodeKind::Output);
    EXPECT_STREQ(catalog.front().name.c_str(), "Material Output");
    EXPECT_STREQ(catalog.front().category.c_str(), "Output");

    const auto sample = SearchMaterialNodeCatalog("sample");
    ASSERT_EQ(sample.size(), 1u);
    EXPECT_EQ(sample[0].kind, MaterialNodeKind::TextureSample);

    const auto math = SearchMaterialNodeCatalog("MATH");
    EXPECT_EQ(math.size(), 20u)
        << "Add/Subtract/Multiply/Divide/Lerp/Clamp/OneMinus/Power/Sine/Dot/"
           "Normalize/Fract/Abs/Saturate/Step/ComponentMask/Swizzle/Min/Max/"
           "Append";
    const auto procedural = SearchMaterialNodeCatalog("noise");
    ASSERT_EQ(procedural.size(), 1u);
    EXPECT_EQ(procedural[0].kind, MaterialNodeKind::Noise);
    EXPECT_EQ(procedural[0].category, std::string("Procedural"));
    const auto proceduralAll = SearchMaterialNodeCatalog("", "procedural");
    EXPECT_EQ(proceduralAll.size(), 3u);
    const auto fresnel = SearchMaterialNodeCatalog("fresnel");
    ASSERT_EQ(fresnel.size(), 1u);
    EXPECT_EQ(fresnel[0].kind, MaterialNodeKind::Fresnel);
    EXPECT_EQ(fresnel[0].category, std::string("Procedural"));
    const auto checker = SearchMaterialNodeCatalog("checker");
    ASSERT_EQ(checker.size(), 1u);
    EXPECT_EQ(checker[0].kind, MaterialNodeKind::Checker);
    EXPECT_EQ(checker[0].category, std::string("Procedural"));

    const auto inputCategory = SearchMaterialNodeCatalog("", "input");
    EXPECT_EQ(inputCategory.size(), 5u);
    for (const auto& entry : inputCategory)
        EXPECT_EQ(MaterialAsciiLower(entry.category), std::string("input"));

    const auto vectorParam = SearchMaterialNodeCatalog("vector parameter");
    ASSERT_EQ(vectorParam.size(), 1u);
    EXPECT_EQ(vectorParam[0].kind, MaterialNodeKind::VectorParameter);

    const auto empty = SearchMaterialNodeCatalog("   ");
    EXPECT_EQ(empty.size(), catalog.size());
    EXPECT_TRUE(SearchMaterialNodeCatalog("not-a-real-node").empty());
    EXPECT_TRUE(SearchMaterialNodeCatalog("sample", "math").empty());

    const auto repeated = SearchMaterialNodeCatalog("MATH");
    ASSERT_EQ(repeated.size(), math.size());
    for (size_t i = 0; i < math.size(); ++i)
        EXPECT_EQ(repeated[i].kind, math[i].kind);

    const Engine::Vec2 colorSize =
        GetMaterialNodeSize(MaterialNodeKind::Color);
    const Engine::Vec2 outputSize =
        GetMaterialNodeSize(MaterialNodeKind::Output);
    EXPECT_FLOAT_EQ(colorSize.x, 220.0f);
    EXPECT_LT(colorSize.y, outputSize.y)
        << "Output with 7 pins must be taller than a one-pin Color node";
}

TEST(MaterialGraphLayout, AutoLayoutLayersBarycenterAndFailClosed) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 out = AddMaterialNode(graph, MaterialNodeKind::Output,
                                       Engine::Vec2(999, 999));
    const uint32 color = AddMaterialNode(graph, MaterialNodeKind::Color,
                                         Engine::Vec2(-50, 70));
    const uint32 half = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                        Engine::Vec2(33, -20));
    const uint32 rough = AddMaterialNode(graph, MaterialNodeKind::ConstantFloat,
                                         Engine::Vec2(88, 12));
    const uint32 mult = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                        Engine::Vec2(5, 5));
    ASSERT_NE(AddMaterialLink(graph, color, 0, mult, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, half, 0, mult, 1), 0u);
    ASSERT_NE(AddMaterialLink(graph, mult, 0, out, 0), 0u);
    ASSERT_NE(AddMaterialLink(graph, rough, 0, out, 2), 0u);

    MaterialGraphLayoutOptions options;
    options.originX = 10.0f;
    options.originY = 20.0f;
    options.columnSpacing = 60.0f;
    options.rowSpacing = 36.0f;
    std::unordered_map<uint32, Engine::Vec2> positions;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(graph, options, positions));
    ASSERT_EQ(positions.size(), 5u);
    EXPECT_FLOAT_EQ(positions[out].x, 10.0f + 2.0f * (220.0f + 60.0f));
    EXPECT_FLOAT_EQ(positions[mult].x, 10.0f + 1.0f * (220.0f + 60.0f));
    EXPECT_FLOAT_EQ(positions[color].x, 10.0f);
    EXPECT_FLOAT_EQ(positions[half].x, 10.0f);
    EXPECT_FLOAT_EQ(positions[rough].x, 10.0f);
    const float32 yColor = positions[color].y;
    const float32 yHalf = positions[half].y;
    const float32 yRough = positions[rough].y;
    EXPECT_LT(yColor, yHalf);
    EXPECT_LT(yHalf, yRough);
    EXPECT_GE(yColor, options.originY);
    const float32 layer0Height =
        GetMaterialNodeSize(MaterialNodeKind::Color).y +
        GetMaterialNodeSize(MaterialNodeKind::ConstantFloat).y +
        GetMaterialNodeSize(MaterialNodeKind::ConstantFloat).y + 72.0f;
    const float32 outHeight = GetMaterialNodeSize(MaterialNodeKind::Output).y;
    // Output layer is centered relative to the tallest layer.
    const float32 expectedCenteredY =
        options.originY + (layer0Height - outHeight) * 0.5f;
    EXPECT_NEAR(positions[out].y, expectedCenteredY, 1e-4f);

    std::unordered_map<uint32, Engine::Vec2> positions2;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(graph, options, positions2));
    ASSERT_EQ(positions.size(), positions2.size());
    for (const auto& entry : positions)
        EXPECT_TRUE(positions2[entry.first] == entry.second);

    ASSERT_TRUE(AutoLayoutMaterialGraph(graph, options));
    for (const auto& entry : positions)
        EXPECT_TRUE(FindMaterialNode(graph, entry.first)->position ==
                    entry.second);

    // Barycenter sweep order: c2 above c1 because its parent p1 is earlier.
    MaterialGraph twoChains;
    const uint32 p1 = AddMaterialNode(twoChains, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 p2 = AddMaterialNode(twoChains, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 c1 = AddMaterialNode(twoChains, MaterialNodeKind::Add,
                                      Engine::Vec2(0, 0));
    const uint32 c2 = AddMaterialNode(twoChains, MaterialNodeKind::Add,
                                      Engine::Vec2(0, 0));
    ASSERT_NE(AddMaterialLink(twoChains, p2, 0, c1, 0), 0u);
    ASSERT_NE(AddMaterialLink(twoChains, p1, 0, c2, 0), 0u);
    std::unordered_map<uint32, Engine::Vec2> swept;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(twoChains, options, swept));
    EXPECT_LT(swept[c2].y, swept[c1].y);
    options.barycenterIterations = 0;
    std::unordered_map<uint32, Engine::Vec2> unswept;
    ASSERT_TRUE(ComputeMaterialGraphAutoLayout(twoChains, options, unswept));
    EXPECT_LT(unswept[c1].y, unswept[c2].y);
    options.barycenterIterations = 2;

    // Invalid options and invalid graphs do not modify positions.
    const MaterialGraph before = graph;
    MaterialGraphLayoutOptions bad = options;
    bad.columnSpacing = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ComputeMaterialGraphAutoLayout(graph, bad, positions2));
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    bad = options;
    bad.rowSpacing = -1.0f;
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    bad = options;
    bad.barycenterIterations = 5;
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    bad = options;
    bad.metrics.width = 0.0f;
    EXPECT_FALSE(AutoLayoutMaterialGraph(graph, bad));
    for (size_t i = 0; i < before.nodes.size(); ++i)
        EXPECT_TRUE(graph.nodes[i].position == before.nodes[i].position);

    MaterialGraph cyclic = twoChains;
    cyclic.links.push_back({999, c1, 0, p1, 1});
    EXPECT_FALSE(ComputeMaterialGraphAutoLayout(cyclic, options, positions2));
    EXPECT_FALSE(AutoLayoutMaterialGraph(cyclic, options));
}

TEST(MaterialGraphLayout, AlignAndDistributeRespectBoundsAndSpacing) {
    using namespace Engine::MaterialGraph;
    MaterialGraph graph;
    const uint32 a = AddMaterialNode(graph, MaterialNodeKind::Color,
                                     Engine::Vec2(10, 40));
    const uint32 b = AddMaterialNode(graph, MaterialNodeKind::Multiply,
                                     Engine::Vec2(300, 120));
    const uint32 c = AddMaterialNode(graph, MaterialNodeKind::Add,
                                     Engine::Vec2(90, -30));
    const std::vector<uint32> ids{a, b, c};
    const Engine::Vec2 sizeA = GetMaterialNodeSize(MaterialNodeKind::Color);
    const Engine::Vec2 sizeB = GetMaterialNodeSize(MaterialNodeKind::Multiply);
    const Engine::Vec2 sizeC = GetMaterialNodeSize(MaterialNodeKind::Add);
    ASSERT_GT(sizeB.y, sizeA.y);
    EXPECT_EQ(sizeB, sizeC);

    std::unordered_map<uint32, Engine::Vec2> positions;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Left, 0.0f,
                                             positions));
    for (uint32 id : ids) EXPECT_FLOAT_EQ(positions[id].x, 10.0f);
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Right, 0.0f,
                                             positions));
    for (uint32 id : ids)
        EXPECT_FLOAT_EQ(positions[id].x + GetMaterialNodeSize(
                              FindMaterialNode(graph, id)->kind).x,
                        300.0f + sizeB.x);
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Top, 0.0f,
                                             positions));
    for (uint32 id : ids) EXPECT_FLOAT_EQ(positions[id].y, -30.0f);
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::Bottom, 0.0f,
                                             positions));
    for (uint32 id : ids)
        EXPECT_FLOAT_EQ(positions[id].y + GetMaterialNodeSize(
                              FindMaterialNode(graph, id)->kind).y,
                        120.0f + sizeB.y);
    const float32 midX = 10.0f + ((300.0f + sizeB.x) - 10.0f) * 0.5f;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::CenterX,
                                             0.0f, positions));
    for (uint32 id : ids)
        EXPECT_NEAR(positions[id].x +
                        GetMaterialNodeSize(FindMaterialNode(graph, id)->kind).x *
                            0.5f,
                    midX, 1e-4f);
    const float32 midY = -30.0f + ((120.0f + sizeB.y) - (-30.0f)) * 0.5f;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(graph, ids,
                                             MaterialNodeAlignMode::CenterY,
                                             0.0f, positions));
    for (uint32 id : ids)
        EXPECT_NEAR(positions[id].y +
                        GetMaterialNodeSize(FindMaterialNode(graph, id)->kind).y *
                            0.5f,
                    midY, 1e-4f);

    // Horizontal distribute of three equal-width Color nodes.
    MaterialGraph row;
    const uint32 r0 = AddMaterialNode(row, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 r1 = AddMaterialNode(row, MaterialNodeKind::Color,
                                      Engine::Vec2(100, 50));
    const uint32 r2 = AddMaterialNode(row, MaterialNodeKind::Color,
                                      Engine::Vec2(500, 20));
    ASSERT_TRUE(ComputeMaterialNodeAlignment(
        row, {r0, r1, r2}, MaterialNodeAlignMode::DistributeHorizontal, 30.0f,
        positions));
    EXPECT_FLOAT_EQ(positions[r0].x, 0.0f);
    EXPECT_FLOAT_EQ(positions[r1].x, 250.0f);
    EXPECT_FLOAT_EQ(positions[r2].x, 500.0f);
    EXPECT_FLOAT_EQ(positions[r1].y, 50.0f);
    EXPECT_FALSE(ComputeMaterialNodeAlignment(
        row, {r0, r1, r2}, MaterialNodeAlignMode::DistributeHorizontal, 30.01f,
        positions));
    EXPECT_TRUE(AlignMaterialNodes(
        row, {r0, r1, r2}, MaterialNodeAlignMode::DistributeHorizontal, 30.0f));
    EXPECT_FLOAT_EQ(FindMaterialNode(row, r1)->position.x, 250.0f);

    // Vertical distribute preserves endpoints and even gaps.
    MaterialGraph column;
    const uint32 v0 = AddMaterialNode(column, MaterialNodeKind::Color,
                                      Engine::Vec2(0, 0));
    const uint32 v1 = AddMaterialNode(column, MaterialNodeKind::Color,
                                      Engine::Vec2(10, 50));
    const uint32 v2 = AddMaterialNode(column, MaterialNodeKind::Color,
                                      Engine::Vec2(20, 300));
    ASSERT_TRUE(ComputeMaterialNodeAlignment(
        column, {v0, v1, v2}, MaterialNodeAlignMode::DistributeVertical, 0.0f,
        positions));
    const float32 h = sizeA.y;
    const float32 expectedGap = (300.0f + h - 0.0f - 3.0f * h) / 2.0f;
    EXPECT_FLOAT_EQ(positions[v0].y, 0.0f);
    EXPECT_NEAR(positions[v1].y, h + expectedGap, 1e-4f);
    EXPECT_FLOAT_EQ(positions[v2].y, 300.0f);

    // Failure cases leave the graph untouched.
    const MaterialGraph before = row;
    EXPECT_FALSE(AlignMaterialNodes(row, {r0}, MaterialNodeAlignMode::Left));
    EXPECT_FALSE(AlignMaterialNodes(row, {r0, r0}, MaterialNodeAlignMode::Left));
    EXPECT_FALSE(AlignMaterialNodes(row, {r0, 999}, MaterialNodeAlignMode::Left));
    EXPECT_FALSE(AlignMaterialNodes(row, {r0, r1},
                                    MaterialNodeAlignMode::DistributeHorizontal));
    EXPECT_FALSE(AlignMaterialNodes(
        row, {r0, r1, r2}, MaterialNodeAlignMode::Left,
        std::numeric_limits<float>::quiet_NaN()));
    for (size_t i = 0; i < before.nodes.size(); ++i)
        EXPECT_TRUE(row.nodes[i].position == before.nodes[i].position);

    // Alignment through the undoable editor state is one transaction.
    MaterialGraphEditorState editor;
    const uint32 e0 = editor.AddNode(MaterialNodeKind::Color,
                                     Engine::Vec2(0, 0));
    const uint32 e1 = editor.AddNode(MaterialNodeKind::Color,
                                     Engine::Vec2(100, 80));
    ASSERT_NE(e0, 0u);
    ASSERT_NE(e1, 0u);
    std::unordered_map<uint32, Engine::Vec2> aligned;
    ASSERT_TRUE(ComputeMaterialNodeAlignment(
        editor.Graph(), {e0, e1}, MaterialNodeAlignMode::Top, 0.0f, aligned));
    const size_t depthBefore = editor.UndoDepth();
    ASSERT_TRUE(editor.ApplyNodePositions(aligned));
    EXPECT_EQ(editor.UndoDepth(), depthBefore + 1u);
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), e1)->position.y, 0.0f);
    EXPECT_FALSE(editor.ApplyNodePositions(aligned))
        << "no-op alignment must not record history";
    std::unordered_map<uint32, Engine::Vec2> invalidPositions;
    invalidPositions[999] = Engine::Vec2(0, 0);
    EXPECT_FALSE(editor.ApplyNodePositions(invalidPositions));
    std::unordered_map<uint32, Engine::Vec2> nanPositions;
    nanPositions[e0] = Engine::Vec2(
        std::numeric_limits<float>::quiet_NaN(), 0.0f);
    EXPECT_FALSE(editor.ApplyNodePositions(nanPositions));
    EXPECT_TRUE(editor.Undo());
    EXPECT_FLOAT_EQ(FindMaterialNode(editor.Graph(), e1)->position.y, 80.0f);
}

TEST(MaterialGraphPanel, InitializesValidEditableGraphWithoutGlContext) {
    namespace MG = Engine::MaterialGraph;

    Engine::MaterialGraphPanel panel;
    EXPECT_FALSE(panel.IsVisible());
    panel.SetVisible(true);
    EXPECT_TRUE(panel.IsVisible());

    const MG::MaterialGraph& graph = panel.State().Graph();
    ASSERT_EQ(graph.nodes.size(), 2u);
    ASSERT_EQ(graph.links.size(), 1u);
    const MG::MaterialNode* output = nullptr;
    const MG::MaterialNode* color = nullptr;
    for (const MG::MaterialNode& node : graph.nodes) {
        if (node.kind == MG::MaterialNodeKind::Output) output = &node;
        if (node.kind == MG::MaterialNodeKind::Color) color = &node;
    }
    ASSERT_NE(output, nullptr);
    ASSERT_NE(color, nullptr);
    EXPECT_EQ(graph.links[0].fromNode, color->id);
    EXPECT_EQ(graph.links[0].toNode, output->id);
    EXPECT_EQ(graph.links[0].toInput, 0u);

    std::vector<MG::MaterialGraphIssue> issues;
    EXPECT_TRUE(panel.State().Validate(issues));
    EXPECT_TRUE(issues.empty());
    EXPECT_TRUE(panel.State().SetNodeName(color->id, "Base Color"));
    EXPECT_EQ(MG::FindMaterialNode(panel.State().Graph(), color->id)->name,
              "Base Color");
}

TEST(MaterialGraphPanel, SelectAllAndNudgeCommands) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    const MG::MaterialGraph& graph = panel.State().Graph();
    ASSERT_EQ(graph.nodes.size(), 2u);
    uint32 colorId = 0u;
    uint32 outputId = 0u;
    for (const MG::MaterialNode& node : graph.nodes) {
        if (node.kind == MG::MaterialNodeKind::Output) outputId = node.id;
        if (node.kind == MG::MaterialNodeKind::Color) colorId = node.id;
    }
    ASSERT_NE(colorId, 0u);
    ASSERT_NE(outputId, 0u);
    const Engine::Vec2 colorStart =
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position;
    const Engine::Vec2 outputStart =
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position;

    // No selection: nudge rejects.
    EXPECT_TRUE(panel.State().SelectedNodes().empty());
    EXPECT_FALSE(panel.NudgeSelectedNodes(1.0f, 0.0f));

    // SelectAllNodes selects both nodes.
    ASSERT_TRUE(panel.SelectAllNodes());
    EXPECT_EQ(panel.State().SelectedNodes().size(), 2u);

    // One step = 5 graph units on x (the default step).
    EXPECT_FLOAT_EQ(Engine::MaterialGraphPanel::kNodeNudgeStep, 5.0f);
    EXPECT_FLOAT_EQ(Engine::MaterialGraphPanel::kNodeNudgeLargeStep, 50.0f);
    ASSERT_TRUE(panel.NudgeSelectedNodes(1.0f, 0.0f));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.x,
        colorStart.x + 5.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.x,
        outputStart.x + 5.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y);

    // Shift-style large step: 50 units on y.
    ASSERT_TRUE(panel.NudgeSelectedNodes(0.0f, -1.0f, true));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y - 50.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.y,
        outputStart.y - 50.0f);
    // Non-finite deltas reject and leave positions untouched.
    EXPECT_FALSE(panel.NudgeSelectedNodes(
        std::numeric_limits<float>::quiet_NaN(), 0.0f));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y - 50.0f);

    // Nudges are undoable through the editor state.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        colorStart.y);
    // Clearing the selection rejects nudging again.
    panel.State().ClearSelection();
    EXPECT_FALSE(panel.NudgeSelectedNodes(1.0f, 1.0f));
}

TEST(MaterialGraphPanel, SnapSelectedNodesToGrid) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    const MG::MaterialGraph& graph = panel.State().Graph();
    ASSERT_EQ(graph.nodes.size(), 2u);
    uint32 colorId = 0u;
    uint32 outputId = 0u;
    for (const MG::MaterialNode& node : graph.nodes) {
        if (node.kind == MG::MaterialNodeKind::Output) outputId = node.id;
        if (node.kind == MG::MaterialNodeKind::Color) colorId = node.id;
    }
    ASSERT_NE(colorId, 0u);
    ASSERT_NE(outputId, 0u);

    // No selection / invalid grids reject.
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(50.0f));
    ASSERT_TRUE(panel.SelectAllNodes());
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(0.0f));
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(-10.0f));
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(
        std::numeric_limits<float>::quiet_NaN()));

    // Grid 50: Color (60,120) -> (50,100); Output (360,120) -> (350,100).
    ASSERT_TRUE(panel.SnapSelectedNodesToGrid(50.0f));
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.x,
        50.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        100.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.x,
        350.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.y,
        100.0f);

    // Already snapped -> no-op reject.
    EXPECT_FALSE(panel.SnapSelectedNodesToGrid(50.0f));

    // Undo restores the pre-snap positions.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.x,
        60.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), outputId)->position.x,
        360.0f);
    EXPECT_FLOAT_EQ(
        MG::FindMaterialNode(panel.State().Graph(), colorId)->position.y,
        120.0f);
}

TEST(MaterialGraphPanel, ClearHistoryAndLastError) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    // Fresh panel has no undo/redo history.
    EXPECT_FALSE(panel.State().CanUndo());
    EXPECT_FALSE(panel.State().CanRedo());
    EXPECT_FALSE(panel.ClearHistory());

    // A failed add records LastError; the next successful op clears it.
    EXPECT_EQ(panel.State().AddNode(MG::MaterialNodeKind::Output,
                                    Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(panel.State().LastError(), "Add node failed.");
    ASSERT_NE(panel.State().AddNode(MG::MaterialNodeKind::Color,
                                    Engine::Vec2(20, 20)),
              0u);
    EXPECT_TRUE(panel.State().LastError().empty());
    EXPECT_EQ(panel.State().UndoDepth(), 1u);
    // Second edit so that one undo leaves both undo and redo non-empty.
    ASSERT_NE(panel.State().AddNode(MG::MaterialNodeKind::Color,
                                    Engine::Vec2(40, 40)),
              0u);
    EXPECT_EQ(panel.State().UndoDepth(), 2u);

    // Build both undo and redo history, then clear it.
    ASSERT_TRUE(panel.State().Undo());
    EXPECT_TRUE(panel.State().CanUndo());
    EXPECT_TRUE(panel.State().CanRedo());
    EXPECT_TRUE(panel.ClearHistory());
    EXPECT_FALSE(panel.State().CanUndo());
    EXPECT_FALSE(panel.State().CanRedo());
    EXPECT_EQ(panel.State().UndoDepth(), 0u);
    EXPECT_EQ(panel.State().RedoDepth(), 0u);
    EXPECT_FALSE(panel.State().Undo());
    EXPECT_FALSE(panel.State().Redo());
    // Clearing again is a no-op reject.
    EXPECT_FALSE(panel.ClearHistory());
}

TEST(MaterialGraphPanel, StatusSurfacesStateLastError) {
    namespace MG = Engine::MaterialGraph;
    Engine::MaterialGraphPanel panel;
    EXPECT_TRUE(panel.IsStatusOk());

    // Direct state call records the error and TakeLastError consumes it.
    EXPECT_EQ(panel.State().AddNode(MG::MaterialNodeKind::Output,
                                    Engine::Vec2(0, 0)),
              0u);
    EXPECT_EQ(panel.State().LastError(), "Add node failed.");
    EXPECT_EQ(panel.State().TakeLastError(), "Add node failed.");
    EXPECT_TRUE(panel.State().LastError().empty());

    // Panel failure surfaces the concrete state error in the status text
    // and consumes it so later unrelated failures do not repeat it.
    EXPECT_FALSE(panel.AddNodeAtCanvasCenter(MG::MaterialNodeKind::Output));
    EXPECT_FALSE(panel.IsStatusOk());
    EXPECT_NE(panel.Status().find("Add node failed."), std::string::npos);
    EXPECT_TRUE(panel.State().LastError().empty());
    // A successful add replaces the status with the success text.
    EXPECT_TRUE(panel.AddNodeAtCanvasCenter(MG::MaterialNodeKind::Color));
    EXPECT_TRUE(panel.IsStatusOk());
    EXPECT_EQ(panel.Status(), "Node added.");
    // Failing again surfaces the error again.
    EXPECT_FALSE(panel.AddNodeAtCanvasCenter(MG::MaterialNodeKind::Output));
    EXPECT_NE(panel.Status().find("Add node failed."), std::string::npos);
}

} // namespace
