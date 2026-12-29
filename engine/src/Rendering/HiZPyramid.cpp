/**
 * @file HiZPyramid.cpp
 * @brief GPU 最小深度金字塔生成实现 — 全屏三角形 + texelFetch 下采样
 */

#include "Engine/Rendering/HiZPyramid.h"
#include "Engine/Core/IRenderContext.h"

#include "Engine/Core/Log.h"
#include "Engine/OpenGL/OpenGLContext.h"

#include <algorithm>
#include <cmath>

namespace {
Engine::Logger s_Log("HiZPyramid");

constexpr const char* kVertexShader = R"GLSL(
#version 460 core
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

// u_Mode: 0 = 线性化单 tap（level 0）；1 = 线性化 4 tap 后 min
// （level 1，源为深度纹理）；2 = 直接 min（level>=2，源为上一级
// 线性值）。texelFetch 精确取格避免过滤/环绕语义；边缘坐标钳到
// 源尺寸内。线性化：深度纹理 texel 中心 NDC 经 u_InvProj 重建
// view 空间，取前向深度 -viewZ（约定无关，见头文件 9.214 修订）。
constexpr const char* kFragmentShader = R"GLSL(
#version 460 core
uniform sampler2D u_Src;
uniform int u_Mode;
uniform ivec2 u_PrevSize;
uniform ivec2 u_SrcSize;
uniform mat4 u_InvProj;
out float o_Depth;

float Linearize(ivec2 p) {
    float d = texelFetch(u_Src, p, 0).r;
    vec2 ndcXY = (vec2(p) + vec2(0.5)) / vec2(u_SrcSize) * 2.0 - vec2(1.0);
    // GL 视口变换恒有 depth01 = ndcZ*0.5+0.5（ZO/NO 区别在矩阵本身），
    // 故 nz = 2d-1 普适。超出该投影 NDC 范围的深度（如某些相机清深度
    // 背景 texel）逆重建为 <=0/NaN，钳为极大前向深度（视为无穷远）。
    float nz = d * 2.0 - 1.0;
    vec4 view = u_InvProj * vec4(ndcXY, nz, 1.0);
    float fwd = -(view.z / view.w);
    if (!(fwd > 0.0)) return 1e9;
    return fwd;
}

float FetchClampedLin(ivec2 p) {
    p = clamp(p, ivec2(0), u_PrevSize - ivec2(1));
    return Linearize(p);
}

float FetchClampedRaw(ivec2 p) {
    p = clamp(p, ivec2(0), u_PrevSize - ivec2(1));
    return texelFetch(u_Src, p, 0).r;
}

void main() {
    ivec2 pos = ivec2(gl_FragCoord.xy);
    if (u_Mode == 0) {
        o_Depth = FetchClampedLin(pos);
    } else {
        ivec2 base = pos * 2;
        float m = (u_Mode == 1) ? FetchClampedLin(base) : FetchClampedRaw(base);
        float v1 = (u_Mode == 1) ? FetchClampedLin(base + ivec2(1, 0))
                                 : FetchClampedRaw(base + ivec2(1, 0));
        float v2 = (u_Mode == 1) ? FetchClampedLin(base + ivec2(0, 1))
                                 : FetchClampedRaw(base + ivec2(0, 1));
        float v3 = (u_Mode == 1) ? FetchClampedLin(base + ivec2(1, 1))
                                 : FetchClampedRaw(base + ivec2(1, 1));
        m = min(m, v1);
        m = min(m, v2);
        m = min(m, v3);
        o_Depth = m;
    }
}
)GLSL";

uint32_t CompileStage(GladGLContext& gl, uint32_t stage, const char* source) {
    const uint32_t shader = gl.CreateShader(stage);
    if (shader == 0) return 0;
    gl.ShaderSource(shader, 1, &source, nullptr);
    gl.CompileShader(shader);
    GLint ok = GL_FALSE;
    gl.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok != GL_TRUE) {
        char log[2048] = {0};
        GLsizei len = 0;
        gl.GetShaderInfoLog(shader, sizeof(log), &len, log);
        s_Log.Error("HiZPyramid shader compile failed: {}", log);
        gl.DeleteShader(shader);
        return 0;
    }
    return shader;
}

} // namespace

namespace Engine {
namespace Rendering {

HiZPyramid::HiZPyramid(GladGLContext& gl, IRenderContext* drawCallSink)
    : m_GL(gl), m_DrawCallSink(drawCallSink) {}

HiZPyramid::~HiZPyramid() {
    for (uint32_t tex : m_LevelTextures) {
        if (tex != 0) m_GL.DeleteTextures(1, &tex);
    }
    if (m_Fbo != 0) m_GL.DeleteFramebuffers(1, &m_Fbo);
    if (m_Vao != 0) m_GL.DeleteVertexArrays(1, &m_Vao);
    if (m_Program != 0) m_GL.DeleteProgram(m_Program);
}

uint32_t HiZPyramid::LevelDim(uint32_t full, uint32_t level) noexcept {
    if (full == 0) return 0;
    const uint32_t shifted = level >= 31 ? 0 : (full >> level);
    const uint32_t hasRemainder = (level < 31 && (full & ((1u << level) - 1u)) != 0) ? 1u : 0u;
    return std::max(1u, shifted + hasRemainder);
}

uint32_t HiZPyramid::LevelCountFor(uint32_t width, uint32_t height) noexcept {
    uint32_t levels = 1;
    uint32_t w = std::max(1u, width);
    uint32_t h = std::max(1u, height);
    while ((w > 1 || h > 1) && levels < 16) {
        w = LevelDim(w, 1);
        h = LevelDim(h, 1);
        ++levels;
    }
    return levels;
}

uint32_t HiZPyramid::LevelForRect(uint32_t rectW, uint32_t rectH,
                                  uint32_t levelCount) noexcept {
    if (levelCount == 0) return 0;
    uint32_t v = std::max(rectW, rectH);
    uint32_t level = 0;
    while (v > 1) {
        v >>= 1;
        ++level;
    }
    return std::min(level, levelCount - 1);
}

bool HiZPyramid::QueryRectMaxMinDepth(uint32_t level, uint32_t x, uint32_t y,
                                      uint32_t w, uint32_t h,
                                      float* outMaxMin) const {
    if (!m_Ready || !outMaxMin) return false;
    uint32_t lw = 0, lh = 0;
    LevelSize(level, &lw, &lh);
    if (lw == 0 || lh == 0) return false;

    const uint32_t x0 = std::min(x, lw);
    const uint32_t y0 = std::min(y, lh);
    const uint32_t x1 = std::min(x + w, lw);
    const uint32_t y1 = std::min(y + h, lh);
    if (x1 <= x0 || y1 <= y0) return false;

    const uint32_t cw = x1 - x0;
    const uint32_t ch = y1 - y0;
    std::vector<float> texels(static_cast<size_t>(cw) * ch);
    m_GL.GetTextureSubImage(
        m_LevelTextures[level], 0, static_cast<GLint>(x0),
        static_cast<GLint>(y0), 0, static_cast<GLsizei>(cw),
        static_cast<GLsizei>(ch), 1, GL_RED, GL_FLOAT,
        static_cast<GLsizei>(texels.size() * sizeof(float)), texels.data());
    if (m_GL.GetError() != GL_NO_ERROR) return false;

    float mx = texels[0];
    for (float v : texels) mx = std::max(mx, v);
    *outMaxMin = mx;
    return true;
}

bool HiZPyramid::QueryOccluded(float nearestForwardDepth, float ndcMinX,
                               float ndcMinY, float ndcMaxX,
                               float ndcMaxY) const {
    if (!m_Ready || m_Width == 0 || m_Height == 0) return false;

    // NDC [-1,1] (y up) -> pixels (y up, matching the framebuffer /
    // texture orientation the pyramid was built from).
    const int32_t px0 = std::max(
        0, std::min(static_cast<int32_t>(m_Width),
                    static_cast<int32_t>(
                        std::floor((ndcMinX + 1.0f) * 0.5f *
                                   static_cast<float>(m_Width)))));
    const int32_t py0 = std::max(
        0, std::min(static_cast<int32_t>(m_Height),
                    static_cast<int32_t>(
                        std::floor((ndcMinY + 1.0f) * 0.5f *
                                   static_cast<float>(m_Height)))));
    const int32_t px1 = std::max(
        0, std::min(static_cast<int32_t>(m_Width),
                    static_cast<int32_t>(
                        std::ceil((ndcMaxX + 1.0f) * 0.5f *
                                  static_cast<float>(m_Width)))));
    const int32_t py1 = std::max(
        0, std::min(static_cast<int32_t>(m_Height),
                    static_cast<int32_t>(
                        std::ceil((ndcMaxY + 1.0f) * 0.5f *
                                  static_cast<float>(m_Height)))));
    if (px1 <= px0 || py1 <= py0) return false;

    const uint32_t level = LevelForRect(static_cast<uint32_t>(px1 - px0),
                                        static_cast<uint32_t>(py1 - py0),
                                        LevelCount());
    const int32_t scale = 1 << level;
    const uint32_t tx0 = static_cast<uint32_t>(px0 / scale);
    const uint32_t ty0 = static_cast<uint32_t>(py0 / scale);
    // NB: lower bound is tx0+1 (texel units) — px0+1 here would blow
    // the rect up to pixel width and pollute the query with background.
    const uint32_t tx1 = static_cast<uint32_t>(
        std::max(static_cast<int32_t>(tx0) + 1, (px1 + scale - 1) / scale));
    const uint32_t ty1 = static_cast<uint32_t>(
        std::max(static_cast<int32_t>(ty0) + 1, (py1 + scale - 1) / scale));

    float maxMin = 0.0f;
    if (!QueryRectMaxMinDepth(level, tx0, ty0, tx1 - tx0, ty1 - ty0,
                              &maxMin)) {
        return false;
    }
    // Strictly behind every stored nearest surface in the rect ->
    // occluded. Equality (touching the occluder) stays visible.
    return nearestForwardDepth > maxMin;
}

void HiZPyramid::LevelSize(uint32_t level, uint32_t* outWidth,
                           uint32_t* outHeight) const noexcept {
    uint32_t w = 0, h = 0;
    if (level < m_LevelSizes.size()) {
        w = m_LevelSizes[level].first;
        h = m_LevelSizes[level].second;
    }
    if (outWidth) *outWidth = w;
    if (outHeight) *outHeight = h;
}

bool HiZPyramid::EnsureProgram() {
    if (m_Program != 0) return true;
    const uint32_t vs = CompileStage(m_GL, GL_VERTEX_SHADER, kVertexShader);
    const uint32_t fs = CompileStage(m_GL, GL_FRAGMENT_SHADER, kFragmentShader);
    if (vs == 0 || fs == 0) {
        if (vs) m_GL.DeleteShader(vs);
        if (fs) m_GL.DeleteShader(fs);
        return false;
    }
    m_Program = m_GL.CreateProgram();
    m_GL.AttachShader(m_Program, vs);
    m_GL.AttachShader(m_Program, fs);
    m_GL.LinkProgram(m_Program);
    m_GL.DeleteShader(vs);
    m_GL.DeleteShader(fs);
    GLint ok = GL_FALSE;
    m_GL.GetProgramiv(m_Program, GL_LINK_STATUS, &ok);
    if (ok != GL_TRUE) {
        char log[2048] = {0};
        GLsizei len = 0;
        m_GL.GetProgramInfoLog(m_Program, sizeof(log), &len, log);
        s_Log.Error("HiZPyramid program link failed: {}", log);
        m_GL.DeleteProgram(m_Program);
        m_Program = 0;
        return false;
    }
    return true;
}

bool HiZPyramid::EnsureResources() {
    if (m_Fbo == 0) {
        m_GL.GenFramebuffers(1, &m_Fbo);
        if (m_Fbo == 0) return false;
    }
    if (m_Vao == 0) {
        m_GL.GenVertexArrays(1, &m_Vao);
        if (m_Vao == 0) return false;
    }
    return true;
}

void HiZPyramid::ReleaseTexture() {
    for (uint32_t tex : m_LevelTextures) {
        if (tex != 0) m_GL.DeleteTextures(1, &tex);
    }
    m_LevelTextures.clear();
    m_Width = 0;
    m_Height = 0;
    m_Ready = false;
    m_LevelSizes.clear();
}

bool HiZPyramid::BuildFromDepthTexture(uint32_t depthTexture, uint32_t width,
                                       uint32_t height,
                                       const float* invProjColumnMajor16) {
    m_Ready = false;
    if (depthTexture == 0 || width == 0 || height == 0 ||
        invProjColumnMajor16 == nullptr) {
        return false;
    }
    if (!EnsureProgram() || !EnsureResources()) return false;

    const uint32_t levelCount = LevelCountFor(width, height);
    std::vector<std::pair<uint32_t, uint32_t>> sizes;
    sizes.reserve(levelCount);
    for (uint32_t l = 0; l < levelCount; ++l) {
        sizes.emplace_back(LevelDim(width, l), LevelDim(height, l));
    }

    if (m_LevelTextures.empty() || m_Width != width || m_Height != height) {
        ReleaseTexture();
        // 每级独立纹理（level 0 图像）：单纹理 mip 链非 0 级附件在本机
        // 驱动上判定 FRAMEBUFFER_INCOMPLETE_DIMENSIONS，独立纹理无此问题；
        // 且逐级独立纹理与后续 CPU 回读消费形态一致。
        m_LevelTextures.assign(levelCount, 0);
        for (uint32_t l = 0; l < levelCount; ++l) {
            uint32_t tex = 0;
            m_GL.GenTextures(1, &tex);
            if (tex == 0) {
                ReleaseTexture();
                return false;
            }
            m_LevelTextures[l] = tex;
            m_GL.BindTexture(GL_TEXTURE_2D, tex);
            m_GL.TexImage2D(GL_TEXTURE_2D, 0, GL_R32F,
                            static_cast<GLint>(sizes[l].first),
                            static_cast<GLint>(sizes[l].second), 0, GL_RED,
                            GL_FLOAT, nullptr);
            m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            m_GL.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        m_Width = width;
        m_Height = height;
        m_LevelSizes = sizes;
    }

    // 保存调用方状态并在结束时恢复（与 Application 后处理同一纪律）。
    GLint prevFbo = 0;
    m_GL.GetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    GLint prevViewport[4] = {0, 0, 0, 0};
    m_GL.GetIntegerv(GL_VIEWPORT, prevViewport);
    const bool blendWas = m_GL.IsEnabled(GL_BLEND) != 0;
    const bool depthTestWas = m_GL.IsEnabled(GL_DEPTH_TEST) != 0;
    const bool scissorWas = m_GL.IsEnabled(GL_SCISSOR_TEST) != 0;
    GLboolean depthMaskWas = GL_TRUE;
    m_GL.GetBooleanv(GL_DEPTH_WRITEMASK, &depthMaskWas);
    GLint prevTex0 = 0;
    m_GL.GetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex0);

    m_GL.Disable(GL_BLEND);
    m_GL.Disable(GL_DEPTH_TEST);
    m_GL.Disable(GL_SCISSOR_TEST);
    m_GL.DepthMask(GL_FALSE);

    const GLint locSrc = m_GL.GetUniformLocation(m_Program, "u_Src");
    const GLint locMode = m_GL.GetUniformLocation(m_Program, "u_Mode");
    const GLint locPrev = m_GL.GetUniformLocation(m_Program, "u_PrevSize");
    const GLint locSrcSize = m_GL.GetUniformLocation(m_Program, "u_SrcSize");
    const GLint locInvProj = m_GL.GetUniformLocation(m_Program, "u_InvProj");

    m_GL.UseProgram(m_Program);
    m_GL.BindVertexArray(m_Vao);
    m_GL.ActiveTexture(GL_TEXTURE0);
    if (locInvProj >= 0) {
        m_GL.UniformMatrix4fv(locInvProj, 1, GL_FALSE, invProjColumnMajor16);
    }
    bool budgetExhausted = false;
    for (uint32_t l = 0; l < levelCount; ++l) {
        const uint32_t lw = sizes[l].first;
        const uint32_t lh = sizes[l].second;
        m_GL.BindFramebuffer(GL_FRAMEBUFFER, m_Fbo);
        m_GL.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                  GL_TEXTURE_2D, m_LevelTextures[l], 0);
        if (m_GL.CheckFramebufferStatus(GL_FRAMEBUFFER) !=
            GL_FRAMEBUFFER_COMPLETE) {
            s_Log.Warn("HiZPyramid level {} framebuffer incomplete "
                       "(float color attachment unsupported?); disabled", l);
            m_GL.BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex0));
            m_GL.UseProgram(0);
            m_GL.BindVertexArray(0);
            m_GL.BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
            m_GL.Viewport(prevViewport[0], prevViewport[1], prevViewport[2],
                          prevViewport[3]);
            if (blendWas) m_GL.Enable(GL_BLEND);
            if (depthTestWas) m_GL.Enable(GL_DEPTH_TEST);
            if (scissorWas) m_GL.Enable(GL_SCISSOR_TEST);
            m_GL.DepthMask(depthMaskWas);
            return false;
        }
        m_GL.Viewport(0, 0, static_cast<GLint>(lw), static_cast<GLint>(lh));

        const uint32_t srcTex =
            (l <= 1) ? depthTexture : m_LevelTextures[l - 1];
        m_GL.BindTexture(GL_TEXTURE_2D, srcTex);
        if (locSrc >= 0) m_GL.Uniform1i(locSrc, 0);
        // l==0 线性化单 tap；l==1 对源深度 4 tap 线性化后 min；
        // l>=2 对上一级线性值直接 min（不再线性化）。
        const GLint mode = (l == 0) ? 0 : (l == 1 ? 1 : 2);
        if (locMode >= 0) m_GL.Uniform1i(locMode, mode);
        const uint32_t sw = (l <= 1) ? width : sizes[l - 1].first;
        const uint32_t sh = (l <= 1) ? height : sizes[l - 1].second;
        if (locPrev >= 0) {
            m_GL.Uniform2i(locPrev, static_cast<GLint>(sw),
                           static_cast<GLint>(sh));
        }
        if (locSrcSize >= 0) {
            m_GL.Uniform2i(locSrcSize, static_cast<GLint>(sw),
                           static_cast<GLint>(sh));
        }
        if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) {
            budgetExhausted = true;
            break;
        }
        m_GL.DrawArrays(GL_TRIANGLES, 0, 3);
    }

    m_GL.BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex0));
    m_GL.UseProgram(0);
    m_GL.BindVertexArray(0);
    m_GL.BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    m_GL.Viewport(prevViewport[0], prevViewport[1], prevViewport[2],
                  prevViewport[3]);
    if (blendWas) m_GL.Enable(GL_BLEND);
    if (depthTestWas) m_GL.Enable(GL_DEPTH_TEST);
    if (scissorWas) m_GL.Enable(GL_SCISSOR_TEST);
    m_GL.DepthMask(depthMaskWas);

    if (budgetExhausted) {
        m_Ready = false;
        return false;
    }
    m_Ready = true;
    return true;
}

} // namespace Rendering
} // namespace Engine
