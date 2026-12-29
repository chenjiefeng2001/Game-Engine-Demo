#pragma once

/**
 * @file HiZPyramid.h
 * @brief GPU 最小深度金字塔（Hi-Z）生成组件 — 逐级 2x2 min 下采样
 *
 * 用途：从生产帧的深度纹理生成逐级金字塔，供遮挡剔除查询消费。
 *
 * 存储语义（9.214 修订，取代 9.211 的裸深度语义）：各级 texel 存
 * 的是**线性化前向深度**（-viewZ，世界单位），不是原始深度纹理值。
 * 理由：生产帧存在 normal-Z（EditorCamera 的 glm::perspective）与
 * reverse-Z（PerspectiveCamera）两种投影约定，原始深度无法统一
 * 比较；线性化后一律 min 下采样，消费者拿「最近前向深度」直接比，
 * 与约定无关。level 0 由深度纹理经 invProj 重建线性化；level 1
 * 对源纹理 4 tap 各线性化后取 min；level>=2 对上一级线性值直接
 * min。invProj 为空直接构建失败（不做裸深度回填）。
 *
 * 约定：
 *  - 各级尺寸为 ceil(w / 2^level)，保证整幅覆盖；边缘 tap 坐标钳到
 *    上一级边界（重复边缘值），min 语义不变。
 *  - 采样端用 texelFetch 精确取格，不依赖过滤/环绕模式。
 *  - 存储为 GL_R32F；若当前上下文不支持浮点颜色附件（FBO 不完整），
 *    BuildFromDepthTexture 返回 false 且 IsReady() 为 false，不降级。
 */

#include "Engine/Types.h"

#include <cstdint>
#include <utility>
#include <vector>

struct GladGLContext;

namespace Engine {
class IRenderContext;
namespace Rendering {

class HiZPyramid {
public:
    explicit HiZPyramid(GladGLContext& gl,
                        IRenderContext* drawCallSink = nullptr);
    ~HiZPyramid();

    HiZPyramid(const HiZPyramid&) = delete;
    HiZPyramid& operator=(const HiZPyramid&) = delete;

    /**
     * @brief 从深度纹理重建金字塔（尺寸变化时自动重分配纹理）
     * @param depthTexture 深度纹理 id（DEPTH_COMPONENT 家族，texelFetch.r 为深度值）
     * @param width/height 源深度纹理尺寸（像素）
     * @param invProjColumnMajor16 逆投影矩阵（列主序 16 floats），把深度
     *        重建为 view 空间前向深度；为空则失败。重建恒以
     *        ndcZ = 2*depth01-1 输入（GL 视口变换不变量）；无法由该
     *        投影表达的深度（如 ZO 相机清深度 0 的背景 texel）重建
     *        为 ≤0/NaN，着色器将其钳为极大值（视为无穷远），不污染 min。
     * @return true 表示各级全部生成完毕
     */
    bool BuildFromDepthTexture(uint32_t depthTexture, uint32_t width,
                               uint32_t height,
                               const float* invProjColumnMajor16);

    bool IsReady() const noexcept { return m_Ready; }

    /** level 0 纹理 id（0 = 未分配）；完整链路见 LevelTexture */
    uint32_t Texture() const noexcept {
        return m_LevelTextures.empty() ? 0 : m_LevelTextures[0];
    }

    /** 指定级纹理 id（越界时 0）。各级是独立纹理（非 mip 链单纹理）：
     *  目标驱动对 mutable 纹理非 0 级附件的完整性判定不可靠，独立
     *  纹理同时方便 CPU 逐级回读消费。 */
    uint32_t LevelTexture(uint32_t level) const noexcept {
        return level < m_LevelTextures.size() ? m_LevelTextures[level] : 0;
    }

    uint32_t Width() const noexcept { return m_Width; }
    uint32_t Height() const noexcept { return m_Height; }
    uint32_t LevelCount() const noexcept {
        return static_cast<uint32_t>(m_LevelSizes.size());
    }

    /** 级尺寸；level 越界时输出 0,0 */
    void LevelSize(uint32_t level, uint32_t* outWidth,
                   uint32_t* outHeight) const noexcept;

    /** ceil(w / 2^level)，最小 1 — 纯函数，供组件与测试共用 */
    static uint32_t LevelDim(uint32_t full, uint32_t level) noexcept;

    /** 直到 1x1 所需级数（含 level 0），上限 16 */
    static uint32_t LevelCountFor(uint32_t width, uint32_t height) noexcept;

    /**
     * @brief 选择覆盖 rect 的金字塔级：floor(log2(max(rectW,rectH)))
     * 钳到 [0, levelCount-1]。越粗的级 min 面越保守（更不易判遮挡）。
     */
    static uint32_t LevelForRect(uint32_t rectW, uint32_t rectH,
                                 uint32_t levelCount) noexcept;

    /**
     * @brief 查询某级矩形内「各 texel 最小前向深度」的最大值（子矩形回读）
     *
     * 遮挡判定（消费者侧）：被测 bounds 的最近前向深度 > 本返回值时，
     * 矩形内每个 texel 的现存最近表面都比该界更近 → 可判遮挡。
     * 矩形越界部分钳到级边界；空矩形/未就绪/级别越界返回 false。
     * @param level 级别；x/y/w/h 为该级 texel 坐标
     */
    bool QueryRectMaxMinDepth(uint32_t level, uint32_t x, uint32_t y,
                              uint32_t w, uint32_t h,
                              float* outMaxMin) const;

    /**
     * @brief 完整遮挡判定：NDC 矩形（y-up，与深度纹理 texel 行向一致）
     * → 像素矩形 → LevelForRect 选级 → 子矩形回读 →
     * nearestForwardDepth > 矩形内 max-of-min 时判遮挡。
     * 未就绪/空矩形返回 false（可见）。Application 回调经此唯一实现
     * （9.218 下沉前其数学在 Application::ProductionHiZOccluded）。
     */
    bool QueryOccluded(float nearestForwardDepth, float ndcMinX,
                       float ndcMinY, float ndcMaxX, float ndcMaxY) const;

private:
    bool EnsureResources();
    bool EnsureProgram();
    void ReleaseTexture();

    GladGLContext& m_GL;
    IRenderContext* m_DrawCallSink = nullptr;
    uint32_t m_Program = 0;
    uint32_t m_Vao = 0;
    uint32_t m_Fbo = 0;
    std::vector<uint32_t> m_LevelTextures;
    uint32_t m_Width = 0;
    uint32_t m_Height = 0;
    bool m_Ready = false;
    std::vector<std::pair<uint32_t, uint32_t>> m_LevelSizes;
};

} // namespace Rendering
} // namespace Engine
