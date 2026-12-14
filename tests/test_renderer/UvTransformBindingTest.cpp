// Per-texture UV transform binding: ApplyMaterialBinding must write the
// baseColor reference's transform to u_Uv* and the normal reference's to
// u_NormalUv* (identity when a reference carries none), never leaking one
// texture's transform into the other. A recording fake Shader captures the
// uniforms the real GL render path pushes.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "Engine/Animation/SkinningComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RHI/MeshGpuResource.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "AssetImport/MaterialRuntimeBinding.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using Engine::GameObject;
using Engine::Mesh;
using Engine::MeshComponent;
using Engine::MeshRenderer;
using Engine::PerspectiveCamera;

class RecordingShader final : public Engine::Shader {
public:
    RecordingShader() : Engine::Shader("recording-fake") {}
    void Bind() const override {}
    void Unbind() const override {}
    void SetMat4(const std::string&, const float*) override {}
    void SetMat4Array(const std::string&, const float*, int) override {}
    void SetMat3(const std::string&, const float*) override {}
    void SetVec3(const std::string& name, const float* data) override {
        vec3s[name] = {data[0], data[1], data[2]};
    }
    void SetVec4(const std::string& name, const float* data) override {
        vec4s[name] = {data[0], data[1], data[2], data[3]};
    }
    void SetVec2(const std::string& name, const float* data) override {
        vec2s[name] = {data[0], data[1]};
    }
    void SetFloat(const std::string& name, float value) override {
        floats[name] = value;
    }
    void SetInt(const std::string& name, int value) override {
        ints[name] = value;
    }

    std::unordered_map<std::string, std::array<float, 2>> vec2s;
    std::unordered_map<std::string, std::array<float, 3>> vec3s;
    std::unordered_map<std::string, std::array<float, 4>> vec4s;
    std::unordered_map<std::string, float> floats;
    std::unordered_map<std::string, int> ints;
};

Engine::AssetImport::MeshMaterialBinding MakeBinding(bool normalTransformed,
                                                      bool unlit = false) {
    Engine::AssetImport::MeshMaterialBinding binding;
    binding.firstMaterialAvailable = true;
    Engine::AssetImport::MaterialBindingEntry entry;
    entry.available = true;
    auto& base = entry.material.baseColor;
    base.present = true;
    base.hasUvTransform = true;
    base.uvOffset[0] = 0.25f;
    base.uvOffset[1] = 0.5f;
    base.uvScale[0] = 2.0f;
    base.uvScale[1] = 3.0f;
    base.uvRotation = 0.5f;
    base.uvCenter[0] = 0.1f;
    base.uvCenter[1] = 0.2f;
    base.texCoord = 1;
    auto& normal = entry.material.normal;
    normal.present = true;
    normal.hasUvTransform = normalTransformed;
    normal.uvOffset[0] = -0.5f;
    normal.uvOffset[1] = 0.75f;
    normal.uvScale[0] = 0.5f;
    normal.uvScale[1] = 4.0f;
    normal.uvRotation = -1.25f;
    normal.uvCenter[0] = 0.3f;
    normal.uvCenter[1] = 0.4f;
    normal.texCoord = 0;
    auto& mr = entry.material.metallicRoughness;
    mr.present = true;
    mr.hasUvTransform = true;
    mr.uvOffset[0] = 0.2f;
    mr.uvOffset[1] = 0.3f;
    mr.uvScale[0] = 3.0f;
    mr.uvScale[1] = 0.25f;
    mr.uvRotation = 0.75f;
    mr.uvCenter[0] = 0.05f;
    mr.uvCenter[1] = 0.06f;
    mr.texCoord = 1;
    auto& occ = entry.material.occlusion;
    occ.present = true;
    occ.hasUvTransform = true;
    occ.uvOffset[0] = -0.2f;
    occ.uvOffset[1] = 0.1f;
    occ.uvScale[0] = 1.5f;
    occ.uvScale[1] = 1.5f;
    occ.texCoord = 0;
    auto& emi = entry.material.emissive;
    emi.present = true;
    emi.texCoord = 1;
    entry.material.emissiveFactor[0] = 0.4f;
    entry.material.emissiveFactor[1] = 0.2f;
    entry.material.emissiveFactor[2] = 0.1f;
    entry.material.baseColorFactor[0] = 0.2f;
    entry.material.baseColorFactor[1] = 0.4f;
    entry.material.baseColorFactor[2] = 0.6f;
    entry.material.baseColorFactor[3] = 1.0f;
    entry.material.unlit = unlit;
    entry.material.specularFactor = 0.25f;
    entry.material.clearcoatFactor = 0.75f;
    entry.material.clearcoatRoughnessFactor = 0.4f;
    entry.material.clearcoatNormalScale = 1.5f;
    auto& coatTex = entry.material.clearcoatTexture;
    coatTex.present = true;
    coatTex.hasUvTransform = true;
    coatTex.uvOffset[0] = 0.05f;
    coatTex.uvOffset[1] = 0.06f;
    coatTex.texCoord = 1;
    auto& coatNormalTex = entry.material.clearcoatNormalTexture;
    coatNormalTex.present = true;
    coatNormalTex.texCoord = 0;
    entry.material.ior = 2.5f;
    entry.material.doubleSided = true;
    entry.material.transmissionFactor = 0.9f;
    entry.material.thicknessFactor = 2.5f;
    entry.material.attenuationColor[0] = 0.9f;
    entry.material.attenuationColor[1] = 0.8f;
    entry.material.attenuationColor[2] = 0.7f;
    entry.material.attenuationDistance = 1.5f;
    auto& transTex = entry.material.transmissionTexture;
    transTex.present = true;
    transTex.hasUvTransform = true;
    transTex.uvOffset[0] = 0.11f;
    transTex.uvOffset[1] = 0.12f;
    transTex.texCoord = 1;
    entry.material.iridescenceFactor = 0.8f;
    entry.material.iridescenceIor = 1.6f;
    entry.material.iridescenceThicknessMinimum = 200.0f;
    entry.material.iridescenceThicknessMaximum = 800.0f;
    auto& iridTex = entry.material.iridescenceTexture;
    iridTex.present = true;
    iridTex.hasUvTransform = true;
    iridTex.uvOffset[0] = 0.03f;
    iridTex.uvOffset[1] = 0.04f;
    iridTex.texCoord = 1;
    auto& iridThickTex = entry.material.iridescenceThicknessTexture;
    iridThickTex.present = true;
    iridThickTex.texCoord = 0;
    entry.material.anisotropyStrength = 0.6f;
    entry.material.anisotropyRotation = 0.5f;
    auto& anisoTex = entry.material.anisotropyTexture;
    anisoTex.present = true;
    anisoTex.hasUvTransform = true;
    anisoTex.uvOffset[0] = 0.07f;
    anisoTex.uvOffset[1] = 0.09f;
    anisoTex.texCoord = 1;
    entry.material.sheenColorFactor[0] = 0.9f;
    entry.material.sheenColorFactor[1] = 0.8f;
    entry.material.sheenColorFactor[2] = 0.7f;
    entry.material.sheenRoughnessFactor = 0.6f;
    auto& sheenColorTex = entry.material.sheenColorTexture;
    sheenColorTex.present = true;
    sheenColorTex.hasUvTransform = true;
    sheenColorTex.uvOffset[0] = 0.04f;
    sheenColorTex.uvOffset[1] = 0.08f;
    sheenColorTex.texCoord = 1;
    auto& sheenRoughTex = entry.material.sheenRoughnessTexture;
    sheenRoughTex.present = true;
    sheenRoughTex.texCoord = 0;
    entry.material.specularColorFactor[0] = 0.9f;
    entry.material.specularColorFactor[1] = 0.8f;
    entry.material.specularColorFactor[2] = 0.7f;
    auto& specTex = entry.material.specularTexture;
    specTex.present = true;
    specTex.hasUvTransform = true;
    specTex.uvOffset[0] = 0.15f;
    specTex.uvOffset[1] = 0.35f;
    specTex.uvScale[0] = 2.0f;
    specTex.uvScale[1] = 2.0f;
    specTex.texCoord = 1;
    auto& specColorTex = entry.material.specularColorTexture;
    specColorTex.present = true;
    specColorTex.hasUvTransform = true;
    specColorTex.uvOffset[0] = -0.3f;
    specColorTex.uvOffset[1] = 0.05f;
    specColorTex.texCoord = 0;
    entry.material.emissiveStrength = 2.5f;
    binding.slotCount = 1;
    binding.slots.push_back(entry);
    return binding;
}

TEST(UvTransformBindingTest, BaseAndNormalTransformsWrittenIndependently) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(64, 64, "UvTransformBinding", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        GTEST_SKIP() << "GL 4.6 context unavailable; test did not run";
    }
    glfwMakeContextCurrent(window);

    std::unique_ptr<Engine::OpenGLGraphicsFactory> factory =
        std::make_unique<Engine::OpenGLGraphicsFactory>();
    std::unique_ptr<Engine::IRenderContext> context =
        factory->CreateRenderContext(static_cast<void*>(window));
    if (!context) {
        glfwDestroyWindow(window);
        glfwTerminate();
        GTEST_SKIP() << "CreateRenderContext returned null; test skipped";
    }
    glfwMakeContextCurrent(window);
    context->Init();
    context->OnResize(64, 64);

    const std::vector<Engine::Vertex3D> vertices = {
        Engine::Vertex3D{{-1, -1, 0}, {0, 0, 1}, {0, 0}},
        Engine::Vertex3D{{1, -1, 0}, {0, 0, 1}, {1, 0}},
        Engine::Vertex3D{{0, 1, 0}, {0, 0, 1}, {0.5f, 1}},
    };
    const std::vector<uint32_t> indices = {0, 1, 2};
    auto mesh = std::make_shared<Mesh>(vertices, indices);

    auto go = std::make_shared<GameObject>("UvTarget");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(mesh);
    std::vector<GameObject*> objects{go.get()};

    // Replicate MeshRenderer's legacy-path resource key for this mesh:
    // identity = component asset identity, digest over payload with the
    // default single span and 0x07-filled vertex flags.
    Engine::MeshGpuSpan span;
    span.firstIndex = 0;
    span.indexCount = static_cast<uint32_t>(indices.size());
    span.materialIndex = 0xFFFFFFFFu;
    const std::vector<uint8_t> flags(vertices.size(), 0x07);
    Engine::MeshGpuResourceKey key;
    key.identity = mc->GetAssetIdentity();
    key.payloadDigest = Engine::MeshGpuCache::ComputePayloadDigest(
        vertices, indices, {span}, flags);

    auto fake = std::make_shared<RecordingShader>();
    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(fake);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    renderer.SetMeshMaterialBinding(
        key, std::make_shared<const Engine::AssetImport::MeshMaterialBinding>(
                 MakeBinding(/*normalTransformed=*/true, /*unlit=*/true)));
    glfwMakeContextCurrent(window);
    renderer.Render(objects);

    EXPECT_EQ(fake->ints["u_UnlitMaterial"], 1);
    EXPECT_EQ(fake->ints["u_DoubleSided"], 1);
    EXPECT_FLOAT_EQ(fake->floats["u_SpecularStrength"], 0.125f);
    // ((2.5-1)/(2.5+1))^2 = (1.5/3.5)^2 ~= 0.18367
    EXPECT_NEAR(fake->floats["u_DielectricF0"], 0.18367347f, 1e-6f);
    ASSERT_EQ(fake->vec3s.count("u_SpecularColor"), 1u);
    EXPECT_FLOAT_EQ(fake->vec3s["u_SpecularColor"][0], 0.9f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_SpecularColor"][1], 0.8f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_SpecularColor"][2], 0.7f);
    ASSERT_EQ(fake->vec2s.count("u_SpecUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_SpecUvOffset"][0], 0.15f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_SpecUvOffset"][1], 0.35f);
    EXPECT_EQ(fake->ints["u_SpecularUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasSpecularMap"], 0);
    ASSERT_EQ(fake->vec2s.count("u_SpecColorUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_SpecColorUvOffset"][0], -0.3f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_SpecColorUvOffset"][1], 0.05f);
    EXPECT_EQ(fake->ints["u_SpecularColorUvSet"], 0);
    EXPECT_EQ(fake->ints["u_HasSpecularColorMap"], 0);
    EXPECT_FLOAT_EQ(fake->floats["u_ClearcoatFactor"], 0.75f);
    EXPECT_FLOAT_EQ(fake->floats["u_ClearcoatRoughnessFactor"], 0.4f);
    EXPECT_FLOAT_EQ(fake->floats["u_ClearcoatNormalScale"], 1.5f);
    EXPECT_EQ(fake->ints["u_ClearcoatUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasClearcoatMap"], 0);
    ASSERT_EQ(fake->vec2s.count("u_ClearcoatUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_ClearcoatUvOffset"][0], 0.05f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_ClearcoatUvOffset"][1], 0.06f);
    EXPECT_EQ(fake->ints["u_HasClearcoatRoughnessMap"], 0);
    EXPECT_EQ(fake->ints["u_HasClearcoatNormalMap"], 0);
    EXPECT_EQ(fake->ints["u_ClearcoatNormalUvSet"], 0);
    ASSERT_EQ(fake->vec3s.count("u_SheenColor"), 1u);
    EXPECT_FLOAT_EQ(fake->vec3s["u_SheenColor"][0], 0.9f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_SheenColor"][1], 0.8f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_SheenColor"][2], 0.7f);
    EXPECT_FLOAT_EQ(fake->floats["u_SheenRoughness"], 0.6f);
    ASSERT_EQ(fake->vec2s.count("u_SheenColorUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_SheenColorUvOffset"][0], 0.04f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_SheenColorUvOffset"][1], 0.08f);
    EXPECT_EQ(fake->ints["u_SheenColorUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasSheenColorMap"], 0);
    EXPECT_EQ(fake->ints["u_HasSheenRoughnessMap"], 0);
    EXPECT_EQ(fake->ints["u_SheenRoughnessUvSet"], 0);
    EXPECT_FLOAT_EQ(fake->floats["u_AnisotropyStrength"], 0.6f);
    ASSERT_EQ(fake->vec2s.count("u_AnisotropyRotation"), 1u);
    EXPECT_NEAR(fake->vec2s["u_AnisotropyRotation"][0], 0.87758256f, 1e-6f);
    EXPECT_NEAR(fake->vec2s["u_AnisotropyRotation"][1], 0.47942554f, 1e-6f);
    ASSERT_EQ(fake->vec2s.count("u_AnisoUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_AnisoUvOffset"][0], 0.07f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_AnisoUvOffset"][1], 0.09f);
    EXPECT_EQ(fake->ints["u_AnisotropyUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasAnisotropyMap"], 0);
    EXPECT_FLOAT_EQ(fake->floats["u_IridescenceFactor"], 0.8f);
    EXPECT_FLOAT_EQ(fake->floats["u_IridescenceIor"], 1.6f);
    EXPECT_FLOAT_EQ(fake->floats["u_IridescenceThicknessMin"], 200.0f);
    EXPECT_FLOAT_EQ(fake->floats["u_IridescenceThicknessMax"], 800.0f);
    ASSERT_EQ(fake->vec2s.count("u_IridescenceUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_IridescenceUvOffset"][0], 0.03f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_IridescenceUvOffset"][1], 0.04f);
    EXPECT_EQ(fake->ints["u_IridescenceUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasIridescenceMap"], 0);
    EXPECT_EQ(fake->ints["u_HasIridescenceThicknessMap"], 0);
    EXPECT_EQ(fake->ints["u_IridescenceThickUvSet"], 0);
    EXPECT_FLOAT_EQ(fake->floats["u_TransmissionFactor"], 0.9f);
    EXPECT_FLOAT_EQ(fake->floats["u_ThicknessFactor"], 2.5f);
    ASSERT_EQ(fake->vec3s.count("u_AttenuationColor"), 1u);
    EXPECT_FLOAT_EQ(fake->vec3s["u_AttenuationColor"][0], 0.9f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_AttenuationColor"][1], 0.8f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_AttenuationColor"][2], 0.7f);
    EXPECT_FLOAT_EQ(fake->floats["u_AttenuationDistance"], 1.5f);
    EXPECT_FLOAT_EQ(fake->floats["u_Ior"], 2.5f);
    ASSERT_EQ(fake->vec2s.count("u_TransUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_TransUvOffset"][0], 0.11f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_TransUvOffset"][1], 0.12f);
    EXPECT_EQ(fake->ints["u_TransmissionUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasTransmissionMap"], 0);
    EXPECT_EQ(fake->ints["u_HasThicknessMap"], 0);
    EXPECT_EQ(fake->ints["u_HasTransmissionFrame"], 1)
        << "transmissive binding must trigger the transmission pre-pass "
           "and present its frame to the main pass";
    ASSERT_EQ(fake->vec2s.count("u_UvOffset"), 1u)
        << "base transform must be written";
    EXPECT_FLOAT_EQ(fake->vec2s["u_UvOffset"][0], 0.25f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_UvOffset"][1], 0.5f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_UvScale"][0], 2.0f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_UvScale"][1], 3.0f);
    EXPECT_FLOAT_EQ(fake->floats["u_UvRotation"], 0.5f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_UvCenter"][0], 0.1f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_UvCenter"][1], 0.2f);
    ASSERT_EQ(fake->vec2s.count("u_NormalUvOffset"), 1u)
        << "normal transform must be written";
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvOffset"][0], -0.5f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvOffset"][1], 0.75f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvScale"][0], 0.5f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvScale"][1], 4.0f);
    EXPECT_FLOAT_EQ(fake->floats["u_NormalUvRotation"], -1.25f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvCenter"][0], 0.3f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvCenter"][1], 0.4f);
    EXPECT_EQ(fake->ints["u_BaseUvSet"], 1);
    EXPECT_EQ(fake->ints["u_NormalUvSet"], 0);

    // Metallic-roughness / occlusion / emissive slot wiring (no GPU
    // textures attached: has-flags stay 0 but transforms still written).
    ASSERT_EQ(fake->vec2s.count("u_MrUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_MrUvOffset"][0], 0.2f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_MrUvOffset"][1], 0.3f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_MrUvScale"][0], 3.0f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_MrUvScale"][1], 0.25f);
    EXPECT_FLOAT_EQ(fake->floats["u_MrUvRotation"], 0.75f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_MrUvCenter"][0], 0.05f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_MrUvCenter"][1], 0.06f);
    EXPECT_EQ(fake->ints["u_MetallicRoughnessUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasMetallicRoughnessMap"], 0);
    ASSERT_EQ(fake->vec2s.count("u_OccUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_OccUvOffset"][0], -0.2f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_OccUvOffset"][1], 0.1f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_OccUvScale"][0], 1.5f);
    EXPECT_EQ(fake->ints["u_OcclusionUvSet"], 0);
    EXPECT_EQ(fake->ints["u_HasOcclusionMap"], 0);
    // Emissive reference has no transform: identity group, set index 1.
    ASSERT_EQ(fake->vec2s.count("u_EmissiveUvOffset"), 1u);
    EXPECT_FLOAT_EQ(fake->vec2s["u_EmissiveUvOffset"][0], 0.0f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_EmissiveUvScale"][0], 1.0f);
    EXPECT_EQ(fake->ints["u_EmissiveUvSet"], 1);
    EXPECT_EQ(fake->ints["u_HasEmissiveMap"], 0);
    ASSERT_EQ(fake->vec3s.count("u_Emissive"), 1u);
    // emissiveFactor (0.4,0.2,0.1) x emissiveStrength 2.5.
    EXPECT_FLOAT_EQ(fake->vec3s["u_Emissive"][0], 1.0f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_Emissive"][1], 0.5f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_Emissive"][2], 0.25f);

    // Normal without a transform: identity writes, base untouched.
    fake->vec2s.clear();
    fake->vec3s.clear();
    fake->floats.clear();
    fake->ints.clear();
    renderer.SetMeshMaterialBinding(
        key, std::make_shared<const Engine::AssetImport::MeshMaterialBinding>(
                 MakeBinding(/*normalTransformed=*/false)));
    glfwMakeContextCurrent(window);
    renderer.Render(objects);

    EXPECT_FLOAT_EQ(fake->vec2s["u_UvOffset"][0], 0.25f);
    EXPECT_FLOAT_EQ(fake->floats["u_UvRotation"], 0.5f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvOffset"][0], 0.0f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvOffset"][1], 0.0f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvScale"][0], 1.0f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvScale"][1], 1.0f);
    EXPECT_FLOAT_EQ(fake->floats["u_NormalUvRotation"], 0.0f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvCenter"][0], 0.0f);
    EXPECT_EQ(fake->ints["u_UnlitMaterial"], 0);
    EXPECT_EQ(fake->ints["u_DoubleSided"], 1);

    // Third UV set (texCoord=2) passes through to the shader selects.
    fake->ints.clear();
    {
        auto binding = MakeBinding(/*normalTransformed=*/true);
        binding.slots[0].material.baseColor.texCoord = 2;
        binding.slots[0].material.metallicRoughness.texCoord = 2;
        binding.slots[0].material.normal.texCoord = 2;
        renderer.SetMeshMaterialBinding(
            key, std::make_shared<
                     const Engine::AssetImport::MeshMaterialBinding>(
                     binding));
    }
    glfwMakeContextCurrent(window);
    renderer.Render(objects);
    EXPECT_EQ(fake->ints["u_BaseUvSet"], 2);
    EXPECT_EQ(fake->ints["u_MetallicRoughnessUvSet"], 2);
    EXPECT_EQ(fake->ints["u_NormalUvSet"], 2);

    glfwDestroyWindow(window);
    glfwTerminate();
}

// ExtractScene must freeze the mesh-derived binding into the packet's
// material snapshot, and ExecuteRenderPackets must apply it (material
// factors + per-texture transforms) instead of the component fallback.
TEST(UvTransformBindingTest, ExtractExecuteAppliesMaterialBinding) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(64, 64, "UvTransformSnapshot", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        GTEST_SKIP() << "GL 4.6 context unavailable; test did not run";
    }
    glfwMakeContextCurrent(window);

    std::unique_ptr<Engine::OpenGLGraphicsFactory> factory =
        std::make_unique<Engine::OpenGLGraphicsFactory>();
    std::unique_ptr<Engine::IRenderContext> context =
        factory->CreateRenderContext(static_cast<void*>(window));
    if (!context) {
        glfwDestroyWindow(window);
        glfwTerminate();
        GTEST_SKIP() << "CreateRenderContext returned null; test skipped";
    }
    glfwMakeContextCurrent(window);
    context->Init();
    context->OnResize(64, 64);

    const std::vector<Engine::Vertex3D> vertices = {
        Engine::Vertex3D{{-1, -1, 0}, {0, 0, 1}, {0, 0}},
        Engine::Vertex3D{{1, -1, 0}, {0, 0, 1}, {1, 0}},
        Engine::Vertex3D{{0, 1, 0}, {0, 0, 1}, {0.5f, 1}},
    };
    const std::vector<uint32_t> indices = {0, 1, 2};
    auto mesh = std::make_shared<Mesh>(vertices, indices);

    auto go = std::make_shared<GameObject>("SnapshotTarget");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(mesh);
    mc->m_Color = {0.9f, 0.1f, 0.1f, 1.0f}; // component fallback (must lose)
    std::vector<GameObject*> objects{go.get()};

    Engine::MeshGpuSpan span;
    span.firstIndex = 0;
    span.indexCount = static_cast<uint32_t>(indices.size());
    span.materialIndex = 0xFFFFFFFFu;
    const std::vector<uint8_t> flags(vertices.size(), 0x07);
    Engine::MeshGpuResourceKey key;
    key.identity = mc->GetAssetIdentity();
    key.payloadDigest = Engine::MeshGpuCache::ComputePayloadDigest(
        vertices, indices, {span}, flags);

    auto fake = std::make_shared<RecordingShader>();
    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(fake);
    Engine::RHI::MeshSlotMap slots(64);
    renderer.SetMeshSlotMap(&slots);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    renderer.SetMeshMaterialBinding(
        key, std::make_shared<const Engine::AssetImport::MeshMaterialBinding>(
                 MakeBinding(/*normalTransformed=*/true)));

    Engine::RHI::SceneExtraction extraction;
    renderer.ExtractScene(objects, extraction);
    ASSERT_EQ(extraction.packets.size(), 1u);
    EXPECT_EQ(extraction.packets[0].materialIndex, 0)
        << "extraction must freeze the mesh-derived binding";
    ASSERT_EQ(extraction.materials.size(), 1u);

    glfwMakeContextCurrent(window);
    renderer.ExecuteRenderPackets(extraction);

    // Material factor wins over the component fallback color.
    ASSERT_EQ(fake->vec4s.count("u_ObjectColor"), 1u);
    EXPECT_FLOAT_EQ(fake->vec4s["u_ObjectColor"][0], 0.2f);
    EXPECT_FLOAT_EQ(fake->vec4s["u_ObjectColor"][1], 0.4f);
    EXPECT_FLOAT_EQ(fake->vec4s["u_ObjectColor"][2], 0.6f);
    // Per-texture transforms applied from the snapshot binding.
    EXPECT_FLOAT_EQ(fake->vec2s["u_UvOffset"][0], 0.25f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_MrUvOffset"][0], 0.2f);
    EXPECT_FLOAT_EQ(fake->vec2s["u_NormalUvOffset"][0], -0.5f);
    EXPECT_FLOAT_EQ(fake->vec3s["u_Emissive"][0], 1.0f);
    EXPECT_EQ(fake->ints["u_BaseUvSet"], 1);

    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace
