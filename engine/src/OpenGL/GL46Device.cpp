/**
 * @file GL46Device.cpp
 * @brief OpenGL 4.6 AZDO 设备实现 — 真实 GPU 计算后端
 *
 * 功能：
 *   - 支持两种初始化模式：
 *     1. Initialize() — 传统方式（需外部创建窗口/GL 上下文）
 *     2. InitializeWithGLContext() — 复用已有 GladGLContext
 *   - DSA 缓冲创建（glCreateBuffers + glNamedBufferStorage + 持久映射）
 *   - 计算着色器编译和缓存
 */

#include "Engine/Core/RHI/GL46AZDODevice.h"
#include "Engine/Core/RHI/GPUAllocation.h"
#include "Engine/Core/RHI/MemoryTypes.h"
#include "Engine/Core/Log.h"
#include "GL46ShaderSources.g.h"   // GENERATED — assets/shaders/*.comp.glsl 嵌入（Phase 1 单一真理源）
#include <GLFW/glfw3.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>
#if defined(__linux__)
#include <execinfo.h>
#endif

namespace Engine {
namespace RHI {

static Logger s_Log("GL46Device");

static void APIENTRY GlDebugOutput(GLenum source, GLenum type, GLuint id,
                                   GLenum severity, GLsizei length,
                                   const GLchar* message,
                                   const void* userParam) {
    (void)source; (void)type; (void)id; (void)severity; (void)length;
    (void)userParam;
    std::fprintf(stderr, "[GL DEBUG] %s\n", message ? message : "(null)");
#if defined(__linux__)
    // Under ENGINE_GL_DEBUG the message alone rarely names the offending engine
    // call, so print the stack of the GL call that raised it.
    void* frames[24];
    const int n = backtrace(frames, 24);
    backtrace_symbols_fd(frames, n, 2);
#endif
}

struct GL46Device::Impl { bool initialized{false}; };

// ── GL_KHR_debug 对象标签辅助函数 ──
// 方便在 Nsight Graphics 中直接识别 GPU 对象
static void SetGLObjectLabel(GladGLContext& gl, GLenum identifier, GLuint name, const char* label) {
    if (gl.ObjectLabel) {
        gl.ObjectLabel(identifier, name, -1, label);
    }
}

static constexpr uint64_t HashString64(const char* str) noexcept {
    uint64_t h = 0xCBF29CE484222325ull;
    while (*str) { h ^= (uint8_t)*str++; h *= 0x100000001B3ull; }
    return h;
}

static uint32 CompileGLShader(GladGLContext& gl, uint32 type, const char* source) {
    uint32 id = gl.CreateShader(type);
    if (id == 0) return 0;
    gl.ShaderSource(id, 1, &source, nullptr);
    gl.CompileShader(id);
    int success = 0;
    gl.GetShaderiv(id, GL_COMPILE_STATUS, &success);
    if (!success) {
        char log[1024];
        gl.GetShaderInfoLog(id, 1024, nullptr, log);
        s_Log.Error("Shader compile error: {}", log);
        gl.DeleteShader(id);
        return 0;
    }
    return id;
}

static uint32 LinkGraphicsProgram(GladGLContext& gl, uint32 vs, uint32 fs) {
    uint32 prog = gl.CreateProgram();
    if (!prog) return 0;
    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    gl.LinkProgram(prog);
    int success = 0;
    gl.GetProgramiv(prog, GL_LINK_STATUS, &success);
    if (!success) {
        char log[1024];
        gl.GetProgramInfoLog(prog, 1024, nullptr, log);
        s_Log.Error("Graphics program link error: {}", log);
        gl.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

static uint32 LinkComputeProgram(GladGLContext& gl, uint32 cs) {
    uint32 prog = gl.CreateProgram();
    gl.AttachShader(prog, cs);
    gl.LinkProgram(prog);
    int success = 0;
    gl.GetProgramiv(prog, GL_LINK_STATUS, &success);
    if (!success) {
        char log[1024];
        gl.GetProgramInfoLog(prog, 1024, nullptr, log);
        s_Log.Error("Compute program link error: {}", log);
        gl.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

GL46Device::GL46Device() : m_Impl(std::make_unique<Impl>()) {}
GL46Device::~GL46Device() { Shutdown(); }

void GL46Device::Shutdown() {
    if (m_GL) {
        for (auto& [hash, prog] : m_ComputePrograms) {
            if (prog.program) { m_GL->DeleteProgram(prog.program); prog.program = 0; }
        }
        for (auto& [hash, program] : m_GraphicsPrograms) {
            if (program) { m_GL->DeleteProgram(program); }
        }
    }
    m_ComputePrograms.clear();
    m_GraphicsPrograms.clear();
    m_IsStub = true;
    if (m_Impl) m_Impl->initialized = false;
}

bool GL46Device::Initialize(void* windowHandle, uint32_t width, uint32_t height) {
    (void)windowHandle; (void)width; (void)height;
    if (m_Impl->initialized) return true;
    if (!m_GL) {
        s_Log.Info("[GL46] Device stub initialized (no GL context)");
        m_Impl->initialized = true; m_IsStub = true;
        m_DeviceName = "OpenGL 4.6 AZDO (stub)";
        return true;
    }
    return true;
}

bool GL46Device::InitializeWithGLContext(GladGLContext* glContext, uint32_t width, uint32_t height) {
    if (!glContext) return false;
    m_GL = glContext; m_OwnsContext = false;

    const char* vendor   = (const char*)m_GL->GetString(GL_VENDOR);
    const char* renderer = (const char*)m_GL->GetString(GL_RENDERER);
    const char* version  = (const char*)m_GL->GetString(GL_VERSION);
    std::stringstream ss;
    ss << (renderer ? renderer : "Unknown") << " (" << (vendor ? vendor : "Unknown")
       << ") — OpenGL " << (version ? version : "?");
    m_DeviceName = ss.str();
    s_Log.Info("[GL46] Device initialized: {}", m_DeviceName);

    // Opt-in debug output (ENGINE_GL_DEBUG=1): Mesa then reports the precise
    // reason for API errors (e.g. why glDrawElements raised
    // GL_INVALID_OPERATION), which is otherwise just a bare error code.
    if (std::getenv("ENGINE_GL_DEBUG") && m_GL->DebugMessageCallback) {
        m_GL->Enable(GL_DEBUG_OUTPUT);
        m_GL->Enable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        m_GL->DebugMessageCallback(&GlDebugOutput, nullptr);
    }

    if (!CompileComputeShaders()) {
        s_Log.Error("Failed to compile compute shaders — stub fallback");
        m_IsStub = true; m_Impl->initialized = true; return true;
    }
    m_IsStub = false; m_Impl->initialized = true; return true;
}

bool GL46Device::CompileComputeShaders() {
    // 表驱动注册：新增 compute 着色器只需
    //   1) assets/shaders/<name>.comp.glsl 放置源文件（单一真理源）
    //   2) 在此表追加 { 注册名, Nsight 标签 }
    struct ComputeProgDesc { const char* name; const char* nsightLabel; };
    static constexpr ComputeProgDesc kComputeProgs[] = {
        { "gpu_physics_integrate",        "CS_Integrate"        },
        { "gpu_physics_collide",          "CS_Collide"          },
        { "gpu_physics_hash_clear",       "CS_HashClear"        },
        { "gpu_physics_hash_build",       "CS_HashBuild"        },
        { "gpu_physics_hash_scan",        "CS_HashScan"         },
        { "gpu_physics_hash_scatter",     "CS_HashScatter"      },
        { "gpu_physics_collide_spatial",  "CS_CollideSpatial"   },
        { "gpu_particles_update",         "CS_ParticlesUpdate"  },
    };

    for (const auto& desc : kComputeProgs) {
        const auto* entry = ShaderSources::Find(desc.name);
        if (!entry) {
            s_Log.Error("Shader source '{}' missing from GL46ShaderSources.g.h "
                        "(regenerate via tools/embed_shaders.cmake)", desc.name);
            return false;
        }

        GL46ComputeProgram prog;
        const std::string source(entry->source);
        uint32 cs = CompileGLShader(*m_GL, GL_COMPUTE_SHADER, source.c_str());
        if (!cs) return false;
        prog.program = LinkComputeProgram(*m_GL, cs); m_GL->DeleteShader(cs);
        if (!prog.program) return false;
        prog.nameHash = HashString64(desc.name);
        m_ComputePrograms[prog.nameHash] = std::move(prog);
        // Nsight 标签：在 GPU 调试器中直接显示（如 "CS_Integrate"）
        SetGLObjectLabel(*m_GL, GL_PROGRAM, prog.program, desc.nsightLabel);
        s_Log.Info("Compute program '{}' compiled (md5-tracked embedded source)", desc.name);
    }
    return true;
}

GL46ComputeProgram* GL46Device::GetComputeProgram(uint64_t nameHash) const {
    auto it = m_ComputePrograms.find(nameHash);
    return (it != m_ComputePrograms.end()) ? const_cast<GL46ComputeProgram*>(&it->second) : nullptr;
}

// ── Graphics programs (9.242) ────────────────────────────────────
// 表驱动注册（与 compute 同一模式）：调用方以 SID("...") 命名 shader，
// 设备按 (vsHash, psHash) 对在表中找到嵌入源码（ShaderSources
// kGraphics，键为文件名）并懒编译。未登记者 program=0（绘制跳过）。
struct GraphicsProgDescInfo {
    const char* vsName;   // SID 名（调用方 desc.vertexShader）
    const char* psName;   // SID 名（调用方 desc.pixelShader）
    const char* vsKey;    // 嵌入源键（文件名，如 "gl46_probe.vert"）
    const char* psKey;
    const char* nsightLabel;
};
static constexpr GraphicsProgDescInfo kGraphicsProgs[] = {
    { "gl46_probe_vs", "gl46_probe_ps", "gl46_probe.vert", "gl46_probe.frag", "PS_Gl46Probe" },
    { "gl46_tri_vs", "gl46_tri_ps", "gl46_tri.vert", "gl46_tri.frag", "PS_Gl46Tri" },
    { "gl46_tex_vs", "gl46_tex_ps", "gl46_tex.vert", "gl46_tex.frag", "PS_Gl46Tex" },
    { "gl46_ubo_vs", "gl46_ubo_ps", "gl46_ubo.vert", "gl46_ubo.frag", "PS_Gl46Ubo" },
    { "deferred_lighting_vs", "deferred_lighting_ps", "deferred_fullscreen.vert", "deferred_light.frag", "PS_DeferredLighting" },
    { "post_fullscreen_vs", "post_bloom_extract", "post_fullscreen.vert", "post_bloom_extract.frag", "PS_PostExtract" },
    { "post_fullscreen_vs", "post_bloom_down", "post_fullscreen.vert", "post_bloom_down.frag", "PS_PostBloomDown" },
    { "post_fullscreen_vs", "post_bloom_up", "post_fullscreen.vert", "post_bloom_up.frag", "PS_PostBloomUp" },
    { "post_fullscreen_vs", "post_bloom_composite", "post_fullscreen.vert", "post_bloom_composite.frag", "PS_PostBloomComposite" },
    { "post_fullscreen_vs", "post_tonemap_aces", "post_fullscreen.vert", "post_tonemap_aces.frag", "PS_PostTonemap" },
    { "post_fullscreen_vs", "post_fxaa", "post_fullscreen.vert", "post_fxaa.frag", "PS_PostFxaa" },
    { "post_fullscreen_vs", "post_taa", "post_fullscreen.vert", "post_taa.frag", "PS_PostTaa" },
    { "post_fullscreen_vs", "post_dof_coc", "post_fullscreen.vert", "post_dof_coc.frag", "PS_PostDof" },
    { "gl46_tex_vs", "gl46_arr_ps", "gl46_tex.vert", "gl46_arr.frag", "PS_Gl46Arr" },
    { "gl46_inst_vs", "gl46_inst_ps", "gl46_inst.vert", "gl46_inst.frag", "PS_Gl46Inst" },
    { "gl46_particle_vs", "gl46_particle_ps", "gpu_particles.vert", "gpu_particles.frag", "PS_Gl46Particles" },
};

uint32_t GL46Device::GetOrCompileGraphicsProgram(const GraphicsPSODesc& desc) {
    if (!m_GL || m_IsStub) return 0;
    const uint64_t pairHash =
        desc.vertexShader.Value() * 31ull + desc.pixelShader.Value();
    auto cached = m_GraphicsPrograms.find(pairHash);
    if (cached != m_GraphicsPrograms.end()) return cached->second;

    const GraphicsProgDescInfo* found = nullptr;
    for (const auto& entry : kGraphicsProgs) {
        if (HashString64(entry.vsName) == desc.vertexShader.Value() &&
            HashString64(entry.psName) == desc.pixelShader.Value()) {
            found = &entry;
            break;
        }
    }
    if (!found) {
        s_Log.Warn("Graphics PSO shader pair not registered "
                   "(vs={:#x}, ps={:#x}); draws will be skipped",
                   desc.vertexShader.Value(), desc.pixelShader.Value());
        m_GraphicsPrograms[pairHash] = 0;
        return 0;
    }
    const auto* vsEntry = ShaderSources::FindGraphics(found->vsKey);
    const auto* psEntry = ShaderSources::FindGraphics(found->psKey);
    if (!vsEntry || !psEntry) {
        s_Log.Error("Graphics shader source missing for '{}'/'{}' "
                    "(regenerate via tools/embed_shaders.cmake)",
                    found->vsKey, found->psKey);
        m_GraphicsPrograms[pairHash] = 0;
        return 0;
    }
    const std::string vsSource(vsEntry->source);
    const std::string psSource(psEntry->source);
    const uint32 vs = CompileGLShader(*m_GL, GL_VERTEX_SHADER, vsSource.c_str());
    const uint32 fs = CompileGLShader(*m_GL, GL_FRAGMENT_SHADER, psSource.c_str());
    uint32 program = 0;
    if (vs && fs) program = LinkGraphicsProgram(*m_GL, vs, fs);
    if (vs) m_GL->DeleteShader(vs);
    if (fs) m_GL->DeleteShader(fs);
    if (program && m_GL->ObjectLabel) {
        m_GL->ObjectLabel(GL_PROGRAM, program, -1, found->nsightLabel);
    }
    m_GraphicsPrograms[pairHash] = program;
    return program;
}

// ── Buffer 创建 ──
std::shared_ptr<IRHIBuffer> GL46Device::CreateBuffer(const RHIBufferDesc& desc) {
    auto buffer = std::make_shared<GL46Buffer>();
    GPUAllocation alloc; alloc.size = desc.size;
    buffer->m_Allocation = alloc; buffer->m_Size = desc.size;

    if (m_IsStub || !m_GL) {
        buffer->m_MappedPtr = std::malloc(desc.size > 0 ? desc.size : 1);
        if (buffer->m_MappedPtr) std::memset(buffer->m_MappedPtr, 0, desc.size);
        buffer->m_Persistent = false;
    } else {
        GladGLContext& gl = *m_GL; uint32_t glBuf = 0;
        gl.CreateBuffers(1, &glBuf);

        GLbitfield storageFlags = GL_DYNAMIC_STORAGE_BIT;
        GLbitfield mapFlags = 0;

        // MemoryUsage: GPU_Only, CPU_To_GPU, GPU_To_CPU, CPU_Only
        // 必须使用 GL_MAP_COHERENT_BIT 确保 CPU 写入 → GPU 可见，GPU 写入 → CPU 可见
        MemoryUsage u = desc.memoryUsage;
        if (u == MemoryUsage::CPU_To_GPU || u == MemoryUsage::CPU_Only) {
            storageFlags |= GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            mapFlags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            buffer->m_Persistent = true;
        } else if (u == MemoryUsage::GPU_To_CPU) {
            storageFlags |= GL_MAP_READ_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            mapFlags = GL_MAP_READ_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            buffer->m_Persistent = true;
        } else {
            storageFlags |= GL_MAP_READ_BIT | GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            mapFlags = GL_MAP_READ_BIT | GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | GL_MAP_COHERENT_BIT;
            buffer->m_Persistent = true;
        }

        uint64_t bufSize = desc.size > 0 ? desc.size : 1;
        const void* initData = desc.initialData;
        gl.NamedBufferStorage(glBuf, (GLsizeiptr)bufSize, initData, storageFlags);

        if (buffer->m_Persistent) {
            void* mapped = gl.MapNamedBufferRange(glBuf, 0, (GLsizeiptr)bufSize, mapFlags);
            if (mapped) {
                buffer->m_MappedPtr = mapped;
                if (!initData) std::memset(mapped, 0, (size_t)bufSize);
            } else { buffer->m_Persistent = false; }
        }
        buffer->m_GLBuffer = glBuf;
        // Nsight 标签：在 GPU 调试器中直接识别缓冲区用途
        // 根据 memoryUsage 打上有意义的标签
        const char* bufLabel = "GPUBuffer";
        switch (u) {
            case MemoryUsage::GPU_Only:  bufLabel = "GPUBuffer_GPUOnly"; break;
            case MemoryUsage::CPU_To_GPU: bufLabel = "GPUBuffer_Upload"; break;
            case MemoryUsage::GPU_To_CPU: bufLabel = "GPUBuffer_Readback"; break;
            case MemoryUsage::CPU_Only:  bufLabel = "GPUBuffer_CPUOnly"; break;
        }
        SetGLObjectLabel(gl, GL_BUFFER, glBuf, bufLabel);

        if (!initData && !buffer->m_MappedPtr) {
            std::vector<uint8_t> zero(bufSize, 0);
            gl.NamedBufferSubData(glBuf, 0, (GLsizeiptr)bufSize, zero.data());
        }
    }
    return buffer;
}

namespace {

struct GLTextureFormatInfo {
    GLint internalFormat = 0;
    GLenum format = 0;
    GLenum type = GL_UNSIGNED_BYTE;
};

// All uncompressed formats with direct GL equivalents (9.267).
// BCn compressed formats stay unmapped ({}): the caller leaves the
// texture unallocated (handle 0, dims recorded) rather than guessing
// a compressed layout/upload path with no current consumer.
GLTextureFormatInfo ToGLTextureFormat(Format format) {
    switch (format) {
        case Format::RGBA8_UNorm:  return {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE};
        case Format::RGBA8_sRGB:   return {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE};
        // BGRA8: core GL has no BGRA8 internal format; storage uses
        // RGBA8/SRGB8_ALPHA8 and CreateTexture applies an R<->B
        // swizzle (sampling side). Render-target writes stay RGBA.
        case Format::BGRA8_UNorm:  return {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE};
        case Format::BGRA8_sRGB:   return {GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE};
        case Format::RGBA8_SNorm:  return {GL_RGBA8_SNORM, GL_RGBA, GL_BYTE};
        case Format::RGBA8_UInt:   return {GL_RGBA8UI, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE};
        case Format::RGBA8_SInt:   return {GL_RGBA8I, GL_RGBA_INTEGER, GL_BYTE};
        case Format::R8_UNorm:     return {GL_R8, GL_RED, GL_UNSIGNED_BYTE};
        case Format::R8_SNorm:    return {GL_R8_SNORM, GL_RED, GL_BYTE};
        case Format::R8_UInt:     return {GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE};
        case Format::R8_SInt:     return {GL_R8I, GL_RED_INTEGER, GL_BYTE};
        case Format::R16_UNorm:    return {GL_R16, GL_RED, GL_UNSIGNED_SHORT};
        case Format::R16_SNorm:    return {GL_R16_SNORM, GL_RED, GL_SHORT};
        case Format::R16_UInt:     return {GL_R16UI, GL_RED_INTEGER, GL_UNSIGNED_SHORT};
        case Format::R16_SInt:     return {GL_R16I, GL_RED_INTEGER, GL_SHORT};
        case Format::R16_Float:    return {GL_R16F, GL_RED, GL_HALF_FLOAT};
        case Format::R32_UInt:     return {GL_R32UI, GL_RED_INTEGER, GL_UNSIGNED_INT};
        case Format::R32_SInt:     return {GL_R32I, GL_RED_INTEGER, GL_INT};
        case Format::R32_Float:    return {GL_R32F, GL_RED, GL_FLOAT};
        case Format::RG8_UNorm:    return {GL_RG8, GL_RG, GL_UNSIGNED_BYTE};
        case Format::RG8_SNorm:    return {GL_RG8_SNORM, GL_RG, GL_BYTE};
        case Format::RG8_UInt:     return {GL_RG8UI, GL_RG_INTEGER, GL_UNSIGNED_BYTE};
        case Format::RG8_SInt:     return {GL_RG8I, GL_RG_INTEGER, GL_BYTE};
        case Format::RG16_UNorm:   return {GL_RG16, GL_RG, GL_UNSIGNED_SHORT};
        case Format::RG16_SNorm:   return {GL_RG16_SNORM, GL_RG, GL_SHORT};
        case Format::RG16_UInt:    return {GL_RG16UI, GL_RG_INTEGER, GL_UNSIGNED_SHORT};
        case Format::RG16_SInt:    return {GL_RG16I, GL_RG_INTEGER, GL_SHORT};
        case Format::RG16_Float:   return {GL_RG16F, GL_RG, GL_HALF_FLOAT};
        case Format::RG32_UInt:    return {GL_RG32UI, GL_RG_INTEGER, GL_UNSIGNED_INT};
        case Format::RG32_SInt:    return {GL_RG32I, GL_RG_INTEGER, GL_INT};
        case Format::RG32_Float:   return {GL_RG32F, GL_RG, GL_FLOAT};
        case Format::RGB32_UInt:   return {GL_RGB32UI, GL_RGB_INTEGER, GL_UNSIGNED_INT};
        case Format::RGB32_SInt:   return {GL_RGB32I, GL_RGB_INTEGER, GL_INT};
        case Format::RGB32_Float:  return {GL_RGB32F, GL_RGB, GL_FLOAT};
        case Format::RGBA16_UNorm: return {GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT};
        case Format::RGBA16_SNorm: return {GL_RGBA16_SNORM, GL_RGBA, GL_SHORT};
        case Format::RGBA16_UInt:  return {GL_RGBA16UI, GL_RGBA_INTEGER, GL_UNSIGNED_SHORT};
        case Format::RGBA16_SInt:  return {GL_RGBA16I, GL_RGBA_INTEGER, GL_SHORT};
        case Format::RGBA16_Float: return {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT};
        case Format::RGBA32_UInt:  return {GL_RGBA32UI, GL_RGBA_INTEGER, GL_UNSIGNED_INT};
        case Format::RGBA32_SInt:  return {GL_RGBA32I, GL_RGBA_INTEGER, GL_INT};
        case Format::RGBA32_Float: return {GL_RGBA32F, GL_RGBA, GL_FLOAT};
        case Format::D16_UNorm:            return {GL_DEPTH_COMPONENT16, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT};
        case Format::D32_Float:            return {GL_DEPTH_COMPONENT32F, GL_DEPTH_COMPONENT, GL_FLOAT};
        case Format::D24_UNorm_S8_UInt:    return {GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8};
        case Format::D32_Float_S8_UInt:    return {GL_DEPTH32F_STENCIL8, GL_DEPTH_STENCIL, GL_FLOAT_32_UNSIGNED_INT_24_8_REV};
        default:                    return {};
    }
}

} // namespace

std::shared_ptr<IRHITexture> GL46Device::CreateTexture(const TextureDesc& desc) {
    auto texture = std::make_shared<GL46Texture>();
    texture->SetSize(desc.width, desc.height, desc.format);
    if (!m_GL || m_IsStub || desc.width == 0 || desc.height == 0) {
        return texture; // recorded dims, no GL allocation
    }
    const bool multisample = desc.sampleCount > 1;
    if (desc.depth > 1 || (multisample && desc.arrayLayers > 1)) {
        s_Log.Warn("CreateTexture: 3D textures and layered multisample "
                   "textures are not supported ({}x{}x{} x{}, {} samples); "
                   "returning unallocated",
                   desc.width, desc.height, desc.depth, desc.arrayLayers,
                   desc.sampleCount);
        return texture;
    }
    const GLTextureFormatInfo info = ToGLTextureFormat(desc.format);
    if (info.internalFormat == 0) {
        s_Log.Warn("CreateTexture: format {} not mapped to GL; returning unallocated",
                   static_cast<int>(desc.format));
        return texture;
    }

    GladGLContext& gl = *m_GL;
    uint32_t handle = 0;
    const bool layered = desc.arrayLayers > 1;
    const uint32_t target = multisample ? GL_TEXTURE_2D_MULTISAMPLE
                                        : (layered ? GL_TEXTURE_2D_ARRAY
                                                   : GL_TEXTURE_2D);
    texture->SetTarget(target);
    gl.CreateTextures(target, 1, &handle);
    if (handle == 0) return texture;
    const uint32_t levels = std::max(1u, desc.mipLevels);
    if (multisample) {
        // Multisample storage has no mip chain, no filtering/wrap
        // parameters and no upload path; contents come from rendering
        // and reach consumers via ResolveTexture (9.281).
        gl.TextureStorage2DMultisample(
            handle, static_cast<GLsizei>(desc.sampleCount), info.internalFormat,
            static_cast<GLsizei>(desc.width), static_cast<GLsizei>(desc.height),
            GL_TRUE);
        if (desc.initialData) {
            s_Log.Warn("CreateTexture: initialData ignored for multisample "
                       "storage; resolve after rendering instead");
        }
        texture->SetGLHandle(handle);
        return texture;
    }
    if (layered) {
        gl.TextureStorage3D(handle, static_cast<GLint>(levels), info.internalFormat,
                            static_cast<GLsizei>(desc.width),
                            static_cast<GLsizei>(desc.height),
                            static_cast<GLsizei>(desc.arrayLayers));
    } else {
        gl.TextureStorage2D(handle, static_cast<GLint>(levels), info.internalFormat,
                            static_cast<GLsizei>(desc.width),
                            static_cast<GLsizei>(desc.height));
    }
    gl.TextureParameteri(handle, GL_TEXTURE_MIN_FILTER,
                         levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    gl.TextureParameteri(handle, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TextureParameteri(handle, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TextureParameteri(handle, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (desc.format == Format::BGRA8_UNorm || desc.format == Format::BGRA8_sRGB) {
        // Storage is RGBA-ordered; BGRA uploads/samples swap R<->B.
        gl.TextureParameteri(handle, GL_TEXTURE_SWIZZLE_R, GL_BLUE);
        gl.TextureParameteri(handle, GL_TEXTURE_SWIZZLE_G, GL_GREEN);
        gl.TextureParameteri(handle, GL_TEXTURE_SWIZZLE_B, GL_RED);
        gl.TextureParameteri(handle, GL_TEXTURE_SWIZZLE_A, GL_ALPHA);
    }
    if (desc.initialData) {
        if (layered) {
            // Single-layer upload to layer 0 via 2D subimage.
            gl.TextureSubImage3D(handle, 0, 0, 0, 0,
                                 static_cast<GLsizei>(desc.width),
                                 static_cast<GLsizei>(desc.height), 1,
                                 info.format, info.type, desc.initialData);
        } else {
            gl.TextureSubImage2D(handle, 0, 0, 0,
                                 static_cast<GLsizei>(desc.width),
                                 static_cast<GLsizei>(desc.height),
                                 info.format, info.type, desc.initialData);
        }
    }
    texture->SetGLHandle(handle);
    return texture;
}

std::shared_ptr<IRHIPipelineState> GL46Device::CreateGraphicsPSO(const GraphicsPSODesc& desc) {
    auto pso = std::make_shared<GL46PipelineState>(); pso->Desc = desc;
    pso->program = GetOrCompileGraphicsProgram(desc);
    return pso;
}

std::shared_ptr<IRHIPipelineState> GL46Device::CreateComputePSO(const ComputePSODesc& desc) {
    auto pso = std::make_shared<GL46ComputePipelineState>();
    uint64_t hash = desc.computeShader.Value();
    pso->program = GetComputeProgram(hash);
    if (!pso->program) s_Log.Warn("Compute program not found for shader hash 0x{:016x}", hash);
    return pso;
}

std::unique_ptr<IRHICommandList> GL46Device::CreateCommandList(CommandListType) {
    auto cmd = std::make_unique<GL46CommandList>();
    cmd->SetGLContext(m_GL);
    cmd->SetDrawCallSink(m_DrawCallSink);
    return cmd;
}

IRHICommandQueue* GL46Device::GetQueue(QueueType) {
    if (!m_Queue || m_QueueGl != m_GL) {
        m_Queue = std::make_unique<GL46Queue>(m_GL);
        m_QueueGl = m_GL;
    }
    return m_Queue.get();
}

std::unique_ptr<IRHISwapChain> GL46Device::CreateSwapChain(const SwapChainDesc& desc) {
    return std::make_unique<GL46SwapChain>(this, m_GL, desc);
}

void GL46Device::WaitIdle() { if (m_GL && !m_IsStub) m_GL->Finish(); }
const char* GL46Device::GetDeviceName() const { return m_DeviceName.c_str(); }

bool GL46Device::SupportsGpuTimestamps() const {
    if (!m_GL || m_IsStub) return false;
    if (!glfwGetCurrentContext()) return false;
    GLint bits = 0;
    m_GL->GetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &bits);
    return bits > 0;
}

GL46Buffer::~GL46Buffer() {}
uint64_t GL46Buffer::GetSize() const noexcept { return m_Size; }
const GPUAllocation& GL46Buffer::GetAllocation() const noexcept { return m_Allocation; }

} // namespace RHI
} // namespace Engine