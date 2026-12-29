#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Rendering/LightProbeAtlasLayout.h"
#include "AssetImport/MaterialRuntimeBinding.h"
#include "Engine/Core/RHI/PotentiallyVisibleSet.h"
#include "Engine/Core/RHI/IPrimitiveBatch.h"
#include "Engine/Core/RHI/ISceneGraph.h"
#include "Engine/Core/RHI/GBuffer.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Animation/SkinningComponent.h"
#include "Engine/Animation/SkinnedMesh.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLFramebuffer.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/RenderResources/VertexBuffer.h"
#include "OpenGL/Resources/OpenGLVertexBuffer.h"
#include "Engine/Core/RenderResources/IndexBuffer.h"
#include "Engine/Core/RenderResources/VertexArray.h"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <numeric>
#include <cstring>
#include <array>

namespace Engine {

    // Shader bone-matrix uniform budget shared by 3d_lit / depth_only /
    // mesh_pick / skinned_lit (u_BoneMatrices[N]). Skeletons beyond it
    // fall back to static drawing on every path.
    constexpr size_t kMaxShaderBones = 128;

    namespace {
    // Shared batching material compatibility predicate for MeshRenderer-level
    // instancing (9.317/9.329): two MeshComponents may share one instanced
    // draw only when every per-object material uniform matches.
    bool SameInstanceMaterial(const MeshComponent& a, const MeshComponent& b) {
        return a.m_Color == b.m_Color &&
               a.m_Shininess == b.m_Shininess &&
               a.m_SpecularStrength == b.m_SpecularStrength &&
               a.m_Roughness == b.m_Roughness &&
               a.m_Metallic == b.m_Metallic &&
               a.m_NormalStrength == b.m_NormalStrength &&
               a.m_ParallaxScale == b.m_ParallaxScale &&
               a.m_DisplacementStrength == b.m_DisplacementStrength &&
               a.m_NormalMap == b.m_NormalMap &&
               a.m_HeightMap == b.m_HeightMap;
    }
    } // namespace

    // ════════════════════════════════════════════════
    // 构造
    // ════════════════════════════════════════════════

    MeshRenderer::~MeshRenderer()
    {
        // P6-1B B5-G2: release GPU mesh resources while the runtime GL context is current.
        (void)m_GpuMeshCache.Clear();
    }

    MeshRenderer::MeshRenderer(IGraphicsFactory& factory, IRenderContext& context)
        : m_Factory(factory)
        , m_Context(context)
    {
        m_Batch = m_Factory.CreatePrimitiveBatch(32768);
        // 批次自带 VAO/EBO，不经过 IRenderContext::DrawIndexed()；
        // 把渲染上下文注入为计数器归属，保证 HUD 的 "Draw Calls" 与实际提交一致。
        if (m_Batch) m_Batch->SetDrawCallSink(&m_Context);
    }


    // ════════════════════════════════════════════════
    // GPU 资源管理
    // ════════════════════════════════════════════════

    std::shared_ptr<VertexArray> MeshRenderer::GetOrCreateSkinnedVao(
        const SkinnedMesh& skinnedMesh) {
        const auto cached = m_SkinnedVertexArrays.find(&skinnedMesh);
        if (cached != m_SkinnedVertexArrays.end())
            return cached->second;
        const auto& vertices = skinnedMesh.GetVertices();
        const auto& indices = skinnedMesh.GetIndices();
        if (vertices.empty() || indices.empty())
            return nullptr;
        auto vao = m_Factory.CreateVertexArray();
        if (!vao) return nullptr;
        auto vbo = m_Factory.CreateVertexBuffer(
            reinterpret_cast<float*>(
                const_cast<SkinnedVertex*>(vertices.data())),
            static_cast<uint32_t>(vertices.size() * sizeof(SkinnedVertex)));
        auto ibo = m_Factory.CreateIndexBuffer(
            const_cast<uint32_t*>(indices.data()),
            static_cast<uint32_t>(indices.size()));
        if (!vbo || !ibo) return nullptr;
        const VertexAttribute attributes[8] = {
            {0, 3, sizeof(SkinnedVertex), offsetof(SkinnedVertex, position)},
            {1, 3, sizeof(SkinnedVertex), offsetof(SkinnedVertex, normal)},
            {2, 2, sizeof(SkinnedVertex), offsetof(SkinnedVertex, texCoord)},
            {3, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, tangent)},
            {4, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, boneIndices)},
            {5, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, boneWeights)},
            {14, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, color)},
            {15, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, uv1)},
        };
        vao->AddVertexBuffer(vbo, attributes, 8);
        vao->SetIndexBuffer(ibo);
        m_SkinnedVertexArrays[&skinnedMesh] = vao;
        return vao;
    }

    std::shared_ptr<VertexArray> MeshRenderer::GetOrCreateMorphVao(
        const SkinnedMesh& skinnedMesh, const MorphSet& morphs) {
        const auto key = std::make_pair(&skinnedMesh, &morphs);
        const auto cached = m_MorphVertexArrays.find(key);
        if (cached != m_MorphVertexArrays.end())
            return cached->second;
        const auto& vertices = skinnedMesh.GetVertices();
        const auto& indices = skinnedMesh.GetIndices();
        if (vertices.empty() || indices.empty() || !morphs.IsValid() ||
            morphs.vertexCount != vertices.size())
            return nullptr;
        auto vao = m_Factory.CreateVertexArray();
        if (!vao) return nullptr;
        auto vbo = m_Factory.CreateVertexBuffer(
            reinterpret_cast<float*>(
                const_cast<SkinnedVertex*>(vertices.data())),
            static_cast<uint32_t>(vertices.size() * sizeof(SkinnedVertex)));
        auto ibo = m_Factory.CreateIndexBuffer(
            const_cast<uint32_t*>(indices.data()),
            static_cast<uint32_t>(indices.size()));
        if (!vbo || !ibo) return nullptr;
        const VertexAttribute attributes[8] = {
            {0, 3, sizeof(SkinnedVertex), offsetof(SkinnedVertex, position)},
            {1, 3, sizeof(SkinnedVertex), offsetof(SkinnedVertex, normal)},
            {2, 2, sizeof(SkinnedVertex), offsetof(SkinnedVertex, texCoord)},
            {3, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, tangent)},
            {4, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, boneIndices)},
            {5, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, boneWeights)},
            {14, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, color)},
            {15, 4, sizeof(SkinnedVertex), offsetof(SkinnedVertex, uv1)},
        };
        vao->AddVertexBuffer(vbo, attributes, 8);
        for (uint32_t t = 0; t < morphs.targetCount; ++t) {
            const Vec3* deltas = morphs.TargetDeltas(t);
            auto deltaVbo = m_Factory.CreateVertexBuffer(
                reinterpret_cast<float*>(
                    const_cast<Vec3*>(deltas)),
                static_cast<uint32_t>(morphs.vertexCount * sizeof(Vec3)));
            if (!deltaVbo) return nullptr;
            const VertexAttribute morphAttr = {
                static_cast<uint32_t>(6 + t), 3, sizeof(Vec3), 0};
            vao->AddVertexBuffer(deltaVbo, &morphAttr, 1);
        }
        if (morphs.HasNormalDeltas()) {
            for (uint32_t t = 0; t < morphs.targetCount; ++t) {
                const Vec3* ndeltas = morphs.TargetNormalDeltas(t);
                auto deltaVbo = m_Factory.CreateVertexBuffer(
                    reinterpret_cast<float*>(const_cast<Vec3*>(ndeltas)),
                    static_cast<uint32_t>(morphs.vertexCount * sizeof(Vec3)));
                if (!deltaVbo) return nullptr;
                const VertexAttribute morphAttr = {
                    static_cast<uint32_t>(10 + t), 3, sizeof(Vec3), 0};
                vao->AddVertexBuffer(deltaVbo, &morphAttr, 1);
            }
        }
        vao->SetIndexBuffer(ibo);
        EnsureMorphTangentSsbo(&skinnedMesh, morphs);
        m_MorphVertexArrays[key] = vao;
        return vao;
    }

    std::shared_ptr<VertexArray> MeshRenderer::BeginSkinnedDraw(
        SkinningComponent* skin, Shader& shader) {
        if (!skin || !skin->GetSkeleton() || !skin->GetSkinnedMesh())
            return nullptr;
        const auto& boneMatrices = skin->GetSkinningMatrices();
        if (boneMatrices.empty() || boneMatrices.size() > kMaxShaderBones)
            return nullptr;
        const MorphSet* morphs =
            skin->GetMorphSet() && skin->GetMorphSet()->IsValid() &&
                    skin->GetMorphCount() > 0
                ? skin->GetMorphSet().get()
                : nullptr;
        std::shared_ptr<VertexArray> vao;
        uint32_t morphCount = 0;
        if (morphs) {
            vao = GetOrCreateMorphVao(*skin->GetSkinnedMesh(), *morphs);
            if (vao)
                morphCount = skin->GetMorphCount();
        }
        if (!vao)
            vao = GetOrCreateSkinnedVao(*skin->GetSkinnedMesh());
        if (!vao) return nullptr;
        shader.SetInt("u_SkinningEnabled", 1);
        shader.SetMat4Array("u_BoneMatrices", boneMatrices[0].Data(),
                            static_cast<uint32_t>(boneMatrices.size()));
        shader.SetInt("u_MorphCount", static_cast<int>(morphCount));
        for (uint32_t t = 0; t < morphCount; ++t) {
            shader.SetFloat(
                ("u_MorphWeights[" + std::to_string(t) + "]").c_str(),
                skin->GetMorphWeights()[t]);
        }
        if (morphs)
            BindMorphTangents(skin->GetSkinnedMesh().get(), *morphs,
                              shader);
        else
            shader.SetInt("u_MorphTangentVertexCount", 0);
        vao->Bind();
        return vao;
    }

    void MeshRenderer::EnsureMorphTangentSsbo(const void* meshKey,
                                              const MorphSet& morphs) {
        if (!morphs.HasTangentDeltas()) return;
        const auto key = std::make_pair(meshKey,
                                        static_cast<const void*>(&morphs));
        if (m_MorphTangentSsboBuffers.find(key) !=
            m_MorphTangentSsboBuffers.end())
            return;
        std::vector<float> data;
        data.reserve(morphs.tangentDeltas.size() * 4);
        for (const Vec3& d : morphs.tangentDeltas) {
            data.push_back(d.x);
            data.push_back(d.y);
            data.push_back(d.z);
            data.push_back(0.0f);
        }
        auto vbo = m_Factory.CreateVertexBuffer(
            data.data(),
            static_cast<uint32_t>(data.size() * sizeof(float)));
        if (vbo) m_MorphTangentSsboBuffers[key] = vbo;
    }

    void MeshRenderer::BindMorphTangents(const void* meshKey,
                                         const MorphSet& morphs,
                                         Shader& shader) {
        shader.SetInt("u_MorphTangentVertexCount", 0);
        if (!morphs.HasTangentDeltas()) return;
        const auto key = std::make_pair(meshKey,
                                        static_cast<const void*>(&morphs));
        const auto it = m_MorphTangentSsboBuffers.find(key);
        if (it == m_MorphTangentSsboBuffers.end()) return;
        auto* glVbo = dynamic_cast<OpenGLVertexBuffer*>(it->second.get());
        auto* glFactory =
            dynamic_cast<OpenGLGraphicsFactory*>(&m_Factory);
        if (!glVbo || !glFactory) return;
        glFactory->GetGLContext().BindBufferBase(
            GL_SHADER_STORAGE_BUFFER, 5, glVbo->GetRendererID());
        shader.SetInt("u_MorphTangentVertexCount",
                      static_cast<int>(morphs.vertexCount));
    }

    void MeshRenderer::EndSkinnedDraw(Shader& shader) {
        shader.SetInt("u_SkinningEnabled", 0);
        shader.SetInt("u_MorphCount", 0);
        shader.SetInt("u_MorphTangentVertexCount", 0);
        if (auto* glFactory =
                dynamic_cast<OpenGLGraphicsFactory*>(&m_Factory))
            glFactory->GetGLContext().BindBufferBase(
                GL_SHADER_STORAGE_BUFFER, 5, 0);
    }

    std::shared_ptr<VertexArray> MeshRenderer::GetOrCreateStaticMorphVao(
        const Mesh& mesh, const MorphSet& morphs) {
        const auto key = std::make_pair(&mesh, &morphs);
        const auto cached = m_StaticMorphVertexArrays.find(key);
        if (cached != m_StaticMorphVertexArrays.end())
            return cached->second;
        const auto& vertices = mesh.GetVertices();
        const auto& indices = mesh.GetIndices();
        if (vertices.empty() || indices.empty() || !morphs.IsValid() ||
            morphs.vertexCount != vertices.size())
            return nullptr;
        auto vao = m_Factory.CreateVertexArray();
        if (!vao) return nullptr;
        auto vbo = m_Factory.CreateVertexBuffer(
            reinterpret_cast<float*>(
                const_cast<Vertex3D*>(vertices.data())),
            static_cast<uint32_t>(vertices.size() * sizeof(Vertex3D)));
        auto ibo = m_Factory.CreateIndexBuffer(
            const_cast<uint32_t*>(indices.data()),
            static_cast<uint32_t>(indices.size()));
        if (!vbo || !ibo) return nullptr;
        const VertexAttribute attributes[6] = {
            {0, 3, sizeof(Vertex3D), offsetof(Vertex3D, position)},
            {1, 3, sizeof(Vertex3D), offsetof(Vertex3D, normal)},
            {2, 2, sizeof(Vertex3D), offsetof(Vertex3D, texCoord)},
            {3, 4, sizeof(Vertex3D), offsetof(Vertex3D, tangent)},
            {14, 4, sizeof(Vertex3D), offsetof(Vertex3D, color)},
            {15, 4, sizeof(Vertex3D), offsetof(Vertex3D, uv1)},
        };
        vao->AddVertexBuffer(vbo, attributes, 6);
        for (uint32_t t = 0; t < morphs.targetCount; ++t) {
            const Vec3* deltas = morphs.TargetDeltas(t);
            auto deltaVbo = m_Factory.CreateVertexBuffer(
                reinterpret_cast<float*>(const_cast<Vec3*>(deltas)),
                static_cast<uint32_t>(morphs.vertexCount * sizeof(Vec3)));
            if (!deltaVbo) return nullptr;
            const VertexAttribute morphAttr = {
                static_cast<uint32_t>(6 + t), 3, sizeof(Vec3), 0};
            vao->AddVertexBuffer(deltaVbo, &morphAttr, 1);
        }
        if (morphs.HasNormalDeltas()) {
            for (uint32_t t = 0; t < morphs.targetCount; ++t) {
                const Vec3* ndeltas = morphs.TargetNormalDeltas(t);
                auto deltaVbo = m_Factory.CreateVertexBuffer(
                    reinterpret_cast<float*>(const_cast<Vec3*>(ndeltas)),
                    static_cast<uint32_t>(morphs.vertexCount * sizeof(Vec3)));
                if (!deltaVbo) return nullptr;
                const VertexAttribute morphAttr = {
                    static_cast<uint32_t>(10 + t), 3, sizeof(Vec3), 0};
                vao->AddVertexBuffer(deltaVbo, &morphAttr, 1);
            }
        }
        vao->SetIndexBuffer(ibo);
        EnsureMorphTangentSsbo(&mesh, morphs);
        m_StaticMorphVertexArrays[key] = vao;
        return vao;
    }

    std::shared_ptr<VertexArray> MeshRenderer::BeginStaticMorphDraw(
        MeshComponent* meshComp, SkinningComponent* skin, Shader& shader) {
        if (!meshComp || !skin || !skin->GetMorphSet() ||
            !skin->GetMorphSet()->IsValid() || skin->GetMorphCount() == 0)
            return nullptr;
        const auto mesh = meshComp->GetMesh();
        if (!mesh || skin->GetMorphSet()->vertexCount !=
                          mesh->GetVertices().size())
            return nullptr;
        auto vao = GetOrCreateStaticMorphVao(*mesh, *skin->GetMorphSet());
        if (!vao) return nullptr;
        shader.SetInt("u_SkinningEnabled", 0);
        shader.SetInt("u_MorphCount",
                      static_cast<int>(skin->GetMorphCount()));
        for (uint32_t t = 0; t < skin->GetMorphCount(); ++t) {
            shader.SetFloat(
                ("u_MorphWeights[" + std::to_string(t) + "]").c_str(),
                skin->GetMorphWeights()[t]);
        }
        BindMorphTangents(mesh.get(), *skin->GetMorphSet(), shader);
        vao->Bind();
        return vao;
    }

    std::shared_ptr<const MeshGpuResource> MeshRenderer::GetOrCreateGpuMesh(
        const std::shared_ptr<Mesh>& mesh, uint64_t assetIdentity) {
        if (!mesh || !mesh->IsValid()) return nullptr;
        const std::vector<Vertex3D>& vertices = mesh->GetVertices();
        const std::vector<uint32>& indices = mesh->GetIndices();
        std::vector<MeshGpuSpan> spans;
        if (!mesh->GetSpans().empty()) {
            spans.reserve(mesh->GetSpans().size());
            for (const MeshSpan& src : mesh->GetSpans()) {
                MeshGpuSpan span;
                span.firstIndex = src.firstIndex;
                span.indexCount = src.indexCount;
                span.materialIndex = src.materialIndex;
                spans.push_back(span);
            }
        } else {
            MeshGpuSpan span;
            span.firstIndex = 0;
            span.indexCount = static_cast<uint32>(indices.size());
            span.materialIndex = 0xFFFFFFFFu;
            spans.push_back(span);
        }
        std::vector<uint8_t> flags = mesh->GetVertexFlags();
        if (flags.empty())
            flags.assign(vertices.size(), static_cast<uint8_t>(0x07));
        MeshGpuResourceKey key;
        key.identity = assetIdentity;
        key.payloadDigest = MeshGpuCache::ComputePayloadDigest(
            vertices, indices, spans, flags);
        return m_GpuMeshCache.Acquire(key, vertices, indices, spans, flags, m_Factory);
    }

    std::shared_ptr<const MeshGpuResource> MeshRenderer::EnsureGpuMesh(
        const std::shared_ptr<Mesh>& mesh, uint64_t assetIdentity) {
        return GetOrCreateGpuMesh(mesh, assetIdentity);
    }

    std::shared_ptr<Mesh> MeshRenderer::ResolveObjectMesh(
        GameObject* obj, MeshComponent* mc, uint32_t* outLOD) {
        if (outLOD) *outLOD = 0;
        if (!mc || !mc->HasMesh()) return nullptr;
        const std::shared_ptr<Mesh> base = mc->GetMesh();
        if (!m_LODEnabled || !obj || base->GetLODLevels().empty())
            return base;
        if (obj->GetComponent<SkinningComponent>())
            return base;
        if (!m_Camera && !m_UseRawMatrices)
            return base;
        const Mat4& world = obj->GetTransform().GetWorldMatrix();
        const Vec3 view = GetViewPosition();
        const float dx = world.data[12] - view.x;
        const float dy = world.data[13] - view.y;
        const float dz = world.data[14] - view.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        uint32_t level = 0;
        std::shared_ptr<Mesh> selected =
            base->SelectLODMesh(base, distance, m_LODBias, &level);
        if (!selected) return base;
        if (outLOD) *outLOD = level;
        return selected;
    }

    std::shared_ptr<const MeshGpuResource> MeshRenderer::ResolveObjectGpuMesh(
        GameObject* obj, MeshComponent* mc, uint32_t* outLOD) {
        if (outLOD) *outLOD = 0;
        if (!mc || !mc->HasMesh()) return nullptr;
        uint32_t level = 0;
        const std::shared_ptr<Mesh> selected = ResolveObjectMesh(obj, mc, &level);
        if (!selected) return nullptr;
        auto gpu = GetOrCreateGpuMesh(selected, mc->GetAssetIdentity());
        if (!gpu && selected.get() != mc->GetMesh().get()) {
            level = 0;
            gpu = GetOrCreateGpuMesh(mc->GetMesh(), mc->GetAssetIdentity());
        } else if (gpu && selected.get() != mc->GetMesh().get()) {
            // A bound Material/Texture asset is keyed by the LOD0 GPU mesh;
            // carry that binding onto the selected LOD resource so dropping
            // to a lower LOD never drops the authored material.
            const auto baseGpu =
                GetOrCreateGpuMesh(mc->GetMesh(), mc->GetAssetIdentity());
            if (baseGpu && gpu->Key() != baseGpu->Key() &&
                m_MeshMaterialBindings.find(gpu->Key()) ==
                    m_MeshMaterialBindings.end()) {
                const auto bindingIt =
                    m_MeshMaterialBindings.find(baseGpu->Key());
                if (bindingIt != m_MeshMaterialBindings.end())
                    m_MeshMaterialBindings.emplace(gpu->Key(), bindingIt->second);
            }
        }
        if (outLOD) *outLOD = level;
        return gpu;
    }

    void MeshRenderer::SetMeshMaterialBinding(
        const MeshGpuResourceKey& key,
        std::shared_ptr<const AssetImport::MeshMaterialBinding> binding) {
        if (binding) {
            m_MeshMaterialBindings[key] = std::move(binding);
        } else {
            m_MeshMaterialBindings.erase(key);
        }
    }

    void MeshRenderer::ClearMeshMaterialBindings() {
        m_MeshMaterialBindings.clear();
    }

    std::shared_ptr<const AssetImport::MeshMaterialBinding>
    MeshRenderer::GetMeshMaterialBindingForTesting(
        const MeshGpuResourceKey& key) const {
        const auto it = m_MeshMaterialBindings.find(key);
        return it == m_MeshMaterialBindings.end() ? nullptr : it->second;
    }

    bool MeshRenderer::RemoveMeshGpuResource(const MeshGpuResourceKey& key) {
        m_MeshMaterialBindings.erase(key);
        return m_GpuMeshCache.Invalidate(key);
    }

    bool MeshRenderer::ClearGpuResources() { return m_GpuMeshCache.Clear(); }

    void MeshRenderer::ApplyMeshMaterialBinding(
        const MeshGpuResource& resource, class Shader& shader,
        uint32_t spanMaterialIndex) {
        const auto it = m_MeshMaterialBindings.find(resource.Key());
        if (it == m_MeshMaterialBindings.end() || !it->second) return;
        ApplyMaterialBinding(*it->second, shader, spanMaterialIndex);
    }

    void MeshRenderer::ApplyMaterialBinding(
        const AssetImport::MeshMaterialBinding& binding, class Shader& shader,
        uint32_t spanMaterialIndex) {
        if (!binding.firstMaterialAvailable || binding.slots.empty()) return;
        const auto& slots = binding.slots;
        size_t slotIndex = 0;
        if (spanMaterialIndex < slots.size() &&
            slots[spanMaterialIndex].available)
            slotIndex = spanMaterialIndex;
        if (!slots[slotIndex].available) slotIndex = 0;
        const AssetImport::MaterialBindingEntry& slot0 = slots[slotIndex];
        shader.SetVec4("u_ObjectColor", slot0.material.baseColorFactor);
        // The bound Material asset owns the PBR factors for this mesh; the
        // component fields are only the fallback when no material is bound.
        shader.SetFloat("u_Roughness", slot0.material.roughnessFactor);
        shader.SetFloat("u_Metallic", slot0.material.metallicFactor);
        // KHR_materials_specular scalar: shader F0 = 0.04 *
        // clamp(u_SpecularStrength * 2), so factor * 0.5 maps the
        // glTF specularFactor (default 1) onto the legacy uniform.
        shader.SetFloat("u_SpecularStrength",
                        slot0.material.specularFactor * 0.5f);
        {
            // KHR_materials_ior: F0 = ((ior-1)/(ior+1))^2 (default 1.5
            // gives the legacy 0.04). Invalid ior falls back to 0.04.
            const float ior = slot0.material.ior;
            const float f0 = (ior > 1.0f && std::isfinite(ior))
                                 ? std::pow((ior - 1.0f) / (ior + 1.0f), 2.0f)
                                 : 0.04f;
            shader.SetFloat("u_DielectricF0", f0);
        }
        // Per-texture UV transforms: baseColor drives u_Uv*, the normal
        // reference drives u_NormalUv*. Both groups are always written
        // (identity when the reference carries no transform) so a
        // previous material's transform cannot leak into this draw.
        {
            static const float kZero[2] = {0.0f, 0.0f};
            static const float kOne[2] = {1.0f, 1.0f};
            const auto writeUvTransform =
                [&shader](const char* prefix,
                          const AssetImport::MaterialTextureRef& ref) {
                    const bool active = ref.present && ref.hasUvTransform;
                    shader.SetVec2((std::string(prefix) + "Offset").c_str(),
                                   active ? ref.uvOffset : kZero);
                    shader.SetVec2((std::string(prefix) + "Scale").c_str(),
                                   active ? ref.uvScale : kOne);
                    shader.SetFloat(
                        (std::string(prefix) + "Rotation").c_str(),
                        active ? ref.uvRotation : 0.0f);
                    shader.SetVec2((std::string(prefix) + "Center").c_str(),
                                   active ? ref.uvCenter : kZero);
                };
            shader.SetInt("u_BaseUvSet",
                          slot0.material.baseColor.present
                              ? static_cast<int>(
                                    slot0.material.baseColor.texCoord)
                              : 0);
            shader.SetInt("u_NormalUvSet",
                          slot0.material.normal.present
                              ? static_cast<int>(
                                    slot0.material.normal.texCoord)
                              : 0);
            writeUvTransform("u_Uv", slot0.material.baseColor);
            writeUvTransform("u_NormalUv", slot0.material.normal);
            writeUvTransform("u_MrUv", slot0.material.metallicRoughness);
            writeUvTransform("u_OccUv", slot0.material.occlusion);
            writeUvTransform("u_EmissiveUv", slot0.material.emissive);
            shader.SetInt("u_MetallicRoughnessUvSet",
                          slot0.material.metallicRoughness.present
                              ? static_cast<int>(slot0.material
                                                     .metallicRoughness
                                                     .texCoord)
                              : 0);
            shader.SetInt("u_OcclusionUvSet",
                          slot0.material.occlusion.present
                              ? static_cast<int>(
                                    slot0.material.occlusion.texCoord)
                              : 0);
            shader.SetInt("u_EmissiveUvSet",
                          slot0.material.emissive.present
                              ? static_cast<int>(
                                    slot0.material.emissive.texCoord)
                              : 0);
            writeUvTransform("u_SpecUv", slot0.material.specularTexture);
            writeUvTransform("u_SpecColorUv",
                             slot0.material.specularColorTexture);
            shader.SetInt("u_SpecularUvSet",
                          slot0.material.specularTexture.present
                              ? static_cast<int>(
                                    slot0.material.specularTexture.texCoord)
                              : 0);
            shader.SetInt("u_SpecularColorUvSet",
                          slot0.material.specularColorTexture.present
                              ? static_cast<int>(slot0.material
                                                     .specularColorTexture
                                                     .texCoord)
                              : 0);
            shader.SetVec3("u_SpecularColor",
                           slot0.material.specularColorFactor);
            writeUvTransform("u_ClearcoatUv", slot0.material.clearcoatTexture);
            writeUvTransform("u_ClearcoatRoughUv",
                             slot0.material.clearcoatRoughnessTexture);
            writeUvTransform("u_ClearcoatNormalUv",
                             slot0.material.clearcoatNormalTexture);
            shader.SetInt("u_ClearcoatUvSet",
                          slot0.material.clearcoatTexture.present
                              ? static_cast<int>(
                                    slot0.material.clearcoatTexture.texCoord)
                              : 0);
            shader.SetInt("u_ClearcoatRoughnessUvSet",
                          slot0.material.clearcoatRoughnessTexture.present
                              ? static_cast<int>(slot0.material
                                                     .clearcoatRoughnessTexture
                                                     .texCoord)
                              : 0);
            shader.SetInt("u_ClearcoatNormalUvSet",
                          slot0.material.clearcoatNormalTexture.present
                              ? static_cast<int>(slot0.material
                                                     .clearcoatNormalTexture
                                                     .texCoord)
                              : 0);
            shader.SetFloat("u_ClearcoatFactor",
                            slot0.material.clearcoatFactor);
            shader.SetFloat("u_ClearcoatRoughnessFactor",
                            slot0.material.clearcoatRoughnessFactor);
            shader.SetFloat("u_ClearcoatNormalScale",
                            slot0.material.clearcoatNormalScale);
        shader.SetInt("u_DoubleSided", slot0.material.doubleSided ? 1 : 0);
        writeUvTransform("u_SheenColorUv", slot0.material.sheenColorTexture);
        writeUvTransform("u_SheenRoughUv",
                         slot0.material.sheenRoughnessTexture);
        shader.SetInt("u_SheenColorUvSet",
                      slot0.material.sheenColorTexture.present
                          ? static_cast<int>(
                                slot0.material.sheenColorTexture.texCoord)
                          : 0);
        shader.SetInt("u_SheenRoughnessUvSet",
                      slot0.material.sheenRoughnessTexture.present
                          ? static_cast<int>(slot0.material
                                                 .sheenRoughnessTexture
                                                 .texCoord)
                          : 0);
        shader.SetVec3("u_SheenColor", slot0.material.sheenColorFactor);
        shader.SetFloat("u_SheenRoughness",
                        slot0.material.sheenRoughnessFactor);
        writeUvTransform("u_AnisoUv", slot0.material.anisotropyTexture);
        shader.SetInt("u_AnisotropyUvSet",
                      slot0.material.anisotropyTexture.present
                          ? static_cast<int>(
                                slot0.material.anisotropyTexture.texCoord)
                          : 0);
        shader.SetFloat("u_AnisotropyStrength",
                        slot0.material.anisotropyStrength);
        {
            const float rot = slot0.material.anisotropyRotation;
            const float cosRot = std::cos(rot);
            const float sinRot = std::sin(rot);
            const float rotVec[2] = {cosRot, sinRot};
            shader.SetVec2("u_AnisotropyRotation", rotVec);
        }
        writeUvTransform("u_IridescenceUv", slot0.material.iridescenceTexture);
        writeUvTransform("u_IridescenceThickUv",
                         slot0.material.iridescenceThicknessTexture);
        shader.SetInt("u_IridescenceUvSet",
                      slot0.material.iridescenceTexture.present
                          ? static_cast<int>(
                                slot0.material.iridescenceTexture.texCoord)
                          : 0);
        shader.SetInt("u_IridescenceThickUvSet",
                      slot0.material.iridescenceThicknessTexture.present
                          ? static_cast<int>(slot0.material
                                                 .iridescenceThicknessTexture
                                                 .texCoord)
                          : 0);
        shader.SetFloat("u_IridescenceFactor",
                        slot0.material.iridescenceFactor);
        shader.SetFloat("u_IridescenceIor", slot0.material.iridescenceIor);
        shader.SetFloat("u_IridescenceThicknessMin",
                        slot0.material.iridescenceThicknessMinimum);
        shader.SetFloat("u_IridescenceThicknessMax",
                        slot0.material.iridescenceThicknessMaximum);
        writeUvTransform("u_TransUv", slot0.material.transmissionTexture);
        writeUvTransform("u_ThickUv", slot0.material.thicknessTexture);
        shader.SetInt("u_TransmissionUvSet",
                      slot0.material.transmissionTexture.present
                          ? static_cast<int>(
                                slot0.material.transmissionTexture.texCoord)
                          : 0);
        shader.SetInt("u_ThicknessUvSet",
                      slot0.material.thicknessTexture.present
                          ? static_cast<int>(
                                slot0.material.thicknessTexture.texCoord)
                          : 0);
        shader.SetFloat("u_TransmissionFactor",
                        slot0.material.transmissionFactor);
        shader.SetFloat("u_ThicknessFactor", slot0.material.thicknessFactor);
        shader.SetVec3("u_AttenuationColor",
                       slot0.material.attenuationColor);
        shader.SetFloat("u_AttenuationDistance",
                        std::isfinite(slot0.material.attenuationDistance)
                            ? slot0.material.attenuationDistance
                            : 1e4f);
        shader.SetInt("u_HasTransmissionFrame",
                      (m_TransmissionReady && !m_TransmittingPass) ? 1 : 0);
        shader.SetFloat("u_Ior", slot0.material.ior);

        }
        if (slot0.baseColor.gpu && slot0.baseColor.gpu->IsValid()) {
            slot0.baseColor.gpu->GetTexture()->Bind(0);
            shader.SetInt("u_Texture", 0);
            shader.SetInt("u_HasTexture", 1);
        } else {
            shader.SetInt("u_HasTexture", 0);
        }
        if (slot0.normal.gpu && slot0.normal.gpu->IsValid()) {
            slot0.normal.gpu->GetTexture()->Bind(1);
            shader.SetInt("u_NormalMap", 1);
            shader.SetInt("u_HasNormalMap", 1);
            shader.SetFloat("u_NormalStrength", 1.0f);
        } else {
            shader.SetInt("u_HasNormalMap", 0);
        }
        // glTF metallic-roughness (G=roughness, B=metallic), occlusion
        // (R multiplies AO) and emissive (factor x map) texture slots.
        {
            const float strength = slot0.material.emissiveStrength;
            const float scaled[3] = {slot0.material.emissiveFactor[0] * strength,
                                     slot0.material.emissiveFactor[1] * strength,
                                     slot0.material.emissiveFactor[2] * strength};
            shader.SetVec3("u_Emissive", scaled);
        }
        shader.SetInt("u_UnlitMaterial", slot0.material.unlit ? 1 : 0);
        if (slot0.metallicRoughness.gpu &&
            slot0.metallicRoughness.gpu->IsValid()) {
            slot0.metallicRoughness.gpu->GetTexture()->Bind(10);
            shader.SetInt("u_MetallicRoughnessMap", 10);
            shader.SetInt("u_HasMetallicRoughnessMap", 1);
        } else {
            shader.SetInt("u_HasMetallicRoughnessMap", 0);
        }
        if (slot0.occlusion.gpu && slot0.occlusion.gpu->IsValid()) {
            slot0.occlusion.gpu->GetTexture()->Bind(11);
            shader.SetInt("u_OcclusionMap", 11);
            shader.SetInt("u_HasOcclusionMap", 1);
        } else {
            shader.SetInt("u_HasOcclusionMap", 0);
        }
        if (slot0.emissive.gpu && slot0.emissive.gpu->IsValid()) {
            slot0.emissive.gpu->GetTexture()->Bind(12);
            shader.SetInt("u_EmissiveMap", 12);
            shader.SetInt("u_HasEmissiveMap", 1);
        } else {
            shader.SetInt("u_HasEmissiveMap", 0);
        }
        if (slot0.specular.gpu && slot0.specular.gpu->IsValid()) {
            slot0.specular.gpu->GetTexture()->Bind(13);
            shader.SetInt("u_SpecularMap", 13);
            shader.SetInt("u_HasSpecularMap", 1);
        } else {
            shader.SetInt("u_HasSpecularMap", 0);
        }
        if (slot0.specularColor.gpu && slot0.specularColor.gpu->IsValid()) {
            slot0.specularColor.gpu->GetTexture()->Bind(14);
            shader.SetInt("u_SpecularColorMap", 14);
            shader.SetInt("u_HasSpecularColorMap", 1);
        } else {
            shader.SetInt("u_HasSpecularColorMap", 0);
        }
        if (slot0.clearcoat.gpu && slot0.clearcoat.gpu->IsValid()) {
            slot0.clearcoat.gpu->GetTexture()->Bind(15);
            shader.SetInt("u_ClearcoatMap", 15);
            shader.SetInt("u_HasClearcoatMap", 1);
        } else {
            shader.SetInt("u_HasClearcoatMap", 0);
        }
        if (slot0.clearcoatRoughness.gpu &&
            slot0.clearcoatRoughness.gpu->IsValid()) {
            slot0.clearcoatRoughness.gpu->GetTexture()->Bind(16);
            shader.SetInt("u_ClearcoatRoughnessMap", 16);
            shader.SetInt("u_HasClearcoatRoughnessMap", 1);
        } else {
            shader.SetInt("u_HasClearcoatRoughnessMap", 0);
        }
        if (slot0.clearcoatNormal.gpu && slot0.clearcoatNormal.gpu->IsValid()) {
            slot0.clearcoatNormal.gpu->GetTexture()->Bind(17);
            shader.SetInt("u_ClearcoatNormalMap", 17);
            shader.SetInt("u_HasClearcoatNormalMap", 1);
        } else {
            shader.SetInt("u_HasClearcoatNormalMap", 0);
        }
        if (slot0.sheenColor.gpu && slot0.sheenColor.gpu->IsValid()) {
            slot0.sheenColor.gpu->GetTexture()->Bind(18);
            shader.SetInt("u_SheenColorMap", 18);
            shader.SetInt("u_HasSheenColorMap", 1);
        } else {
            shader.SetInt("u_HasSheenColorMap", 0);
        }
        if (slot0.sheenRoughness.gpu && slot0.sheenRoughness.gpu->IsValid()) {
            slot0.sheenRoughness.gpu->GetTexture()->Bind(19);
            shader.SetInt("u_SheenRoughnessMap", 19);
            shader.SetInt("u_HasSheenRoughnessMap", 1);
        } else {
            shader.SetInt("u_HasSheenRoughnessMap", 0);
        }
        if (slot0.anisotropy.gpu && slot0.anisotropy.gpu->IsValid()) {
            slot0.anisotropy.gpu->GetTexture()->Bind(20);
            shader.SetInt("u_AnisotropyMap", 20);
            shader.SetInt("u_HasAnisotropyMap", 1);
        } else {
            shader.SetInt("u_HasAnisotropyMap", 0);
        }
        if (slot0.iridescence.gpu && slot0.iridescence.gpu->IsValid()) {
            slot0.iridescence.gpu->GetTexture()->Bind(21);
            shader.SetInt("u_IridescenceMap", 21);
            shader.SetInt("u_HasIridescenceMap", 1);
        } else {
            shader.SetInt("u_HasIridescenceMap", 0);
        }
        if (slot0.iridescenceThickness.gpu &&
            slot0.iridescenceThickness.gpu->IsValid()) {
            slot0.iridescenceThickness.gpu->GetTexture()->Bind(22);
            shader.SetInt("u_IridescenceThicknessMap", 22);
            shader.SetInt("u_HasIridescenceThicknessMap", 1);
        } else {
            shader.SetInt("u_IridescenceThicknessMap", 0);
            shader.SetInt("u_HasIridescenceThicknessMap", 0);
        }
        if (slot0.transmission.gpu && slot0.transmission.gpu->IsValid()) {
            slot0.transmission.gpu->GetTexture()->Bind(24);
            shader.SetInt("u_TransmissionMap", 24);
            shader.SetInt("u_HasTransmissionMap", 1);
        } else {
            shader.SetInt("u_HasTransmissionMap", 0);
        }
        if (slot0.thickness.gpu && slot0.thickness.gpu->IsValid()) {
            slot0.thickness.gpu->GetTexture()->Bind(25);
            shader.SetInt("u_ThicknessMap", 25);
            shader.SetInt("u_HasThicknessMap", 1);
        } else {
            shader.SetInt("u_HasThicknessMap", 0);
        }
    }

    // ════════════════════════════════════════════════
    // 坐标轴 / 网格辅助
    // ════════════════════════════════════════════════

    MeshRenderer::LightProbeSelection MeshRenderer::SelectLightProbes(
        const std::vector<LightProbeCapture>& captures,
        const Vec3& worldPosition) {
        LightProbeSelection selection;
        for (const auto& probe : captures) {
            if (probe.colorTexture == 0 || probe.range <= 0.0f) continue;
            const float distance =
                Vec3::Length(worldPosition - probe.position);
            const float t = 1.0f - distance / probe.range;
            if (t <= 0.0f) continue;
            const float weight = t * t * (3.0f - 2.0f * t);
            if (weight > selection.bestWeight) {
                selection.second = selection.best;
                selection.secondWeight = selection.bestWeight;
                selection.best = &probe;
                selection.bestWeight = weight;
            } else if (weight > selection.secondWeight) {
                selection.second = &probe;
                selection.secondWeight = weight;
            }
        }
        return selection;
    }

    void MeshRenderer::ApplyLightProbe(Shader& shader,
                                       const Vec3& worldPosition) {
        // Single source of truth for the probe atlas layout and max sampled
        // mip; raising LightProbeAtlas::kMaxLod widens the gutter, stride and
        // atlas and updates the shader sampling LOD together.
        namespace ProbeAtlas = Rendering::LightProbeAtlas;
        shader.SetFloat("u_ProbeMaxLod", ProbeAtlas::kMaxLodF);
        shader.SetFloat("u_ProbeInnerSize",
                        static_cast<float>(ProbeAtlas::kInnerSize));
        shader.SetFloat("u_ProbeGutter",
                        static_cast<float>(ProbeAtlas::kGutter));
        shader.SetFloat("u_ProbeStride",
                        static_cast<float>(ProbeAtlas::kStride));
        const float atlasSize[2] = {
            static_cast<float>(ProbeAtlas::kAtlasWidth),
            static_cast<float>(ProbeAtlas::kAtlasHeight)};
        shader.SetVec2("u_ProbeAtlasSize", atlasSize);
        // Nearest two baked probes; the shader blends them by relative
        // weight and mixes toward the result by the clamped weight sum.
        const auto selection = SelectLightProbes(m_LightProbes, worldPosition);
        const LightProbeCapture* best = selection.best;
        const float bestWeight = selection.bestWeight;
        const LightProbeCapture* second = selection.second;
        const float secondWeight = selection.secondWeight;
        if (!best) {
            shader.SetFloat("u_ProbeWeight", 0.0f);
            shader.SetInt("u_ProbeEnabled", 0);
            shader.SetFloat("u_ProbeWeight2", 0.0f);
            shader.SetInt("u_ProbeEnabled2", 0);
            return;
        }
        auto* glFactory =
            dynamic_cast<OpenGLGraphicsFactory*>(&m_Factory);
        if (glFactory) {
            glFactory->GetGLContext().BindTextureUnit(8, best->colorTexture);
            if (second && secondWeight > 0.0f) {
                glFactory->GetGLContext().BindTextureUnit(
                    9, second->colorTexture);
            }
        }
        shader.SetInt("u_ProbeMap", 8);
        shader.SetFloat("u_ProbeWeight", bestWeight);
        shader.SetInt("u_ProbeEnabled", 1);
        if (second && secondWeight > 0.0f) {
            shader.SetInt("u_ProbeMap2", 9);
            shader.SetFloat("u_ProbeWeight2", secondWeight);
            shader.SetInt("u_ProbeEnabled2", 1);
        } else {
            shader.SetFloat("u_ProbeWeight2", 0.0f);
            shader.SetInt("u_ProbeEnabled2", 0);
        }
    }

    void MeshRenderer::ApplyShadowUniforms(Shader& shader) {
        // Pin the shadow sampler to its own unit even when shadows are off:
        // an unset sampler2DShadow defaults to unit 0 next to sampler2D
        // uniforms, and Mesa rejects a draw where two sampler types share a
        // unit (NVIDIA silently accepts it).
        shader.SetInt("u_ShadowMap", 3);
        if (m_ShadowEnabled && m_ShadowMapper && m_ShadowMapper->IsValid()) {
            const uint32_t tex = m_ShadowMapper->GetGLTextureName();
            if (tex != 0) {
                auto* glFactory =
                    dynamic_cast<OpenGLGraphicsFactory*>(&m_Factory);
                if (glFactory) {
                    glFactory->GetGLContext().BindTextureUnit(3, tex);
                }
            }
            const auto& csmData = m_ShadowMapper->GetCSMData();
            shader.SetMat4("u_LightSpaceMatrix",
                           csmData.cascades[0].lightViewProj.Data());
            uint32_t cascadeCount =
                csmData.cascadeCount != 0 ? csmData.cascadeCount : 1;
            cascadeCount =
                std::min<uint32_t>(cascadeCount, 4);
            const uint32_t texCascades =
                m_ShadowMapper->GetCascadeCount();
            if (texCascades != 0 && texCascades < cascadeCount)
                cascadeCount = texCascades;
            for (uint32_t i = 0; i < 4; ++i) {
                const std::string idx = std::to_string(i);
                shader.SetMat4(("u_CascadeVP[" + idx + "]").c_str(),
                               csmData.cascades[i].lightViewProj.Data());
                shader.SetFloat(("u_CascadeSplits[" + idx + "]").c_str(),
                                csmData.cascades[i].splitDepth);
            }
            shader.SetInt("u_CascadeCount", (int)cascadeCount);
            shader.SetFloat("u_ShadowBias", csmData.shadowBias);
            shader.SetInt("u_ShadowEnabled", 1);
            return;
        }
        shader.SetInt("u_ShadowEnabled", 0);
    }

    void MeshRenderer::PinSamplerUnits(Shader& shader) {
        // Sampler uniforms that no code path sets would otherwise all
        // default to unit 0. Mesa rejects a draw where two sampler types
        // share one unit (an unset samplerCube next to sampler2D), while
        // other drivers silently accept it. Units match the texture
        // bindings used by the lit paths (shadow 3, IBL 5/6/7, probes 8/9).
        shader.SetInt("u_ShadowMap", 3);
        shader.SetInt("u_IrradianceMap", 5);
        shader.SetInt("u_PrefilterMap", 6);
        shader.SetInt("u_BRDFLUT", 7);
        shader.SetInt("u_ProbeMap", 8);
        shader.SetInt("u_ProbeMap2", 9);
    }

    MeshRenderer::AxisMesh MeshRenderer::GenerateAxes(float length) {        AxisMesh mesh;

        // 3 条线段: 从原点沿 X/Y/Z 正方向和负方向延伸
        //   X = 红色, Y = 绿色, Z = 蓝色
        float h = length;

        // X 轴（红）
        mesh.vertices.push_back({{-h, 0, 0}, {1, 0, 0}});
        mesh.vertices.push_back({{ h, 0, 0}, {1, 0, 0}});
        // Y 轴（绿）
        mesh.vertices.push_back({{0, -h, 0}, {0, 1, 0}});
        mesh.vertices.push_back({{0,  h, 0}, {0, 1, 0}});
        // Z 轴（蓝）
        mesh.vertices.push_back({{0, 0, -h}, {0, 0, 1}});
        mesh.vertices.push_back({{0, 0,  h}, {0, 0, 1}});

        mesh.indices = {0, 1, 2, 3, 4, 5};
        return mesh;
    }

    MeshRenderer::AxisMesh MeshRenderer::GenerateGrid(float size, int32 steps) {
        AxisMesh mesh;
        float half = size / 2.0f;
        float step = size / (float)steps;

        // 平行于 X 轴的线
        for (int32 i = 0; i <= steps; ++i) {
            float z = -half + i * step;
            Vec3 color = (i == steps / 2) ? Vec3(0.3f, 0.3f, 0.3f) : Vec3(0.2f, 0.2f, 0.2f);
            mesh.vertices.push_back({{-half, 0, z}, color});
            mesh.vertices.push_back({{ half, 0, z}, color});
            mesh.indices.push_back((uint32)mesh.vertices.size() - 2);
            mesh.indices.push_back((uint32)mesh.vertices.size() - 1);
        }
        // 平行于 Z 轴的线
        for (int32 i = 0; i <= steps; ++i) {
            float x = -half + i * step;
            Vec3 color = (i == steps / 2) ? Vec3(0.3f, 0.3f, 0.3f) : Vec3(0.2f, 0.2f, 0.2f);
            mesh.vertices.push_back({{x, 0, -half}, color});
            mesh.vertices.push_back({{x, 0,  half}, color});
            mesh.indices.push_back((uint32)mesh.vertices.size() - 2);
            mesh.indices.push_back((uint32)mesh.vertices.size() - 1);
        }

        return mesh;
    }

    // ════════════════════════════════════════════════
    // 批处理渲染 — 所有可见网格合并到单个 DrawCall
    // ════════════════════════════════════════════════

    void MeshRenderer::RenderBatched(const std::vector<GameObject*>& objects,
                                      IPrimitiveBatch& batch)
    {
        if (!m_Shader || (!m_Camera && !m_UseRawMatrices))
            return;

        m_Shader->Bind();

        // 设置相机 uniform
        const Mat4& projMatrix = GetProjectionMatrix();
        const Mat4& viewMatrix = GetViewMatrix();
        const float* vpPtr     = GetViewProjectionMatrixPtr();

        m_Shader->SetMat4("u_View",       viewMatrix.Data());
        m_Shader->SetMat4("u_Projection", projMatrix.Data());

        Vec3 viewPos = GetViewPosition();
        m_Shader->SetInt("u_LightCount", (int)m_Lights.size());
        for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
            auto& L = m_Lights[li];
            std::string si = std::to_string(li);
            m_Shader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
            m_Shader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
            m_Shader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
        }
        m_Shader->SetVec3("u_ViewPos",        &viewPos.x);
        m_Shader->SetVec3("u_AmbientColor",   &m_AmbientColor.x);
        PinSamplerUnits(*m_Shader);

        // 收集所有网格到批处理器
        batch.Begin(PrimitiveType::Triangles);

        for (auto* obj : objects) {
            if (!obj || !obj->IsActive()) continue;

            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;

            auto mesh = ResolveObjectMesh(obj, meshComp);
            if (!mesh) continue;
            auto& verts = mesh->GetVertices();
            auto& indices = mesh->GetIndices();

            if (verts.empty() || indices.empty())
                continue;

            // 获取物体世界矩阵
            const Mat4& worldMatrix = obj->GetTransform().GetWorldMatrix();
            m_Shader->SetMat4("u_Model", worldMatrix.Data());

            // 计算 MVP 和法线矩阵
            glm::mat4 model = glm::make_mat4(worldMatrix.Data());
            glm::mat4 view  = glm::make_mat4(viewMatrix.Data());
            glm::mat4 proj  = glm::make_mat4(projMatrix.Data());
            glm::mat4 mvp   = proj * view * model;

            // 法线矩阵 = transpose(inverse(model))
            glm::mat3 normalMat = glm::transpose(glm::inverse(glm::mat3(model)));
            glm::mat4 normalMat4(normalMat);

            m_Shader->SetMat4("u_MVP",          glm::value_ptr(mvp));
            m_Shader->SetMat4("u_NormalMatrix",  glm::value_ptr(normalMat4));

            // 设置物体颜色
            Vec4 objColor = meshComp->m_Color;
            m_Shader->SetVec4("u_ObjectColor", &objColor.x);
            m_Shader->SetInt("u_HasTexture", 0);

            // 将网格顶点/索引添加到批处理器
            uint32 baseIndex = batch.GetVertexCount();
            for (auto& v : verts) {
                batch.Vertex(
                    Vec3(v.position.x, v.position.y, v.position.z),
                    Vec3(v.normal.x,   v.normal.y,   v.normal.z),
                    Vec2(v.texCoord.x, v.texCoord.y),
                    Vec4(objColor.x, objColor.y, objColor.z, 1.0f)
                );
            }
            for (uint32 idx : indices) {
                batch.Index(baseIndex + idx);
            }
        }

        // 一次性提交所有图元
        batch.Commit();
        batch.End();
    }

    // ════════════════════════════════════════════════
    // 全屏四边形（延迟渲染光照通道）
    // ════════════════════════════════════════════════

    void MeshRenderer::InitFullscreenQuad() {
        // 延迟初始化：通过 CreatePrimitiveBatch 获取批处理器
        if (m_Batch) return;
    }

    void MeshRenderer::RenderFullscreenQuad() {
        // 使用批处理器绘制全屏四边形
        if (!m_Batch) return;
        m_Batch->Begin(PrimitiveType::Triangles);
        m_Batch->Vertex(Vec3(-1, 1, 0), Vec4(1,1,1,1));
        m_Batch->Vertex(Vec3(-1,-1, 0), Vec4(1,1,1,1));
        m_Batch->Vertex(Vec3( 1,-1, 0), Vec4(1,1,1,1));
        m_Batch->Vertex(Vec3(-1, 1, 0), Vec4(1,1,1,1));
        m_Batch->Vertex(Vec3( 1,-1, 0), Vec4(1,1,1,1));
        m_Batch->Vertex(Vec3( 1, 1, 0), Vec4(1,1,1,1));
        m_Batch->Index(0);m_Batch->Index(1);m_Batch->Index(2);
        m_Batch->Index(3);m_Batch->Index(4);m_Batch->Index(5);
        m_Batch->Commit();
        m_Batch->End();
    }

    // ════════════════════════════════════════════════
    // 延迟渲染 — 几何通道 + 光照通道
    // ════════════════════════════════════════════════

    void MeshRenderer::RenderDeferred(const std::vector<GameObject*>& objects,
                                       std::shared_ptr<Shader> lightShader)
    {
        if (!m_GBuffer || !m_GBuffer->IsValid() || !lightShader) {
            Render(objects);  // 退化为前向渲染
            return;
        }

        // ── Pass 1: 几何通道 — 写入 G-Buffer ──
        m_GBuffer->BindForGeometryPass();
        m_GBuffer->Clear();

        auto geomShader = m_GeomShader ? m_GeomShader : m_Shader;
        geomShader->Bind();

        const Mat4& projMatrix = GetProjectionMatrix();
        const Mat4& viewMatrix = GetViewMatrix();
        glm::mat4 viewGlm = glm::make_mat4(viewMatrix.Data());
        glm::mat4 projGlm = glm::make_mat4(projMatrix.Data());

        for (auto* obj : objects) {
            if (!obj || !obj->IsActive()) continue;
            auto* mc = obj->GetComponent<MeshComponent>();
            if (!mc || !mc->m_Visible || !mc->HasMesh()) continue;
            const auto gpu = ResolveObjectGpuMesh(obj, mc);
            if (!gpu) continue;
            glm::mat4 model = glm::make_mat4(obj->GetTransform().GetWorldMatrix().Data());
            glm::mat4 mvp = projGlm * viewGlm * model;
            glm::mat3 nm = glm::transpose(glm::inverse(glm::mat3(model)));

            geomShader->SetMat4("u_Model", obj->GetTransform().GetWorldMatrix().Data());
            geomShader->SetMat4("u_View", viewMatrix.Data());
            geomShader->SetMat4("u_Projection", projMatrix.Data());
            geomShader->SetMat4("u_MVP", glm::value_ptr(mvp));
            geomShader->SetMat4("u_NormalMatrix", glm::value_ptr(glm::mat4(nm)));
            geomShader->SetVec4("u_ObjectColor", &mc->m_Color.x);
            geomShader->SetInt("u_HasTexture", 0);
            geomShader->SetFloat("u_Shininess", mc->m_Shininess);
            geomShader->SetFloat("u_SpecularStrength", mc->m_SpecularStrength);
            geomShader->SetFloat("u_Roughness", mc->m_Roughness);
            geomShader->SetFloat("u_Metallic", mc->m_Metallic);

            // 法线贴图
            if (mc->m_NormalMap) {
                geomShader->SetInt("u_HasNormalMap", 1);
                geomShader->SetFloat("u_NormalStrength", mc->m_NormalStrength);
                mc->m_NormalMap->Bind(1);
                geomShader->SetInt("u_NormalMap", 1);
            } else {
                geomShader->SetInt("u_HasNormalMap", 0);
            }

            gpu->GetVertexArray()->Bind();
            m_Context.DrawIndexed(gpu->GetVertexArray());
        }

        // ── Pass 2: 光照通道 — 全屏四边形 ──
        m_GBuffer->Unbind();
        m_Context.ClearColor(0,0,0,1);  // clears color+depth

        lightShader->Bind();
        lightShader->SetInt("u_PositionMap", 0);
        lightShader->SetInt("u_NormalMap", 1);
        lightShader->SetInt("u_AlbedoMap", 2);
        lightShader->SetInt("u_AOMap", 3);
        lightShader->SetInt("u_DepthMap", 4);

        Vec3 viewPos = GetViewPosition();
        lightShader->SetVec3("u_ViewPos", &viewPos.x);
        lightShader->SetVec3("u_AmbientColor", &m_AmbientColor.x);
        PinSamplerUnits(*lightShader);
        lightShader->SetMat4("u_View", viewMatrix.Data());

        // 光源
        lightShader->SetInt("u_LightCount", (int)m_Lights.size());
        for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
            auto& L = m_Lights[li];
            std::string si = std::to_string(li);
            lightShader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
            lightShader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
            lightShader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
        }

        // 阴影（使用新 Rendering::ShadowMapper 接口）
        if (m_ShadowEnabled && m_ShadowMapper && m_ShadowMapper->IsValid()) {
            const auto& csmData = m_ShadowMapper->GetCSMData();
            for (uint32 ci = 0; ci < csmData.cascadeCount; ++ci) {
                std::string s = std::to_string(ci);
                lightShader->SetMat4(("u_CSMData.cascades[" + s + "].lightViewProj").c_str(), csmData.cascades[ci].lightViewProj.Data());
                lightShader->SetFloat(("u_CSMData.cascades[" + s + "].splitDepth").c_str(), csmData.cascades[ci].splitDepth);
            }
            lightShader->SetInt("u_CSMData.cascadeCount", (int)csmData.cascadeCount);
            lightShader->SetFloat("u_CSMData.shadowBias", csmData.shadowBias);
            lightShader->SetInt("u_ShadowEnabled", 1);
        } else {
            lightShader->SetInt("u_ShadowEnabled", 0);
        }

        m_GBuffer->BindTexturesForLighting();

        // 全屏四边形
        InitFullscreenQuad();  // 复用全屏 VAO
        RenderFullscreenQuad();
    }

    // Frustum plane extraction (Gribb/Hartmann) + conservative sphere
    // test shared by shadow-cascade culling and main-pass rigid-object
    // culling. Planes are inward-facing with normalized normals; a
    // degenerate plane normalizes to zero and never culls. reverseZ
    // selects the [0,w] clip-z convention (near plane = row2, as built
    // by PerspectiveCamera) over GL's [-w,w] (near = row3+row2).
    static std::array<glm::vec4, 6> ExtractFrustumPlanes(
        const glm::mat4& m, bool reverseZ) {
        const auto normalizePlane = [](const glm::vec4& p) {
            const glm::vec3 n(p.x, p.y, p.z);
            const float len = glm::length(n);
            return len > 0.0f ? glm::vec4(n / len, p.w / len)
                              : glm::vec4(0.0f);
        };
        const glm::vec4 row0(m[0][0], m[1][0], m[2][0], m[3][0]);
        const glm::vec4 row1(m[0][1], m[1][1], m[2][1], m[3][1]);
        const glm::vec4 row2(m[0][2], m[1][2], m[2][2], m[3][2]);
        const glm::vec4 row3(m[0][3], m[1][3], m[2][3], m[3][3]);
        return {normalizePlane(row3 + row0), normalizePlane(row3 - row0),
                normalizePlane(row3 + row1), normalizePlane(row3 - row1),
                normalizePlane(reverseZ ? row2 : row3 + row2),
                normalizePlane(row3 - row2)};
    }

    static bool SphereOutsideFrustum(
        const glm::vec3& center, float radius,
        const std::array<glm::vec4, 6>& planes) {
        for (const glm::vec4& plane : planes) {
            if (glm::dot(glm::vec3(plane), center) + plane.w < -radius)
                return true;
        }
        return false;
    }

    // World bounding sphere of a mesh under a model matrix: local
    // AABB center transformed, radius = half-diagonal scaled by the
    // largest basis-column length (conservative for any rotation).
    static void MeshWorldSphere(const glm::mat4& model, const Vec3& bmin,
                                const Vec3& bmax, glm::vec3& outCenter,
                                float& outRadius) {
        const glm::vec3 centerL((bmin.x + bmax.x) * 0.5f,
                                (bmin.y + bmax.y) * 0.5f,
                                (bmin.z + bmax.z) * 0.5f);
        outCenter = glm::vec3(model * glm::vec4(centerL, 1.0f));
        const float maxScale =
            std::max(glm::length(glm::vec3(model[0])),
                     std::max(glm::length(glm::vec3(model[1])),
                              glm::length(glm::vec3(model[2]))));
        outRadius =
            0.5f * glm::length(glm::vec3(bmax.x - bmin.x, bmax.y - bmin.y,
                                         bmax.z - bmin.z)) *
            maxScale;
    }

    // Hi-Z 查询输入：世界球 → 最近前向深度 + 投影 NDC 矩形。
    // 六个轴向端点投影取包围盒（球的保守屏幕包围）；任一点在相机
    // 后方（clip.w<=0）或最近点跨过相机平面时返回 false（视为可见，
    // 绝不误剔）。NDC 矩形不钳位（消费者换算像素时自行钳）。
    static bool ComputeHiZOcclusionInput(
        const glm::vec3& centerW, float radius, const glm::mat4& view,
        const glm::mat4& proj, MeshRenderer::HiZOcclusionInput* out) {
        const glm::vec3 centerV = glm::vec3(view * glm::vec4(centerW, 1.0f));
        const float nearestForward = -centerV.z - radius;
        if (nearestForward <= 0.0f) return false;

        float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
        const glm::vec3 axes[3] = {glm::vec3(radius, 0.0f, 0.0f),
                                   glm::vec3(0.0f, radius, 0.0f),
                                   glm::vec3(0.0f, 0.0f, radius)};
        for (int a = 0; a < 3; ++a) {
            for (int s = -1; s <= 1; s += 2) {
                const glm::vec3 p = centerV + axes[a] * static_cast<float>(s);
                const glm::vec4 clip = proj * glm::vec4(p, 1.0f);
                if (clip.w <= 0.0f) return false;
                const float ndcX = clip.x / clip.w;
                const float ndcY = clip.y / clip.w;
                if (a == 0 && s == -1) {
                    minX = maxX = ndcX;
                    minY = maxY = ndcY;
                } else {
                    minX = std::min(minX, ndcX);
                    maxX = std::max(maxX, ndcX);
                    minY = std::min(minY, ndcY);
                    maxY = std::max(maxY, ndcY);
                }
            }
        }
        out->nearestForwardDepth = nearestForward;
        out->ndcMinX = minX;
        out->ndcMinY = minY;
        out->ndcMaxX = maxX;
        out->ndcMaxY = maxY;
        return true;
    }

    // ════════════════════════════════════════════════
    // 阴影渲染 — 从光源视角渲染深度图
    // ════════════════════════════════════════════════

    void MeshRenderer::RenderShadowPass(const std::vector<GameObject*>& objects) {
        m_LastInstancedBatches = 0;
        m_LastInstancedInstances = 0;
        if (!m_ShadowMapper || !m_ShadowMapper->IsValid() || !m_DepthShader) {
            return;
        }

        // 从新接口获取 CSM 矩阵数据
        const auto& csmData = m_ShadowMapper->GetCSMData();
        uint32_t cascadeCount =
            csmData.cascadeCount != 0 ? csmData.cascadeCount : 1;
        cascadeCount = std::min<uint32_t>(cascadeCount, 4);
        const uint32_t texCascades = m_ShadowMapper->GetCascadeCount();
        if (texCascades != 0 && texCascades < cascadeCount)
            cascadeCount = texCascades;
        m_DepthShader->Bind();
        m_DepthShader->SetInt("u_Instanced", 0);

        for (uint32_t ci = 0; ci < cascadeCount; ++ci) {
            // Bind + clear the cascade layer. Mappers that cannot bind
            // layers keep the caller-bound FBO for layer 0 (legacy
            // contract) and stop the cascade loop above it.
            if (!m_ShadowMapper->BindCascadeLayer(ci) && ci > 0)
                break;
            glm::mat4 lightVP;
            std::memcpy(&lightVP, csmData.cascades[ci].lightViewProj.data,
                        sizeof(float) * 16);

            // Cascade frustum planes from the light VP (standard GL
            // clip convention: the CSM ortho fit targets [-1,1]).
            const std::array<glm::vec4, 6> frustumPlanes =
                ExtractFrustumPlanes(lightVP, false);
            m_DepthShader->SetMat4("u_InstancedViewProj",
                                   glm::value_ptr(lightVP));
            m_DepthShader->SetInt("u_Instanced", 0);

            for (size_t objIndex = 0; objIndex < objects.size(); ++objIndex) {
                auto* obj = objects[objIndex];
                if (!obj || !obj->IsActive()) continue;
                auto* mc = obj->GetComponent<MeshComponent>();
                if (!mc || !mc->m_Visible || !mc->HasMesh()) continue;
                const auto gpu = ResolveObjectGpuMesh(obj, mc);
                if (!gpu) continue;
                const Mat4& world = obj->GetTransform().GetWorldMatrix();
                glm::mat4 model;
                std::memcpy(&model, world.data, sizeof(float) * 16);
                const bool hasSkin =
                    obj->GetComponent<SkinningComponent>() != nullptr;
                // Per-cascade caster culling for rigid static meshes:
                // objects with a SkinningComponent can deform outside
                // their bind-pose bounds and always cast into every layer.
                if (!hasSkin) {
                    glm::vec3 centerW;
                    float radius;
                    MeshWorldSphere(model, gpu->LocalBoundsMin(),
                                    gpu->LocalBoundsMax(), centerW, radius);
                    if (SphereOutsideFrustum(centerW, radius, frustumPlanes))
                        continue;
                }

                // Batch consecutive compatible static casters into one
                // instanced depth draw (9.329).
                if (m_InstancingEnabled && m_Context.SupportsInstancedDrawing() &&
                    !hasSkin) {
                    std::vector<Mat4> batchMatrices;
                    batchMatrices.push_back(world);
                    size_t scan = objIndex + 1;
                    while (scan < objects.size()) {
                        GameObject* other = objects[scan];
                        if (!other || !other->IsActive()) break;
                        auto* omc = other->GetComponent<MeshComponent>();
                        if (!omc || !omc->m_Visible || !omc->HasMesh()) break;
                        if (other->GetComponent<SkinningComponent>()) break;
                        if (omc->GetMesh().get() != mc->GetMesh().get()) break;
                        if (omc->GetAssetIdentity() != mc->GetAssetIdentity())
                            break;
                        if (omc->GetMaterialOverride().get() !=
                            mc->GetMaterialOverride().get()) break;
                        if (!SameInstanceMaterial(*mc, *omc)) break;
                        const auto ogpu = ResolveObjectGpuMesh(other, omc);
                        if (!ogpu || ogpu.get() != gpu.get()) break;
                        const Mat4& otherWorld =
                            other->GetTransform().GetWorldMatrix();
                        glm::mat4 otherModel;
                        std::memcpy(&otherModel, otherWorld.data,
                                    sizeof(float) * 16);
                        glm::vec3 otherCenter;
                        float otherRadius;
                        MeshWorldSphere(otherModel, ogpu->LocalBoundsMin(),
                                        ogpu->LocalBoundsMax(), otherCenter,
                                        otherRadius);
                        if (!SphereOutsideFrustum(otherCenter, otherRadius,
                                                  frustumPlanes)) {
                            batchMatrices.push_back(otherWorld);
                        }
                        ++scan;
                    }
                    objIndex = scan - 1;
                    if (batchMatrices.size() >= 2) {
                        const uint32_t instances =
                            static_cast<uint32_t>(batchMatrices.size());
                        m_DepthShader->SetInt("u_Instanced", 1);
                        m_Context.SetInstanceTransforms(batchMatrices.data(),
                                                        instances);
                        m_Context.DrawIndexedInstanced(gpu->GetVertexArray(),
                                                       instances);
                        m_DepthShader->SetInt("u_Instanced", 0);
                        ++m_LastInstancedBatches;
                        m_LastInstancedInstances += instances;
                        continue;
                    }
                }

                glm::mat4 mvp = lightVP * model;
                m_DepthShader->SetMat4("u_MVP", glm::value_ptr(mvp));
                // Skinned casters write their current pose into the shadow
                // map (same 128-bone shader budget as the main pass); objects
                // without a usable binding keep the static depth draw.
                bool drewSkinned = false;
                if (auto skinnedVao = BeginSkinnedDraw(
                        obj->GetComponent<SkinningComponent>(), *m_DepthShader)) {
                    m_Context.DrawIndexed(skinnedVao);
                    EndSkinnedDraw(*m_DepthShader);
                    drewSkinned = true;
                }
                if (!drewSkinned) {
                    if (auto morphVao = BeginStaticMorphDraw(
                            mc, obj->GetComponent<SkinningComponent>(),
                            *m_DepthShader)) {
                        m_Context.DrawIndexed(morphVao);
                        EndSkinnedDraw(*m_DepthShader);
                    } else {
                        gpu->GetVertexArray()->Bind();
                        m_Context.DrawIndexed(gpu->GetVertexArray());
                    }
                }
            }
        }

        m_Shader->Bind(); // 绑定主 shader 以便继续主渲染
    }

    // ════════════════════════════════════════════════
    // 深度预渲染 + 主渲染（两遍法减少 overdraw）
    // ════════════════════════════════════════════════

    void MeshRenderer::RenderWithDepthPrePass(const std::vector<GameObject*>& objects)
    {
        m_LastInstancedBatches = 0;
        m_LastInstancedInstances = 0;
        if (!m_DepthPrePassEnabled || !m_DepthShader || !m_Camera) {
            Render(objects);
            return;
        }

        const Mat4& projMatrix = GetProjectionMatrix();
        const Mat4& viewMatrix = GetViewMatrix();
        glm::mat4 viewGlm = glm::make_mat4(viewMatrix.Data());
        glm::mat4 projGlm = glm::make_mat4(projMatrix.Data());

        // Camera frustum planes for rigid-object culling (identical
        // predicate in both passes keeps the EQUAL depth contract).
        const std::array<glm::vec4, 6> cameraPlanes =
            ExtractFrustumPlanes(projGlm * viewGlm, true);

        // ── 确保所有网格的 GPU 资源已创建 ──
        for (auto* obj : objects) {
            if (!obj || !obj->IsActive()) continue;
            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh()) continue;
                        (void)ResolveObjectGpuMesh(obj, meshComp);
        }

        // ── Pass 1: depth only (static meshes batched, 9.329) ──
        m_Context.SetDepthMask(true);
        m_Context.SetColorMask(false, false, false, false);

        m_DepthShader->Bind();
        m_DepthShader->SetInt("u_SkinningEnabled", 0);
        m_DepthShader->SetInt("u_Instanced", 0);
        {
            glm::mat4 camVP = projGlm * viewGlm;
            m_DepthShader->SetMat4("u_InstancedViewProj",
                                   glm::value_ptr(camVP));
        }

        for (size_t objIndex = 0; objIndex < objects.size(); ++objIndex) {
            auto* obj = objects[objIndex];
            if (!obj || !obj->IsActive()) continue;
            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;
            const auto gpu = ResolveObjectGpuMesh(obj, meshComp);
            if (!gpu) continue;
            const Mat4& world = obj->GetTransform().GetWorldMatrix();
            glm::mat4 modelGlm;
            std::memcpy(&modelGlm, world.data, sizeof(float) * 16);
            const bool hasSkin =
                obj->GetComponent<SkinningComponent>() != nullptr;
            if (!hasSkin) {
                glm::vec3 centerW;
                float radius;
                MeshWorldSphere(modelGlm, gpu->LocalBoundsMin(),
                                gpu->LocalBoundsMax(), centerW, radius);
                if (SphereOutsideFrustum(centerW, radius, cameraPlanes))
                    continue;
            }

            if (m_InstancingEnabled && m_Context.SupportsInstancedDrawing() &&
                !hasSkin) {
                std::vector<Mat4> batchMatrices;
                batchMatrices.push_back(world);
                size_t scan = objIndex + 1;
                while (scan < objects.size()) {
                    GameObject* other = objects[scan];
                    if (!other || !other->IsActive()) break;
                    auto* omc = other->GetComponent<MeshComponent>();
                    if (!omc || !omc->m_Visible || !omc->HasMesh()) break;
                    if (other->GetComponent<SkinningComponent>()) break;
                    if (omc->GetMesh().get() != meshComp->GetMesh().get()) break;
                    if (omc->GetAssetIdentity() != meshComp->GetAssetIdentity())
                        break;
                    if (omc->GetMaterialOverride().get() !=
                        meshComp->GetMaterialOverride().get()) break;
                    if (!SameInstanceMaterial(*meshComp, *omc)) break;
                    const auto ogpu = ResolveObjectGpuMesh(other, omc);
                    if (!ogpu || ogpu.get() != gpu.get()) break;
                    const Mat4& otherWorld =
                        other->GetTransform().GetWorldMatrix();
                    glm::mat4 otherModel;
                    std::memcpy(&otherModel, otherWorld.data,
                                sizeof(float) * 16);
                    glm::vec3 otherCenter;
                    float otherRadius;
                    MeshWorldSphere(otherModel, ogpu->LocalBoundsMin(),
                                    ogpu->LocalBoundsMax(), otherCenter,
                                    otherRadius);
                    if (!SphereOutsideFrustum(otherCenter, otherRadius,
                                              cameraPlanes)) {
                        batchMatrices.push_back(otherWorld);
                    }
                    ++scan;
                }
                objIndex = scan - 1;
                if (batchMatrices.size() >= 2) {
                    const uint32_t instances =
                        static_cast<uint32_t>(batchMatrices.size());
                    m_DepthShader->SetInt("u_Instanced", 1);
                    m_Context.SetInstanceTransforms(batchMatrices.data(),
                                                    instances);
                    m_Context.DrawIndexedInstanced(gpu->GetVertexArray(),
                                                   instances);
                    m_DepthShader->SetInt("u_Instanced", 0);
                    ++m_LastInstancedBatches;
                    m_LastInstancedInstances += instances;
                    continue;
                }
            }

            glm::mat4 mvp = projGlm * viewGlm * modelGlm;
            m_DepthShader->SetMat4("u_MVP", glm::value_ptr(mvp));
            // Pass 1 skins exactly when pass 2 below will — deformed
            // depth with static color (or vice versa) would fail EQUAL.
            bool drewSkinned = false;
            if (auto skinnedVao = BeginSkinnedDraw(
                    obj->GetComponent<SkinningComponent>(), *m_DepthShader)) {
                m_Context.DrawIndexed(skinnedVao);
                EndSkinnedDraw(*m_DepthShader);
                drewSkinned = true;
            }
            if (!drewSkinned) {
                if (auto morphVao = BeginStaticMorphDraw(
                        meshComp, obj->GetComponent<SkinningComponent>(),
                        *m_DepthShader)) {
                    m_Context.DrawIndexed(morphVao);
                    EndSkinnedDraw(*m_DepthShader);
                } else {
                    gpu->GetVertexArray()->Bind();
                    m_Context.DrawIndexed(gpu->GetVertexArray());
                }
            }
        }

        m_Context.SetColorMask(true, true, true, true);
        m_Context.SetDepthFunc(0x0202);  // GL_EQUAL
        m_Context.SetDepthMask(false);

        m_Shader->Bind();
        m_Shader->SetMat4("u_View",       viewMatrix.Data());
        m_Shader->SetMat4("u_Projection", projMatrix.Data());

        Vec3 viewPos = GetViewPosition();
        m_Shader->SetInt("u_LightCount", (int)m_Lights.size());
        for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
            auto& L = m_Lights[li];
            std::string si = std::to_string(li);
            m_Shader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
            m_Shader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
            m_Shader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
        }
        m_Shader->SetVec3("u_ViewPos",        &viewPos.x);
        m_Shader->SetVec3("u_AmbientColor",   &m_AmbientColor.x);
        PinSamplerUnits(*m_Shader);
        ApplyShadowUniforms(*m_Shader);
        m_Shader->SetFloat("u_Exposure", m_Exposure);

        for (auto* obj : objects) {
            if (!obj || !obj->IsActive()) continue;
            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh()) continue;

                        const auto gpu = ResolveObjectGpuMesh(obj, meshComp);
            if (!gpu) continue;
            glm::mat4 modelGlm = glm::make_mat4(obj->GetTransform().GetWorldMatrix().Data());
            if (!obj->GetComponent<SkinningComponent>()) {
                glm::vec3 centerW;
                float radius;
                MeshWorldSphere(modelGlm, gpu->LocalBoundsMin(),
                                gpu->LocalBoundsMax(), centerW, radius);
                if (SphereOutsideFrustum(centerW, radius, cameraPlanes))
                    continue;
            }
            glm::mat4 mvp = projGlm * viewGlm * modelGlm;
            glm::mat3 normalMat3 = glm::transpose(glm::inverse(glm::mat3(modelGlm)));
            glm::mat4 normalMat4(normalMat3);

            m_Shader->SetMat4("u_Model", obj->GetTransform().GetWorldMatrix().Data());
            m_Shader->SetMat4("u_MVP", glm::value_ptr(mvp));
            m_Shader->SetMat4("u_NormalMatrix", glm::value_ptr(normalMat4));
            m_Shader->SetVec4("u_ObjectColor", &meshComp->m_Color.x);
            m_Shader->SetInt("u_HasTexture", 0);
            m_Shader->SetFloat("u_Roughness", meshComp->m_Roughness);
            m_Shader->SetFloat("u_Metallic", meshComp->m_Metallic);
            {
                static const float kZeroEmissive[3] = {0.0f, 0.0f, 0.0f};
                m_Shader->SetVec3("u_Emissive", kZeroEmissive);
                m_Shader->SetInt("u_UnlitMaterial", 0);
                {
                    static const float kSpecWhite[3] = {1.0f, 1.0f, 1.0f};
                    static const float kZero2[2] = {0.0f, 0.0f};
                    static const float kOne2[2] = {1.0f, 1.0f};
                    m_Shader->SetVec3("u_SpecularColor", kSpecWhite);
                    m_Shader->SetFloat("u_DielectricF0", 0.04f);
                    {
                        static const float kSheenZero[3] = {0.0f, 0.0f, 0.0f};
                        m_Shader->SetVec3("u_SheenColor", kSheenZero);
                    }
                    m_Shader->SetFloat("u_SheenRoughness", 0.0f);
                    m_Shader->SetFloat("u_AnisotropyStrength", 0.0f);
                    {
                        static const float kAnisoRot[2] = {1.0f, 0.0f};
                        m_Shader->SetVec2("u_AnisotropyRotation", kAnisoRot);
                    }
                    m_Shader->SetInt("u_HasAnisotropyMap", 0);
                    m_Shader->SetInt("u_AnisotropyUvSet", 0);
                    m_Shader->SetVec2("u_AnisoUvOffset", kZero2);
                    m_Shader->SetVec2("u_AnisoUvScale", kOne2);
                    m_Shader->SetFloat("u_AnisoUvRotation", 0.0f);
                    m_Shader->SetVec2("u_AnisoUvCenter", kZero2);
                    m_Shader->SetFloat("u_IridescenceFactor", 0.0f);
                    m_Shader->SetFloat("u_IridescenceIor", 1.3f);
                    m_Shader->SetFloat("u_IridescenceThicknessMin", 100.0f);
                    m_Shader->SetFloat("u_IridescenceThicknessMax", 400.0f);
                    m_Shader->SetInt("u_HasIridescenceMap", 0);
                    m_Shader->SetInt("u_HasIridescenceThicknessMap", 0);
                    m_Shader->SetInt("u_IridescenceUvSet", 0);
                    m_Shader->SetInt("u_IridescenceThickUvSet", 0);
                    m_Shader->SetVec2("u_IridescenceUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceUvCenter", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceThickUvCenter", kZero2);
                    m_Shader->SetFloat("u_TransmissionFactor", 0.0f);
                    m_Shader->SetFloat("u_ThicknessFactor", 0.0f);
                    {
                        static const float kAttenWhite[3] = {1.0f, 1.0f, 1.0f};
                        m_Shader->SetVec3("u_AttenuationColor", kAttenWhite);
                    }
                    m_Shader->SetFloat("u_AttenuationDistance", 1e4f);
                    m_Shader->SetFloat("u_Ior", 1.5f);
                    m_Shader->SetInt("u_HasTransmissionFrame", 0);
                    m_Shader->SetInt("u_HasTransmissionMap", 0);
                    m_Shader->SetInt("u_HasThicknessMap", 0);
                    m_Shader->SetInt("u_TransmissionUvSet", 0);
                    m_Shader->SetInt("u_ThicknessUvSet", 0);
                    m_Shader->SetVec2("u_TransUvOffset", kZero2);
                    m_Shader->SetVec2("u_TransUvScale", kOne2);
                    m_Shader->SetFloat("u_TransUvRotation", 0.0f);
                    m_Shader->SetVec2("u_TransUvCenter", kZero2);
                    m_Shader->SetVec2("u_ThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_ThickUvScale", kOne2);
                    m_Shader->SetFloat("u_ThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ThickUvCenter", kZero2);

                    m_Shader->SetInt("u_HasSheenColorMap", 0);
                    m_Shader->SetInt("u_HasSheenRoughnessMap", 0);
                    m_Shader->SetInt("u_SheenColorUvSet", 0);
                    m_Shader->SetInt("u_SheenRoughnessUvSet", 0);
                    m_Shader->SetVec2("u_SheenColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenColorUvCenter", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenRoughUvCenter", kZero2);
                    m_Shader->SetInt("u_DoubleSided", 1);
                    m_Shader->SetFloat("u_ClearcoatFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatRoughnessFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatNormalScale", 1.0f);
                    m_Shader->SetInt("u_HasClearcoatMap", 0);
                    m_Shader->SetInt("u_HasClearcoatRoughnessMap", 0);
                    m_Shader->SetInt("u_HasClearcoatNormalMap", 0);
                    m_Shader->SetInt("u_ClearcoatUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatRoughnessUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatNormalUvSet", 0);
                    m_Shader->SetVec2("u_ClearcoatUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatRoughUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatNormalUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatNormalUvCenter", kZero2);
                    m_Shader->SetInt("u_HasSpecularMap", 0);
                    m_Shader->SetInt("u_HasSpecularColorMap", 0);
                    m_Shader->SetInt("u_SpecularUvSet", 0);
                    m_Shader->SetInt("u_SpecularColorUvSet", 0);
                    m_Shader->SetVec2("u_SpecUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecUvCenter", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecColorUvCenter", kZero2);
                }
                m_Shader->SetInt("u_HasMetallicRoughnessMap", 0);
                m_Shader->SetInt("u_HasOcclusionMap", 0);
                m_Shader->SetInt("u_HasEmissiveMap", 0);
            }

            // Per-entity Material override wins over the mesh-derived slots in
            // the depth-prepass color pass exactly as it does in Render().
            // UV transform defaults (identity); binding may override.
            {
                static const float kUvZero[2] = {0.0f, 0.0f};
                static const float kUvOne[2] = {1.0f, 1.0f};
                m_Shader->SetVec2("u_UvOffset", kUvZero);
                m_Shader->SetVec2("u_UvScale", kUvOne);
                m_Shader->SetFloat("u_UvRotation", 0.0f);
                m_Shader->SetVec2("u_UvCenter", kUvZero);
                m_Shader->SetVec2("u_NormalUvOffset", kUvZero);
                m_Shader->SetVec2("u_NormalUvScale", kUvOne);
                m_Shader->SetFloat("u_NormalUvRotation", 0.0f);
                m_Shader->SetVec2("u_NormalUvCenter", kUvZero);
                m_Shader->SetVec2("u_MrUvOffset", kUvZero);
                m_Shader->SetVec2("u_MrUvScale", kUvOne);
                m_Shader->SetFloat("u_MrUvRotation", 0.0f);
                m_Shader->SetVec2("u_MrUvCenter", kUvZero);
                m_Shader->SetVec2("u_OccUvOffset", kUvZero);
                m_Shader->SetVec2("u_OccUvScale", kUvOne);
                m_Shader->SetFloat("u_OccUvRotation", 0.0f);
                m_Shader->SetVec2("u_OccUvCenter", kUvZero);
                m_Shader->SetVec2("u_EmissiveUvOffset", kUvZero);
                m_Shader->SetVec2("u_EmissiveUvScale", kUvOne);
                m_Shader->SetFloat("u_EmissiveUvRotation", 0.0f);
                m_Shader->SetVec2("u_EmissiveUvCenter", kUvZero);
                m_Shader->SetInt("u_BaseUvSet", 0);
                m_Shader->SetInt("u_NormalUvSet", 0);
                m_Shader->SetInt("u_MetallicRoughnessUvSet", 0);
                m_Shader->SetInt("u_OcclusionUvSet", 0);
                m_Shader->SetInt("u_EmissiveUvSet", 0);
                m_Shader->SetInt("u_HasMetallicRoughnessMap", 0);
                m_Shader->SetInt("u_HasOcclusionMap", 0);
                m_Shader->SetInt("u_HasEmissiveMap", 0);
                static const float kUvZero3[3] = {0.0f, 0.0f, 0.0f};
                m_Shader->SetVec3("u_Emissive", kUvZero3);
                m_Shader->SetInt("u_UnlitMaterial", 0);
                {
                    static const float kSpecWhite[3] = {1.0f, 1.0f, 1.0f};
                    static const float kZero2[2] = {0.0f, 0.0f};
                    static const float kOne2[2] = {1.0f, 1.0f};
                    m_Shader->SetVec3("u_SpecularColor", kSpecWhite);
                    m_Shader->SetFloat("u_DielectricF0", 0.04f);
                    {
                        static const float kSheenZero[3] = {0.0f, 0.0f, 0.0f};
                        m_Shader->SetVec3("u_SheenColor", kSheenZero);
                    }
                    m_Shader->SetFloat("u_SheenRoughness", 0.0f);
                    m_Shader->SetFloat("u_AnisotropyStrength", 0.0f);
                    {
                        static const float kAnisoRot[2] = {1.0f, 0.0f};
                        m_Shader->SetVec2("u_AnisotropyRotation", kAnisoRot);
                    }
                    m_Shader->SetInt("u_HasAnisotropyMap", 0);
                    m_Shader->SetInt("u_AnisotropyUvSet", 0);
                    m_Shader->SetVec2("u_AnisoUvOffset", kZero2);
                    m_Shader->SetVec2("u_AnisoUvScale", kOne2);
                    m_Shader->SetFloat("u_AnisoUvRotation", 0.0f);
                    m_Shader->SetVec2("u_AnisoUvCenter", kZero2);
                    m_Shader->SetFloat("u_IridescenceFactor", 0.0f);
                    m_Shader->SetFloat("u_IridescenceIor", 1.3f);
                    m_Shader->SetFloat("u_IridescenceThicknessMin", 100.0f);
                    m_Shader->SetFloat("u_IridescenceThicknessMax", 400.0f);
                    m_Shader->SetInt("u_HasIridescenceMap", 0);
                    m_Shader->SetInt("u_HasIridescenceThicknessMap", 0);
                    m_Shader->SetInt("u_IridescenceUvSet", 0);
                    m_Shader->SetInt("u_IridescenceThickUvSet", 0);
                    m_Shader->SetVec2("u_IridescenceUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceUvCenter", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceThickUvCenter", kZero2);
                    m_Shader->SetFloat("u_TransmissionFactor", 0.0f);
                    m_Shader->SetFloat("u_ThicknessFactor", 0.0f);
                    {
                        static const float kAttenWhite[3] = {1.0f, 1.0f, 1.0f};
                        m_Shader->SetVec3("u_AttenuationColor", kAttenWhite);
                    }
                    m_Shader->SetFloat("u_AttenuationDistance", 1e4f);
                    m_Shader->SetFloat("u_Ior", 1.5f);
                    m_Shader->SetInt("u_HasTransmissionFrame", 0);
                    m_Shader->SetInt("u_HasTransmissionMap", 0);
                    m_Shader->SetInt("u_HasThicknessMap", 0);
                    m_Shader->SetInt("u_TransmissionUvSet", 0);
                    m_Shader->SetInt("u_ThicknessUvSet", 0);
                    m_Shader->SetVec2("u_TransUvOffset", kZero2);
                    m_Shader->SetVec2("u_TransUvScale", kOne2);
                    m_Shader->SetFloat("u_TransUvRotation", 0.0f);
                    m_Shader->SetVec2("u_TransUvCenter", kZero2);
                    m_Shader->SetVec2("u_ThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_ThickUvScale", kOne2);
                    m_Shader->SetFloat("u_ThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ThickUvCenter", kZero2);

                    m_Shader->SetInt("u_HasSheenColorMap", 0);
                    m_Shader->SetInt("u_HasSheenRoughnessMap", 0);
                    m_Shader->SetInt("u_SheenColorUvSet", 0);
                    m_Shader->SetInt("u_SheenRoughnessUvSet", 0);
                    m_Shader->SetVec2("u_SheenColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenColorUvCenter", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenRoughUvCenter", kZero2);
                    m_Shader->SetInt("u_DoubleSided", 1);
                    m_Shader->SetFloat("u_ClearcoatFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatRoughnessFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatNormalScale", 1.0f);
                    m_Shader->SetInt("u_HasClearcoatMap", 0);
                    m_Shader->SetInt("u_HasClearcoatRoughnessMap", 0);
                    m_Shader->SetInt("u_HasClearcoatNormalMap", 0);
                    m_Shader->SetInt("u_ClearcoatUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatRoughnessUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatNormalUvSet", 0);
                    m_Shader->SetVec2("u_ClearcoatUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatRoughUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatNormalUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatNormalUvCenter", kZero2);
                    m_Shader->SetInt("u_HasSpecularMap", 0);
                    m_Shader->SetInt("u_HasSpecularColorMap", 0);
                    m_Shader->SetInt("u_SpecularUvSet", 0);
                    m_Shader->SetInt("u_SpecularColorUvSet", 0);
                    m_Shader->SetVec2("u_SpecUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecUvCenter", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecColorUvCenter", kZero2);
                }
            }
            const auto& materialOverride = meshComp->GetMaterialOverride();
            ApplyLightProbe(*m_Shader,
                            Vec3(modelGlm[3].x, modelGlm[3].y, modelGlm[3].z));
            // Skinned branch mirrors Render(): same material uniforms,
            // deformed vertices. Pass 1 wrote the same deformation, so
            // the EQUAL depth test keeps exactly the deformed surface.
            bool drewSkinned = false;
            if (auto skinnedVao = BeginSkinnedDraw(
                    obj->GetComponent<SkinningComponent>(), *m_Shader)) {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                else
                    ApplyMeshMaterialBinding(*gpu, *m_Shader);
                m_Context.DrawIndexed(skinnedVao);
                EndSkinnedDraw(*m_Shader);
                drewSkinned = true;
            }
            if (drewSkinned) {
                continue;
            }
            if (auto morphVao = BeginStaticMorphDraw(
                    meshComp, obj->GetComponent<SkinningComponent>(),
                    *m_Shader)) {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                else
                    ApplyMeshMaterialBinding(*gpu, *m_Shader);
                m_Context.DrawIndexed(morphVao);
                EndSkinnedDraw(*m_Shader);
                continue;
            }
            if (gpu->Spans().empty()) {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                else
                    ApplyMeshMaterialBinding(*gpu, *m_Shader);
                gpu->GetVertexArray()->Bind();
                m_Context.DrawIndexed(gpu->GetVertexArray());
            } else {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                for (const MeshGpuSpan& span : gpu->Spans()) {
                    if (!materialOverride)
                        ApplyMeshMaterialBinding(*gpu, *m_Shader,
                                                 span.materialIndex);
                    m_Context.DrawIndexedRange(gpu->GetVertexArray(),
                                               span.firstIndex,
                                               span.indexCount);
                }
            }
        }

        // ── 恢复默认深度状态 ──
        m_Context.SetDepthFunc(0x0201);  // GL_LESS
        m_Context.SetDepthMask(true);
    }

    // ════════════════════════════════════════════════
    // 场景图渲染 — 平截头体剔除 + 自动切换
    // ════════════════════════════════════════════════

    void MeshRenderer::RenderWithSceneGraph(const std::vector<GameObject*>& objects,
                                             const Frustum* frustum,
                                             bool forceDepthPrePass)
    {
        m_LastTotalObjects = (uint32)objects.size();

        bool useSG = m_SceneGraph && m_SceneGraph->IsValid() &&
                     objects.size() >= m_SGThreshold;

        if (!useSG) {
            if ((m_DepthPrePassEnabled || forceDepthPrePass) && m_DepthShader) {
                RenderWithDepthPrePass(objects);
            } else {
                Render(objects);
            }
            m_LastVisibleObjects = m_LastTotalObjects;
            return;
        }

        // 更新平截头体
        if (frustum) {
            const_cast<ISceneGraph*>(m_SceneGraph)->SetFrustum(*frustum);
        }

        // 获取可见物体
        thread_local std::vector<GameObject*> visibleObjects;
        visibleObjects.clear();
        m_SceneGraph->GetVisibleObjects(visibleObjects);
        m_LastVisibleObjects = (uint32)visibleObjects.size();

        bool useDepth = m_DepthPrePassEnabled || forceDepthPrePass;
        if (useDepth && m_DepthShader) {
            RenderWithDepthPrePass(visibleObjects);
        } else {
            Render(visibleObjects);
        }
    }

    // ════════════════════════════════════════════════
    // PVS 加速渲染 — 先剔除不可见物体，再调用 Render()
    // ════════════════════════════════════════════════

    void MeshRenderer::RenderWithPVS(const std::vector<GameObject*>& objects,
                                      const Vec3& cameraPos)
    {
        if (!m_PVS || !m_PVS->IsValid()) {
            // 没有 PVS，退化为普通渲染
            Render(objects);
            return;
        }

        // 使用 PVS 获取可见物体
        thread_local std::vector<GameObject*> visibleObjects;
        visibleObjects.clear();
        m_PVS->GetVisibleObjects(cameraPos, visibleObjects);

        // 渲染可见物体
        if (m_DepthPrePassEnabled && m_DepthShader) {
            RenderWithDepthPrePass(visibleObjects);
        } else {
            Render(visibleObjects);
        }
    }

    // ════════════════════════════════════════════════
    // 主渲染入口
    // ════════════════════════════════════════════════

    std::shared_ptr<const AssetImport::MeshMaterialBinding>
    MeshRenderer::ResolveMaterialBindingForObject(GameObject* obj) {
        auto* meshComp = obj ? obj->GetComponent<MeshComponent>() : nullptr;
        if (!meshComp)
            return nullptr;
        if (auto overrideBinding = meshComp->GetMaterialOverride())
            return overrideBinding;
        const auto gpu = ResolveObjectGpuMesh(obj, meshComp);
        if (!gpu)
            return nullptr;
        const auto it = m_MeshMaterialBindings.find(gpu->Key());
        return it != m_MeshMaterialBindings.end() ? it->second : nullptr;
    }

    bool MeshRenderer::IsTransmissiveBinding(
        const AssetImport::MeshMaterialBinding* binding) const {
        return binding && binding->firstMaterialAvailable &&
               !binding->slots.empty() && binding->slots[0].available &&
               (binding->slots[0].material.transmissionFactor > 0.0f ||
                binding->slots[0].material.transmissionTexture.present);
    }

    bool MeshRenderer::NeedsTransmission(
        const std::vector<GameObject*>& objects) {
        for (auto* obj : objects) {
            if (!obj || !obj->IsActive())
                continue;
            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;
            if (IsTransmissiveBinding(
                    ResolveMaterialBindingForObject(obj).get()))
                return true;
        }
        return false;
    }

    bool MeshRenderer::RenderTransmissionPass(
        const std::vector<GameObject*>& objects) {
        auto* glContext = dynamic_cast<OpenGLContext*>(&m_Context);
        if (!glContext)
            return false;
        GladGLContext& gl = glContext->GetGL();
        // Capture the caller's bound framebuffer before Resize (which
        // binds the transmission FBO as a side effect) so the main
        // pass can be restored to it afterwards.
        GLint prevFbo = 0;
        gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
        GLint vp[4] = {0, 0, 0, 0};
        gl.GetIntegerv(GL_VIEWPORT, vp);
        if (vp[2] <= 0 || vp[3] <= 0)
            return false;
        if (!m_TransmissionFbo)
            m_TransmissionFbo = std::make_unique<OpenGLFramebuffer>(gl);
        const uint32_t targetW =
            static_cast<uint32_t>(vp[2] / 2 >= 1 ? vp[2] / 2 : 1);
        const uint32_t targetH =
            static_cast<uint32_t>(vp[3] / 2 >= 1 ? vp[3] / 2 : 1);
        if (!m_TransmissionFbo->Resize(targetW, targetH))
            return false;
        gl.BindTexture(GL_TEXTURE_2D, m_TransmissionFbo->GetColorTextureID());
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                         GL_LINEAR_MIPMAP_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        m_TransmissionFbo->Bind();
        gl.ClearDepth(0.0);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        m_TransmittingPass = true;
        Render(objects);
        m_TransmittingPass = false;
        gl.BindTexture(GL_TEXTURE_2D, m_TransmissionFbo->GetColorTextureID());
        gl.GenerateMipmap(GL_TEXTURE_2D);
        gl.BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
        gl.Viewport(vp[0], vp[1], vp[2], vp[3]);
        m_TransmissionReady = true;
        return true;
    }

    void MeshRenderer::BindTransmissionFrameTexture() {
        auto* glContext = dynamic_cast<OpenGLContext*>(&m_Context);
        if (!glContext || !m_TransmissionFbo)
            return;
        GladGLContext& gl = glContext->GetGL();
        GLint vp[4] = {0, 0, 1, 1};
        gl.GetIntegerv(GL_VIEWPORT, vp);
        gl.ActiveTexture(GL_TEXTURE0 + 23);
        gl.BindTexture(GL_TEXTURE_2D,
                       m_TransmissionFbo->GetColorTextureID());
        m_Shader->SetInt("u_TransmissionFrame", 23);
        const float vpSize[2] = {static_cast<float>(vp[2]),
                                 static_cast<float>(vp[3])};
        m_Shader->SetVec2("u_ViewportSize", vpSize);
    }

    bool MeshRenderer::NeedsTransmissionForExtraction(
        const RHI::SceneExtraction& extraction) {
        for (const auto& pkt : extraction.packets) {
            if (pkt.materialIndex < 0 ||
                pkt.materialIndex >=
                    static_cast<int32_t>(extraction.materials.size()))
                continue;
            if (IsTransmissiveBinding(
                    extraction.materials[static_cast<size_t>(pkt.materialIndex)]
                        .binding.get()))
                return true;
        }
        return false;
    }

    bool MeshRenderer::RenderTransmissionPassForExtraction(
        const RHI::SceneExtraction& extraction) {
        auto* glContext = dynamic_cast<OpenGLContext*>(&m_Context);
        if (!glContext)
            return false;
        GladGLContext& gl = glContext->GetGL();
        GLint prevFbo = 0;
        gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
        GLint vp[4] = {0, 0, 0, 0};
        gl.GetIntegerv(GL_VIEWPORT, vp);
        if (vp[2] <= 0 || vp[3] <= 0)
            return false;
        if (!m_TransmissionFbo)
            m_TransmissionFbo = std::make_unique<OpenGLFramebuffer>(gl);
        const uint32_t targetW =
            static_cast<uint32_t>(vp[2] / 2 >= 1 ? vp[2] / 2 : 1);
        const uint32_t targetH =
            static_cast<uint32_t>(vp[3] / 2 >= 1 ? vp[3] / 2 : 1);
        if (!m_TransmissionFbo->Resize(targetW, targetH))
            return false;
        gl.BindTexture(GL_TEXTURE_2D, m_TransmissionFbo->GetColorTextureID());
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                         GL_LINEAR_MIPMAP_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        m_TransmissionFbo->Bind();
        gl.ClearDepth(0.0);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        m_TransmittingPass = true;
        ExecuteRenderPackets(extraction);
        m_TransmittingPass = false;
        gl.BindTexture(GL_TEXTURE_2D, m_TransmissionFbo->GetColorTextureID());
        gl.GenerateMipmap(GL_TEXTURE_2D);
        gl.BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
        gl.Viewport(vp[0], vp[1], vp[2], vp[3]);
        m_TransmissionReady = true;
        return true;
    }


    void MeshRenderer::Render(const std::vector<GameObject*>& objects) {
        m_HiZCulled = 0;
        m_LastInstancedBatches = 0;
        m_LastInstancedInstances = 0;
        m_LastLODCounts.fill(0u);
        if (!m_Shader || (!m_Camera && !m_UseRawMatrices))
            return;

        m_Shader->Bind();
        m_Shader->SetInt("u_Instanced", 0);
        // UI-EC EC-05 (v1.26): propagate the view mode to the lit shader so
        // Unlit/debug channels are actually produced by the GPU, not by a
        // managed-side tint that would fake the result.
        m_Context.BindViewModeUniform(m_Shader.get());

        // Transmission pre-pass: render opaque scene (excluding
        // transmissive objects) into the transmission target first.
        if (!m_TransmittingPass && NeedsTransmission(objects)) {
            RenderTransmissionPass(objects);
            // The recursive pass unbinds the shared program on exit;
            // re-bind so subsequent uniform writes land on it.
            m_Shader->Bind();
        }
        if (!m_TransmittingPass && m_TransmissionReady && m_TransmissionFbo)
            BindTransmissionFrameTexture();

        // ═══════════════════════════════════════════════════
        // 坐标空间变换链（每个坐标空间的含义）
        //
        //   模型空间 (Model Space / Local Space / Object Space)
        //     ─ 顶点在 Mesh 中定义的原始坐标
        //     ─ 由 u_Model 变换到世界空间
        //     │
        //     ▼
        //   世界空间 (World Space)
        //     ─ 所有物体共享的全局坐标空间
        //     ─ 由 u_View 变换到观察空间
        //     │
        //     ▼
        //   观察空间 (View Space / Camera Space / Eye Space)
        //     ─ 以相机为原点的坐标空间
        //     ─ 由 u_Projection 变换到裁剪空间
        //     │
        //     ▼
        //   裁剪空间 (Clip Space)
        //     ─ 齐次坐标，经过透视除法后变为 NDC (-1 ~ 1)
        // ═══════════════════════════════════════════════════

        // 获取相机的三个矩阵
        const Mat4& projMatrix = GetProjectionMatrix();
        const Mat4& viewMatrix = GetViewMatrix();
        const float* vpPtr     = GetViewProjectionMatrixPtr();

        // Camera frustum planes for rigid-object culling below
        // (reverse-Z clip convention, matching PerspectiveCamera).
        glm::mat4 projCull;
        std::memcpy(&projCull, projMatrix.data, sizeof(float) * 16);
        glm::mat4 viewCull;
        std::memcpy(&viewCull, viewMatrix.data, sizeof(float) * 16);
        const std::array<glm::vec4, 6> cameraPlanes =
            ExtractFrustumPlanes(projCull * viewCull, true);

        // 设置观察空间 uniform
        m_Shader->SetMat4("u_View",       viewMatrix.Data());
        m_Shader->SetMat4("u_Projection", projMatrix.Data());

        // 光源 / 环境光 uniform
        Vec3 viewPos = GetViewPosition();
        m_Shader->SetInt("u_LightCount", (int)m_Lights.size());
        for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
            auto& L = m_Lights[li];
            std::string si = std::to_string(li);
            m_Shader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
            m_Shader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
            m_Shader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
        }
        m_Shader->SetVec3("u_ViewPos",        &viewPos.x);
        m_Shader->SetVec3("u_AmbientColor",   &m_AmbientColor.x);
        PinSamplerUnits(*m_Shader);

        // ── IBL uniform（E2.3）──
        // Units 5/6/7 are disjoint from base color (0), normal (1), height (2)
        // and screen-space AO (4). Missing/broken baked data disables the
        // branch so the single ambient term stays the honest fallback.
        //
        // The units are pinned even when no IBL is bound: an unset
        // samplerCube defaults to unit 0 next to sampler2D uniforms, and Mesa
        // rejects the draw when two sampler types share one unit.
        if (m_IBL != nullptr && m_IBL->IsValid()) {
            m_IBL->irradianceMap->Bind(5);
            m_IBL->prefilteredMap->Bind(6);
            m_IBL->brdfLUT->Bind(7);
            m_Shader->SetFloat("u_IBLIntensity", m_IBLIntensity);
            m_Shader->SetInt("u_HasIBL", 1);
        } else {
            m_Shader->SetInt("u_HasIBL", 0);
        }

        // ── 阴影 uniform ──
        ApplyShadowUniforms(*m_Shader);
        m_Shader->SetFloat("u_Exposure", m_Exposure);

        // ── SSAO uniform ──
        if (m_SSAOEnabled && m_SSAOTex) {
            m_Shader->SetInt("u_SSAOMap", 4);
            m_Shader->SetInt("u_SSAOEnabled", 1);
            m_Shader->SetFloat("u_SSAOStrength", m_SSAOStrength);
        } else {
            m_Shader->SetInt("u_SSAOEnabled", 0);
        }

        // ── 焦散 uniform ──
        if (m_CausticsEnabled) {
            m_Shader->SetInt("u_CausticsEnabled", 1);
            m_Shader->SetFloat("u_CausticStrength", m_CausticStrength);
        } else {
            m_Shader->SetInt("u_CausticsEnabled", 0);
        }

        // ── 遍历所有 GameObject 并渲染带 MeshComponent 的 ──
        for (size_t objIndex = 0; objIndex < objects.size(); ++objIndex) {
            auto* obj = objects[objIndex];
            if (!obj || !obj->IsActive()) continue;

            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;

                        uint32_t lodLevel = 0;
            const auto gpu = ResolveObjectGpuMesh(obj, meshComp, &lodLevel);
            if (!gpu) continue;
            if (m_TransmittingPass &&
                IsTransmissiveBinding(
                    ResolveMaterialBindingForObject(obj).get()))
                continue;

            // ═══════════════════════════════════════════════
            // Model 矩阵:  模型空间 → 世界空间
            //   - 从 TransformComponent 的 GetWorldMatrix() 获取
            //   - 已经包含了父级变换链
            // ═══════════════════════════════════════════════
            const Mat4& worldMatrix   = obj->GetTransform().GetWorldMatrix();

            // MVP 矩阵: 模型空间 → 裁剪空间（快捷组合）
            //   MVP = Projection * View * Model
            glm::mat4 modelGlm;
            std::memcpy(&modelGlm, worldMatrix.data, sizeof(float) * 16);
            glm::mat4 viewGlm;
            std::memcpy(&viewGlm, viewMatrix.data, sizeof(float) * 16);
            glm::mat4 projGlm;
            std::memcpy(&projGlm, projMatrix.data, sizeof(float) * 16);

            // Frustum culling for rigid static meshes: without a
            // SkinningComponent nothing deforms vertices outside the
            // bind bounds; height displacement is absorbed by
            // inflating the sphere (|disp| <= 0.5*strength).
            if (!obj->GetComponent<SkinningComponent>()) {
                glm::vec3 centerW;
                float radius;
                MeshWorldSphere(modelGlm, gpu->LocalBoundsMin(),
                                gpu->LocalBoundsMax(), centerW, radius);
                radius +=
                    0.5f * std::abs(meshComp->m_DisplacementStrength);
                if (SphereOutsideFrustum(centerW, radius, cameraPlanes))
                    continue;
                // Hi-Z 遮挡（可选回调）：输入无效（球跨相机平面/端点
                // 在相机后）时不剔除。回调捕获的是上一帧深度数据，
                // 其保守语义保证最坏结果是漏剔而非误删。
                if (m_HiZTest) {
                    HiZOcclusionInput hizInput;
                    if (ComputeHiZOcclusionInput(centerW, radius, viewGlm,
                                                 projGlm, &hizInput) &&
                        m_HiZTest(hizInput)) {
                        ++m_HiZCulled;
                        continue;
                    }
                }
            }

            glm::mat4 mvp = projGlm * viewGlm * modelGlm;
            float mvpData[16];
            std::memcpy(mvpData, &mvp, sizeof(float) * 16);

            m_Shader->SetMat4("u_Model", worldMatrix.Data());
            m_Shader->SetMat4("u_MVP",   mvpData);

            // ═══════════════════════════════════════════════
            // Normal 矩阵: 用于将法线从模型空间变换到世界空间
            //   公式: transpose(inverse(u_Model))
            //   因为法线是方向向量，不能用 Model 直接变换（会受非均匀缩放影响）
            // ═══════════════════════════════════════════════
            glm::mat3 normalMat3 = glm::transpose(glm::inverse(glm::mat3(modelGlm)));
            glm::mat4 normalMat4(normalMat3);
            m_Shader->SetMat4("u_NormalMatrix", glm::value_ptr(normalMat4));

            // ── 材质属性 ──
            m_Shader->SetVec4("u_ObjectColor", &meshComp->m_Color.x);
            m_Shader->SetInt("u_HasTexture", 0);
            m_Shader->SetFloat("u_Shininess", meshComp->m_Shininess);
            m_Shader->SetFloat("u_SpecularStrength", meshComp->m_SpecularStrength);
            m_Shader->SetFloat("u_Roughness", meshComp->m_Roughness);
            m_Shader->SetFloat("u_Metallic", meshComp->m_Metallic);
            {
                static const float kZeroEmissive[3] = {0.0f, 0.0f, 0.0f};
                m_Shader->SetVec3("u_Emissive", kZeroEmissive);
                m_Shader->SetInt("u_UnlitMaterial", 0);
                {
                    static const float kSpecWhite[3] = {1.0f, 1.0f, 1.0f};
                    static const float kZero2[2] = {0.0f, 0.0f};
                    static const float kOne2[2] = {1.0f, 1.0f};
                    m_Shader->SetVec3("u_SpecularColor", kSpecWhite);
                    m_Shader->SetFloat("u_DielectricF0", 0.04f);
                    {
                        static const float kSheenZero[3] = {0.0f, 0.0f, 0.0f};
                        m_Shader->SetVec3("u_SheenColor", kSheenZero);
                    }
                    m_Shader->SetFloat("u_SheenRoughness", 0.0f);
                    m_Shader->SetFloat("u_AnisotropyStrength", 0.0f);
                    {
                        static const float kAnisoRot[2] = {1.0f, 0.0f};
                        m_Shader->SetVec2("u_AnisotropyRotation", kAnisoRot);
                    }
                    m_Shader->SetInt("u_HasAnisotropyMap", 0);
                    m_Shader->SetInt("u_AnisotropyUvSet", 0);
                    m_Shader->SetVec2("u_AnisoUvOffset", kZero2);
                    m_Shader->SetVec2("u_AnisoUvScale", kOne2);
                    m_Shader->SetFloat("u_AnisoUvRotation", 0.0f);
                    m_Shader->SetVec2("u_AnisoUvCenter", kZero2);
                    m_Shader->SetFloat("u_IridescenceFactor", 0.0f);
                    m_Shader->SetFloat("u_IridescenceIor", 1.3f);
                    m_Shader->SetFloat("u_IridescenceThicknessMin", 100.0f);
                    m_Shader->SetFloat("u_IridescenceThicknessMax", 400.0f);
                    m_Shader->SetInt("u_HasIridescenceMap", 0);
                    m_Shader->SetInt("u_HasIridescenceThicknessMap", 0);
                    m_Shader->SetInt("u_IridescenceUvSet", 0);
                    m_Shader->SetInt("u_IridescenceThickUvSet", 0);
                    m_Shader->SetVec2("u_IridescenceUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceUvCenter", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceThickUvCenter", kZero2);
                    m_Shader->SetFloat("u_TransmissionFactor", 0.0f);
                    m_Shader->SetFloat("u_ThicknessFactor", 0.0f);
                    {
                        static const float kAttenWhite[3] = {1.0f, 1.0f, 1.0f};
                        m_Shader->SetVec3("u_AttenuationColor", kAttenWhite);
                    }
                    m_Shader->SetFloat("u_AttenuationDistance", 1e4f);
                    m_Shader->SetFloat("u_Ior", 1.5f);
                    m_Shader->SetInt("u_HasTransmissionFrame", 0);
                    m_Shader->SetInt("u_HasTransmissionMap", 0);
                    m_Shader->SetInt("u_HasThicknessMap", 0);
                    m_Shader->SetInt("u_TransmissionUvSet", 0);
                    m_Shader->SetInt("u_ThicknessUvSet", 0);
                    m_Shader->SetVec2("u_TransUvOffset", kZero2);
                    m_Shader->SetVec2("u_TransUvScale", kOne2);
                    m_Shader->SetFloat("u_TransUvRotation", 0.0f);
                    m_Shader->SetVec2("u_TransUvCenter", kZero2);
                    m_Shader->SetVec2("u_ThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_ThickUvScale", kOne2);
                    m_Shader->SetFloat("u_ThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ThickUvCenter", kZero2);

                    m_Shader->SetInt("u_HasSheenColorMap", 0);
                    m_Shader->SetInt("u_HasSheenRoughnessMap", 0);
                    m_Shader->SetInt("u_SheenColorUvSet", 0);
                    m_Shader->SetInt("u_SheenRoughnessUvSet", 0);
                    m_Shader->SetVec2("u_SheenColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenColorUvCenter", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenRoughUvCenter", kZero2);
                    m_Shader->SetInt("u_DoubleSided", 1);
                    m_Shader->SetFloat("u_ClearcoatFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatRoughnessFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatNormalScale", 1.0f);
                    m_Shader->SetInt("u_HasClearcoatMap", 0);
                    m_Shader->SetInt("u_HasClearcoatRoughnessMap", 0);
                    m_Shader->SetInt("u_HasClearcoatNormalMap", 0);
                    m_Shader->SetInt("u_ClearcoatUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatRoughnessUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatNormalUvSet", 0);
                    m_Shader->SetVec2("u_ClearcoatUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatRoughUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatNormalUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatNormalUvCenter", kZero2);
                    m_Shader->SetInt("u_HasSpecularMap", 0);
                    m_Shader->SetInt("u_HasSpecularColorMap", 0);
                    m_Shader->SetInt("u_SpecularUvSet", 0);
                    m_Shader->SetInt("u_SpecularColorUvSet", 0);
                    m_Shader->SetVec2("u_SpecUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecUvCenter", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecColorUvCenter", kZero2);
                }
                m_Shader->SetInt("u_HasMetallicRoughnessMap", 0);
                m_Shader->SetInt("u_HasOcclusionMap", 0);
                m_Shader->SetInt("u_HasEmissiveMap", 0);
            }

            // ── 法线贴图 ──
            if (meshComp->m_NormalMap) {
                m_Shader->SetInt("u_HasNormalMap", 1);
                m_Shader->SetFloat("u_NormalStrength", meshComp->m_NormalStrength);
                meshComp->m_NormalMap->Bind(1);
                m_Shader->SetInt("u_NormalMap", 1);
            } else {
                m_Shader->SetInt("u_HasNormalMap", 0);
            }

            // ── 高度贴图（视差/位移） ──
            if (meshComp->m_HeightMap) {
                m_Shader->SetInt("u_HasHeightMap", 1);
                m_Shader->SetFloat("u_ParallaxScale", meshComp->m_ParallaxScale);
                m_Shader->SetFloat("u_DisplacementStrength", meshComp->m_DisplacementStrength);
                meshComp->m_HeightMap->Bind(2);
                m_Shader->SetInt("u_HeightMap", 2);
            } else {
                m_Shader->SetInt("u_HasHeightMap", 0);
                m_Shader->SetFloat("u_DisplacementStrength", 0.0f);
            }

            // ── 动态多光源 ──
            m_Shader->SetInt("u_LightCount", (int)m_Lights.size());
            for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
                auto& L = m_Lights[li];
                std::string si = std::to_string(li);
                m_Shader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
                m_Shader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
                m_Shader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
            }

            // ── 绘制 ──
            // A per-entity Material override owns the PBR/texture uniforms for
            // every span of this mesh; otherwise the mesh-derived per-slot
            // binding applies as before.
            // UV transform defaults (identity); binding may override.
            {
                static const float kUvZero[2] = {0.0f, 0.0f};
                static const float kUvOne[2] = {1.0f, 1.0f};
                m_Shader->SetVec2("u_UvOffset", kUvZero);
                m_Shader->SetVec2("u_UvScale", kUvOne);
                m_Shader->SetFloat("u_UvRotation", 0.0f);
                m_Shader->SetVec2("u_UvCenter", kUvZero);
                m_Shader->SetVec2("u_NormalUvOffset", kUvZero);
                m_Shader->SetVec2("u_NormalUvScale", kUvOne);
                m_Shader->SetFloat("u_NormalUvRotation", 0.0f);
                m_Shader->SetVec2("u_NormalUvCenter", kUvZero);
                m_Shader->SetVec2("u_MrUvOffset", kUvZero);
                m_Shader->SetVec2("u_MrUvScale", kUvOne);
                m_Shader->SetFloat("u_MrUvRotation", 0.0f);
                m_Shader->SetVec2("u_MrUvCenter", kUvZero);
                m_Shader->SetVec2("u_OccUvOffset", kUvZero);
                m_Shader->SetVec2("u_OccUvScale", kUvOne);
                m_Shader->SetFloat("u_OccUvRotation", 0.0f);
                m_Shader->SetVec2("u_OccUvCenter", kUvZero);
                m_Shader->SetVec2("u_EmissiveUvOffset", kUvZero);
                m_Shader->SetVec2("u_EmissiveUvScale", kUvOne);
                m_Shader->SetFloat("u_EmissiveUvRotation", 0.0f);
                m_Shader->SetVec2("u_EmissiveUvCenter", kUvZero);
                m_Shader->SetInt("u_BaseUvSet", 0);
                m_Shader->SetInt("u_NormalUvSet", 0);
                m_Shader->SetInt("u_MetallicRoughnessUvSet", 0);
                m_Shader->SetInt("u_OcclusionUvSet", 0);
                m_Shader->SetInt("u_EmissiveUvSet", 0);
                m_Shader->SetInt("u_HasMetallicRoughnessMap", 0);
                m_Shader->SetInt("u_HasOcclusionMap", 0);
                m_Shader->SetInt("u_HasEmissiveMap", 0);
                static const float kUvZero3[3] = {0.0f, 0.0f, 0.0f};
                m_Shader->SetVec3("u_Emissive", kUvZero3);
                m_Shader->SetInt("u_UnlitMaterial", 0);
                {
                    static const float kSpecWhite[3] = {1.0f, 1.0f, 1.0f};
                    static const float kZero2[2] = {0.0f, 0.0f};
                    static const float kOne2[2] = {1.0f, 1.0f};
                    m_Shader->SetVec3("u_SpecularColor", kSpecWhite);
                    m_Shader->SetFloat("u_DielectricF0", 0.04f);
                    {
                        static const float kSheenZero[3] = {0.0f, 0.0f, 0.0f};
                        m_Shader->SetVec3("u_SheenColor", kSheenZero);
                    }
                    m_Shader->SetFloat("u_SheenRoughness", 0.0f);
                    m_Shader->SetFloat("u_AnisotropyStrength", 0.0f);
                    {
                        static const float kAnisoRot[2] = {1.0f, 0.0f};
                        m_Shader->SetVec2("u_AnisotropyRotation", kAnisoRot);
                    }
                    m_Shader->SetInt("u_HasAnisotropyMap", 0);
                    m_Shader->SetInt("u_AnisotropyUvSet", 0);
                    m_Shader->SetVec2("u_AnisoUvOffset", kZero2);
                    m_Shader->SetVec2("u_AnisoUvScale", kOne2);
                    m_Shader->SetFloat("u_AnisoUvRotation", 0.0f);
                    m_Shader->SetVec2("u_AnisoUvCenter", kZero2);
                    m_Shader->SetFloat("u_IridescenceFactor", 0.0f);
                    m_Shader->SetFloat("u_IridescenceIor", 1.3f);
                    m_Shader->SetFloat("u_IridescenceThicknessMin", 100.0f);
                    m_Shader->SetFloat("u_IridescenceThicknessMax", 400.0f);
                    m_Shader->SetInt("u_HasIridescenceMap", 0);
                    m_Shader->SetInt("u_HasIridescenceThicknessMap", 0);
                    m_Shader->SetInt("u_IridescenceUvSet", 0);
                    m_Shader->SetInt("u_IridescenceThickUvSet", 0);
                    m_Shader->SetVec2("u_IridescenceUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceUvCenter", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceThickUvCenter", kZero2);
                    m_Shader->SetFloat("u_TransmissionFactor", 0.0f);
                    m_Shader->SetFloat("u_ThicknessFactor", 0.0f);
                    {
                        static const float kAttenWhite[3] = {1.0f, 1.0f, 1.0f};
                        m_Shader->SetVec3("u_AttenuationColor", kAttenWhite);
                    }
                    m_Shader->SetFloat("u_AttenuationDistance", 1e4f);
                    m_Shader->SetFloat("u_Ior", 1.5f);
                    m_Shader->SetInt("u_HasTransmissionFrame", 0);
                    m_Shader->SetInt("u_HasTransmissionMap", 0);
                    m_Shader->SetInt("u_HasThicknessMap", 0);
                    m_Shader->SetInt("u_TransmissionUvSet", 0);
                    m_Shader->SetInt("u_ThicknessUvSet", 0);
                    m_Shader->SetVec2("u_TransUvOffset", kZero2);
                    m_Shader->SetVec2("u_TransUvScale", kOne2);
                    m_Shader->SetFloat("u_TransUvRotation", 0.0f);
                    m_Shader->SetVec2("u_TransUvCenter", kZero2);
                    m_Shader->SetVec2("u_ThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_ThickUvScale", kOne2);
                    m_Shader->SetFloat("u_ThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ThickUvCenter", kZero2);

                    m_Shader->SetInt("u_HasSheenColorMap", 0);
                    m_Shader->SetInt("u_HasSheenRoughnessMap", 0);
                    m_Shader->SetInt("u_SheenColorUvSet", 0);
                    m_Shader->SetInt("u_SheenRoughnessUvSet", 0);
                    m_Shader->SetVec2("u_SheenColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenColorUvCenter", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenRoughUvCenter", kZero2);
                    m_Shader->SetInt("u_DoubleSided", 1);
                    m_Shader->SetFloat("u_ClearcoatFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatRoughnessFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatNormalScale", 1.0f);
                    m_Shader->SetInt("u_HasClearcoatMap", 0);
                    m_Shader->SetInt("u_HasClearcoatRoughnessMap", 0);
                    m_Shader->SetInt("u_HasClearcoatNormalMap", 0);
                    m_Shader->SetInt("u_ClearcoatUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatRoughnessUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatNormalUvSet", 0);
                    m_Shader->SetVec2("u_ClearcoatUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatRoughUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatNormalUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatNormalUvCenter", kZero2);
                    m_Shader->SetInt("u_HasSpecularMap", 0);
                    m_Shader->SetInt("u_HasSpecularColorMap", 0);
                    m_Shader->SetInt("u_SpecularUvSet", 0);
                    m_Shader->SetInt("u_SpecularColorUvSet", 0);
                    m_Shader->SetVec2("u_SpecUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecUvCenter", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecColorUvCenter", kZero2);
                }
            }
            const auto& materialOverride = meshComp->GetMaterialOverride();
            ApplyLightProbe(*m_Shader,
                            Vec3(worldMatrix.data[12], worldMatrix.data[13],
                                 worldMatrix.data[14]));
            // S3 skinned draw: same material/lighting uniforms as the
            // static path, but vertices deform in the vertex shader via
            // the bone-attribute VAO. Falls back to static when the
            // skeleton exceeds the shader's 128-matrix array.
            bool drewSkinned = false;
            if (auto skinnedVao = BeginSkinnedDraw(
                    obj->GetComponent<SkinningComponent>(), *m_Shader)) {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                else
                    ApplyMeshMaterialBinding(*gpu, *m_Shader);
                m_Context.DrawIndexed(skinnedVao);
                EndSkinnedDraw(*m_Shader);
                drewSkinned = true;
            }
            if (drewSkinned) {
                m_LastLODCounts[0] += 1u;
                continue;
            }
            if (auto morphVao = BeginStaticMorphDraw(
                    meshComp, obj->GetComponent<SkinningComponent>(),
                    *m_Shader)) {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                else
                    ApplyMeshMaterialBinding(*gpu, *m_Shader);
                m_Context.DrawIndexed(morphVao);
                EndSkinnedDraw(*m_Shader);
                m_LastLODCounts[0] += 1u;
                continue;
            }

            // MeshRenderer-level instancing (9.317): gather consecutive static
            // objects sharing the same mesh + material state into one batch.
            std::vector<Mat4> batchMatrices;
            if (m_InstancingEnabled && m_Context.SupportsInstancedDrawing() &&
                !obj->GetComponent<SkinningComponent>()) {
                batchMatrices.push_back(worldMatrix);
                size_t scan = objIndex + 1;
                while (scan < objects.size()) {
                    GameObject* other = objects[scan];
                    if (!other || !other->IsActive()) break;
                    auto* omc = other->GetComponent<MeshComponent>();
                    if (!omc || !omc->m_Visible || !omc->HasMesh()) break;
                    if (other->GetComponent<SkinningComponent>()) break;
                    if (omc->GetMesh().get() != meshComp->GetMesh().get()) break;
                    if (omc->GetAssetIdentity() != meshComp->GetAssetIdentity()) break;
                    if (omc->GetMaterialOverride().get() !=
                        meshComp->GetMaterialOverride().get()) break;
                    if (!SameInstanceMaterial(*meshComp, *omc)) break;
                    uint32_t oLod = 0;
                    const auto ogpu = ResolveObjectGpuMesh(other, omc, &oLod);
                    if (!ogpu || ogpu.get() != gpu.get()) break;

                    const Mat4& otherWorld =
                        other->GetTransform().GetWorldMatrix();
                    glm::mat4 otherModel;
                    std::memcpy(&otherModel, otherWorld.data,
                                sizeof(float) * 16);
                    glm::vec3 centerW;
                    float radius;
                    MeshWorldSphere(otherModel, ogpu->LocalBoundsMin(),
                                    ogpu->LocalBoundsMax(), centerW, radius);
                    radius += 0.5f * std::abs(omc->m_DisplacementStrength);
                    bool culled =
                        SphereOutsideFrustum(centerW, radius, cameraPlanes);
                    if (!culled && m_HiZTest) {
                        HiZOcclusionInput hizInput;
                        if (ComputeHiZOcclusionInput(centerW, radius, viewGlm,
                                                     projGlm, &hizInput) &&
                            m_HiZTest(hizInput)) {
                            ++m_HiZCulled;
                            culled = true;
                        }
                    }
                    if (!culled) batchMatrices.push_back(otherWorld);
                    ++scan;
                }
                objIndex = scan - 1;
            }
            const uint32_t instanceCount =
                static_cast<uint32_t>(batchMatrices.size());
            const bool useInstanced = instanceCount >= 2;

            if (useInstanced) {
                m_Shader->SetInt("u_Instanced", 1);
                m_Context.SetInstanceTransforms(batchMatrices.data(),
                                                instanceCount);
                ++m_LastInstancedBatches;
                m_LastInstancedInstances += instanceCount;
            }
            if (gpu->Spans().empty()) {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                else
                    ApplyMeshMaterialBinding(*gpu, *m_Shader);
                gpu->GetVertexArray()->Bind();
                if (useInstanced) {
                    m_Context.DrawIndexedInstanced(gpu->GetVertexArray(),
                                                   instanceCount);
                } else {
                    m_Context.DrawIndexed(gpu->GetVertexArray());
                }
            } else {
                if (materialOverride)
                    ApplyMaterialBinding(*materialOverride, *m_Shader);
                for (const MeshGpuSpan& span : gpu->Spans()) {
                    if (!materialOverride)
                        ApplyMeshMaterialBinding(*gpu, *m_Shader,
                                                 span.materialIndex);
                    if (useInstanced) {
                        m_Context.DrawIndexedInstancedRange(
                            gpu->GetVertexArray(), span.firstIndex,
                            span.indexCount, instanceCount);
                    } else {
                        m_Context.DrawIndexedRange(gpu->GetVertexArray(),
                                                   span.firstIndex,
                                                   span.indexCount);
                    }
                }
            }
            const uint32_t trackedLOD =
                lodLevel < kMaxTrackedLOD ? lodLevel : kMaxTrackedLOD - 1;
            m_LastLODCounts[trackedLOD] += useInstanced ? instanceCount : 1u;
            if (useInstanced)
                m_Shader->SetInt("u_Instanced", 0);
        }

    m_Shader->Unbind();
    }

    // ════════════════════════════════════════════════════════════
    // RHI v2 新路径 — 使用 IRHIVertexArray 完全不依赖 OpenGL 类型
    // ════════════════════════════════════════════════════════════

    uint32_t MeshRenderer::RenderObjectIds(
        const std::vector<GameObject*>& objects,
        std::shared_ptr<Shader> shader) {
        m_LastInstancedBatches = 0;
        m_LastInstancedInstances = 0;
        if (!shader || (!m_Camera && !m_UseRawMatrices)) return 0;
        uint32_t draws = 0;

        shader->Bind();
        shader->SetInt("u_Instanced", 0);
        const Mat4& projMatrix = GetProjectionMatrix();
        const Mat4& viewMatrix = GetViewMatrix();
        glm::mat4 viewGlm;
        glm::mat4 projGlm;
        std::memcpy(&viewGlm, viewMatrix.data, sizeof(float) * 16);
        std::memcpy(&projGlm, projMatrix.data, sizeof(float) * 16);
        const glm::mat4 viewProj = projGlm * viewGlm;
        shader->SetMat4("u_InstancedViewProj", glm::value_ptr(viewProj));

        // Camera frustum planes: an object fully outside cannot be
        // picked, so culling it here cannot change hit results.
        const std::array<glm::vec4, 6> cameraPlanes =
            ExtractFrustumPlanes(viewProj, true);
        const bool instancingAvailable =
            m_InstancingEnabled && m_Context.SupportsInstancedDrawing();

        for (size_t objIndex = 0; objIndex < objects.size(); ++objIndex) {
            auto* obj = objects[objIndex];
            if (!obj || !obj->IsActive()) continue;
            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;
            const auto gpu = ResolveObjectGpuMesh(obj, meshComp);
            if (!gpu) continue;

            const Mat4& world = obj->GetTransform().GetWorldMatrix();
            glm::mat4 modelGlm;
            std::memcpy(&modelGlm, world.data, sizeof(float) * 16);
            const bool hasSkin =
                obj->GetComponent<SkinningComponent>() != nullptr;
            if (!hasSkin) {
                glm::vec3 centerW;
                float radius;
                MeshWorldSphere(modelGlm, gpu->LocalBoundsMin(),
                                gpu->LocalBoundsMax(), centerW, radius);
                if (SphereOutsideFrustum(centerW, radius, cameraPlanes))
                    continue;
            }
            const int entityId = static_cast<int>(obj->GetID());
            const int resolvedId = entityId > 0 ? entityId : -1;

            if (instancingAvailable && !hasSkin) {
                std::vector<Mat4> batchMatrices;
                std::vector<int32> batchIds;
                batchMatrices.push_back(world);
                batchIds.push_back(resolvedId);
                size_t scan = objIndex + 1;
                while (scan < objects.size()) {
                    GameObject* other = objects[scan];
                    if (!other || !other->IsActive()) break;
                    auto* omc = other->GetComponent<MeshComponent>();
                    if (!omc || !omc->m_Visible || !omc->HasMesh()) break;
                    if (other->GetComponent<SkinningComponent>()) break;
                    if (omc->GetMesh().get() != meshComp->GetMesh().get()) break;
                    if (omc->GetAssetIdentity() != meshComp->GetAssetIdentity())
                        break;
                    const auto ogpu = ResolveObjectGpuMesh(other, omc);
                    if (!ogpu || ogpu.get() != gpu.get()) break;
                    const Mat4& otherWorld =
                        other->GetTransform().GetWorldMatrix();
                    glm::mat4 otherModel;
                    std::memcpy(&otherModel, otherWorld.data,
                                sizeof(float) * 16);
                    glm::vec3 otherCenter;
                    float otherRadius;
                    MeshWorldSphere(otherModel, ogpu->LocalBoundsMin(),
                                    ogpu->LocalBoundsMax(), otherCenter,
                                    otherRadius);
                    if (!SphereOutsideFrustum(otherCenter, otherRadius,
                                              cameraPlanes)) {
                        batchMatrices.push_back(otherWorld);
                        const int otherId = static_cast<int>(other->GetID());
                        batchIds.push_back(otherId > 0 ? otherId : -1);
                    }
                    ++scan;
                }
                objIndex = scan - 1;
                if (batchMatrices.size() >= 2) {
                    const uint32_t instances =
                        static_cast<uint32_t>(batchMatrices.size());
                    shader->SetInt("u_Instanced", 1);
                    m_Context.SetInstanceTransforms(batchMatrices.data(),
                                                    instances);
                    m_Context.SetInstanceEntityIds(batchIds.data(), instances);
                    gpu->GetVertexArray()->Bind();
                    if (gpu->Spans().empty()) {
                        m_Context.DrawIndexedInstanced(gpu->GetVertexArray(),
                                                       instances);
                        ++draws;
                    } else {
                        for (const MeshGpuSpan& span : gpu->Spans()) {
                            m_Context.DrawIndexedInstancedRange(
                                gpu->GetVertexArray(), span.firstIndex,
                                span.indexCount, instances);
                            ++draws;
                        }
                    }
                    shader->SetInt("u_Instanced", 0);
                    ++m_LastInstancedBatches;
                    m_LastInstancedInstances += instances;
                    continue;
                }
            }

            glm::mat4 mvp = viewProj * modelGlm;
            float mvpData[16];
            std::memcpy(mvpData, &mvp, sizeof(float) * 16);
            shader->SetMat4("u_MVP", mvpData);
            shader->SetInt("u_EntityID", resolvedId);

            // Pick footprints track the drawn pose: skinned objects
            // rasterize through the bone VAO when the pick shader
            // consumes the skinning uniforms (missing ones are ignored).
            bool drewSkinned = false;
            if (auto skinnedVao = BeginSkinnedDraw(
                    obj->GetComponent<SkinningComponent>(), *shader)) {
                m_Context.DrawIndexed(skinnedVao);
                EndSkinnedDraw(*shader);
                ++draws;
                drewSkinned = true;
            }
            if (drewSkinned) continue;

            if (auto morphVao = BeginStaticMorphDraw(
                    meshComp, obj->GetComponent<SkinningComponent>(),
                    *shader)) {
                m_Context.DrawIndexed(morphVao);
                EndSkinnedDraw(*shader);
                ++draws;
                continue;
            }

            gpu->GetVertexArray()->Bind();
            if (gpu->Spans().empty()) {
                m_Context.DrawIndexed(gpu->GetVertexArray());
                ++draws;
            } else {
                for (const MeshGpuSpan& span : gpu->Spans()) {
                    m_Context.DrawIndexedRange(gpu->GetVertexArray(),
                                               span.firstIndex,
                                               span.indexCount);
                    ++draws;
                }
            }
        }
        shader->Unbind();
        return draws;
    }
    uint32_t MeshRenderer::RenderVelocity(
        const std::vector<GameObject*>& objects,
        std::shared_ptr<Shader> shader,
        const Mat4& currUnjitteredViewProj,
        const Mat4& prevUnjitteredViewProj) {
        m_LastInstancedBatches = 0;
        m_LastInstancedInstances = 0;
        if (!shader) return 0;
        uint32_t draws = 0;

        shader->Bind();
        shader->SetInt("u_Instanced", 0);
        shader->SetMat4("u_CurrViewProj", currUnjitteredViewProj.Data());
        shader->SetMat4("u_PrevViewProj", prevUnjitteredViewProj.Data());
        const bool instancingAvailable =
            m_InstancingEnabled && m_Context.SupportsInstancedDrawing();

        m_VelocityHistory.BeginFrame();
        for (size_t objIndex = 0; objIndex < objects.size(); ++objIndex) {
            auto* obj = objects[objIndex];
            if (!obj || !obj->IsActive()) continue;
            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;
            const auto gpu = ResolveObjectGpuMesh(obj, meshComp);
            if (!gpu) continue;

            const Mat4& model = obj->GetTransform().GetWorldMatrix();
            // Scene entity ID is stable across frames; the component-level
            // GameObject ID is the fallback for detached objects.
            const auto entityIdOf = [](GameObject* o) -> uint64 {
                return o->GetSceneEntityId() != 0
                           ? o->GetSceneEntityId()
                           : static_cast<uint64>(o->GetID());
            };
            const uint64 entityId = entityIdOf(obj);
            const bool hasSkin =
                obj->GetComponent<SkinningComponent>() != nullptr;

            if (instancingAvailable && !hasSkin) {
                std::vector<Mat4> batchModels;
                std::vector<Mat4> batchPrev;
                batchModels.push_back(model);
                batchPrev.push_back(
                    m_VelocityHistory.PrevModelFor(entityId, model));
                size_t scan = objIndex + 1;
                while (scan < objects.size()) {
                    GameObject* other = objects[scan];
                    if (!other || !other->IsActive()) break;
                    auto* omc = other->GetComponent<MeshComponent>();
                    if (!omc || !omc->m_Visible || !omc->HasMesh()) break;
                    if (other->GetComponent<SkinningComponent>()) break;
                    if (omc->GetMesh().get() != meshComp->GetMesh().get()) break;
                    const auto ogpu = ResolveObjectGpuMesh(other, omc);
                    if (!ogpu || ogpu.get() != gpu.get()) break;
                    const Mat4& otherModel =
                        other->GetTransform().GetWorldMatrix();
                    batchModels.push_back(otherModel);
                    batchPrev.push_back(m_VelocityHistory.PrevModelFor(
                        entityIdOf(other), otherModel));
                    ++scan;
                }
                objIndex = scan - 1;
                if (batchModels.size() >= 2) {
                    const uint32_t instances =
                        static_cast<uint32_t>(batchModels.size());
                    shader->SetInt("u_Instanced", 1);
                    m_Context.SetInstanceTransforms(batchModels.data(),
                                                    instances);
                    m_Context.SetPrevInstanceTransforms(batchPrev.data(),
                                                        instances);
                    gpu->GetVertexArray()->Bind();
                    if (gpu->Spans().empty()) {
                        m_Context.DrawIndexedInstanced(gpu->GetVertexArray(),
                                                       instances);
                        ++draws;
                    } else {
                        for (const MeshGpuSpan& span : gpu->Spans()) {
                            m_Context.DrawIndexedInstancedRange(
                                gpu->GetVertexArray(), span.firstIndex,
                                span.indexCount, instances);
                            ++draws;
                        }
                    }
                    shader->SetInt("u_Instanced", 0);
                    ++m_LastInstancedBatches;
                    m_LastInstancedInstances += instances;
                    continue;
                }
                shader->SetMat4("u_Model", batchModels[0].Data());
                shader->SetMat4("u_PrevModel", batchPrev[0].Data());
            } else {
                const Mat4 prevModel =
                    m_VelocityHistory.PrevModelFor(entityId, model);
                shader->SetMat4("u_Model", model.Data());
                shader->SetMat4("u_PrevModel", prevModel.Data());
            }

            gpu->GetVertexArray()->Bind();
            if (gpu->Spans().empty()) {
                m_Context.DrawIndexed(gpu->GetVertexArray());
                ++draws;
            } else {
                for (const MeshGpuSpan& span : gpu->Spans()) {
                    m_Context.DrawIndexedRange(gpu->GetVertexArray(),
                                               span.firstIndex, span.indexCount);
                    ++draws;
                }
            }
        }
        m_VelocityHistory.EndFrame();
        shader->Unbind();
        return draws;
    }
    uint64 MeshRenderer::UploadMesh_RHI(const std::shared_ptr<Mesh>& mesh) {
        if (!mesh || !mesh->IsValid()) return 0;

        uint64 id = reinterpret_cast<uint64>(mesh.get());

        auto it = m_MeshCache_RHI.find(id);
        if (it != m_MeshCache_RHI.end())
            return id;

        const auto& vertices = mesh->GetVertices();
        const auto& indices  = mesh->GetIndices();

        // RHI 顶点缓冲区（const void* data, size_t size, uint32 stride）
        auto vb = m_Factory.CreateVertexBuffer_RHI(
            vertices.data(),
            vertices.size() * sizeof(Vertex3D),
            sizeof(Vertex3D));

        // RHI 索引缓冲区
        auto ib = m_Factory.CreateIndexBuffer_RHI(
            indices.data(),
            static_cast<uint32>(indices.size()));

        // RHI 顶点数组
        auto va = m_Factory.CreateVertexArray_RHI();

        RHI::RHIVertexAttribute attributes[6] = {
            {0, 3, sizeof(Vertex3D), static_cast<uint32>(offsetof(Vertex3D, position))},
            {1, 3, sizeof(Vertex3D), static_cast<uint32>(offsetof(Vertex3D, normal))},
            {2, 2, sizeof(Vertex3D), static_cast<uint32>(offsetof(Vertex3D, texCoord))},
            {3, 4, sizeof(Vertex3D), static_cast<uint32>(offsetof(Vertex3D, tangent))},
            {14, 4, sizeof(Vertex3D), static_cast<uint32>(offsetof(Vertex3D, color))},
            {15, 4, sizeof(Vertex3D), static_cast<uint32>(offsetof(Vertex3D, uv1))},
        };
        va->AddVertexBuffer(vb, attributes, 6);
        va->SetIndexBuffer(ib);

        Vec3 boundsMin = vertices.front().position;
        Vec3 boundsMax = boundsMin;
        for (const Vertex3D& v : vertices) {
            boundsMin.x = std::min(boundsMin.x, v.position.x);
            boundsMin.y = std::min(boundsMin.y, v.position.y);
            boundsMin.z = std::min(boundsMin.z, v.position.z);
            boundsMax.x = std::max(boundsMax.x, v.position.x);
            boundsMax.y = std::max(boundsMax.y, v.position.y);
            boundsMax.z = std::max(boundsMax.z, v.position.z);
        }

        CachedMeshData_RHI cached;
        cached.vertexBuffer = std::move(vb);
        cached.indexBuffer  = std::move(ib);
        cached.vertexArray  = std::move(va);
        cached.indexCount   = static_cast<uint32>(indices.size());
        cached.boundsMin = boundsMin;
        cached.boundsMax = boundsMax;
        m_MeshCache_RHI[id] = std::move(cached);

        return id;
    }

    void MeshRenderer::Render_RHI(const std::vector<GameObject*>& objects) {
        if (!m_Shader || (!m_Camera && !m_UseRawMatrices))
            return;

        m_Shader->Bind();

        const Mat4& projMatrix = GetProjectionMatrix();
        const Mat4& viewMatrix = GetViewMatrix();

        m_Shader->SetMat4("u_View",       viewMatrix.Data());
        m_Shader->SetMat4("u_Projection", projMatrix.Data());

        Vec3 viewPos = GetViewPosition();
        m_Shader->SetInt("u_LightCount", (int)m_Lights.size());
        for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
            auto& L = m_Lights[li];
            std::string si = std::to_string(li);
            m_Shader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
            m_Shader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
            m_Shader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
        }
        m_Shader->SetVec3("u_ViewPos",        &viewPos.x);
        m_Shader->SetVec3("u_AmbientColor",   &m_AmbientColor.x);
        PinSamplerUnits(*m_Shader);

        // 阴影 uniform
        ApplyShadowUniforms(*m_Shader);
        m_Shader->SetFloat("u_Exposure", m_Exposure);

        // SSAO uniform
        if (m_SSAOEnabled && m_SSAOTex) {
            m_Shader->SetInt("u_SSAOMap", 4);
            m_Shader->SetInt("u_SSAOEnabled", 1);
            m_Shader->SetFloat("u_SSAOStrength", m_SSAOStrength);
        } else {
            m_Shader->SetInt("u_SSAOEnabled", 0);
        }

        // 焦散 uniform
        if (m_CausticsEnabled) {
            m_Shader->SetInt("u_CausticsEnabled", 1);
            m_Shader->SetFloat("u_CausticStrength", m_CausticStrength);
        } else {
            m_Shader->SetInt("u_CausticsEnabled", 0);
        }

        for (auto* obj : objects) {
            if (!obj || !obj->IsActive()) continue;

            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;

            uint32_t lodLevel = 0;
            auto mesh = ResolveObjectMesh(obj, meshComp, &lodLevel);
            if (!mesh) continue;
            uint64 gpuId = reinterpret_cast<uint64>(mesh.get());

            auto it = m_MeshCache_RHI.find(gpuId);
            if (it == m_MeshCache_RHI.end()) {
                gpuId = UploadMesh_RHI(mesh);
                if (gpuId == 0) continue;
                it = m_MeshCache_RHI.find(gpuId);
                if (it == m_MeshCache_RHI.end()) continue;
            }

            const auto& cached = it->second;

            const Mat4& worldMatrix = obj->GetTransform().GetWorldMatrix();

            glm::mat4 modelGlm;
            std::memcpy(&modelGlm, worldMatrix.data, sizeof(float) * 16);
            glm::mat4 viewGlm;
            std::memcpy(&viewGlm, viewMatrix.data, sizeof(float) * 16);
            glm::mat4 projGlm;
            std::memcpy(&projGlm, projMatrix.data, sizeof(float) * 16);

            glm::mat4 mvp = projGlm * viewGlm * modelGlm;
            float mvpData[16];
            std::memcpy(mvpData, &mvp, sizeof(float) * 16);

            m_Shader->SetMat4("u_Model", worldMatrix.Data());
            m_Shader->SetMat4("u_MVP",   mvpData);

            glm::mat3 normalMat3 = glm::transpose(glm::inverse(glm::mat3(modelGlm)));
            glm::mat4 normalMat4(normalMat3);
            m_Shader->SetMat4("u_NormalMatrix", glm::value_ptr(normalMat4));

            m_Shader->SetVec4("u_ObjectColor", &meshComp->m_Color.x);
            m_Shader->SetInt("u_HasTexture", 0);
            m_Shader->SetFloat("u_Shininess", meshComp->m_Shininess);
            m_Shader->SetFloat("u_SpecularStrength", meshComp->m_SpecularStrength);
            m_Shader->SetFloat("u_Roughness", meshComp->m_Roughness);
            m_Shader->SetFloat("u_Metallic", meshComp->m_Metallic);
            {
                static const float kZeroEmissive[3] = {0.0f, 0.0f, 0.0f};
                m_Shader->SetVec3("u_Emissive", kZeroEmissive);
                m_Shader->SetInt("u_UnlitMaterial", 0);
                {
                    static const float kSpecWhite[3] = {1.0f, 1.0f, 1.0f};
                    static const float kZero2[2] = {0.0f, 0.0f};
                    static const float kOne2[2] = {1.0f, 1.0f};
                    m_Shader->SetVec3("u_SpecularColor", kSpecWhite);
                    m_Shader->SetFloat("u_DielectricF0", 0.04f);
                    {
                        static const float kSheenZero[3] = {0.0f, 0.0f, 0.0f};
                        m_Shader->SetVec3("u_SheenColor", kSheenZero);
                    }
                    m_Shader->SetFloat("u_SheenRoughness", 0.0f);
                    m_Shader->SetFloat("u_AnisotropyStrength", 0.0f);
                    {
                        static const float kAnisoRot[2] = {1.0f, 0.0f};
                        m_Shader->SetVec2("u_AnisotropyRotation", kAnisoRot);
                    }
                    m_Shader->SetInt("u_HasAnisotropyMap", 0);
                    m_Shader->SetInt("u_AnisotropyUvSet", 0);
                    m_Shader->SetVec2("u_AnisoUvOffset", kZero2);
                    m_Shader->SetVec2("u_AnisoUvScale", kOne2);
                    m_Shader->SetFloat("u_AnisoUvRotation", 0.0f);
                    m_Shader->SetVec2("u_AnisoUvCenter", kZero2);
                    m_Shader->SetFloat("u_IridescenceFactor", 0.0f);
                    m_Shader->SetFloat("u_IridescenceIor", 1.3f);
                    m_Shader->SetFloat("u_IridescenceThicknessMin", 100.0f);
                    m_Shader->SetFloat("u_IridescenceThicknessMax", 400.0f);
                    m_Shader->SetInt("u_HasIridescenceMap", 0);
                    m_Shader->SetInt("u_HasIridescenceThicknessMap", 0);
                    m_Shader->SetInt("u_IridescenceUvSet", 0);
                    m_Shader->SetInt("u_IridescenceThickUvSet", 0);
                    m_Shader->SetVec2("u_IridescenceUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceUvCenter", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceThickUvCenter", kZero2);
                    m_Shader->SetFloat("u_TransmissionFactor", 0.0f);
                    m_Shader->SetFloat("u_ThicknessFactor", 0.0f);
                    {
                        static const float kAttenWhite[3] = {1.0f, 1.0f, 1.0f};
                        m_Shader->SetVec3("u_AttenuationColor", kAttenWhite);
                    }
                    m_Shader->SetFloat("u_AttenuationDistance", 1e4f);
                    m_Shader->SetFloat("u_Ior", 1.5f);
                    m_Shader->SetInt("u_HasTransmissionFrame", 0);
                    m_Shader->SetInt("u_HasTransmissionMap", 0);
                    m_Shader->SetInt("u_HasThicknessMap", 0);
                    m_Shader->SetInt("u_TransmissionUvSet", 0);
                    m_Shader->SetInt("u_ThicknessUvSet", 0);
                    m_Shader->SetVec2("u_TransUvOffset", kZero2);
                    m_Shader->SetVec2("u_TransUvScale", kOne2);
                    m_Shader->SetFloat("u_TransUvRotation", 0.0f);
                    m_Shader->SetVec2("u_TransUvCenter", kZero2);
                    m_Shader->SetVec2("u_ThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_ThickUvScale", kOne2);
                    m_Shader->SetFloat("u_ThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ThickUvCenter", kZero2);

                    m_Shader->SetInt("u_HasSheenColorMap", 0);
                    m_Shader->SetInt("u_HasSheenRoughnessMap", 0);
                    m_Shader->SetInt("u_SheenColorUvSet", 0);
                    m_Shader->SetInt("u_SheenRoughnessUvSet", 0);
                    m_Shader->SetVec2("u_SheenColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenColorUvCenter", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenRoughUvCenter", kZero2);
                    m_Shader->SetInt("u_DoubleSided", 1);
                    m_Shader->SetFloat("u_ClearcoatFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatRoughnessFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatNormalScale", 1.0f);
                    m_Shader->SetInt("u_HasClearcoatMap", 0);
                    m_Shader->SetInt("u_HasClearcoatRoughnessMap", 0);
                    m_Shader->SetInt("u_HasClearcoatNormalMap", 0);
                    m_Shader->SetInt("u_ClearcoatUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatRoughnessUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatNormalUvSet", 0);
                    m_Shader->SetVec2("u_ClearcoatUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatRoughUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatNormalUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatNormalUvCenter", kZero2);
                    m_Shader->SetInt("u_HasSpecularMap", 0);
                    m_Shader->SetInt("u_HasSpecularColorMap", 0);
                    m_Shader->SetInt("u_SpecularUvSet", 0);
                    m_Shader->SetInt("u_SpecularColorUvSet", 0);
                    m_Shader->SetVec2("u_SpecUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecUvCenter", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecColorUvCenter", kZero2);
                }
                m_Shader->SetInt("u_HasMetallicRoughnessMap", 0);
                m_Shader->SetInt("u_HasOcclusionMap", 0);
                m_Shader->SetInt("u_HasEmissiveMap", 0);
            }

            // 法线贴图
            if (meshComp->m_NormalMap) {
                m_Shader->SetInt("u_HasNormalMap", 1);
                m_Shader->SetFloat("u_NormalStrength", meshComp->m_NormalStrength);
                meshComp->m_NormalMap->Bind(1);
                m_Shader->SetInt("u_NormalMap", 1);
            } else {
                m_Shader->SetInt("u_HasNormalMap", 0);
            }

            // 高度贴图
            if (meshComp->m_HeightMap) {
                m_Shader->SetInt("u_HasHeightMap", 1);
                m_Shader->SetFloat("u_ParallaxScale", meshComp->m_ParallaxScale);
                m_Shader->SetFloat("u_DisplacementStrength", meshComp->m_DisplacementStrength);
                meshComp->m_HeightMap->Bind(2);
                m_Shader->SetInt("u_HeightMap", 2);
            } else {
                m_Shader->SetInt("u_HasHeightMap", 0);
                m_Shader->SetFloat("u_DisplacementStrength", 0.0f);
            }

            // 动态多光源
            m_Shader->SetInt("u_LightCount", (int)m_Lights.size());
            for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
                auto& L = m_Lights[li];
                std::string si = std::to_string(li);
                m_Shader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
                m_Shader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
                m_Shader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
            }

            // 使用 RHI DrawIndexed
            m_Context.DrawIndexed_RHI(cached.vertexArray);
        }

        m_Shader->Unbind();
    }

    // ════════════════════════════════════════════════════════════
    // v3 提取 + 执行分离
    // ════════════════════════════════════════════════════════════

    void MeshRenderer::ExtractScene(const std::vector<GameObject*>& objects,
                                     RHI::SceneExtraction& outExtraction)
    {
        outExtraction.Clear();

        if (!m_MeshSlotMap) {
            // 没有 SlotMap 则跳过（需要在提取前设置）
            return;
        }

        for (auto* obj : objects) {
            if (!obj || !obj->IsActive()) continue;

            auto* meshComp = obj->GetComponent<MeshComponent>();
            if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
                continue;

            uint32_t lodLevel = 0;
            auto mesh = ResolveObjectMesh(obj, meshComp, &lodLevel);
            if (!mesh || !mesh->IsValid()) continue;

            // ── 构建 RenderPacket ──
            RHI::RenderPacket pkt = {};

            // 复制世界矩阵
            const Mat4& worldMatrix = obj->GetTransform().GetWorldMatrix();
            std::memcpy(pkt.worldMatrix, worldMatrix.data, sizeof(float) * 16);

            // 资源句柄：首次提取时把网格副本注册进 SlotMap 并复用句柄，
            // 使 ExecuteRenderPackets 能解析到网格（此前恒为 Invalid 而
            // 被执行端整体跳过）。
            {
                const auto known = m_MeshHandles.find(mesh.get());
                if (known != m_MeshHandles.end()) {
                    pkt.meshHandle = known->second;
                } else if (m_MeshSlotMap->Size() < m_MeshSlotMap->Capacity()) {
                    const RHI::MeshHandle handle =
                        m_MeshSlotMap->Insert(*mesh);
                    m_MeshHandles[mesh.get()] = handle;
                    pkt.meshHandle = handle;
                } else {
                    continue; // slot map full: skip this object
                }
            }
            pkt.textureHandle = RHI::TextureHandle::Invalid();
            pkt.shaderHandle  = RHI::ShaderHandle::Invalid();

            // 从 MeshComponent 提取材质数据
            pkt.baseColor[0] = meshComp->m_Color.x;
            pkt.baseColor[1] = meshComp->m_Color.y;
            pkt.baseColor[2] = meshComp->m_Color.z;
            pkt.baseColor[3] = meshComp->m_Color.w;
            pkt.metallic     = meshComp->m_Metallic;
            pkt.roughness    = meshComp->m_Roughness;
            pkt.ao           = 1.0f;
            pkt.shininess    = meshComp->m_Shininess;
            pkt.specularStrength = meshComp->m_SpecularStrength;

            // Material snapshot: per-entity override wins over the
            // mesh-derived binding, exactly as in Render().
            {
                std::shared_ptr<const AssetImport::MeshMaterialBinding>
                    resolved = meshComp->GetMaterialOverride();
                if (!resolved) {
                    if (const auto gpu = ResolveObjectGpuMesh(obj, meshComp)) {
                        const auto bit =
                            m_MeshMaterialBindings.find(gpu->Key());
                        if (bit != m_MeshMaterialBindings.end())
                            resolved = bit->second;
                    }
                }
                if (resolved && resolved->firstMaterialAvailable) {
                    pkt.materialIndex = static_cast<int32_t>(
                        outExtraction.materials.size());
                    outExtraction.materials.push_back({resolved});
                }
            }

            // UV 偏移默认值
            pkt.uvOffset[0] = 0.0f;
            pkt.uvOffset[1] = 0.0f;
            pkt.uvOffset[2] = 1.0f;
            pkt.uvOffset[3] = 1.0f;

            // 排序键（默认不透明，深度基于摄像机距离平方）
            Vec3 objPos(
                worldMatrix.data[12],
                worldMatrix.data[13],
                worldMatrix.data[14]
            );
            Vec3 camPos = m_Camera ? GetViewPosition() : Vec3();
            Vec3 delta  = objPos - camPos;
            float depth = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
            pkt.sortKey  = RHI::SortKey::Make(false, 0, depth);
            pkt.layerMask = 0xFFFFFFFF;

            // Skinning snapshot: bone matrices frozen at extraction time
            // so ExecuteRenderPackets can deform exactly like Render().
            if (auto* skin = obj->GetComponent<SkinningComponent>()) {
                const auto& boneMatrices = skin->GetSkinningMatrices();
                if (skin->GetSkeleton() && skin->GetSkinnedMesh() &&
                    !boneMatrices.empty() &&
                    boneMatrices.size() <= kMaxShaderBones) {
                    RHI::SkinningSnapshot snapshot;
                    snapshot.skinnedMesh = skin->GetSkinnedMesh();
                    snapshot.boneMatrices = boneMatrices;
                    snapshot.morphSet = skin->GetMorphSet();
                    snapshot.morphCount = skin->GetMorphCount();
                    for (uint32_t t = 0; t < snapshot.morphCount; ++t)
                        snapshot.morphWeights[t] =
                            skin->GetMorphWeights()[t];
                    pkt.skinningIndex =
                        static_cast<int32_t>(outExtraction.skinning.size());
                    outExtraction.skinning.push_back(
                        std::move(snapshot));
                } else if (skin->GetMorphSet() &&
                           skin->GetMorphSet()->IsValid() &&
                           skin->GetMorphCount() > 0) {
                    // Morph-only snapshot (no skeleton): static mesh +
                    // morph weights frozen at extraction time.
                    RHI::SkinningSnapshot snapshot;
                    snapshot.staticMesh = mesh;
                    snapshot.morphSet = skin->GetMorphSet();
                    snapshot.morphCount = skin->GetMorphCount();
                    for (uint32_t t = 0; t < snapshot.morphCount; ++t)
                        snapshot.morphWeights[t] =
                            skin->GetMorphWeights()[t];
                    pkt.skinningIndex =
                        static_cast<int32_t>(outExtraction.skinning.size());
                    outExtraction.skinning.push_back(
                        std::move(snapshot));
                }
            }

            outExtraction.packets.push_back(pkt);
        }

        // 排序
        outExtraction.Sort();
    }

    void MeshRenderer::ExecuteRenderPackets(const RHI::SceneExtraction& extraction)
    {
        m_HiZCulled = 0;
        if (!m_Shader || (!m_Camera && !m_UseRawMatrices))
            return;

        m_Shader->Bind();

        // Snapshot packets carry no displacement data (no height-map
        // binding exists on this path): pin vertex displacement off
        // so stale program state from a live Render() cannot move
        // vertices outside the culling bounds below.
        m_Shader->SetInt("u_HasHeightMap", 0);
        m_Shader->SetFloat("u_DisplacementStrength", 0.0f);

        // Transmission pre-pass over the snapshot packets (same target
        // and exclusion rule as the live Render path).
        if (!m_TransmittingPass && NeedsTransmissionForExtraction(extraction)) {
            RenderTransmissionPassForExtraction(extraction);
            m_Shader->Bind();
        }
        if (!m_TransmittingPass && m_TransmissionReady && m_TransmissionFbo)
            BindTransmissionFrameTexture();

        const Mat4& projMatrix = GetProjectionMatrix();
        const Mat4& viewMatrix = GetViewMatrix();

        // Camera frustum planes for static-packet culling below
        // (reverse-Z clip convention, matching PerspectiveCamera).
        glm::mat4 projCull;
        std::memcpy(&projCull, projMatrix.data, sizeof(float) * 16);
        glm::mat4 viewCull;
        std::memcpy(&viewCull, viewMatrix.data, sizeof(float) * 16);
        const std::array<glm::vec4, 6> cameraPlanes =
            ExtractFrustumPlanes(projCull * viewCull, true);

        m_Shader->SetMat4("u_View",       viewMatrix.Data());
        m_Shader->SetMat4("u_Projection", projMatrix.Data());

        Vec3 viewPos = GetViewPosition();
        m_Shader->SetVec3("u_ViewPos",      &viewPos.x);
        m_Shader->SetVec3("u_AmbientColor", &m_AmbientColor.x);
        PinSamplerUnits(*m_Shader);
        m_Shader->SetInt("u_LightCount", (int)m_Lights.size());
        for (size_t li = 0; li < m_Lights.size() && li < 4; ++li) {
            auto& L = m_Lights[li];
            std::string si = std::to_string(li);
            m_Shader->SetVec3(("u_LightPos["+si+"]").c_str(), &L.position.x);
            m_Shader->SetVec3(("u_LightColor["+si+"]").c_str(), &L.color.x);
            m_Shader->SetFloat(("u_LightIntensity["+si+"]").c_str(), L.intensity);
        }

        // 阴影
        ApplyShadowUniforms(*m_Shader);
        m_Shader->SetFloat("u_Exposure", m_Exposure);

        // 遍历 RenderPackets
        for (const auto& pkt : extraction.packets) {
            // 跳过无效句柄的包（实际使用 Handle 时需从 SlotMap 获取资源）
            if (!pkt.meshHandle.IsValid())
                continue;

            // 从 MeshSlotMap 获取 Mesh 对象
            Mesh* mesh = m_MeshSlotMap ? m_MeshSlotMap->Get(pkt.meshHandle) : nullptr;
            if (!mesh) continue;
            if (m_TransmittingPass && pkt.materialIndex >= 0 &&
                pkt.materialIndex <
                    static_cast<int32_t>(extraction.materials.size()) &&
                IsTransmissiveBinding(
                    extraction.materials[static_cast<size_t>(pkt.materialIndex)]
                        .binding.get()))
                continue;

            // 上传/获取 RHI 资源
            auto meshShared = std::shared_ptr<Mesh>(mesh, [](Mesh*) {});
            uint64 gpuId = reinterpret_cast<uint64>(mesh);
            auto it = m_MeshCache_RHI.find(gpuId);
            if (it == m_MeshCache_RHI.end()) {
                gpuId = UploadMesh_RHI(meshShared);
                if (gpuId == 0) continue;
                it = m_MeshCache_RHI.find(gpuId);
                if (it == m_MeshCache_RHI.end()) continue;
            }

            const auto& cached = it->second;

            // 计算 MVP
            glm::mat4 modelGlm;
            std::memcpy(&modelGlm, pkt.worldMatrix, sizeof(float) * 16);
            glm::mat4 viewGlm;
            std::memcpy(&viewGlm, viewMatrix.data, sizeof(float) * 16);
            glm::mat4 projGlm;
            std::memcpy(&projGlm, projMatrix.data, sizeof(float) * 16);
            glm::mat4 mvp = projGlm * viewGlm * modelGlm;

            // Static-packet frustum culling: skinningIndex < 0 means
            // no snapshot deformation reaches this draw; the
            // upload-time bounds are exact for the rigid transform.
            if (pkt.skinningIndex < 0) {
                glm::vec3 centerW;
                float radius;
                MeshWorldSphere(modelGlm, cached.boundsMin,
                                cached.boundsMax, centerW, radius);
                if (SphereOutsideFrustum(centerW, radius, cameraPlanes))
                    continue;
                // Hi-Z 遮挡（与主 Render 通道同一回调；快照包同样使用
                // 上一帧深度，保守语义不变）。阴影/深度预 pass 不查：
                // 它们的视角与该金字塔不对应。
                if (m_HiZTest) {
                    HiZOcclusionInput hizInput;
                    if (ComputeHiZOcclusionInput(centerW, radius, viewGlm,
                                                 projGlm, &hizInput) &&
                        m_HiZTest(hizInput)) {
                        ++m_HiZCulled;
                        continue;
                    }
                }
            }

            m_Shader->SetMat4("u_Model", pkt.worldMatrix);
            m_Shader->SetMat4("u_MVP",   glm::value_ptr(mvp));

            glm::mat3 normalMat3 = glm::transpose(glm::inverse(glm::mat3(modelGlm)));
            glm::mat4 normalMat4(normalMat3);
            m_Shader->SetMat4("u_NormalMatrix", glm::value_ptr(normalMat4));

            m_Shader->SetVec4("u_ObjectColor", pkt.baseColor);
            m_Shader->SetInt("u_HasTexture", 0);
            m_Shader->SetFloat("u_Shininess", pkt.shininess);
            m_Shader->SetFloat("u_SpecularStrength", pkt.specularStrength);
            m_Shader->SetFloat("u_Roughness", pkt.roughness);
            m_Shader->SetFloat("u_Metallic", pkt.metallic);
            {
                static const float kZeroEmissive[3] = {0.0f, 0.0f, 0.0f};
                m_Shader->SetVec3("u_Emissive", kZeroEmissive);
                m_Shader->SetInt("u_UnlitMaterial", 0);
                {
                    static const float kSpecWhite[3] = {1.0f, 1.0f, 1.0f};
                    static const float kZero2[2] = {0.0f, 0.0f};
                    static const float kOne2[2] = {1.0f, 1.0f};
                    m_Shader->SetVec3("u_SpecularColor", kSpecWhite);
                    m_Shader->SetFloat("u_DielectricF0", 0.04f);
                    {
                        static const float kSheenZero[3] = {0.0f, 0.0f, 0.0f};
                        m_Shader->SetVec3("u_SheenColor", kSheenZero);
                    }
                    m_Shader->SetFloat("u_SheenRoughness", 0.0f);
                    m_Shader->SetFloat("u_AnisotropyStrength", 0.0f);
                    {
                        static const float kAnisoRot[2] = {1.0f, 0.0f};
                        m_Shader->SetVec2("u_AnisotropyRotation", kAnisoRot);
                    }
                    m_Shader->SetInt("u_HasAnisotropyMap", 0);
                    m_Shader->SetInt("u_AnisotropyUvSet", 0);
                    m_Shader->SetVec2("u_AnisoUvOffset", kZero2);
                    m_Shader->SetVec2("u_AnisoUvScale", kOne2);
                    m_Shader->SetFloat("u_AnisoUvRotation", 0.0f);
                    m_Shader->SetVec2("u_AnisoUvCenter", kZero2);
                    m_Shader->SetFloat("u_IridescenceFactor", 0.0f);
                    m_Shader->SetFloat("u_IridescenceIor", 1.3f);
                    m_Shader->SetFloat("u_IridescenceThicknessMin", 100.0f);
                    m_Shader->SetFloat("u_IridescenceThicknessMax", 400.0f);
                    m_Shader->SetInt("u_HasIridescenceMap", 0);
                    m_Shader->SetInt("u_HasIridescenceThicknessMap", 0);
                    m_Shader->SetInt("u_IridescenceUvSet", 0);
                    m_Shader->SetInt("u_IridescenceThickUvSet", 0);
                    m_Shader->SetVec2("u_IridescenceUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceUvCenter", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_IridescenceThickUvScale", kOne2);
                    m_Shader->SetFloat("u_IridescenceThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_IridescenceThickUvCenter", kZero2);
                    m_Shader->SetFloat("u_TransmissionFactor", 0.0f);
                    m_Shader->SetFloat("u_ThicknessFactor", 0.0f);
                    {
                        static const float kAttenWhite[3] = {1.0f, 1.0f, 1.0f};
                        m_Shader->SetVec3("u_AttenuationColor", kAttenWhite);
                    }
                    m_Shader->SetFloat("u_AttenuationDistance", 1e4f);
                    m_Shader->SetFloat("u_Ior", 1.5f);
                    m_Shader->SetInt("u_HasTransmissionFrame", 0);
                    m_Shader->SetInt("u_HasTransmissionMap", 0);
                    m_Shader->SetInt("u_HasThicknessMap", 0);
                    m_Shader->SetInt("u_TransmissionUvSet", 0);
                    m_Shader->SetInt("u_ThicknessUvSet", 0);
                    m_Shader->SetVec2("u_TransUvOffset", kZero2);
                    m_Shader->SetVec2("u_TransUvScale", kOne2);
                    m_Shader->SetFloat("u_TransUvRotation", 0.0f);
                    m_Shader->SetVec2("u_TransUvCenter", kZero2);
                    m_Shader->SetVec2("u_ThickUvOffset", kZero2);
                    m_Shader->SetVec2("u_ThickUvScale", kOne2);
                    m_Shader->SetFloat("u_ThickUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ThickUvCenter", kZero2);

                    m_Shader->SetInt("u_HasSheenColorMap", 0);
                    m_Shader->SetInt("u_HasSheenRoughnessMap", 0);
                    m_Shader->SetInt("u_SheenColorUvSet", 0);
                    m_Shader->SetInt("u_SheenRoughnessUvSet", 0);
                    m_Shader->SetVec2("u_SheenColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenColorUvCenter", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_SheenRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_SheenRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SheenRoughUvCenter", kZero2);
                    m_Shader->SetInt("u_DoubleSided", 1);
                    m_Shader->SetFloat("u_ClearcoatFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatRoughnessFactor", 0.0f);
                    m_Shader->SetFloat("u_ClearcoatNormalScale", 1.0f);
                    m_Shader->SetInt("u_HasClearcoatMap", 0);
                    m_Shader->SetInt("u_HasClearcoatRoughnessMap", 0);
                    m_Shader->SetInt("u_HasClearcoatNormalMap", 0);
                    m_Shader->SetInt("u_ClearcoatUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatRoughnessUvSet", 0);
                    m_Shader->SetInt("u_ClearcoatNormalUvSet", 0);
                    m_Shader->SetVec2("u_ClearcoatUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatRoughUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatRoughUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatRoughUvCenter", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvOffset", kZero2);
                    m_Shader->SetVec2("u_ClearcoatNormalUvScale", kOne2);
                    m_Shader->SetFloat("u_ClearcoatNormalUvRotation", 0.0f);
                    m_Shader->SetVec2("u_ClearcoatNormalUvCenter", kZero2);
                    m_Shader->SetInt("u_HasSpecularMap", 0);
                    m_Shader->SetInt("u_HasSpecularColorMap", 0);
                    m_Shader->SetInt("u_SpecularUvSet", 0);
                    m_Shader->SetInt("u_SpecularColorUvSet", 0);
                    m_Shader->SetVec2("u_SpecUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecUvCenter", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvOffset", kZero2);
                    m_Shader->SetVec2("u_SpecColorUvScale", kOne2);
                    m_Shader->SetFloat("u_SpecColorUvRotation", 0.0f);
                    m_Shader->SetVec2("u_SpecColorUvCenter", kZero2);
                }
                m_Shader->SetInt("u_HasMetallicRoughnessMap", 0);
                m_Shader->SetInt("u_HasOcclusionMap", 0);
                m_Shader->SetInt("u_HasEmissiveMap", 0);
            }

            ApplyLightProbe(*m_Shader,
                            Vec3(pkt.worldMatrix[12], pkt.worldMatrix[13],
                                 pkt.worldMatrix[14]));

            // Frozen material binding (override or mesh-derived) shades
            // snapshot packets exactly like live Render() draws.
            if (pkt.materialIndex >= 0 &&
                pkt.materialIndex <
                    static_cast<int32_t>(extraction.materials.size())) {
                if (const auto& bound = extraction
                        .materials[static_cast<size_t>(pkt.materialIndex)]
                        .binding)
                    ApplyMaterialBinding(*bound, *m_Shader);
            }

            // Skinned packets draw through the bone VAO with the
            // snapshot matrices (same 128-bone budget as Render()).
            bool drewSkinned = false;
            if (pkt.skinningIndex >= 0 &&
                pkt.skinningIndex <
                    static_cast<int32_t>(extraction.skinning.size())) {
                const auto& snapshot =
                    extraction.skinning[static_cast<size_t>(
                        pkt.skinningIndex)];
                if (snapshot.skinnedMesh && !snapshot.boneMatrices.empty() &&
                    snapshot.boneMatrices.size() <= kMaxShaderBones) {
                    const bool useMorph =
                        snapshot.morphSet && snapshot.morphSet->IsValid() &&
                        snapshot.morphCount > 0;
                    auto skinnedVao = useMorph
                        ? GetOrCreateMorphVao(*snapshot.skinnedMesh,
                                              *snapshot.morphSet)
                        : GetOrCreateSkinnedVao(*snapshot.skinnedMesh);
                    const uint32_t morphCount =
                        (useMorph && skinnedVao) ? snapshot.morphCount : 0;
                    if (!skinnedVao && useMorph)
                        skinnedVao =
                            GetOrCreateSkinnedVao(*snapshot.skinnedMesh);
                    if (skinnedVao) {
                        m_Shader->SetInt("u_SkinningEnabled", 1);
                        m_Shader->SetMat4Array(
                            "u_BoneMatrices",
                            snapshot.boneMatrices[0].Data(),
                            static_cast<uint32_t>(
                                snapshot.boneMatrices.size()));
                        m_Shader->SetInt("u_MorphCount",
                                         static_cast<int>(morphCount));
                        for (uint32_t t = 0; t < morphCount; ++t) {
                            m_Shader->SetFloat(
                                ("u_MorphWeights[" + std::to_string(t) + "]")
                                    .c_str(),
                                snapshot.morphWeights[t]);
                        }
                        if (useMorph && snapshot.morphSet)
                            BindMorphTangents(
                                snapshot.skinnedMesh.get(),
                                *snapshot.morphSet, *m_Shader);
                        else
                            m_Shader->SetInt("u_MorphTangentVertexCount", 0);
                        skinnedVao->Bind();
                        m_Context.DrawIndexed(skinnedVao);
                        EndSkinnedDraw(*m_Shader);
                        drewSkinned = true;
                    }
                }
            }
            if (!drewSkinned && pkt.skinningIndex >= 0 &&
                pkt.skinningIndex <
                    static_cast<int32_t>(extraction.skinning.size())) {
                const auto& snapshot =
                    extraction.skinning[static_cast<size_t>(
                        pkt.skinningIndex)];
                if (!snapshot.skinnedMesh && snapshot.staticMesh &&
                    snapshot.morphSet && snapshot.morphSet->IsValid() &&
                    snapshot.morphCount > 0) {
                    if (auto morphVao = GetOrCreateStaticMorphVao(
                            *snapshot.staticMesh, *snapshot.morphSet)) {
                        m_Shader->SetInt("u_SkinningEnabled", 0);
                        m_Shader->SetInt("u_MorphCount",
                                         static_cast<int>(snapshot.morphCount));
                        for (uint32_t t = 0; t < snapshot.morphCount; ++t) {
                            m_Shader->SetFloat(
                                ("u_MorphWeights[" + std::to_string(t) + "]")
                                    .c_str(),
                                snapshot.morphWeights[t]);
                        }
                        BindMorphTangents(snapshot.staticMesh.get(),
                                          *snapshot.morphSet, *m_Shader);
                        morphVao->Bind();
                        m_Context.DrawIndexed(morphVao);
                        EndSkinnedDraw(*m_Shader);
                        drewSkinned = true;
                    }
                }
            }
            if (drewSkinned) continue;

            // 绘制
            m_Context.DrawIndexed_RHI(cached.vertexArray);
        }

        m_Shader->Unbind();
    }

} // namespace Engine
