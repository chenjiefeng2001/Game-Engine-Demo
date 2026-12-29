#pragma once

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/RHI/Handle.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/Core/RHI/RenderPacket.h"
#include "Engine/Core/RHI/VelocityHistory.h"
#include "Engine/Core/RHI/IRHIVertexArray.h"
#include "Engine/Core/RHI/IRHIVertexBuffer.h"
#include "Engine/Core/RHI/IRHIIndexBuffer.h"
#include "Engine/Rendering/ShadowMapper.h"
#include "Engine/Rendering/IBLBaker.h"
#include "Engine/Core/RHI/MeshGpuResource.h"
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>
#include <unordered_map>

namespace Engine {

namespace AssetImport { struct MeshMaterialBinding; }

    class Mesh;
    class MeshComponent;
    class OpenGLFramebuffer;
    class Shader;
    class PerspectiveCamera;
    class GameObject;
    class IGraphicsFactory;
    class IRenderContext;
    class PotentiallyVisibleSet;
    class ISceneGraph;
    class IPrimitiveBatch;
    namespace Rendering { class ShadowMapper; }
    class GBuffer;
    struct Frustum;

    /// 渲染模式
    enum class RenderMode : uint8 {
        Forward  = 0,   // 前向渲染 (直接光照)
        Deferred = 1,   // 延迟渲染 (G-Buffer + 光照通道)
        Default  = Forward,
    };

    /**
     * @brief 3D 网格渲染器 — 将 MeshComponent 渲染到屏幕
     *
     * 负责：
     *   1. 遍历场景中的 MeshComponent
     *   2. 管理 GPU 资源（VBO/IBO/VAO）
     *   3. 绑定 3D Shader 并设置光源、相机 uniform
     *   4. 提交绘制调用
     *
     * RHI 路径（v2）：使用 IRHIVertexArray/IRHIVertexBuffer/IRHIIndexBuffer，
     *   完全不依赖 OpenGL 具体类型，支持多后端。
     * 旧路径（v1）：使用 VertexArray/VertexBuffer/IndexBuffer（保留向后兼容）。
     */
    class MeshRenderer {
    public:
        MeshRenderer(IGraphicsFactory& factory, IRenderContext& context);
        ~MeshRenderer();

        void SetShader(std::shared_ptr<Shader> shader) { m_Shader = std::move(shader); }
        std::shared_ptr<Shader> GetShader() const { return m_Shader; }

        void SetCamera(PerspectiveCamera* camera) { m_Camera = camera; m_UseRawMatrices = false; }
        PerspectiveCamera* GetCamera() const { return m_Camera; }

        // P4-B C3: raw matrix camera (EditorCamera bridge)
        void SetCameraMatrices(const Mat4& view, const Mat4& proj, const Vec3& viewPos) {
            m_RawView = view;
            m_RawProj = proj;
            m_RawViewPos = viewPos;
            Mat4Multiply(m_RawProj, m_RawView, m_RawViewProj);
            m_UseRawMatrices = true;
        }
        bool IsUsingRawMatrices() const { return m_UseRawMatrices; }

        // P4-B C3: camera access helpers (raw or PerspectiveCamera)
        const Mat4& GetViewMatrix() const {
            if (m_UseRawMatrices) return m_RawView;
            return m_Camera ? m_Camera->GetViewMatrix() : m_RawView;
        }
        const Mat4& GetProjectionMatrix() const {
            if (m_UseRawMatrices) return m_RawProj;
            return m_Camera ? m_Camera->GetProjectionMatrix() : m_RawProj;
        }
        const float* GetViewProjectionMatrixPtr() const {
            if (m_UseRawMatrices) return m_RawViewProj.Data();
            return m_Camera ? m_Camera->GetViewProjectionMatrixPtr() : m_RawViewProj.Data();
        }
        Vec3 GetViewPosition() const {
            if (m_UseRawMatrices) return m_RawViewPos;
            return m_Camera ? m_Camera->GetPosition() : m_RawViewPos;
        }

        // ── 多光源 ──
        struct Light {
            Vec3  position  = {5, 10, 5};
            Vec3  color     = {1, 1, 1};
            float intensity = 1.0f;
        };

        void ClearLights() { m_Lights.clear(); }
        void AddLight(const Light& light) { if (m_Lights.size() < 4) m_Lights.push_back(light); }
        size_t GetLightCount() const { return m_Lights.size(); }
        Light& GetLight(size_t i) { return m_Lights[i]; }
        const std::vector<Light>& GetLights() const { return m_Lights; }

        // v1.50 light probes: baked captures feeding per-object nearest
        // probe sampling in the lit shader. Empty means no probe influence.
        struct LightProbeCapture {
            Vec3 position{0, 0, 0};
            float range = 0.0f;
            uint32_t colorTexture = 0;
        };
        void SetLightProbes(const std::vector<LightProbeCapture>& captures) {
            m_LightProbes = captures;
        }
        struct LightProbeSelection {
            const LightProbeCapture* best = nullptr;
            const LightProbeCapture* second = nullptr;
            float bestWeight = 0.0f;
            float secondWeight = 0.0f;
        };
        // Pure nearest-two selection with smoothstep-in-range weights;
        // shared by every color pass so sampling cannot drift between paths.
        static LightProbeSelection SelectLightProbes(
            const std::vector<LightProbeCapture>& captures,
            const Vec3& worldPosition);
        const std::vector<LightProbeCapture>& GetLightProbes() const {
            return m_LightProbes;
        }

        // ── 向后兼容的单光源接口 ──
        void SetLightPosition(const Vec3& pos)   { if (m_Lights.empty()) m_Lights.push_back({}); m_Lights[0].position = pos; }
        void SetLightColor(const Vec3& color)    { if (m_Lights.empty()) m_Lights.push_back({}); m_Lights[0].color = color; }
        void SetLightIntensity(float intensity)  { if (m_Lights.empty()) m_Lights.push_back({}); m_Lights[0].intensity = intensity; }
        void SetAmbientColor(const Vec3& color)  { m_AmbientColor = color; }
        // v1.57: filmic exposure for the Rendered view mode (u_Exposure).
        void SetExposure(float exposure) { m_Exposure = exposure; }
        float GetExposure() const { return m_Exposure; }

        const Vec3& GetLightPosition()  const { return m_Lights.empty() ? m_AmbientColor : m_Lights[0].position; }
        const Vec3& GetLightColor()     const { return m_Lights.empty() ? m_AmbientColor : m_Lights[0].color; }
        float       GetLightIntensity() const { return m_Lights.empty() ? 1.0f : m_Lights[0].intensity; }
        const Vec3& GetAmbientColor()   const { return m_AmbientColor; }

        // ── 世界坐标轴辅助（调试用）──
        struct AxisVert {
            Vec3 position;
            Vec3 color;
        };
        struct AxisMesh {
            std::vector<AxisVert> vertices;
            std::vector<uint32> indices;
        };

        static AxisMesh GenerateAxes(float length = 10.0f);
        static AxisMesh GenerateGrid(float size = 10.0f, int32 steps = 10);

        // ── 潜在可见集 (PVS) ──
        void SetPVS(const PotentiallyVisibleSet* pvs) { m_PVS = pvs; }
        const PotentiallyVisibleSet* GetPVS() const { return m_PVS; }

        // ── Hi-Z 遮挡查询（可选，主 Render 通道）──
        // 回调返回 true 表示该世界球被保守判定遮挡 → 跳过绘制。
        // 输入由渲染器在剔除点计算：最近前向深度（-viewZ，>0 在相机
        // 前方）与世界球投影的 NDC 矩形；像素换算/深度数据读取由
        // 回调实现方（Application）负责——渲染器是 RHI 层，不持有
        // GL 金字塔。pick 通道（RenderObjectIds）刻意不调用本回调：
        // 遮挡剔除会改变命中集。未设置时行为逐字节不变。
        struct HiZOcclusionInput {
            float nearestForwardDepth = 0.0f;
            float ndcMinX = -1.0f;
            float ndcMinY = -1.0f;
            float ndcMaxX = 1.0f;
            float ndcMaxY = 1.0f;
        };
        using HiZOcclusionTest =
            std::function<bool(const HiZOcclusionInput&)>;
        void SetHiZOcclusionTest(HiZOcclusionTest test) {
            m_HiZTest = std::move(test);
        }
        bool HasHiZOcclusionTest() const { return static_cast<bool>(m_HiZTest); }
        /// 上一次 Render/ExecuteRenderPackets 调用中被 Hi-Z 剔除的对象数
        uint32_t HiZCulledCount() const { return m_HiZCulled; }

        void RenderWithPVS(const std::vector<GameObject*>& objects,
                           const Vec3& cameraPos);

        void RenderBatched(const std::vector<GameObject*>& objects,
                           IPrimitiveBatch& batch);

        // ── 深度预渲染 (Depth Pre-Pass) ──
        void SetDepthShader(std::shared_ptr<Shader> shader) { m_DepthShader = std::move(shader); }
        void SetDepthPrePassEnabled(bool enable) { m_DepthPrePassEnabled = enable; }
        bool IsDepthPrePassEnabled() const { return m_DepthPrePassEnabled; }
        void RenderWithDepthPrePass(const std::vector<GameObject*>& objects);

        // ── 场景图管理 ──
        void SetSceneGraph(const ISceneGraph* sceneGraph) { m_SceneGraph = sceneGraph; }
        const ISceneGraph* GetSceneGraph() const { return m_SceneGraph; }
        void SetSceneGraphThreshold(uint32 threshold) { m_SGThreshold = threshold; }
        uint32 GetSceneGraphThreshold() const { return m_SGThreshold; }
        IPrimitiveBatch* GetBatch() const { return m_Batch.get(); }
        void RenderWithSceneGraph(const std::vector<GameObject*>& objects,
                                  const Frustum* frustum = nullptr,
                                  bool forceDepthPrePass = false);

        // ── 阴影映射 ──
        void SetShadowMapper(Rendering::ShadowMapper* sm) { m_ShadowMapper = sm; }
        Rendering::ShadowMapper* GetShadowMapper() { return m_ShadowMapper; }
        void SetShadowEnabled(bool enable) { m_ShadowEnabled = enable; }
        bool IsShadowEnabled() const { return m_ShadowEnabled; }
        void RenderShadowPass(const std::vector<GameObject*>& objects);

        // ── SSAO ──
        void SetSSAOEnabled(bool enable) { m_SSAOEnabled = enable; }
        bool IsSSAOEnabled() const { return m_SSAOEnabled; }
        void SetSSAOStrength(float strength) { m_SSAOStrength = strength; }

        // ── Image-based lighting (E2.3) ──
        /// Baked irradiance/prefilter/BRDF textures from IBLBaker. Passing
        /// nullptr (or a non-valid IBLData) keeps the honest single-ambient
        /// fallback instead of faking an environment.
        void SetIBL(const Rendering::IBLData* ibl) {
            m_IBL = (ibl && ibl->IsValid()) ? ibl : nullptr;
        }
        bool HasIBL() const { return m_IBL != nullptr && m_IBL->IsValid(); }
        void SetIBLIntensity(float intensity) { m_IBLIntensity = intensity; }
        float GetIBLIntensity() const { return m_IBLIntensity; }

        // ── 焦散 ──
        void SetCausticsEnabled(bool enable) { m_CausticsEnabled = enable; }
        bool IsCausticsEnabled() const { return m_CausticsEnabled; }
        void SetCausticStrength(float s) { m_CausticStrength = s; }

        // ── 渲染模式 ──
        void SetRenderMode(RenderMode mode) { m_RenderMode = mode; }
        RenderMode GetRenderMode() const { return m_RenderMode; }
        bool IsDeferred() const { return m_RenderMode == RenderMode::Deferred; }

        // ── GBuffer ──
        void SetGBuffer(GBuffer* gbuf) { m_GBuffer = gbuf; }
        GBuffer* GetGBuffer() const { return m_GBuffer; }
        void RenderDeferred(const std::vector<GameObject*>& objects,
                            std::shared_ptr<Shader> lightShader);

        // ── Mesh LOD selection (9.318) ──
        void SetLODEnabled(bool enable) { m_LODEnabled = enable; }
        bool IsLODEnabled() const { return m_LODEnabled; }
        /// bias > 1 keeps higher detail farther away; invalid values rejected.
        void SetLODBias(float bias) {
            if (std::isfinite(bias) && bias > 0.0f) m_LODBias = bias;
        }
        float GetLODBias() const { return m_LODBias; }
        static constexpr uint32_t kMaxTrackedLOD = 16;
        /// Number of instances drawn at @p level during the last Render().
        uint32_t GetLastLODCount(uint32_t level) const {
            return level < kMaxTrackedLOD ? m_LastLODCounts[level] : 0u;
        }

        // ── MeshRenderer-level instancing (9.317) ──
        // Eligible static objects sharing one mesh/material are collapsed
        // into a single DrawIndexedInstanced call when the context supports
        // real instanced drawing.
        void SetInstancingEnabled(bool enable) { m_InstancingEnabled = enable; }
        bool IsInstancingEnabled() const { return m_InstancingEnabled; }
        /// Per-invocation counters reset at the start of Render(),
        /// RenderShadowPass(), RenderWithDepthPrePass(), RenderObjectIds()
        /// and RenderVelocity(). Depth prepass pass 1, shadow cascades,
        /// Object-ID and velocity passes batch static meshes (9.329/9.330);
        /// the prepass colour pass remains per-object.
        uint32_t GetLastInstancedBatchCount() const { return m_LastInstancedBatches; }
        uint32_t GetLastInstancedInstanceCount() const { return m_LastInstancedInstances; }

        // ── 主渲染入口 ──
        void Render(const std::vector<GameObject*>& objects);

        /// VP3: draw each mesh Entity ID into the bound Object-ID attachment
        /// using the supplied pick shader (u_MVP + u_EntityID). Static meshes
        /// sharing a GPU resource batch into DrawIndexedInstanced with the
        /// per-instance ID stream (binding 7, 9.330).
        uint32_t RenderObjectIds(const std::vector<GameObject*>& objects,
                                 std::shared_ptr<Shader> shader);

        /// TAA velocity pass (9.310): draws screen-space velocity
        /// (currUV - prevUV) for every visible static mesh with the given
        /// shader (u_Model/u_PrevModel/u_CurrViewProj/u_PrevViewProj are
        /// set here). Maintains the per-entity previous-model history:
        /// first frame, scene reset or hidden->visible yields zero
        /// velocity. Both matrices must be UNJITTERED. Static meshes sharing
        /// one GPU resource batch with per-instance current/previous models
        /// (bindings 6/8, 9.330).
        uint32_t RenderVelocity(const std::vector<GameObject*>& objects,
                                std::shared_ptr<Shader> shader,
                                const Mat4& currUnjitteredViewProj,
                                const Mat4& prevUnjitteredViewProj);

        /// Clears the velocity history (scene switch / load).
        void ResetVelocityHistory() { m_VelocityHistory.Reset(); }

        // ═══════════════════════════════════════════════
        // 【RHI v2 新路径】
        // ═══════════════════════════════════════════════

        /** 启用/禁用 RHI 渲染路径 */
        void SetRHIEnabled(bool enable) { m_RHIEnabled = enable; }
        bool IsRHIEnabled() const { return m_RHIEnabled; }

        /**
         * @brief 使用 RHI 路径渲染主场景
         * @param objects 物体列表
         */
        void Render_RHI(const std::vector<GameObject*>& objects);

        // ═══════════════════════════════════════════════
        // 【v3 提取+执行分离】
        // ═══════════════════════════════════════════════

        /// 设置渲染中使用的槽位映射（必须在使用 ExtractScene 前设置）
        void SetMeshSlotMap(RHI::MeshSlotMap* map) { m_MeshSlotMap = map; }
        void SetTextureSlotMap(RHI::TextureSlotMap* map) { m_TextureSlotMap = map; }

        /**
         * @brief 从 GameObject 列表中提取渲染数据包到 SceneExtraction
         * @param objects 物体列表
         * @param outExtraction 输出提取结果
         *
         * 此方法不绑定任何 shader / 不产生任何 glDraw 调用。
         * 纯粹从 ECS 中拷贝变换矩阵和材质信息。
         */
        void ExtractScene(const std::vector<GameObject*>& objects,
                          RHI::SceneExtraction& outExtraction);

        /**
         * @brief 执行提取后的渲染数据包
         * @param extraction 由 ExtractScene 填充的提取结果
         *
         * 遍历 packets，绑定 shader 并发出 DrawIndexed 调用。
         * 可在线程安全的情况下调用（此时 packets 是只读快照）。
         */
        void ExecuteRenderPackets(const RHI::SceneExtraction& extraction);

        /// P6-1B B5-G3: attach/detach the resolved Material/Texture binding
        /// for a mesh GPU resource (key comes from MeshGpuResource::Key()).
        void SetMeshMaterialBinding(
            const MeshGpuResourceKey& key,
            std::shared_ptr<const AssetImport::MeshMaterialBinding> binding);
        void ClearMeshMaterialBindings();
        std::shared_ptr<const AssetImport::MeshMaterialBinding>
        GetMeshMaterialBindingForTesting(const MeshGpuResourceKey& key) const;

        /// P6-1B B5-G4: runtime upload/registration seam. Uploads (or reuses)
        /// the GPU mesh for a runtime asset identity and returns the resource.
        std::shared_ptr<const MeshGpuResource> EnsureGpuMesh(
            const std::shared_ptr<Mesh>& mesh, uint64_t assetIdentity);

        /// Drops the material binding and invalidates the GPU mesh for this key.
        /// Requires a current GL context on the cache owner thread.
        bool RemoveMeshGpuResource(const MeshGpuResourceKey& key);

        size_t GpuMeshCountForTesting() const { return m_GpuMeshCache.Size(); }

    private:
        const PotentiallyVisibleSet* m_PVS = nullptr;
        HiZOcclusionTest m_HiZTest;
        uint32_t m_HiZCulled = 0;
        std::unique_ptr<IPrimitiveBatch> m_Batch;
        /// Per-entity previous model matrices for the velocity pass.
        /// (MeshRenderer lives in Engine, the helper in Engine::RHI.)
        RHI::VelocityHistory m_VelocityHistory;

        void InitFullscreenQuad();
        void RenderFullscreenQuad();

        // ── 深度预渲染 ──
        std::shared_ptr<Shader> m_DepthShader;
        bool m_DepthPrePassEnabled = true;

        // ── 场景图 ──
        const ISceneGraph* m_SceneGraph = nullptr;
        uint32 m_SGThreshold = 50;

        // ── 阴影 ──
        Rendering::ShadowMapper* m_ShadowMapper = nullptr;
        bool m_ShadowEnabled = false;

        // ── SSAO ──
        bool m_SSAOEnabled = false;
        float m_SSAOStrength = 1.0f;
        std::shared_ptr<class Shader> m_SSAOShader;
        uint32 m_SSAOFBO = 0, m_SSAOTex = 0;

        // ── Image-based lighting (E2.3) ──
        const Rendering::IBLData* m_IBL = nullptr;
        float m_IBLIntensity = 1.0f;

        // ── 焦散 ──
        bool m_CausticsEnabled = false;
        float m_CausticStrength = 0.3f;

        // ── 延迟渲染 ──
        RenderMode m_RenderMode = RenderMode::Forward;
        GBuffer*   m_GBuffer = nullptr;
        std::shared_ptr<Shader> m_GeomShader;

        // ── Transmission pre-pass (KHR_materials_transmission) ──
        std::unique_ptr<OpenGLFramebuffer> m_TransmissionFbo;
        bool m_TransmittingPass = false;
        bool m_TransmissionReady = false;

        // ── 统计 ──
        mutable uint32 m_LastTotalObjects = 0;
        mutable uint32 m_LastVisibleObjects = 0;
        bool m_InstancingEnabled = true;
        uint32_t m_LastInstancedBatches = 0;
        uint32_t m_LastInstancedInstances = 0;
        bool m_LODEnabled = true;
        float m_LODBias = 1.0f;
        std::array<uint32_t, kMaxTrackedLOD> m_LastLODCounts{};

        // ════════════════════════════════════
        // v1 旧路径 GPU 资源（向后兼容）
        // ════════════════════════════════════

        /**
         * @brief 为 Mesh 创建或获取旧路径 GPU 资源
         */
        // P6-1B B5-G2: identity-based GPU mesh cache (replaces pointer-key cache)
        void ApplyMeshMaterialBinding(const MeshGpuResource& resource,
                                    class Shader& shader,
                                    uint32_t spanMaterialIndex = 0xFFFFFFFFu);

        /// Binds an explicit material override for one entity. Used before the
        /// span loop so the per-entity Material asset wins over the mesh's
        /// imported per-slot materials.
        void ApplyMaterialBinding(
            const AssetImport::MeshMaterialBinding& binding, class Shader& shader,
            uint32_t spanMaterialIndex = 0xFFFFFFFFu);

        // Transmission pre-pass helpers: resolve the effective material
        // binding for an object (override wins, else mesh binding).
        std::shared_ptr<const AssetImport::MeshMaterialBinding>
        ResolveMaterialBindingForObject(GameObject* obj);
        bool IsTransmissiveBinding(
            const AssetImport::MeshMaterialBinding* binding) const;
        bool NeedsTransmission(const std::vector<GameObject*>& objects);
        bool RenderTransmissionPass(const std::vector<GameObject*>& objects);
        bool NeedsTransmissionForExtraction(
            const RHI::SceneExtraction& extraction);
        bool RenderTransmissionPassForExtraction(
            const RHI::SceneExtraction& extraction);
        void BindTransmissionFrameTexture();

        // ── Mesh LOD resolution helpers (9.318) ──
        std::shared_ptr<Mesh> ResolveObjectMesh(GameObject* obj,
                                                MeshComponent* mc,
                                                uint32_t* outLOD = nullptr);
        std::shared_ptr<const MeshGpuResource> ResolveObjectGpuMesh(
            GameObject* obj, MeshComponent* mc, uint32_t* outLOD = nullptr);

        // v1.50: binds the nearest baked probe atlas (unit 8) and sets the
        // smooth range falloff weight for one object; no probe in range
        // disables the shader branch.
        void ApplyLightProbe(class Shader& shader, const Vec3& worldPosition);

        // Binds the shadow depth map (unit 3) and cascade-0 uniforms for
        // the 3d_lit shader; disables the branch when shadows are off or
        // no valid mapper/texture is attached.
        void ApplyShadowUniforms(class Shader& shader);
        /// Pins sampler uniforms with no engine-set unit to distinct units.
        void PinSamplerUnits(class Shader& shader);

        std::shared_ptr<const MeshGpuResource> GetOrCreateGpuMesh(
            const std::shared_ptr<Mesh>& mesh, uint64_t assetIdentity = 0);

        // S3 skinned draw cache: bone-attributed VAOs keyed by the
        // SkinnedMesh identity (kept alive by the owning component).
        std::shared_ptr<class VertexArray> GetOrCreateSkinnedVao(
            const class SkinnedMesh& skinnedMesh);
        std::unordered_map<const class SkinnedMesh*,
                           std::shared_ptr<class VertexArray>>
            m_SkinnedVertexArrays;

        // Morph VAO cache: skinned layout + per-target delta buffers
        // (loc6..), keyed by (mesh, morph set) identity.
        std::shared_ptr<class VertexArray> GetOrCreateMorphVao(
            const class SkinnedMesh& skinnedMesh,
            const class MorphSet& morphs);
        std::map<std::pair<const class SkinnedMesh*, const class MorphSet*>,
                 std::shared_ptr<class VertexArray>>
            m_MorphVertexArrays;

        // Shared skinned-draw setup for every pass: validates the
        // binding (skeleton + mesh, <=64 bones), uploads bone matrices
        // and morph weights, binds the (morph) VAO. Returns the VAO to
        // draw or nullptr when the static path should be used. Caller
        // must EndSkinnedDraw(shader) after drawing.
        std::shared_ptr<class VertexArray> BeginSkinnedDraw(
            class SkinningComponent* skin, class Shader& shader);
        void EndSkinnedDraw(class Shader& shader);

        // Morph tangent deltas ride an SSBO (binding 5) because every
        // vertex-attribute location is taken; created lazily by the
        // morph VAO builders, bound per draw by the Begin helpers and
        // the snapshot executor.
        void EnsureMorphTangentSsbo(const void* meshKey,
                                    const class MorphSet& morphs);
        void BindMorphTangents(const void* meshKey,
                               const class MorphSet& morphs,
                               class Shader& shader);
        std::map<std::pair<const void*, const void*>,
                 std::shared_ptr<class VertexBuffer>>
            m_MorphTangentSsboBuffers;

        // Static (unskinned) morph draw: morph VAO keyed by
        // (Mesh, MorphSet); Begin sets morph uniforms + binds.
        std::shared_ptr<class VertexArray> GetOrCreateStaticMorphVao(
            const class Mesh& mesh, const class MorphSet& morphs);
        std::map<std::pair<const class Mesh*, const class MorphSet*>,
                 std::shared_ptr<class VertexArray>>
            m_StaticMorphVertexArrays;
        std::shared_ptr<class VertexArray> BeginStaticMorphDraw(
            class MeshComponent* meshComp, class SkinningComponent* skin,
            class Shader& shader);
        MeshGpuCache m_GpuMeshCache;
        std::unordered_map<MeshGpuResourceKey,
                           std::shared_ptr<const AssetImport::MeshMaterialBinding>,
                           MeshGpuResourceKeyHash>
            m_MeshMaterialBindings;

        /// Release all GPU mesh resources. Requires a current GL context on
        /// the owner thread (returns false otherwise). Shutdown calls this
        /// while the runtime context is current.
        bool ClearGpuResources();

        // ════════════════════════════════════
        // v2 RHI 新路径 GPU 资源
        // ════════════════════════════════════

        /**
         * @brief 为 Mesh 创建或获取 RHI GPU 资源
         * @return RHI 资源哈希键
         */
        uint64 UploadMesh_RHI(const std::shared_ptr<Mesh>& mesh);

        struct CachedMeshData_RHI {
            std::shared_ptr<RHI::IRHIVertexBuffer> vertexBuffer;
            std::shared_ptr<RHI::IRHIIndexBuffer>  indexBuffer;
            std::shared_ptr<RHI::IRHIVertexArray>   vertexArray;
            uint32 indexCount = 0;
            // Local vertex bounds at upload time (snapshot culling).
            Vec3 boundsMin = {0.0f, 0.0f, 0.0f};
            Vec3 boundsMax = {0.0f, 0.0f, 0.0f};
        };
        std::unordered_map<uint64, CachedMeshData_RHI> m_MeshCache_RHI;

    private:
        IGraphicsFactory& m_Factory;
        IRenderContext& m_Context;
        std::shared_ptr<Shader> m_Shader;
        PerspectiveCamera* m_Camera = nullptr;

        // P4-B C3: raw matrix camera support
        bool m_UseRawMatrices = false;
        Mat4 m_RawView{};
        Mat4 m_RawProj{};
        Mat4 m_RawViewProj{};
        Vec3 m_RawViewPos = {0, 0, 5};

        Vec3  m_AmbientColor  = {0.15f, 0.15f, 0.20f};
        float m_Exposure = 1.0f;
        std::vector<Light> m_Lights;
        std::vector<LightProbeCapture> m_LightProbes;

        bool m_RHIEnabled = false;

        // ── v3 SplotMap 指针（由外部设置，不拥有所有权） ──
        RHI::MeshSlotMap*    m_MeshSlotMap    = nullptr;
        RHI::TextureSlotMap* m_TextureSlotMap = nullptr;
        // ExtractScene mesh->handle registry: first extraction copies the
        // mesh into the slot map; later edits to the source mesh are not
        // re-registered (legacy path; production uses Render()).
        std::unordered_map<Mesh*, RHI::MeshHandle> m_MeshHandles;
    };

} // namespace Engine
