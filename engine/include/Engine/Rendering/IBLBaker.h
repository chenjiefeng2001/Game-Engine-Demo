#pragma once

/**
 * @file IBLBaker.h
 * @brief IBL (Image-Based Lighting) 环境光预计算。
 *
 * 核心算法：
 *   1. Irradiance Map: 对环境贴图做半球卷积，生成 32×32 立方体贴图（用于 PBR 漫反射）
 *   2. Prefiltered Environment Map: 对多级 roughness 级别做 specular lobe 卷积
 *   3. BRDF LUT: 2D 查找表，预积分 Cook-Torrance BRDF 的镜面响应
 *
 * 实现只落在 OpenGL 后端（本仓库的生产视口是 GL 4.6）；传入非 GL 工厂或
 * 没有当前 GL 上下文时 Initialize 返回 false，由调用方诚实回退到单 ambient
 * 项，而不是伪造 cubemap 或程序化渐变。
 */

#include "Engine/Types.h"
#include <memory>
#include <string>

struct GladGLContext;

namespace Engine {

    class IGraphicsFactory;
    class IRenderContext;
    class Shader;
    class Texture;

    namespace Rendering {

        struct IBLData {
            std::shared_ptr<Texture> irradianceMap;
            std::shared_ptr<Texture> prefilteredMap;
            std::shared_ptr<Texture> brdfLUT;
            std::string sourcePath;

            bool IsValid() const noexcept {
                return irradianceMap != nullptr &&
                       prefilteredMap != nullptr &&
                       brdfLUT != nullptr;
            }
        };

        struct IBLBakerConfig {
            uint32_t irradianceMapSize   = 32;
            uint32_t prefilteredMapSize  = 128;
            uint32_t prefilterMipLevels  = 4;
            uint32_t brdfLUTSize         = 256;
            uint32_t sampleCount         = 256;
        };

        class IBLBaker {
        public:
            IBLBaker();
            ~IBLBaker();

            IBLBaker(const IBLBaker&) = delete;
            IBLBaker& operator=(const IBLBaker&) = delete;

            /// Loads `hdrPath` (Radiance .hdr, float RGB), converts it to a
            /// cubemap, and compiles the bake shaders. Does not run the
            /// convolutions yet; call ComputeAll (or the three Compute* calls).
            bool Initialize(IGraphicsFactory& factory,
                            const std::string& hdrPath,
                            const IBLBakerConfig& config = {});

            void SetDrawCallSink(IRenderContext* sink) {
                m_DrawCallSink = sink;
            }
            bool ComputeAll();
            bool ComputeIrradianceMap();
            bool ComputePrefilteredMap();
            bool ComputeBRDFLUT();

            const IBLData& GetResult() const noexcept { return m_Result; }
            const IBLBakerConfig& GetConfig() const noexcept { return m_Config; }
            bool IsInitialized() const noexcept {
                return m_GL != nullptr && m_EnvironmentCube != 0;
            }
            bool IsComputed() const noexcept { return m_Result.IsValid(); }
            uint32_t EnvironmentSize() const noexcept { return m_EnvSize; }

            /// Native evidence seam: average linear RGB of the baked
            /// irradiance cube (mip 0, +X face). False when nothing is baked.
            bool ReadIrradianceAverageForTesting(float& outR, float& outG,
                                                 float& outB) const;

        private:
            bool EnsureShaders();
            bool CreateEnvironmentCube();
            bool Reset();
            void ReleaseGlObjects();

            IBLBakerConfig m_Config;
            IBLData m_Result;
            IGraphicsFactory* m_Factory = nullptr;
            GladGLContext* m_GL = nullptr;
            IRenderContext* m_DrawCallSink = nullptr;

            std::shared_ptr<Shader> m_EquirectShader;
            std::shared_ptr<Shader> m_IrradianceShader;
            std::shared_ptr<Shader> m_PrefilterShader;
            std::shared_ptr<Shader> m_BRDFShader;

            uint32_t m_Framebuffer = 0;
            uint32_t m_QuadVao = 0;
            uint32_t m_EquirectTexture = 0;
            uint32_t m_EnvironmentCube = 0;
            uint32_t m_EnvSize = 0;
            uint32_t m_EnvMipLevels = 0;
        };

    } // namespace Rendering
} // namespace Engine
