/**
 * @file GL46CommandList.cpp
 * @brief GL46 命令列表 - 真实施行后端
 *
 * 实现所有 IRHICommandList 接口，直接在 GladGLContext 上执行 GL 调用。
 * 用于 Compute Shader 调度（Dispatch/SetUnorderedAccess/ResourceBarrier）
 * 与图形 PSO 绘制（SetPipelineState/Draw，9.242 起；顶点/索引输入
 * 与纹理绑定仍为后续切片）。
 *
 * Uniform 传递策略（修复记录 v4 - 最终方案）：
 *   使用 glProgramUniform* (DSA) 接口直接设置 uniform。
 *   glProgramUniform* 不依赖当前 program 是否 active，
 *   直接将值写入指定 program 对象，完美绕过所有程序切换问题。
 *   在 SetCompute* 中立即施加，在 Dispatch 中冗余施加。
 */

#include "Engine/Core/RHI/GL46AZDODevice.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/Log.h"
#include <cstring>
#include <vector>
#include <string>

namespace Engine {
namespace RHI {

static Logger s_Log("GL46CommandList");

// Uniform 值类型枚举（compute 与 graphics 共用结构）
enum class UniformType : uint8_t {
    Float,
    Vec2,
    Vec3,
    Int,
    Mat4
};

// 缓存的 Uniform 值
struct CachedUniform {
    std::string name;
    UniformType type;
    union {
        float floatVal[16];
        int32_t intVal;
    } data;
};

struct GL46CommandList::Impl {
    bool isRecording{false};
    GL46ComputePipelineState* currentComputePSO{nullptr};

    // ── Graphics state (9.242) ──
    GL46PipelineState* currentGraphicsPSO{nullptr};
    PrimitiveTopology topology{PrimitiveTopology::TriangleList};
    uint32_t dummyVao{0}; // attribute-less VAO for gl_VertexID draws

    // ── Vertex/index input (G2, 9.243) ──
    static constexpr uint32_t kMaxVertexBuffers = 8;
    struct VertexBufferSlot {
        uint32_t handle = 0;
        uint32_t stride = 0;
        uint32_t offset = 0;
        bool     set = false;
    };
    VertexBufferSlot vertexBuffers[kMaxVertexBuffers];
    std::vector<CachedUniform> pendingGraphicsUniforms;

    // ── Rendering scope (G14, 9.264): FBO owned by the scope ──
    bool renderingActive = false;
    uint32_t scopeFbo = 0;
    int32_t savedFramebuffer = 0;

    uint32_t indexBufferHandle = 0;
    uint32_t indexBufferOffset = 0;
    bool     indexSet = false;
    uint32_t enabledAttribMask = 0; // locations <32 enabled by last configure

    // ── SSBO 多绑定（Phase 2 Ping-Pong：binding0=src, binding1=dst；
    //    Phase 4 Spatial Hash：collide_spatial 使用到 binding5）──
    static constexpr uint32_t kMaxSSBOBindings = 8;
    struct SSBOSlot {
        uint32_t binding = 0;
        uint32_t handle  = 0;
        bool     set     = false;
    };
    SSBOSlot ssbo[kMaxSSBOBindings];

    std::vector<CachedUniform> pendingUniforms;

    // ── GPU 时间戳查询环（Phase 0 Benchmark Baseline）──
    // 模式复用 OpenGLContext::InitGPUQueries 的已验证实现：
    // glGenQueries 池 + glQueryCounter(GL_TIMESTAMP) + glGetQueryObjectui64v 解析
    static constexpr uint32_t kMaxTimestamps = 512;
    GLuint queryPool[kMaxTimestamps] = {};
    uint32_t tsCount = 0;
    bool poolReady = false;
};

GL46CommandList::GL46CommandList() : m_Impl(std::make_unique<Impl>()) {}
GL46CommandList::~GL46CommandList() {
    if (m_Impl && m_Impl->dummyVao && m_GL)
        m_GL->DeleteVertexArrays(1, &m_Impl->dummyVao);
}

void GL46CommandList::Begin() {
    m_Impl->isRecording = true;
    m_Impl->currentComputePSO = nullptr;
    m_Impl->currentGraphicsPSO = nullptr;
    m_Impl->topology = PrimitiveTopology::TriangleList;
    for (auto& s : m_Impl->ssbo) s = {};
    for (auto& s : m_Impl->vertexBuffers) s = {};
    m_Impl->indexBufferHandle = 0;
    m_Impl->indexBufferOffset = 0;
    m_Impl->indexSet = false;
    m_Impl->enabledAttribMask = 0;
    m_Impl->pendingUniforms.clear();
    m_Impl->pendingGraphicsUniforms.clear();
}

void GL46CommandList::End() {
    if (m_GL) {
        // An unterminated scope owns its FBO; tear it down here so
        // the handle never leaks across recording sessions.
        if (m_Impl->renderingActive) {
            m_GL->DeleteFramebuffers(1, &m_Impl->scopeFbo);
            m_Impl->renderingActive = false;
            m_Impl->scopeFbo = 0;
        }
        m_GL->MemoryBarrier(GL_ALL_BARRIER_BITS);
        m_GL->BindVertexArray(0);
        m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    m_Impl->isRecording = false;
    m_Impl->pendingUniforms.clear();
}
void GL46CommandList::Reset() {
    if (m_Impl->renderingActive) {
        if (m_GL && m_Impl->scopeFbo) {
            m_GL->DeleteFramebuffers(1, &m_Impl->scopeFbo);
        }
        m_Impl->renderingActive = false;
        m_Impl->scopeFbo = 0;
    }
    m_Impl->currentComputePSO = nullptr;
    m_Impl->currentGraphicsPSO = nullptr;
    for (auto& s : m_Impl->ssbo) s = {};
    for (auto& s : m_Impl->vertexBuffers) s = {};
    m_Impl->indexBufferHandle = 0;
    m_Impl->indexBufferOffset = 0;
    m_Impl->indexSet = false;
    m_Impl->enabledAttribMask = 0;
    m_Impl->pendingUniforms.clear();
    m_Impl->pendingGraphicsUniforms.clear();
}

namespace {

GLenum ToGLBlendFactor(BlendFactor f) {
    switch (f) {
        case BlendFactor::Zero:         return GL_ZERO;
        case BlendFactor::One:          return GL_ONE;
        case BlendFactor::SrcColor:     return GL_SRC_COLOR;
        case BlendFactor::InvSrcColor:  return GL_ONE_MINUS_SRC_COLOR;
        case BlendFactor::SrcAlpha:     return GL_SRC_ALPHA;
        case BlendFactor::InvSrcAlpha:  return GL_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha:     return GL_DST_ALPHA;
        case BlendFactor::InvDstAlpha:  return GL_ONE_MINUS_DST_ALPHA;
        case BlendFactor::DstColor:     return GL_DST_COLOR;
        case BlendFactor::InvDstColor:  return GL_ONE_MINUS_DST_COLOR;
    }
    return GL_ONE;
}

GLenum ToGLBlendOp(BlendOp op) {
    switch (op) {
        case BlendOp::Add:         return GL_FUNC_ADD;
        case BlendOp::Subtract:    return GL_FUNC_SUBTRACT;
        case BlendOp::RevSubtract: return GL_FUNC_REVERSE_SUBTRACT;
        case BlendOp::Min:         return GL_MIN;
        case BlendOp::Max:         return GL_MAX;
    }
    return GL_FUNC_ADD;
}

GLenum ToGLCompareFunc(CompareFunc f) {
    switch (f) {
        case CompareFunc::Never:       return GL_NEVER;
        case CompareFunc::Less:        return GL_LESS;
        case CompareFunc::Equal:       return GL_EQUAL;
        case CompareFunc::LessEqual:   return GL_LEQUAL;
        case CompareFunc::Greater:     return GL_GREATER;
        case CompareFunc::NotEqual:    return GL_NOTEQUAL;
        case CompareFunc::GreaterEqual:return GL_GEQUAL;
        case CompareFunc::Always:      return GL_ALWAYS;
    }
    return GL_LEQUAL;
}

GLenum ToGLTopology(PrimitiveTopology topology) {
    switch (topology) {
        case PrimitiveTopology::TriangleList:  return GL_TRIANGLES;
        case PrimitiveTopology::TriangleStrip: return GL_TRIANGLE_STRIP;
        case PrimitiveTopology::LineList:      return GL_LINES;
        case PrimitiveTopology::LineStrip:     return GL_LINE_STRIP;
        case PrimitiveTopology::PointList:     return GL_POINTS;
    }
    return GL_TRIANGLES;
}

struct GLAttribFormat {
    uint32_t components = 0;
    GLenum type = GL_FLOAT;
    bool normalized = false;
    bool integer = false;
};

// Vertex formats used by production meshes (pos/normal/uv/color/
// tangents/weights). BGRA8 maps to the RGBA8 read shape (channel
// swizzle is a texture-format concern, not vertex data here).
GLAttribFormat ToGLAttribFormat(Format format) {
    switch (format) {
        case Format::R8_UNorm:    return {1, GL_UNSIGNED_BYTE, true, false};
        case Format::R8_SNorm:    return {1, GL_BYTE, true, false};
        case Format::R8_UInt:     return {1, GL_UNSIGNED_BYTE, false, true};
        case Format::R8_SInt:     return {1, GL_BYTE, false, true};
        case Format::R16_UNorm:   return {1, GL_UNSIGNED_SHORT, true, false};
        case Format::R16_SNorm:   return {1, GL_SHORT, true, false};
        case Format::R16_UInt:    return {1, GL_UNSIGNED_SHORT, false, true};
        case Format::R16_SInt:    return {1, GL_SHORT, false, true};
        case Format::R16_Float:   return {1, GL_HALF_FLOAT, false, false};
        case Format::RG8_UNorm:   return {2, GL_UNSIGNED_BYTE, true, false};
        case Format::RG8_SNorm:   return {2, GL_BYTE, true, false};
        case Format::RG8_UInt:    return {2, GL_UNSIGNED_BYTE, false, true};
        case Format::RG8_SInt:    return {2, GL_BYTE, false, true};
        case Format::R32_UInt:    return {1, GL_UNSIGNED_INT, false, true};
        case Format::R32_SInt:    return {1, GL_INT, false, true};
        case Format::R32_Float:   return {1, GL_FLOAT, false, false};
        case Format::RG16_UNorm:  return {2, GL_UNSIGNED_SHORT, true, false};
        case Format::RG16_SNorm:  return {2, GL_SHORT, true, false};
        case Format::RG16_UInt:   return {2, GL_UNSIGNED_SHORT, false, true};
        case Format::RG16_SInt:   return {2, GL_SHORT, false, true};
        case Format::RG16_Float:  return {2, GL_HALF_FLOAT, false, false};
        case Format::RGBA8_UNorm:
        case Format::RGBA8_sRGB:
        case Format::BGRA8_UNorm:
        case Format::BGRA8_sRGB:  return {4, GL_UNSIGNED_BYTE, true, false};
        case Format::RGBA8_SNorm: return {4, GL_BYTE, true, false};
        case Format::RGBA8_UInt:  return {4, GL_UNSIGNED_BYTE, false, true};
        case Format::RGBA8_SInt:  return {4, GL_BYTE, false, true};
        case Format::RG32_UInt:   return {2, GL_UNSIGNED_INT, false, true};
        case Format::RG32_SInt:   return {2, GL_INT, false, true};
        case Format::RG32_Float:  return {2, GL_FLOAT, false, false};
        case Format::RGB32_UInt:  return {3, GL_UNSIGNED_INT, false, true};
        case Format::RGB32_SInt:  return {3, GL_INT, false, true};
        case Format::RGB32_Float: return {3, GL_FLOAT, false, false};
        case Format::RGBA16_UNorm:return {4, GL_UNSIGNED_SHORT, true, false};
        case Format::RGBA16_SNorm:return {4, GL_SHORT, true, false};
        case Format::RGBA16_UInt: return {4, GL_UNSIGNED_SHORT, false, true};
        case Format::RGBA16_SInt: return {4, GL_SHORT, false, true};
        case Format::RGBA16_Float:return {4, GL_HALF_FLOAT, false, false};
        case Format::RGBA32_UInt: return {4, GL_UNSIGNED_INT, false, true};
        case Format::RGBA32_SInt: return {4, GL_INT, false, true};
        case Format::RGBA32_Float:return {4, GL_FLOAT, false, false};
        default:                  return {};
    }
}

GLenum ToGLStencilOp(StencilOp op) {
    switch (op) {
        case StencilOp::Keep:    return GL_KEEP;
        case StencilOp::Zero:    return GL_ZERO;
        case StencilOp::Replace: return GL_REPLACE;
        case StencilOp::IncrSat: return GL_INCR; // no SAT variant in GL core
        case StencilOp::Invert:  return GL_INVERT;
        case StencilOp::Incr:    return GL_INCR;
        case StencilOp::Decr:    return GL_DECR;
    }
    return GL_KEEP;
}

// Fixed-function state from the PSO desc (applied on every graphics
// SetPipelineState; later SetViewport/SetScissorRect calls in the
// stream still take effect in-order). Stencil uses the desc's
// func/ref/masks and a per-face op (9.284; previously ALWAYS(0) only).
void ApplyGraphicsFixedState(GladGLContext& gl, const GraphicsPSODesc& desc) {
    const BlendDesc& blend = desc.blend;
    if (blend.enable) {
        gl.Enable(GL_BLEND);
        gl.BlendFuncSeparate(ToGLBlendFactor(blend.srcColor),
                             ToGLBlendFactor(blend.dstColor),
                             ToGLBlendFactor(blend.srcAlpha),
                             ToGLBlendFactor(blend.dstAlpha));
        gl.BlendEquationSeparate(ToGLBlendOp(blend.colorOp),
                                 ToGLBlendOp(blend.alphaOp));
    } else {
        gl.Disable(GL_BLEND);
    }
    gl.ColorMask((blend.writeMask & 0x1) ? GL_TRUE : GL_FALSE,
                 (blend.writeMask & 0x2) ? GL_TRUE : GL_FALSE,
                 (blend.writeMask & 0x4) ? GL_TRUE : GL_FALSE,
                 (blend.writeMask & 0x8) ? GL_TRUE : GL_FALSE);

    const DepthStencilDesc& depth = desc.depthStencil;
    if (depth.depthTest) {
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(ToGLCompareFunc(depth.depthFunc));
    } else {
        gl.Disable(GL_DEPTH_TEST);
    }
    gl.DepthMask(depth.depthWrite ? GL_TRUE : GL_FALSE);
    if (depth.stencilTest) {
        gl.Enable(GL_STENCIL_TEST);
        gl.StencilFunc(ToGLCompareFunc(depth.stencilFunc), depth.stencilRef,
                       depth.stencilReadMask);
        // One op per face (this engine's StencilOp semantics): the same
        // op applies to fail/zfail/zpass, front and back independently.
        gl.StencilOpSeparate(GL_FRONT, ToGLStencilOp(depth.frontOp),
                             ToGLStencilOp(depth.frontOp),
                             ToGLStencilOp(depth.frontOp));
        gl.StencilOpSeparate(GL_BACK, ToGLStencilOp(depth.backOp),
                             ToGLStencilOp(depth.backOp),
                             ToGLStencilOp(depth.backOp));
        gl.StencilMask(depth.stencilWriteMask);
    } else {
        gl.Disable(GL_STENCIL_TEST);
    }

    const RasterizerDesc& raster = desc.rasterizer;
    switch (raster.cullMode) {
        case CullMode::None:
            gl.Disable(GL_CULL_FACE);
            break;
        case CullMode::Front:
            gl.Enable(GL_CULL_FACE);
            gl.CullFace(GL_FRONT);
            break;
        case CullMode::Back:
            gl.Enable(GL_CULL_FACE);
            gl.CullFace(GL_BACK);
            break;
    }
    gl.FrontFace(raster.frontCCW ? GL_CCW : GL_CW);
    gl.PolygonMode(GL_FRONT_AND_BACK,
                   raster.fillMode == FillMode::Wireframe ? GL_LINE : GL_FILL);
    if (raster.scissorTest) {
        gl.Enable(GL_SCISSOR_TEST);
    } else {
        gl.Disable(GL_SCISSOR_TEST);
    }
}

} // namespace

void GL46CommandList::SetPipelineState(IRHIPipelineState* pso) {
    if (!m_Impl->isRecording || !m_GL) return;
    if (!pso) return;

    if (auto* computePSO = dynamic_cast<GL46ComputePipelineState*>(pso)) {
        if (computePSO->program && computePSO->program->program) {
            m_Impl->currentComputePSO = computePSO;
            m_Impl->currentGraphicsPSO = nullptr;
            for (auto& s : m_Impl->ssbo) s.set = false;
            m_Impl->pendingUniforms.clear();
            m_GL->UseProgram(computePSO->program->program);
        }
        return;
    }

    if (auto* graphicsPSO = dynamic_cast<GL46PipelineState*>(pso)) {
        m_Impl->currentGraphicsPSO = graphicsPSO;
        m_Impl->currentComputePSO = nullptr;
        m_Impl->topology = graphicsPSO->Desc.topology;
        if (graphicsPSO->program) {
            m_GL->UseProgram(graphicsPSO->program);
            ApplyGraphicsFixedState(*m_GL, graphicsPSO->Desc);
        }
    }
}

bool GL46CommandList::ConfigureVertexLayout(const GraphicsPSODesc& desc) {
    GladGLContext& gl = *m_GL;
    if (m_Impl->dummyVao == 0) {
        gl.GenVertexArrays(1, &m_Impl->dummyVao);
        if (m_Impl->dummyVao == 0) return false;
    }
    gl.BindVertexArray(m_Impl->dummyVao);

    for (uint32_t loc = 0; loc < 32; ++loc) {
        if (m_Impl->enabledAttribMask & (1u << loc))
            gl.DisableVertexAttribArray(loc);
    }
    uint32_t mask = 0;
    for (const auto& attr : desc.vertexInput.attributes) {
        if (attr.location >= 32 || attr.binding >= Impl::kMaxVertexBuffers) {
            s_Log.Warn("ConfigureVertexLayout: attribute loc={} binding={} out of range; skipped",
                       attr.location, attr.binding);
            continue;
        }
        const GLAttribFormat fmt = ToGLAttribFormat(attr.format);
        if (fmt.components == 0) {
            s_Log.Warn("ConfigureVertexLayout: unsupported vertex format {}; loc {} skipped",
                       static_cast<int>(attr.format), attr.location);
            continue;
        }
        const Impl::VertexBufferSlot& slot = m_Impl->vertexBuffers[attr.binding];
        if (!slot.set || slot.handle == 0) {
            s_Log.Warn("ConfigureVertexLayout: no vertex buffer bound at slot {}; loc {} uses default attribute",
                       attr.binding, attr.location);
            continue;
        }
        uint32_t stride = slot.stride;
        uint32_t divisor = 0;
        for (const auto& binding : desc.vertexInput.buffers) {
            if (binding.slot == attr.binding) {
                if (stride == 0) stride = binding.stride;
                if (binding.rate == VertexInputRate::Instance) divisor = 1;
            }
        }
        gl.BindBuffer(GL_ARRAY_BUFFER, slot.handle);
        const GLvoid* ptr = reinterpret_cast<const GLvoid*>(
            static_cast<uintptr_t>(slot.offset + attr.offset));
        if (fmt.integer) {
            gl.VertexAttribIPointer(attr.location, fmt.components, fmt.type,
                                    stride, ptr);
        } else {
            gl.VertexAttribPointer(attr.location, fmt.components, fmt.type,
                                   fmt.normalized ? GL_TRUE : GL_FALSE, stride, ptr);
        }
        gl.EnableVertexAttribArray(attr.location);
        gl.VertexAttribDivisor(attr.location, divisor);
        mask |= (1u << attr.location);
    }
    gl.BindBuffer(GL_ARRAY_BUFFER, 0);
    m_Impl->enabledAttribMask = mask;
    return true;
}

void GL46CommandList::SetVertexBuffer(uint32 slot, IRHIBuffer* buffer,
                                      uint32 stride, uint32 offset) {
    if (!m_Impl->isRecording || !m_GL || !buffer) return;
    if (slot >= Impl::kMaxVertexBuffers) {
        s_Log.Warn("SetVertexBuffer: slot {} exceeds kMaxVertexBuffers", slot);
        return;
    }
    auto* glBuf = dynamic_cast<GL46Buffer*>(buffer);
    if (!glBuf || glBuf->GetGLHandle() == 0) {
        s_Log.Warn("SetVertexBuffer: buffer is not a GL46 buffer with a handle");
        return;
    }
    auto& s = m_Impl->vertexBuffers[slot];
    s.handle = glBuf->GetGLHandle();
    s.stride = stride;
    s.offset = offset;
    s.set = true;
}

void GL46CommandList::SetIndexBuffer(IRHIBuffer* buffer, uint32 offset) {
    if (!m_Impl->isRecording || !m_GL || !buffer) return;
    auto* glBuf = dynamic_cast<GL46Buffer*>(buffer);
    if (!glBuf || glBuf->GetGLHandle() == 0) {
        s_Log.Warn("SetIndexBuffer: buffer is not a GL46 buffer with a handle");
        return;
    }
    m_Impl->indexBufferHandle = glBuf->GetGLHandle();
    m_Impl->indexBufferOffset = offset;
    m_Impl->indexSet = true;
}
void GL46CommandList::SetPrimitiveTopology(PrimitiveTopology topology) {
    m_Impl->topology = topology;
}
void GL46CommandList::DrawIndexed(uint32 indexCount, uint32 startIndex,
                                  uint32 baseVertex) {
    if (!m_Impl->isRecording || !m_GL) return;
    const GL46PipelineState* pso = m_Impl->currentGraphicsPSO;
    if (!pso || !pso->program || indexCount == 0) return;
    if (!m_Impl->indexSet || m_Impl->indexBufferHandle == 0) {
        s_Log.Warn("DrawIndexed: no index buffer bound; skipped");
        return;
    }
    if (!ConfigureVertexLayout(pso->Desc)) return;
    ApplyPendingGraphicsUniforms(pso->program);
    if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) return;
    m_GL->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_Impl->indexBufferHandle);
    const GLvoid* ptr = reinterpret_cast<const GLvoid*>(
        static_cast<uintptr_t>(m_Impl->indexBufferOffset +
                               startIndex * sizeof(uint32_t)));
    m_GL->DrawElementsBaseVertex(ToGLTopology(m_Impl->topology),
                                 static_cast<GLsizei>(indexCount),
                                 GL_UNSIGNED_INT, ptr,
                                 static_cast<GLint>(baseVertex));
    m_GL->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}
void GL46CommandList::DrawIndexedInstanced(uint32 indexCount,
                                           uint32 instanceCount,
                                           uint32 startIndex, uint32 baseVertex,
                                           uint32 startInstance) {
    if (!m_Impl->isRecording || !m_GL) return;
    const GL46PipelineState* pso = m_Impl->currentGraphicsPSO;
    if (!pso || !pso->program || indexCount == 0 || instanceCount == 0) return;
    if (!m_Impl->indexSet || m_Impl->indexBufferHandle == 0) {
        s_Log.Warn("DrawIndexedInstanced: no index buffer bound; skipped");
        return;
    }
    if (!ConfigureVertexLayout(pso->Desc)) return;
    ApplyPendingGraphicsUniforms(pso->program);
    if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) return;
    m_GL->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_Impl->indexBufferHandle);
    const GLvoid* ptr = reinterpret_cast<const GLvoid*>(
        static_cast<uintptr_t>(m_Impl->indexBufferOffset +
                               startIndex * sizeof(uint32_t)));
    m_GL->DrawElementsInstancedBaseVertexBaseInstance(
        ToGLTopology(m_Impl->topology), static_cast<GLsizei>(indexCount),
        GL_UNSIGNED_INT, ptr, static_cast<GLsizei>(instanceCount),
        static_cast<GLint>(baseVertex), static_cast<GLuint>(startInstance));
    m_GL->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}
void GL46CommandList::Draw(uint32 vertexCount, uint32 startVertex) {
    if (!m_Impl->isRecording || !m_GL) return;
    const GL46PipelineState* pso = m_Impl->currentGraphicsPSO;
    if (!pso || !pso->program || vertexCount == 0) return;
    if (!ConfigureVertexLayout(pso->Desc)) return;
    ApplyPendingGraphicsUniforms(pso->program);
    if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) return;
    m_GL->DrawArrays(ToGLTopology(m_Impl->topology),
                     static_cast<GLint>(startVertex),
                     static_cast<GLsizei>(vertexCount));
}
void GL46CommandList::DrawIndexedIndirect(IRHIBuffer* argsBuffer, uint32 offset) {
    if (!m_Impl->isRecording || !m_GL || !argsBuffer) return;
    const GL46PipelineState* pso = m_Impl->currentGraphicsPSO;
    if (!pso || !pso->program) return;
    if (!m_Impl->indexSet || m_Impl->indexBufferHandle == 0) {
        s_Log.Warn("DrawIndexedIndirect: no index buffer bound; skipped");
        return;
    }
    auto* glArgs = dynamic_cast<GL46Buffer*>(argsBuffer);
    if (!glArgs || glArgs->GetGLHandle() == 0) {
        s_Log.Warn("DrawIndexedIndirect: args buffer is not a GL46 buffer with a handle");
        return;
    }
    if (!ConfigureVertexLayout(pso->Desc)) return;
    ApplyPendingGraphicsUniforms(pso->program);
    if (m_DrawCallSink && !m_DrawCallSink->TryConsumeDrawCall()) return;
    m_GL->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_Impl->indexBufferHandle);
    m_GL->BindBuffer(GL_DRAW_INDIRECT_BUFFER, glArgs->GetGLHandle());
    m_GL->DrawElementsIndirect(
        ToGLTopology(m_Impl->topology), GL_UNSIGNED_INT,
        reinterpret_cast<const GLvoid*>(static_cast<uintptr_t>(offset)));
    m_GL->BindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
    m_GL->BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}
void GL46CommandList::SetViewport(const Viewport& vp) {
    if (!m_GL) return;
    m_GL->Viewport(static_cast<GLint>(vp.x), static_cast<GLint>(vp.y),
                   static_cast<GLsizei>(vp.width),
                   static_cast<GLsizei>(vp.height));
}

void GL46CommandList::SetScissorRect(const Rect& rect) {
    if (!m_GL) return;
    m_GL->Enable(GL_SCISSOR_TEST);
    m_GL->Scissor(rect.x, rect.y, rect.width, rect.height);
}

void GL46CommandList::BindNativeFramebuffer(uintptr_t nativeHandle) {
    if (m_GL) {
        m_GL->BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(nativeHandle));
    }
}

void GL46CommandList::ResolveTexture(IRHITexture* source,
                                     IRHITexture* destination) {
    if (!m_GL || !source || !destination) return;
    auto* src = dynamic_cast<GL46Texture*>(source);
    auto* dst = dynamic_cast<GL46Texture*>(destination);
    if (!src || !dst || src->GetGLHandle() == 0 || dst->GetGLHandle() == 0) {
        s_Log.Warn("ResolveTexture: textures are not allocated GL46 textures");
        return;
    }
    if (src->GetTarget() != GL_TEXTURE_2D_MULTISAMPLE) {
        s_Log.Warn("ResolveTexture: source is not a multisample texture");
        return;
    }
    if (dst->GetTarget() != GL_TEXTURE_2D) {
        s_Log.Warn("ResolveTexture: destination is not a single-sample 2D texture");
        return;
    }
    const uint32_t w = src->GetWidth();
    const uint32_t h = src->GetHeight();
    if (dst->GetWidth() != w || dst->GetHeight() != h) {
        s_Log.Warn("ResolveTexture: size mismatch {}x{} vs {}x{}", w, h,
                   dst->GetWidth(), dst->GetHeight());
        return;
    }

    GLint previousRead = 0;
    GLint previousDraw = 0;
    m_GL->GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    m_GL->GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    GLuint readFbo = 0;
    GLuint drawFbo = 0;
    m_GL->GenFramebuffers(1, &readFbo);
    m_GL->GenFramebuffers(1, &drawFbo);
    m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
    m_GL->FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D_MULTISAMPLE, src->GetGLHandle(), 0);
    m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFbo);
    m_GL->FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, dst->GetGLHandle(), 0);
    if (m_GL->CheckFramebufferStatus(GL_READ_FRAMEBUFFER) ==
            GL_FRAMEBUFFER_COMPLETE &&
        m_GL->CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) ==
            GL_FRAMEBUFFER_COMPLETE) {
        m_GL->BlitFramebuffer(0, 0, static_cast<GLint>(w), static_cast<GLint>(h),
                             0, 0, static_cast<GLint>(w), static_cast<GLint>(h),
                             GL_COLOR_BUFFER_BIT, GL_NEAREST);
    } else {
        s_Log.Warn("ResolveTexture: blit framebuffers incomplete");
    }
    m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER,
                          static_cast<GLuint>(previousRead));
    m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER,
                          static_cast<GLuint>(previousDraw));
    m_GL->DeleteFramebuffers(1, &readFbo);
    m_GL->DeleteFramebuffers(1, &drawFbo);
}

void GL46CommandList::BeginRendering(const RenderTargetDesc& desc) {
    if (!m_Impl->isRecording || !m_GL) return;
    if (m_Impl->renderingActive) {
        s_Log.Warn("BeginRendering called while already in a scope; ignored");
        return;
    }
    if (desc.colorCount == 0 ||
        desc.colorCount > RenderTargetDesc::kMaxColorAttachments) {
        s_Log.Warn("BeginRendering: colorCount={} out of range",
                   static_cast<int>(desc.colorCount));
        return;
    }

    struct Attachment {
        GL46Texture* texture;
        uint32_t width;
        uint32_t height;
    };
    Attachment colors[RenderTargetDesc::kMaxColorAttachments];
    uint32_t usable = 0;
    const auto isAttachable = [](const GL46Texture* tex) {
        return tex && tex->GetGLHandle() != 0 &&
               (tex->GetTarget() == GL_TEXTURE_2D ||
                tex->GetTarget() == GL_TEXTURE_2D_MULTISAMPLE);
    };
    for (uint32_t i = 0; i < desc.colorCount; ++i) {
        auto* tex = dynamic_cast<GL46Texture*>(desc.color[i]);
        if (!isAttachable(tex)) {
            s_Log.Warn("BeginRendering: color[{}] is not a GL46 2D/multisample "
                       "texture with a handle; skipped",
                       static_cast<int>(i));
            continue;
        }
        colors[usable++] = {tex, tex->GetWidth(), tex->GetHeight()};
    }
    if (usable == 0) return;

    GL46Texture* depthTex =
        desc.depth ? dynamic_cast<GL46Texture*>(desc.depth) : nullptr;
    const bool hasDepth = isAttachable(depthTex);
    if (desc.depth && !hasDepth) {
        s_Log.Warn("BeginRendering: depth texture is not a GL46 2D/multisample "
                   "texture with a handle; depth attachment skipped");
    }

    GLint previousFramebuffer = 0;
    m_GL->GetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);

    GLuint fbo = 0;
    m_GL->GenFramebuffers(1, &fbo);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, fbo);
    GLenum drawBuffers[RenderTargetDesc::kMaxColorAttachments];
    for (uint32_t i = 0; i < usable; ++i) {
        const GLenum attachment = GL_COLOR_ATTACHMENT0 + i;
        drawBuffers[i] = attachment;
        // Attachment target must match the texture's target (multisample
        // render targets attach as GL_TEXTURE_2D_MULTISAMPLE).
        m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, attachment,
                                   colors[i].texture->GetTarget(),
                                   colors[i].texture->GetGLHandle(), 0);
    }
    m_GL->DrawBuffers(static_cast<GLsizei>(usable), drawBuffers);
    const bool depthHasStencil =
        hasDepth && (depthTex->GetFormat() == Format::D24_UNorm_S8_UInt ||
                     depthTex->GetFormat() == Format::D32_Float_S8_UInt);
    if (hasDepth) {
        // Packed depth-stencil formats must attach as one combined
        // attachment, not as depth alone (9.284).
        m_GL->FramebufferTexture2D(
            GL_FRAMEBUFFER,
            depthHasStencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
            depthTex->GetTarget(), depthTex->GetGLHandle(), 0);
    }
    if (m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) !=
        GL_FRAMEBUFFER_COMPLETE) {
        s_Log.Warn("BeginRendering: framebuffer incomplete; scope not entered");
        m_GL->DeleteFramebuffers(1, &fbo);
        m_GL->BindFramebuffer(GL_FRAMEBUFFER,
                              static_cast<GLuint>(previousFramebuffer));
        return;
    }

    // Viewport follows the first usable attachment (Vulkan sets
    // viewport+scissor from the rendering info extent the same way).
    m_GL->Viewport(0, 0, static_cast<GLsizei>(colors[0].width),
                   static_cast<GLsizei>(colors[0].height));
    m_GL->Scissor(0, 0, static_cast<GLsizei>(colors[0].width),
                  static_cast<GLsizei>(colors[0].height));

    if (desc.clear) {
        m_GL->ClearColor(desc.clearColor[0], desc.clearColor[1],
                         desc.clearColor[2], desc.clearColor[3]);
        m_GL->ClearDepth(desc.depthClearValue);
        GLbitfield mask = GL_COLOR_BUFFER_BIT;
        if (hasDepth) mask |= GL_DEPTH_BUFFER_BIT;
        if (depthHasStencil) {
            // Masked draws assume stencil starts at 0.
            m_GL->ClearStencil(0);
            mask |= GL_STENCIL_BUFFER_BIT;
        }
        m_GL->Clear(mask);
    }

    m_Impl->renderingActive = true;
    m_Impl->scopeFbo = fbo;
    m_Impl->savedFramebuffer = previousFramebuffer;
}

void GL46CommandList::EndRendering() {
    if (!m_Impl->renderingActive || !m_GL) return;
    m_GL->MemoryBarrier(GL_FRAMEBUFFER_BARRIER_BIT |
                        GL_TEXTURE_FETCH_BARRIER_BIT);
    m_GL->DeleteFramebuffers(1, &m_Impl->scopeFbo);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER,
                          static_cast<GLuint>(m_Impl->savedFramebuffer));
    m_Impl->renderingActive = false;
    m_Impl->scopeFbo = 0;
}

void GL46CommandList::Submit() {
    // Immediate mode: commands already executed at record time;
    // Submit is the caller's completion point (matches the Vulkan
    // Submit semantics of making recorded work visible/done).
    if (m_GL) m_GL->Finish();
}

void GL46CommandList::ResourceBarrier(uint32 count, const ResourceBarrierDesc* barriers) {
    if (!m_Impl->isRecording || !m_GL) return;
    for (uint32 i = 0; i < count; ++i) {
        const auto& b = barriers[i];
        if (b.type == ResourceBarrierDesc::Type::UAV)
            // 必须包含 CLIENT_MAPPED_BUFFER_BARRIER_BIT 以确保持久映射的 CPU 端
            // 能正确看到 GPU compute shader 的写入结果（COHERENT 映射需要此屏障）
            m_GL->MemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT |
                                GL_SHADER_IMAGE_ACCESS_BARRIER_BIT |
                                GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT);
        else if (b.type == ResourceBarrierDesc::Type::Transition)
            m_GL->MemoryBarrier(GL_ALL_BARRIER_BITS);
    }
}

void GL46CommandList::SetConstantBuffer(uint32 set, uint32 binding,
                                        IRHIBuffer* buffer, uint64_t offset,
                                        uint64_t size) {
    (void)set; // GL46: uniform block binding point = binding (sets are
               // a Vulkan/D3D12 concept; GL has separate binding spaces)
    if (!m_Impl->isRecording || !m_GL || !buffer) return;
    auto* glBuf = dynamic_cast<GL46Buffer*>(buffer);
    if (!glBuf || glBuf->GetGLHandle() == 0) {
        s_Log.Warn("SetConstantBuffer: buffer is not a GL46 buffer with a handle");
        return;
    }
    m_GL->BindBufferRange(GL_UNIFORM_BUFFER, binding, glBuf->GetGLHandle(),
                          static_cast<GLintptr>(offset),
                          static_cast<GLsizeiptr>(size));
}

void GL46CommandList::SetShaderResource(uint32 set, uint32 binding,
                                        IRHITexture* texture) {
    (void)set; // GL46: texture unit = binding (see SetConstantBuffer)
    if (!m_Impl->isRecording || !m_GL || !texture) return;
    if (binding >= 32) {
        s_Log.Warn("SetShaderResource: binding {} exceeds 32 texture units", binding);
        return;
    }
    auto* glTex = dynamic_cast<GL46Texture*>(texture);
    if (!glTex || glTex->GetGLHandle() == 0) {
        s_Log.Warn("SetShaderResource: texture is not an allocated GL46 texture");
        return;
    }
    m_GL->ActiveTexture(GL_TEXTURE0 + binding);
    m_GL->BindTexture(glTex->GetTarget(), glTex->GetGLHandle());
}

void GL46CommandList::Dispatch(uint32_t groupX, uint32_t groupY, uint32_t groupZ) {
    if (!m_Impl->isRecording || !m_GL) {
        s_Log.Warn("Dispatch skipped: not recording or no GL context");
        return;
    }

    auto* pso = m_Impl->currentComputePSO;
    GL46ComputeProgram* prog = pso ? pso->program : nullptr;
    if (!prog || !prog->program) {
        s_Log.Warn("Dispatch: no valid compute PSO");
        return;
    }

    GladGLContext& gl = *m_GL;
    uint32_t program = prog->program;

    // Step 1: Activate target program
    gl.UseProgram(program);

    // Step 2: Bind SSBO（多绑定支持 —— Phase 2 Ping-Pong: binding0=src, binding1=dst）
    bool anyBound = false;
    for (const auto& s : m_Impl->ssbo) {
        if (!s.set || s.handle == 0) continue;
        gl.BindBufferBase(GL_SHADER_STORAGE_BUFFER, s.binding, s.handle);
        anyBound = true;
    }
    if (!anyBound)
        s_Log.Warn("Dispatch: no SSBO bound");

    // Step 3: Apply uniform via glUniform* (traditional approach)
    // glProgramUniform* (DSA) had issues with uint uniform types on NVIDIA drivers.
    // Since glUseProgram is already called above, glUniform* is safe.
    for (const auto& u : m_Impl->pendingUniforms) {
        GLint loc = gl.GetUniformLocation(program, u.name.c_str());
        if (loc < 0) continue;
        switch (u.type) {
            case UniformType::Float:
                gl.Uniform1f(loc, u.data.floatVal[0]);
                break;
            case UniformType::Vec3:
                gl.Uniform3f(loc, u.data.floatVal[0], u.data.floatVal[1], u.data.floatVal[2]);
                break;
            case UniformType::Int:
                gl.Uniform1ui(loc, static_cast<GLuint>(u.data.intVal));
                break;
            case UniformType::Mat4:
                gl.UniformMatrix4fv(loc, 1, GL_FALSE, u.data.floatVal);
                break;
        }
    }

    // Step 4: Dispatch
    gl.DispatchCompute(groupX, groupY, groupZ);

    // Step 5: Memory barrier
    gl.MemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT |
                     GL_CLIENT_MAPPED_BUFFER_BARRIER_BIT);
}

void GL46CommandList::SetUnorderedAccess(uint32 slot, IRHIBuffer* buffer) {
    if (!m_Impl->isRecording || !m_GL) return;
    if (!buffer) return;

    auto* gl46Buf = dynamic_cast<GL46Buffer*>(buffer);
    if (!gl46Buf) return;

    if (slot >= Impl::kMaxSSBOBindings) {
        s_Log.Warn("SetUnorderedAccess: slot {} exceeds kMaxSSBOBindings", slot);
        return;
    }

    auto& s = m_Impl->ssbo[slot];
    s.binding = slot;
    s.handle  = gl46Buf->GetGLHandle();
    s.set     = true;

    m_GL->BindBufferBase(GL_SHADER_STORAGE_BUFFER, slot, s.handle);
}

void GL46CommandList::SetGraphicsStorageBuffer(uint32 slot,
                                               IRHIBuffer* buffer) {
    if (!m_Impl->isRecording || !m_GL || !buffer) return;
    auto* glBuf = dynamic_cast<GL46Buffer*>(buffer);
    if (!glBuf || glBuf->GetGLHandle() == 0) {
        s_Log.Warn("SetGraphicsStorageBuffer: buffer is not a GL46 buffer "
                   "with a handle");
        return;
    }
    if (slot >= 16) {
        s_Log.Warn("SetGraphicsStorageBuffer: slot {} out of range", slot);
        return;
    }
    m_GL->BindBufferBase(GL_SHADER_STORAGE_BUFFER, slot, glBuf->GetGLHandle());
}

// SetCompute* use glProgramUniform* (DSA) - no glUseProgram required
void GL46CommandList::SetComputeFloat(const char* name, float value) {
    if (!m_GL || !m_Impl->currentComputePSO) return;
    if (!m_Impl->currentComputePSO->program) return;
    uint32 prog = m_Impl->currentComputePSO->program->program;
    if (!prog) return;

    // Immediately apply via glUniform* (program is already active from SetPipelineState)
    GLint loc = m_GL->GetUniformLocation(prog, name);
    if (loc >= 0)
        m_GL->Uniform1f(loc, value);

    // Cache for redispatch redundancy
    for (auto& existing : m_Impl->pendingUniforms) {
        if (existing.name == name && existing.type == UniformType::Float) {
            existing.data.floatVal[0] = value;
            return;
        }
    }
    CachedUniform cu;
    cu.name = name;
    cu.type = UniformType::Float;
    cu.data.floatVal[0] = value;
    m_Impl->pendingUniforms.push_back(std::move(cu));
}

void GL46CommandList::SetComputeVec3(const char* name, float x, float y, float z) {
    if (!m_GL || !m_Impl->currentComputePSO) return;
    if (!m_Impl->currentComputePSO->program) return;
    uint32 prog = m_Impl->currentComputePSO->program->program;
    if (!prog) return;

    // Immediately apply via glUniform* (program is already active from SetPipelineState)
    GLint loc = m_GL->GetUniformLocation(prog, name);
    if (loc >= 0)
        m_GL->Uniform3f(loc, x, y, z);

    // Cache
    for (auto& existing : m_Impl->pendingUniforms) {
        if (existing.name == name && existing.type == UniformType::Vec3) {
            existing.data.floatVal[0] = x;
            existing.data.floatVal[1] = y;
            existing.data.floatVal[2] = z;
            return;
        }
    }
    CachedUniform cu;
    cu.name = name;
    cu.type = UniformType::Vec3;
    cu.data.floatVal[0] = x;
    cu.data.floatVal[1] = y;
    cu.data.floatVal[2] = z;
    m_Impl->pendingUniforms.push_back(std::move(cu));
}

void GL46CommandList::SetComputeInt(const char* name, int32_t value) {
    if (!m_GL || !m_Impl->currentComputePSO) return;
    if (!m_Impl->currentComputePSO->program) return;
    uint32 prog = m_Impl->currentComputePSO->program->program;
    if (!prog) return;

    // Immediately apply via glUniform* (program is already active from SetPipelineState)
    GLint loc = m_GL->GetUniformLocation(prog, name);
    if (loc >= 0)
        m_GL->Uniform1ui(loc, static_cast<GLuint>(value));

    // Cache
    for (auto& existing : m_Impl->pendingUniforms) {
        if (existing.name == name && existing.type == UniformType::Int) {
            existing.data.intVal = value;
            return;
        }
    }
    CachedUniform cu;
    cu.name = name;
    cu.type = UniformType::Int;
    cu.data.intVal = value;
    m_Impl->pendingUniforms.push_back(std::move(cu));
}

void GL46CommandList::SetComputeMat4(const char* name,
                                     const float* columnMajor16) {
    if (!name || !columnMajor16) return;
    if (!m_GL || !m_Impl->currentComputePSO) return;
    if (!m_Impl->currentComputePSO->program) return;
    uint32 prog = m_Impl->currentComputePSO->program->program;
    if (!prog) return;

    // Immediately apply via glUniformMatrix4fv (program already active).
    GLint loc = m_GL->GetUniformLocation(prog, name);
    if (loc >= 0)
        m_GL->UniformMatrix4fv(loc, 1, GL_FALSE, columnMajor16);

    for (auto& existing : m_Impl->pendingUniforms) {
        if (existing.name == name && existing.type == UniformType::Mat4) {
            std::memcpy(existing.data.floatVal, columnMajor16,
                        sizeof(float) * 16);
            return;
        }
    }
    CachedUniform cu;
    cu.name = name;
    cu.type = UniformType::Mat4;
    std::memcpy(cu.data.floatVal, columnMajor16, sizeof(float) * 16);
    m_Impl->pendingUniforms.push_back(std::move(cu));
}

// ── Graphics uniforms (G6): cached by name, flushed at Draw via
// glUniform* against the bound graphics program. ──

namespace {
void UpsertGraphicsUniform(std::vector<CachedUniform>& cache,
                           const char* name, UniformType type,
                           const float* values, size_t valueBytes,
                           int32_t intValue) {
    for (auto& existing : cache) {
        if (existing.name == name && existing.type == type) {
            // NB: intVal aliases floatVal[0] in the union — writing it
            // for float-family types would zero their first element.
            if (type == UniformType::Int) existing.data.intVal = intValue;
            else if (values) std::memcpy(existing.data.floatVal, values, valueBytes);
            return;
        }
    }
    CachedUniform cu;
    cu.name = name;
    cu.type = type;
    if (type == UniformType::Int) cu.data.intVal = intValue;
    else if (values) std::memcpy(cu.data.floatVal, values, valueBytes);
    cache.push_back(std::move(cu));
}
} // namespace

void GL46CommandList::SetGraphicsFloat(const char* name, float value) {
    if (!name) return;
    UpsertGraphicsUniform(m_Impl->pendingGraphicsUniforms, name,
                          UniformType::Float, &value, sizeof(value), 0);
}

void GL46CommandList::SetGraphicsVec2(const char* name, float x, float y) {
    if (!name) return;
    const float values[2] = {x, y};
    UpsertGraphicsUniform(m_Impl->pendingGraphicsUniforms, name,
                          UniformType::Vec2, values, sizeof(values), 0);
}

void GL46CommandList::SetGraphicsVec3(const char* name, float x, float y, float z) {
    if (!name) return;
    const float values[3] = {x, y, z};
    UpsertGraphicsUniform(m_Impl->pendingGraphicsUniforms, name,
                          UniformType::Vec3, values, sizeof(values), 0);
}

void GL46CommandList::SetGraphicsInt(const char* name, int32_t value) {
    if (!name) return;
    UpsertGraphicsUniform(m_Impl->pendingGraphicsUniforms, name,
                          UniformType::Int, nullptr, 0, value);
}

void GL46CommandList::SetGraphicsMat4(const char* name, const float* columnMajor16) {
    if (!name || !columnMajor16) return;
    UpsertGraphicsUniform(m_Impl->pendingGraphicsUniforms, name,
                          UniformType::Mat4, columnMajor16,
                          16 * sizeof(float), 0);
}

void GL46CommandList::ApplyPendingGraphicsUniforms(uint32_t program) {
    for (const auto& u : m_Impl->pendingGraphicsUniforms) {
        GLint loc = m_GL->GetUniformLocation(program, u.name.c_str());
        if (loc < 0) continue;
        switch (u.type) {
            case UniformType::Float:
                m_GL->Uniform1f(loc, u.data.floatVal[0]);
                break;
            case UniformType::Vec2:
                m_GL->Uniform2f(loc, u.data.floatVal[0], u.data.floatVal[1]);
                break;
            case UniformType::Vec3:
                m_GL->Uniform3f(loc, u.data.floatVal[0], u.data.floatVal[1],
                                u.data.floatVal[2]);
                break;
            case UniformType::Int:
                m_GL->Uniform1i(loc, u.data.intVal);
                break;
            case UniformType::Mat4:
                m_GL->UniformMatrix4fv(loc, 1, GL_FALSE, u.data.floatVal);
                break;
        }
    }
}

CommandListType GL46CommandList::GetType() const noexcept { return CommandListType::Direct; }

// ══════════════════════════════════════════════════════════
// GPU 时间戳（Phase 0 Benchmark Baseline）
// GL 立即模式执行 ⇒ 录制点即 GPU 时间线插入点
// ══════════════════════════════════════════════════════════

uint32_t GL46CommandList::WriteTimestamp() {
    if (!m_GL || !m_Impl->isRecording) return kInvalidTimestamp;

    if (!m_Impl->poolReady) {
        m_GL->GenQueries(Impl::kMaxTimestamps, m_Impl->queryPool);
        m_Impl->poolReady = true;
    }
    if (m_Impl->tsCount >= Impl::kMaxTimestamps) {
        static bool warned = false;
        if (!warned) {
            s_Log.Warn("WriteTimestamp: pool exhausted ({}), call ResetTimestamps after resolve",
                       Impl::kMaxTimestamps);
            warned = true;
        }
        return kInvalidTimestamp;
    }

    const uint32_t idx = m_Impl->tsCount++;
    m_GL->QueryCounter(m_Impl->queryPool[idx], GL_TIMESTAMP);
    return idx;
}

bool GL46CommandList::ResolveTimestampSpan(uint32 beginIdx, uint32 endIdx, double& outMs) {
    if (!m_GL || !m_Impl->poolReady) return false;
    if (beginIdx >= m_Impl->tsCount || endIdx >= m_Impl->tsCount || beginIdx > endIdx) return false;

    GLuint64 startNs = 0, endNs = 0;
    m_GL->GetQueryObjectui64v(m_Impl->queryPool[beginIdx], GL_QUERY_RESULT, &startNs);
    if (endIdx > beginIdx)
        m_GL->GetQueryObjectui64v(m_Impl->queryPool[endIdx], GL_QUERY_RESULT, &endNs);
    else
        endNs = startNs;

    outMs = static_cast<double>(endNs - startNs) / 1.0e6;
    return true;
}

void GL46CommandList::ResetTimestamps() {
    // 查询对象复用语义：WaitIdle 后所有查询已完成，直接回卷计数即可。
    // glQueryCounter 对已 signal 的查询对象重新写入是合法操作。
    if (m_Impl->poolReady) m_Impl->tsCount = 0;
}

void GL46CommandList::ExecuteOnMainThread() {}
uint32_t GL46CommandList::GetRecordedCommandCount() const noexcept { return m_Impl->isRecording ? 1 : 0; }

} // namespace RHI
} // namespace Engine
