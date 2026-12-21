// ═════════════════════════════════════════════════════════
// GENERATED FILE — DO NOT EDIT
// Source of truth : assets/shaders/*.comp.glsl (8 files) + *.vert/*.frag (24 files)
// Regenerator     : tools/embed_shaders.cmake (invoked by engine/CMakeLists.txt)
// Contract        : docs/GPU-Physics-v3.0-Simulation-Domain-Architecture.md · Phase 1
// ═════════════════════════════════════════════════════════

#pragma once
#include <string_view>

namespace Engine {
namespace RHI {
namespace ShaderSources {

struct Entry {
    std::string_view name;    ///< PSO 注册名
    std::string_view source;  ///< 完整 GLSL 源码（含 #version）
};

inline constexpr Entry kCompute[] = {
    // assets/shaders/gpu_particles_update.comp.glsl  md5:0a88e1201e27982ed8ca331a77278cdc
    { "gpu_particles_update",
      R"GLSL_EMBED_7F3A(#version 460 core
// GPU particle simulation update (9.319): RHI compute pass.
// Runs through IRHICommandList::Dispatch with a persistent particle buffer
// (binding 0). Struct layout is 64 bytes and matches GPUParticle in C++.
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

struct Particle {
    vec4 position;   // xyz world position, w padding
    vec4 velocity;   // xyz velocity, w padding
    vec4 color;      // rgba
    float size;
    float lifetime;
    float age;
    uint alive;
};

layout(std430, binding = 0) buffer ParticleBuf {
    Particle particles[];
} buf;

uniform float u_DeltaTime;
uniform float u_Gravity;
uniform float u_Bounce;
uniform uint u_MaxParticles;
// 9.331: optional scene-depth collision through RHI compute sampling:
// u_DepthTexture is bound at texture unit / binding 1, u_ViewProj maps
// world -> clip, and the depth texture stores normalized device depth
// (ndc.z * 0.5 + 0.5) in the red channel. Disabled keeps the analytic path.
layout(binding = 1) uniform sampler2D u_DepthTexture;
uniform mat4 u_ViewProj;
uniform float u_DepthBias;
uniform uint u_DepthCollisionEnabled;

void main() {
    uint id = gl_GlobalInvocationID.x;
    if (id >= u_MaxParticles) return;

    Particle p = buf.particles[id];
    if (p.alive == 0u) return;

    p.age += u_DeltaTime;
    if (p.age >= p.lifetime) {
        p.alive = 0u;
        buf.particles[id] = p;
        return;
    }

    p.velocity.y += u_Gravity * u_DeltaTime;
    p.position.xyz += p.velocity.xyz * u_DeltaTime;
    if (p.position.y < 0.0) {
        p.position.y = 0.0;
        p.velocity.y = abs(p.velocity.y) * u_Bounce;
    }
    if (u_DepthCollisionEnabled != 0u) {
        vec4 clip = u_ViewProj * vec4(p.position.xyz, 1.0);
        if (clip.w > 1e-6) {
            vec3 ndc = clip.xyz / clip.w;
            vec2 uv = ndc.xy * 0.5 + 0.5;
            if (all(greaterThanEqual(uv, vec2(0.0))) &&
                all(lessThanEqual(uv, vec2(1.0)))) {
                float sceneDepth = texture(u_DepthTexture, uv).r;
                float particleDepth = ndc.z * 0.5 + 0.5;
                if (particleDepth > sceneDepth + u_DepthBias) {
                    vec4 world = inverse(u_ViewProj) *
                                 vec4(ndc.xy, sceneDepth * 2.0 - 1.0, 1.0);
                    if (abs(world.w) > 1e-6) {
                        vec3 surface = world.xyz / world.w;
                        p.position.xyz = mix(p.position.xyz, surface, 0.5);
                        p.velocity.y = abs(p.velocity.y) * u_Bounce;
                    }
                }
            }
        }
    }
    buf.particles[id] = p;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_physics_collide.comp.glsl  md5:6a2d2e390ad853577a22acdc980415f2
    { "gpu_physics_collide",
      R"GLSL_EMBED_7F3A(#version 460 core
// ════════════════════════════════════════════════════════════════
// gpu_physics_collide.comp.glsl — GPU 物理 Collide Pass（单一真理源）
//
// 本文件是运行时着色器的唯一来源：
//   构建期由 tools/embed_shaders.cmake 嵌入至
//   engine/src/OpenGL/GL46ShaderSources.g.h（GENERATED, DO NOT EDIT）
// 修改本文件 → 重新构建 → 自动生效。禁止在 C++ 中手写 GLSL。
//
// ── 绑定契约（Phase 2 Ping-Pong）────────────────────────────
// PSO 注册名     : "gpu_physics_collide"     （Nsight 标签: CS_Collide）
// SSBO binding 0 : InBuf  — std430 readonly，积分后状态（稳定快照输入）
// SSBO binding 1 : OutBuf — std430，碰撞修正结果
// Workgroup      : local_size_x = 256 = GPUPhysicsConfig::workGroupSize
//
// ── Uniform 契约（与 GPUPhysicsEngine::RecordCollidePass 对应）──
//   u_Dt            float  （当前未消费；Phase 4 空间哈希将使用）
//   u_Restitution   float  碰撞弹性系数
//   u_ParticleCount uint   粒子总数（越界守卫 + 暴力遍历上界）
//
// ── 算法状态 ────────────────────────────────────────────────
// 当前为 O(N²) 全量暴力遍历 —— Phase 0 基线实测（RTX 3070 Laptop）:
//   16K=13.3ms / 64K=110.7ms / 256K≈1.27s
// Phase 4 将替换为空间哈希网格 26-Cell 邻接遍历，
// 本实现保留作为 Ring7 内核等价性 diff 的参考路径。
//
// ── 求解语义变更（Phase 2）─────────────────────────────────
// 旧版：单缓冲原位更新（Gauss-Seidel 式，读到的邻居可能已被本趟修改）
// 新版：src→dst 分离（Jacobi 式，全部线程读同一稳定输入快照）
//       ⇒ 确定性提升：同输入必产生同输出，与线程调度顺序无关
// ════════════════════════════════════════════════════════════════

layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

struct Particle {
    vec3  position;
    float radius;
    vec3  velocity;
    float mass;
    vec4  color;
    float padding[4];
};

layout(std430, binding = 0) readonly buffer InBuf {
    Particle particles[];
} inBuf;

layout(std430, binding = 1) buffer OutBuf {
    Particle particles[];
} outBuf;

uniform float u_Dt;
uniform float u_Restitution;
uniform uint  u_ParticleCount;

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= u_ParticleCount) return;

    Particle p = inBuf.particles[idx];
    vec3 originPos = p.position;   ///< 真 Jacobi：距离始终基于快照位置（顺序无关）
    uint probeEval = 0u;   // DEBUG PROBE (Phase 4)
    uint probeFix  = 0u;   // DEBUG PROBE (Phase 4)

    // 碰撞搜索：遍历所有粒子（暴力参考实现，读稳定快照）
    // Phase 4 将替换为空间哈希网格 26-Cell 邻接遍历
    for (uint j = 0; j < u_ParticleCount; ++j) {
        if (j == idx) continue;
        Particle other = inBuf.particles[j];
        vec3 diff = other.position - originPos;
        float dist = length(diff);
        float minDist = p.radius + other.radius;

        if (dist < minDist && dist > 0.0001) {
            vec3 normal = diff / dist;
            float overlap = minDist - dist;
            float totalMass = p.mass + other.mass;
            if (totalMass < 0.0001) continue;
            float pWeight = other.mass / totalMass;
            p.position -= normal * overlap * pWeight;

            vec3 relVel = p.velocity - other.velocity;
            float velAlongNormal = dot(relVel, normal);
            if (velAlongNormal < 0.0) {
                vec3 impulse = normal * velAlongNormal * (1.0 + u_Restitution) / totalMass;
                p.velocity -= impulse * other.mass;
            }
            ++probeFix;
        }
        ++probeEval;
    }

    // 无条件写回 —— 未碰撞粒子也必须落到目标槽位（Ping-Pong 完整性）
    p.padding[0] = uintBitsToFloat(probeEval);   // DEBUG PROBE (Phase 4)
    p.padding[1] = uintBitsToFloat(probeFix);    // DEBUG PROBE (Phase 4)
    outBuf.particles[idx] = p;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_physics_collide_spatial.comp.glsl  md5:418ae697cbb66d1b9782ffebdc2f20e2
    { "gpu_physics_collide_spatial",
      R"GLSL_EMBED_7F3A(#version 460 core
// ════════════════════════════════════════════════════════════════
// gpu_physics_collide_spatial.comp.glsl — 27-Cell 邻域 Jacobi 碰撞（Phase 4-C/D）
//
// 本文件是运行时着色器的唯一来源（构建期嵌入 GL46ShaderSources.g.h）。
//
// ── 绑定契约 ────────────────────────────────────────────────
// PSO 注册名     : "gpu_physics_collide_spatial" （Nsight 标签: CS_CollideSpatial）
// SSBO binding 0 : InBuf     — readonly，稳定输入快照（与 brute-force 版一致）
// SSBO binding 1 : OutBuf    — 碰撞修正结果
// SSBO binding 4 : StartBuf  — uint cellStart[]（排他前缀和，长度 = cell 数）
// SSBO binding 5 : SortedBuf — uint sortedIdx[]（按 cell 分组的粒子索引）
//
// ── Uniform 契约（与 RecordCollideSpatialPass 对应）──────────
//   u_Dt            float  （未消费，保持与 brute-force 内核绑定兼容）
//   u_Restitution   float
//   u_ParticleCount uint
//   u_GridMin / u_CellSize / u_GridDim(vec3)  — 与 hash_build 相同
//
// ── 语义约束（Phase 4 核心架构红线）─────────────────────────
// 求解器语义与 brute-force 版【逐行一致】：
//   - Jacobi 快照：全部线程只读 InBuf，写 OutBuf，无原位修改
//   - 无条件写回所有槽位
//   - 冲量公式 / 质量加权位置修正 / 弹性系数完全相同
// 空间哈希仅改变"评估哪些候选对"：
//   候选集 = 27 个邻接 cell 的有序分段 [cellStart[c], cellStart[c+1])
//   完备性条件：cellSize ≥ 2×maxRadius ⇒ 所有可能接触对必然落在
//   27-cell 邻域内（Ring7 由 1-step Δv/Δpos 门禁验证）
// ════════════════════════════════════════════════════════════════

layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

struct Particle {
    vec3  position;
    float radius;
    vec3  velocity;
    float mass;
    vec4  color;
    float padding[4];
};

layout(std430, binding = 0) readonly buffer InBuf {
    Particle particles[];
} inBuf;

layout(std430, binding = 1) writeonly buffer OutBuf {
    Particle particles[];
} outBuf;

layout(std430, binding = 4) readonly buffer StartBuf {
    uint cellStart[];
};

layout(std430, binding = 5) readonly buffer SortedBuf {
    uint sortedIdx[];
};

uniform float u_Dt;
uniform float u_Restitution;
uniform uint  u_ParticleCount;
uniform uint  u_CellCount;
uniform vec3  u_GridMin;
uniform float u_CellSize;
uniform vec3  u_GridDim;   // 整数维度以 float 传递（< 2^24 精确）

ivec3 cellCoords(vec3 pos) {
    ivec3 g = ivec3(floor((pos - u_GridMin) / u_CellSize));
    return clamp(g, ivec3(0), ivec3(u_GridDim) - ivec3(1));
}

uint encodeCell(ivec3 g) {
    return uint(g.x) + uint(g.y) * uint(u_GridDim.x)
         + uint(g.z) * uint(u_GridDim.x) * uint(u_GridDim.y);
}

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= u_ParticleCount) return;

    Particle p = inBuf.particles[idx];
    vec3 originPos = p.position;   ///< 真 Jacobi：距离始终基于快照位置（与 brute 内核一致）
    uint probeEval = 0u;   // DEBUG PROBE (Phase 4)
    uint probeFix  = 0u;   // DEBUG PROBE (Phase 4)

    const ivec3 base = cellCoords(p.position);

    // ── 27-cell 邻域遍历（连续内存分段）──
    for (int oz = -1; oz <= 1; ++oz)
    for (int oy = -1; oy <= 1; ++oy)
    for (int ox = -1; ox <= 1; ++ox) {
        ivec3 g = base + ivec3(ox, oy, oz);
        if (any(lessThan(g, ivec3(0))) || any(greaterThanEqual(g, ivec3(u_GridDim))))
            continue;                                   // 网格外

        const uint c  = encodeCell(g);
        const uint cs = cellStart[c];
        const uint ce = (c + 1u < u_CellCount) ? cellStart[c + 1u] : u_ParticleCount;

        for (uint k = cs; k < ce; ++k) {
            const uint j = sortedIdx[k];
            if (j == idx) continue;

            Particle other = inBuf.particles[j];
            vec3 diff = other.position - originPos;
            float dist = length(diff);
            float minDist = p.radius + other.radius;

            if (dist < minDist && dist > 0.0001) {
                vec3 normal = diff / dist;
                float overlap = minDist - dist;
                float totalMass = p.mass + other.mass;
                if (totalMass > 0.0001) {
                    float pWeight = other.mass / totalMass;
                    p.position -= normal * overlap * pWeight;

                    vec3 relVel = p.velocity - other.velocity;
                    float velAlongNormal = dot(relVel, normal);
                    if (velAlongNormal < 0.0) {
                        vec3 impulse = normal * velAlongNormal
                                     * (1.0 + u_Restitution) / totalMass;
                        p.velocity -= impulse * other.mass;
                    }
                    ++probeFix;
                }
            }
            ++probeEval;
        }
    }

    // 无条件写回 —— 与 brute-force 内核相同的 Ping-Pong 完整性契约
    p.padding[0] = uintBitsToFloat(probeEval);   // DEBUG PROBE (Phase 4)
    p.padding[1] = uintBitsToFloat(probeFix);    // DEBUG PROBE (Phase 4)
    outBuf.particles[idx] = p;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_physics_hash_build.comp.glsl  md5:e3e2b711082ac2b1507f7b1a67982019
    { "gpu_physics_hash_build",
      R"GLSL_EMBED_7F3A(#version 460 core
// ════════════════════════════════════════════════════════════════
// gpu_physics_hash_build.comp.glsl — 计数阶段（Phase 4-B）
//
// 本文件是运行时着色器的唯一来源（构建期嵌入 GL46ShaderSources.g.h）。
//
// ── 绑定契约 ────────────────────────────────────────────────
// PSO 注册名     : "gpu_physics_hash_build"  （Nsight 标签: CS_HashBuild）
// SSBO binding 0 : InBuf    — readonly，积分后粒子快照
// SSBO binding 1 : CountBuf — uint cellCount[]，本 pass 前 clear 过
// SSBO binding 2 : CellOfBuf  — uint cellOf[]，每粒子所属 cell
// SSBO binding 3 : OffsetBuf  — uint offset[]，每粒子在 cell 内的序号
//
// ── Uniform 契约 ────────────────────────────────────────────
//   u_ParticleCount / u_GridMin / u_CellSize / u_GridDim(vec3)
// ════════════════════════════════════════════════════════════════

layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

struct Particle {
    vec3  position;
    float radius;
    vec3  velocity;
    float mass;
    vec4  color;
    float padding[4];
};

layout(std430, binding = 0) readonly buffer InBuf {
    Particle particles[];
} inBuf;

layout(std430, binding = 1) buffer CountBuf {
    uint cellCount[];
};

layout(std430, binding = 2) writeonly buffer CellOfBuf {
    uint cellOf[];
};

layout(std430, binding = 3) writeonly buffer OffsetBuf {
    uint offset[];
};

uniform uint  u_ParticleCount;
uniform vec3  u_GridMin;
uniform float u_CellSize;
uniform vec3  u_GridDim;   // 整数维度以 float 传递（< 2^24 精确）

uint linearCell(vec3 pos) {
    // 越界钳制：边界碰撞保证粒子位于 [boxMin+r, boxMax-r]，此处仅防御浮点误差
    ivec3 g = ivec3(floor((pos - u_GridMin) / u_CellSize));
    g = clamp(g, ivec3(0), ivec3(u_GridDim) - ivec3(1));
    return uint(g.x)
         + uint(g.y) * uint(u_GridDim.x)
         + uint(g.z) * uint(u_GridDim.x) * uint(u_GridDim.y);
}

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= u_ParticleCount) return;

    uint c = linearCell(inBuf.particles[idx].position);
    cellOf[idx]  = c;
    offset[idx]  = atomicAdd(cellCount[c], 1u);   // cell 内序号（乱序但唯一）
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_physics_hash_clear.comp.glsl  md5:b0d9ae70efe5d5bc801583ab25e366d4
    { "gpu_physics_hash_clear",
      R"GLSL_EMBED_7F3A(#version 460 core
// ════════════════════════════════════════════════════════════════
// gpu_physics_hash_clear.comp.glsl — 网格计数清空（Phase 4-B）
//
// 本文件是运行时着色器的唯一来源（构建期嵌入 GL46ShaderSources.g.h）。
//
// ── 绑定契约 ────────────────────────────────────────────────
// PSO 注册名     : "gpu_physics_hash_clear"  （Nsight 标签: CS_HashClear）
// SSBO binding 0 : CountBuf — uint cellCount[]，每元素写 0
//
// ── 设计说明 ────────────────────────────────────────────────
// Broad-phase 采用"计数排序"而非链表桶：
//   - 仅依赖 atomicAdd（atomicExch 在部分编译器存在重载解析问题）
//   - 排序后邻域遍历为连续内存访问，缓存友好性优于链表随机跳转
// 约束：网格总 cell 数 ≤ 65536（CPU 侧自适应 cellSize 保证），
//       使 Scan 可在单工作组内完成。
// ════════════════════════════════════════════════════════════════

layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

layout(std430, binding = 0) writeonly buffer CountBuf {
    uint cellCount[];
};

uniform uint u_CellCount;

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= u_CellCount) return;
    cellCount[idx] = 0u;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_physics_hash_scan.comp.glsl  md5:20f177affa6737af52fa2e1d3bc245ba
    { "gpu_physics_hash_scan",
      R"GLSL_EMBED_7F3A(#version 460 core
// ════════════════════════════════════════════════════════════════
// gpu_physics_hash_scan.comp.glsl — 单工作组排他前缀和（Phase 4-B）
//
// 本文件是运行时着色器的唯一来源（构建期嵌入 GL46ShaderSources.g.h）。
//
// ── 绑定契约 ────────────────────────────────────────────────
// PSO 注册名     : "gpu_physics_hash_scan"   （Nsight 标签: CS_HashScan）
// SSBO binding 1 : CountBuf  — uint cellCount[]（输入：每 cell 粒子数）
// SSBO binding 2 : StartBuf  — uint cellStart[]（输出：exclusive prefix sum）
//
// ── Uniform 契约 ────────────────────────────────────────────
//   u_CellCount uint — 网格总 cell 数（≤ 65536，CPU 侧保证）
//
// ── 算法 ────────────────────────────────────────────────────
// 单工作组分块串行扫描：
//   每线程负责一段连续 chunk（chunk 内串行累加）→ 共享内存汇总 →
//   tid0 对 chunk 总量做排他扫描 → 各线程回写自己 chunk 的绝对起点。
// 复杂度 O(C / 512 + C) @ 单工作组；C ≤ 65536 时 < 0.05ms。
// ════════════════════════════════════════════════════════════════

layout(local_size_x = 512, local_size_y = 1, local_size_z = 1) in;

layout(std430, binding = 1) buffer CountBuf {
    uint cellCount[];
};

layout(std430, binding = 2) writeonly buffer StartBuf {
    uint cellStart[];
};

uniform uint u_CellCount;

shared uint chunkSum[512];
shared uint chunkBase[512];

void main() {
    const uint tid  = gl_LocalInvocationID.x;
    const uint nT   = 512u;
    const uint cCnt = u_CellCount;
    const uint chunkLen = (cCnt + nT - 1u) / nT;

    // ── Pass 1: chunk 内串行求和 ──
    uint sum = 0u;
    {
        const uint begin = tid * chunkLen;
        const uint end   = min(begin + chunkLen, cCnt);
        for (uint c = begin; c < end; ++c) sum += cellCount[c];
    }
    chunkSum[tid] = sum;
    barrier();

    // ── Pass 2: tid0 对 chunk 总量做排他扫描 ──
    if (tid == 0u) {
        uint run = 0u;
        for (uint t = 0; t < nT; ++t) {
            chunkBase[t] = run;
            run += chunkSum[t];
        }
    }
    barrier();

    // ── Pass 3: 回写本 chunk 每 cell 的绝对起点 ──
    uint run = chunkBase[tid];
    {
        const uint begin = tid * chunkLen;
        const uint end   = min(begin + chunkLen, cCnt);
        for (uint c = begin; c < end; ++c) {
            cellStart[c] = run;
            run += cellCount[c];
        }
    }
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_physics_hash_scatter.comp.glsl  md5:56e58bcedcbcd0efadd6a1d3b7628493
    { "gpu_physics_hash_scatter",
      R"GLSL_EMBED_7F3A(#version 460 core
// ════════════════════════════════════════════════════════════════
// gpu_physics_hash_scatter.comp.glsl — 粒子散射进有序槽位（Phase 4-B）
//
// 本文件是运行时着色器的唯一来源（构建期嵌入 GL46ShaderSources.g.h）。
//
// ── 绑定契约 ────────────────────────────────────────────────
// PSO 注册名     : "gpu_physics_hash_scatter" （Nsight 标签: CS_HashScatter）
// SSBO binding 2 : CellOfBuf — uint cellOf[]
// SSBO binding 3 : OffsetBuf — uint offset[]
// SSBO binding 4 : StartBuf  — uint cellStart[]
// SSBO binding 5 : SortedBuf — uint sortedIdx[]（输出：按 cell 分组的粒子索引）
//
// 无原子操作：slot = cellStart[cellOf[i]] + offset[i]，各槽位互斥。
// ════════════════════════════════════════════════════════════════

layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

layout(std430, binding = 2) readonly buffer CellOfBuf {
    uint cellOf[];
};

layout(std430, binding = 3) readonly buffer OffsetBuf {
    uint offset[];
};

layout(std430, binding = 4) readonly buffer StartBuf {
    uint cellStart[];
};

layout(std430, binding = 5) writeonly buffer SortedBuf {
    uint sortedIdx[];
};

uniform uint u_ParticleCount;

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= u_ParticleCount) return;
    sortedIdx[cellStart[cellOf[idx]] + offset[idx]] = idx;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_physics_integrate.comp.glsl  md5:6f3cbd8b73ceb8f875b7561c6dfbf1f9
    { "gpu_physics_integrate",
      R"GLSL_EMBED_7F3A(#version 460 core
// ════════════════════════════════════════════════════════════════
// gpu_physics_integrate.comp.glsl — GPU 物理 Integrate Pass（单一真理源）
//
// 本文件是运行时着色器的唯一来源：
//   构建期由 tools/embed_shaders.cmake 嵌入至
//   engine/src/OpenGL/GL46ShaderSources.g.h（GENERATED, DO NOT EDIT）
// 修改本文件 → 重新构建 → 自动生效。禁止在 C++ 中手写 GLSL。
//
// ── 绑定契约（Phase 2 Ping-Pong）────────────────────────────
// PSO 注册名     : "gpu_physics_integrate"   （Nsight 标签: CS_Integrate）
// SSBO binding 0 : InBuf  — std430 readonly，上一步状态（源）
// SSBO binding 1 : OutBuf — std430，本步结果（目标）
//   数据布局与 C++ GPUParticleData 对齐：
//   engine/include/Engine/Core/Physics/GPUParticle.h（64B/粒子，static_assert）
// Workgroup      : local_size_x = 256 = GPUPhysicsConfig::workGroupSize
//
// ── Uniform 契约（与 GPUPhysicsEngine::RecordIntegratePass 对应）──
//   u_Dt            float  时间步长
//   u_Gravity       vec3   重力加速度
//   u_Restitution   float  边界弹性系数
//   u_Damping       float  线性阻尼系数
//   u_BoxMin        vec3   仿真包围盒最小点
//   u_BoxMax        vec3   仿真包围盒最大点
//   u_ParticleCount uint   粒子总数（越界守卫）
//
// ── 语义 ────────────────────────────────────────────────────
// State(cur) → 半隐式欧拉积分 + 边界反弹 → State(next)
// 纯函数：读 src 写 dst，无跨线程依赖，无同 buffer 读 写竞争。
// ════════════════════════════════════════════════════════════════

layout(local_size_x = 256, local_size_y = 1, local_size_z = 1) in;

struct Particle {
    vec3  position;
    float radius;
    vec3  velocity;
    float mass;
    vec4  color;
    float padding[4];
};

layout(std430, binding = 0) readonly buffer InBuf {
    Particle particles[];
} inBuf;

layout(std430, binding = 1) writeonly buffer OutBuf {
    Particle particles[];
} outBuf;

uniform float u_Dt;
uniform vec3  u_Gravity;
uniform vec3  u_BoxMin;
uniform vec3  u_BoxMax;
uniform float u_Restitution;
uniform float u_Damping;
uniform uint  u_ParticleCount;

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= u_ParticleCount) return;

    Particle p = inBuf.particles[idx];

    // ── 半隐式欧拉积分 ──
    // v(t+dt) = v(t) + g * dt
    p.velocity += u_Gravity * u_Dt;

    // 阻尼: v *= (1 - damping * dt)
    p.velocity *= (1.0 - u_Damping * u_Dt);

    // x(t+dt) = x(t) + v(t+dt) * dt
    p.position += p.velocity * u_Dt;

    // ── 边界碰撞 ──
    // X
    if (p.position.x - p.radius < u_BoxMin.x) {
        p.position.x = u_BoxMin.x + p.radius;
        p.velocity.x = -p.velocity.x * u_Restitution;
    }
    if (p.position.x + p.radius > u_BoxMax.x) {
        p.position.x = u_BoxMax.x - p.radius;
        p.velocity.x = -p.velocity.x * u_Restitution;
    }
    // Y
    if (p.position.y - p.radius < u_BoxMin.y) {
        p.position.y = u_BoxMin.y + p.radius;
        p.velocity.y = -p.velocity.y * u_Restitution;
    }
    if (p.position.y + p.radius > u_BoxMax.y) {
        p.position.y = u_BoxMax.y - p.radius;
        p.velocity.y = -p.velocity.y * u_Restitution;
    }
    // Z
    if (p.position.z - p.radius < u_BoxMin.z) {
        p.position.z = u_BoxMin.z + p.radius;
        p.velocity.z = -p.velocity.z * u_Restitution;
    }
    if (p.position.z + p.radius > u_BoxMax.z) {
        p.position.z = u_BoxMax.z - p.radius;
        p.velocity.z = -p.velocity.z * u_Restitution;
    }

    // 无条件写回（Ping-Pong 目标必须每槽位完整）
    outBuf.particles[idx] = p;
}
)GLSL_EMBED_7F3A" },
};

/** 按 PSO 注册名查找源码；未命中返回 nullptr */
inline const Entry* Find(std::string_view name) {
    for (const Entry& e : kCompute)
        if (e.name == name) return &e;
    return nullptr;
}

inline constexpr Entry kGraphics[] = {
    // assets/shaders/deferred_fullscreen.vert  md5:8069aaf4838890219515523594d9734c
    { "deferred_fullscreen.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// Deferred lighting fullscreen triangle (9.245, G4): gl_VertexID
// generated, varying name matches deferred_light.frag's v_UV.
out vec2 v_UV;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_UV = p;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/deferred_light.frag  md5:f8527451064b9ad2f8de48c1afb792a7
    { "deferred_light.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// ═══════════════════════════════════════════════════════════════
// 延迟渲染 — 光照通道 Fragment Shader
// PBR Cook-Torrance BRDF + 级联阴影贴图 (CSM)
//
// 输入:
//   G-Buffer 纹理 (layout 与 CompactGBuffer 一致)
//   LightsUBO (set=0, binding=0)
//   CSMUBO    (set=0, binding=1)
//   阴影贴图数组 (set=1, binding=4)
//
// 输出:
//   HDR Scene Color
// ═══════════════════════════════════════════════════════════════

in vec2 v_UV;
out vec4 FragColor;

// ═══════════════════════════════════════════════════════════════
// G-Buffer 纹理输入 (Compact GBuffer 布局)
// ═══════════════════════════════════════════════════════════════

layout(binding = 0) uniform sampler2D u_AlbedoAO;     // RGB10A2: R=BaseColor.r, G=BaseColor.g, B=BaseColor.b, A=AO(2bit)
layout(binding = 1) uniform sampler2D u_NormalRgh;     // RGB10A2: R=EncNormalX, G=EncNormalY, B=Roughness(10bit), A=MaterialMask
layout(binding = 2) uniform sampler2D u_Emissive;      // RGBA8:   RGB=Emissive, A=ShadingModelID
layout(binding = 3) uniform sampler2D u_Depth;         // D32S8:   Depth

// ═══════════════════════════════════════════════════════════════
// 光源数据 UBO (std140)
// ═══════════════════════════════════════════════════════════════

#define MAX_LIGHTS 256

struct GPULight {
    vec4  position;        // xyz + pad
    vec4  direction;       // xyz + pad
    vec4  color;           // RGB + intensity
    float range;
    float spotInnerAngle;  // cos
    float spotOuterAngle;  // cos
    int   type;            // 0=directional, 1=point, 2=spot
};

layout(std140, binding = 0) uniform LightsUBO {
    GPULight lights[MAX_LIGHTS];
    int      lightCount;
    vec3     _padLights;
};

// ═══════════════════════════════════════════════════════════════
// CSM 数据 UBO (std140)
// ═══════════════════════════════════════════════════════════════

struct CascadeParams {
    mat4 lightViewProj;       // 64 bytes
    float splitDepth;         // 视图空间 Z 分割深度
    // Scalar pads (NOT vec3): std140 aligns vec3 to 16B, which would
    // make this struct 96B and shift every cascade + cascadeCount,
    // diverging from the C++ CSMUBOData layout (80B stride, 9.249).
    float _pad0;
    float _pad1;
    float _pad2;
};

#define MAX_CASCADES 4

layout(std140, binding = 1) uniform CSMUBO {
    CascadeParams cascades[MAX_CASCADES];
    int           cascadeCount;
    float         shadowMapSize;
    float         shadowBias;
    float         _padCSM;
};

layout(binding = 4) uniform sampler2DArray u_ShadowMap;

// ═══════════════════════════════════════════════════════════════
// 相机参数
// ═══════════════════════════════════════════════════════════════

uniform vec3 u_ViewPos;
uniform mat4 u_View;
uniform mat4 u_Proj;
uniform mat4 u_InvProj;
uniform vec3 u_AmbientColor;
uniform float u_AmbientIntensity = 1.0;

// ═══════════════════════════════════════════════════════════════
// PBR 常量
// ═══════════════════════════════════════════════════════════════

const float PI = 3.14159265358979323846;
const float INV_PI = 0.3183098861837907;

// ═══════════════════════════════════════════════════════════════
// Octahedron Normal 解码
// ═══════════════════════════════════════════════════════════════

vec3 DecodeOctNormal(vec2 enc) {
    vec3 n;
    n.x = enc.x * 2.0 - 1.0;
    n.y = enc.y * 2.0 - 1.0;
    n.z = 1.0 - abs(n.x) - abs(n.y);
    if (n.z < 0.0) {
        float tcx = (1.0 - abs(n.y)) * (n.x >= 0.0 ? 1.0 : -1.0);
        float tcy = (1.0 - abs(n.x)) * (n.y >= 0.0 ? 1.0 : -1.0);
        n.x = tcx; n.y = tcy;
    }
    return normalize(n);
}

// ═══════════════════════════════════════════════════════════════
// 从深度重建世界空间位置
// ═══════════════════════════════════════════════════════════════

vec3 ReconstructWorldPos(vec2 uv, float depth) {
    // NDC 坐标
    vec4 ndc = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    vec4 clip = u_InvProj * ndc;
    vec3 viewPos = clip.xyz / clip.w;
    // 视图空间 → 世界空间 (使用 u_View 的逆矩阵)
    vec4 worldPos = inverse(u_View) * vec4(viewPos, 1.0);
    return worldPos.xyz / worldPos.w;
}

// ═══════════════════════════════════════════════════════════════
// PBR Cook-Torrance BRDF
// ═══════════════════════════════════════════════════════════════

// 法线分布函数 GGX/Trowbridge-Reitz
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = NdotH2 * (a2 - 1.0) + 1.0;
    return a2 / (PI * denom * denom);
}

// 几何遮蔽函数 Smith-GGX
float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    return GeometrySchlickGGX(NdotV, roughness) *
           GeometrySchlickGGX(NdotL, roughness);
}

// 菲涅尔 Schlick 近似
vec3 FresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// Cook-Torrance BRDF 计算
vec3 CalculateBRDF(vec3 N, vec3 V, vec3 L, vec3 albedo, float metallic, float roughness) {
    vec3 H = normalize(V + L);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    float NDF = DistributionGGX(N, H, roughness);
    float G   = GeometrySmith(N, V, L, roughness);
    vec3  F   = FresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 kS = F;
    vec3 kD = (1.0 - kS) * (1.0 - metallic);

    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);

    vec3 specular = NDF * G * F / max(4.0 * max(dot(N, V), 0.0) * NdotL, 0.001);
    vec3 diffuse  = kD * albedo * INV_PI;

    return (diffuse + specular) * NdotL;
}

// ═══════════════════════════════════════════════════════════════
// 点光源衰减
// ═══════════════════════════════════════════════════════════════

float GetAttenuation(float dist, float range) {
    // 物理正确的 inverse-square + range 平滑裁切
    // Unreal 风格的衰减
    float denom = dist * dist + 1.0;
    float attenuation = 1.0 / denom;
    // 平滑截止 (在 range 处衰减到 0)
    float ratio = dist / range;
    attenuation *= clamp(1.0 - ratio * ratio * ratio * ratio, 0.0, 1.0);
    return attenuation * attenuation;
}

// ═══════════════════════════════════════════════════════════════
// CSM 阴影采样 (Percentage Closer Filtering)
// ═══════════════════════════════════════════════════════════════

float SampleCSM(vec3 worldPos, float depthVS) {
    // 1. 选择级联
    int cascadeIndex = cascadeCount - 1;
    for (int i = 0; i < cascadeCount - 1; ++i) {
        if (depthVS < cascades[i].splitDepth) {
            cascadeIndex = i;
            break;
        }
    }

    // 2. 转换到光源裁剪空间
    vec4 clipPos = cascades[cascadeIndex].lightViewProj * vec4(worldPos, 1.0);
    vec3 proj = clipPos.xyz / clipPos.w;
    vec3 texCoord = proj * 0.5 + 0.5;  // [0, 1]

    // 检查是否在阴影贴图范围内
    if (texCoord.x < 0.0 || texCoord.x > 1.0 ||
        texCoord.y < 0.0 || texCoord.y > 1.0 ||
        texCoord.z > 1.0) {
        return 0.0;
    }

    // 3. PCF 3x3 Poisson Disk
    float currentDepth = texCoord.z - shadowBias;
    float shadow = 0.0;
    vec2 texelSize = 1.0 / textureSize(u_ShadowMap, 0).xy;

    // 3x3 PCF
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 offset = vec2(x, y) * texelSize;
            float sampleDepth = texture(u_ShadowMap, vec3(texCoord.xy + offset, cascadeIndex)).r;
            shadow += (currentDepth > sampleDepth ? 1.0 : 0.0);
        }
    }
    shadow /= 9.0;

    return shadow;
}

// ═══════════════════════════════════════════════════════════════
// IBL - 简化的环境光照
// ═══════════════════════════════════════════════════════════════

vec3 CalculateIBL(vec3 N, vec3 V, vec3 albedo, float metallic, float roughness, float ao) {
    // 简化 IBL: 使用环境色 + AO
    // 完整实现需要 Irradiance Map + Prefiltered Map + BRDF LUT
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 kS = FresnelSchlick(max(dot(N, V), 0.0), F0);
    vec3 kD = (1.0 - kS) * (1.0 - metallic);
    return kD * albedo * u_AmbientColor * u_AmbientIntensity * ao;
}

// ═══════════════════════════════════════════════════════════════
// 主函数
// ═══════════════════════════════════════════════════════════════

void main() {
    vec2 uv = v_UV;

    // ── 1. 解码 G-Buffer ──
    vec4 albedoAORaw = texture(u_AlbedoAO, uv);
    vec3 albedo = albedoAORaw.rgb;

    // AO 从 A 通道解码 (2-bit 量化, 映射回 [0, 1])
    float ao = float(int(albedoAORaw.a * 3.0 + 0.5)) / 3.0;
    if (ao < 0.01) ao = 1.0;  // 未设置 AO 时默认 1.0

    vec4 normalRghRaw = texture(u_NormalRgh, uv);
    vec3 N = DecodeOctNormal(normalRghRaw.rg);
    float roughness = normalRghRaw.b;

    vec4 emissiveRaw = texture(u_Emissive, uv);
    vec3 emissive = emissiveRaw.rgb;

    // ── 2. 深度 → 世界位置 ──
    float depth = texture(u_Depth, uv).r;
    vec3 worldPos = ReconstructWorldPos(uv, depth);

    // 空像素 (远平面) 跳过
    if (abs(depth - 1.0) < 0.0001) {
        FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    vec3 V = normalize(u_ViewPos - worldPos);
    float metallic = 0.0;  // GBuffer 当前未编码 metallic

    // ── 3. PBR 光照 ──
    vec3 Lo = vec3(0.0);

    for (int i = 0; i < min(lightCount, MAX_LIGHTS); ++i) {
        vec3 L;
        float attenuation = 1.0;
        float shadow = 0.0;

        if (lights[i].type == 0) {
            // Directional Light
            L = normalize(-lights[i].direction.xyz);
            // 级联阴影
            // 视图空间 Z (用于级联选择)
            vec4 viewPos = u_View * vec4(worldPos, 1.0);
            float depthVS = -viewPos.z;
            shadow = SampleCSM(worldPos, depthVS);
        } else if (lights[i].type == 1) {
            // Point Light
            vec3 lightToWorld = lights[i].position.xyz - worldPos;
            float dist = length(lightToWorld);
            L = lightToWorld / max(dist, 0.001);
            attenuation = GetAttenuation(dist, lights[i].range);
        } else if (lights[i].type == 2) {
            // Spot Light
            vec3 lightToWorld = lights[i].position.xyz - worldPos;
            float dist = length(lightToWorld);
            L = lightToWorld / max(dist, 0.001);
            // 聚光锥体角度检测
            float cosAngle = dot(-L, normalize(lights[i].direction.xyz));
            float cosInner = lights[i].spotInnerAngle;
            float cosOuter = lights[i].spotOuterAngle;
            float spotFactor = smoothstep(cosOuter, cosInner, cosAngle);
            attenuation = GetAttenuation(dist, lights[i].range) * spotFactor;
        }

        // BRDF
        vec3 radiance = lights[i].color.rgb * lights[i].color.a * attenuation;
        vec3 brdf = CalculateBRDF(N, V, L, albedo, metallic, roughness);
        Lo += brdf * radiance * (1.0 - shadow * 0.8);
    }

    // ── 4. 环境光照 + 自发光 ──
    vec3 ambient = CalculateIBL(N, V, albedo, metallic, roughness, ao);
    vec3 finalColor = ambient + Lo + emissive;

    FragColor = vec4(finalColor, 1.0);
})GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_arr.frag  md5:735e3fd886947d846511a7f47a7cc7ed
    { "gl46_arr.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 texture-array probe fragment (9.249, G10): samples layer 0 of
// the bound sampler2DArray and republishes its red channel.
layout(binding = 0) uniform sampler2DArray u_tex;
// No explicit location: the vertex stage's v_uv output has none either.
// Mesa rejects a mixed pair ("fragment shader input with explicit location
// has no matching output"), NVIDIA accepts it.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
void main() {
    float v = texture(u_tex, vec3(v_uv, 0.0)).r;
    o_color = vec4(v, v, v, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_inst.frag  md5:13767543d6270e4342b01af25b0c95f2
    { "gl46_inst.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 instanced-draw probe (9.314): instance 0 red, instance 1 green.
in flat int v_Instance;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = v_Instance == 0 ? vec4(1.0, 0.0, 0.0, 1.0)
                             : vec4(0.0, 1.0, 0.0, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_inst.vert  md5:8ea8231c2f7985dc9be68fa56433c3b4
    { "gl46_inst.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 instanced-draw probe (9.314): half-screen triangle shifted by
// gl_InstanceID so each instance covers a distinct half. The instance id
// is forwarded flat: gl_InstanceID is a vertex-stage input only.
out flat int v_Instance;
void main() {
    const vec2 base[3] = vec2[3](vec2(-1.0, -1.0), vec2(0.0, -1.0),
                                vec2(-1.0, 1.0));
    vec2 p = base[gl_VertexID] + vec2(float(gl_InstanceID), 0.0);
    v_Instance = gl_InstanceID;
    gl_Position = vec4(p, 0.0, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_probe.frag  md5:25b135d4b23a84ea99c5e8b145cde299
    { "gl46_probe.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 graphics execution probe fragment shader (9.242): constant
// color so the first real GL46 Draw can be pixel-verified.
layout(location = 0) out vec4 o_color;
void main() {
    o_color = vec4(1.0, 0.25, 0.0, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_probe.vert  md5:ee471c9cd1350d0c3d6117f2cc440095
    { "gl46_probe.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 graphics execution probe vertex shader (9.242): gl_VertexID
// fullscreen triangle consuming no vertex buffers, so the first
// real GL46 Draw path can be pixel-verified without vertex layout.
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_uv = p;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_tex.frag  md5:c571418ea45bc80775af4d26086839ba
    { "gl46_tex.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 texture probe fragment (9.244, G3): samples the bound texture
// at the center quadrant; with NEAREST filtering the screen center
// resolves to texel (1,1).
layout(binding = 0) uniform sampler2D u_tex;
// No explicit location: the vertex stage's v_uv output has none either.
// Mesa rejects a mixed pair; NVIDIA accepts it.
in vec2 v_uv;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = texture(u_tex, v_uv * 0.5 + vec2(0.25));
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_tex.vert  md5:8cdf021980f155ffe280f909bb28e273
    { "gl46_tex.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 texture probe vertex shader (9.244, G3).
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_uv = p;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_tri.frag  md5:075dd1e8eae40ca39ebc48f8252085db
    { "gl46_tri.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 graphics vertex-input probe fragment (9.243, G2).
// No explicit location: the vertex stage's v_color output has none either.
in vec4 v_color;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = v_color;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_tri.vert  md5:745b493297968f3faaec92622e1c8387
    { "gl46_tri.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 graphics vertex-input probe (9.243, G2): interleaved
// position+color attributes consumed through the PSO vertex layout.
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec4 a_color;
out vec4 v_color;
void main() {
    gl_Position = vec4(a_pos, 1.0);
    v_color = a_color;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_ubo.frag  md5:78750d801a3d8787b333110cc38ca5e0
    { "gl46_ubo.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 UBO probe fragment (9.244, G3): color comes from the binding-0
// uniform block, proving SetConstantBuffer range binding end to end.
layout(std140, binding = 0) uniform ProbeBlock {
    vec4 color;
} u_block;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = u_block.color;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gl46_ubo.vert  md5:9e573f68d55466293dc68b89dec9194a
    { "gl46_ubo.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// GL46 UBO probe vertex shader (9.244, G3).
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_particles.frag  md5:44764de8588149bd1b29e306df96acce
    { "gpu_particles.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// GPU particle billboard fragment shader (9.319): soft circular mask.
in vec2 v_TexCoord;
in vec4 v_Color;
out vec4 o_Color;

void main() {
    vec2 centered = v_TexCoord - vec2(0.5);
    float dist = length(centered);
    if (dist > 0.5) discard;
    float alpha = smoothstep(0.5, 0.0, dist) * v_Color.a;
    o_Color = vec4(v_Color.rgb, alpha);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/gpu_particles.vert  md5:41230f49e5190292d6457ba0854f80f6
    { "gpu_particles.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// GPU particle billboard vertex shader (9.319): particle state comes from
// the same RHI buffer the compute pass updates (binding 0); draw is
// instanced with instanced-quad vertex input.
layout(location = 0) in vec2 a_Position;
layout(location = 1) in vec2 a_TexCoord;

struct Particle {
    vec4 position;
    vec4 velocity;
    vec4 color;
    float size;
    float lifetime;
    float age;
    uint alive;
};

layout(std430, binding = 0) readonly buffer ParticleBuf {
    Particle particles[];
} buf;

uniform mat4 u_ViewProj;

out vec2 v_TexCoord;
out vec4 v_Color;

void main() {
    Particle p = buf.particles[gl_InstanceID];
    if (p.alive == 0u) {
        gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
        v_TexCoord = vec2(0.0);
        v_Color = vec4(0.0);
        return;
    }
    vec3 camRight = vec3(u_ViewProj[0][0], u_ViewProj[1][0], u_ViewProj[2][0]);
    vec3 camUp = vec3(u_ViewProj[0][1], u_ViewProj[1][1], u_ViewProj[2][1]);
    vec3 worldPos = p.position.xyz +
        (a_Position.x * camRight + a_Position.y * camUp) * p.size;
    gl_Position = u_ViewProj * vec4(worldPos, 1.0);
    v_TexCoord = a_TexCoord;
    v_Color = p.color;
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_bloom_composite.frag  md5:d63eb80b796cdaae428f7b6946134e84
    { "post_bloom_composite.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_SceneColor;
layout(binding = 1) uniform sampler2D u_Bloom;
in vec2 v_UV;
layout(std140, binding=0) uniform PostProcessUBO {
    float bloomIntensity; float bloomThreshold; float bloomRadius; float _pad0;
    float exposure; float gamma; float _pad1a; float _pad1b;  // scalar pads: std140 arrays stride 16B would diverge from the C++ 48B layout
    float brightness; float contrast; float saturation; float colorGradingStrength;
};
void main() {
    vec3 scene = texture(u_SceneColor, v_UV).rgb;
    vec3 bloom = texture(u_Bloom, v_UV).rgb;
    FragColor = vec4(scene + bloom * bloomIntensity, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_bloom_down.frag  md5:e617b47b5da6c26d3615dfc8aa69af3b
    { "post_bloom_down.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_Source;
in vec2 v_UV;
uniform vec2 u_TexelSize;
void main() {
    vec2 size = u_TexelSize;
    vec3 s00 = texture(u_Source, v_UV + vec2(-1, -1) * size).rgb;
    vec3 s01 = texture(u_Source, v_UV + vec2(-1,  1) * size).rgb;
    vec3 s10 = texture(u_Source, v_UV + vec2( 1, -1) * size).rgb;
    vec3 s11 = texture(u_Source, v_UV + vec2( 1,  1) * size).rgb;
    FragColor = vec4((s00 + s01 + s10 + s11) * 0.25, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_bloom_extract.frag  md5:111ee643b65f2846d7bd5d3313fe406c
    { "post_bloom_extract.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_SceneColor;
layout(std140, binding=0) uniform PostProcessUBO {
    float bloomIntensity; float bloomThreshold; float bloomRadius; float _pad0;
    float exposure; float gamma; float _pad1a; float _pad1b;  // scalar pads: std140 arrays stride 16B would diverge from the C++ 48B layout
    float brightness; float contrast; float saturation; float colorGradingStrength;
};
in vec2 v_UV;
void main() {
    vec3 color = texture(u_SceneColor, v_UV).rgb;
    float luminance = dot(color, vec3(0.2126, 0.7152, 0.0722));
    float amount = clamp(luminance - bloomThreshold, 0.0, 1.0);
    FragColor = vec4(color * amount * bloomIntensity, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_bloom_up.frag  md5:94b2fd8a756b25fa3ae805956a008934
    { "post_bloom_up.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_LowRes;
layout(binding = 1) uniform sampler2D u_HighRes;
in vec2 v_UV;
uniform float u_Intensity;
void main() {
    vec3 low = texture(u_LowRes, v_UV).rgb;
    vec3 high = texture(u_HighRes, v_UV).rgb;
    FragColor = vec4(low + high * u_Intensity, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_dof_coc.frag  md5:3f0a36af339b49135b34f4c47f98f5e6
    { "post_dof_coc.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
layout(location = 0) out float FragColor;
layout(binding = 0) uniform sampler2D u_Depth;
in vec2 v_UV;
uniform float u_FocusDistance;
uniform float u_FocusRange;
void main() {
    float depth = texture(u_Depth, v_UV).r;
    float coc = abs(depth - u_FocusDistance) / u_FocusRange;
    FragColor = clamp(coc, 0.0, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_fullscreen.vert  md5:68488a39a3d8ed5b8cad606931f83182
    { "post_fullscreen.vert",
      R"GLSL_EMBED_7F3A(#version 460 core
// No explicit location on the varying: Mesa only matches a fragment input
// without an explicit location against a vertex output that also has none.
// With layout(location = 0) here, every post-process program failed to link
// with "fragment shader input `v_UV' has no matching output in the previous
// stage" (reproduced on Mesa 24 and 26; NVIDIA accepts the mixed form).
out vec2 v_UV;
void main() {
    // gl_VertexID bit trick (avoids gl_VertexIndex, which NVIDIA
    // desktop GLSL rejects without GL_ARB_shader_draw_parameters).
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    v_UV = p; // uv = clip*0.5+0.5 with clip = 2p-1 (range 0..2)
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_fxaa.frag  md5:b39476ab92d5cd66e02e6d1d2ced4786
    { "post_fxaa.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// FXAA 3.11 (quality subset): luma edge detection with an early
// out on flat areas, then a directional blur along the detected
// edge. Replaces the former neighbourhood-average approximation
// (9.275), whose edge behaviour was untested.
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_Color;
in vec2 v_UV;
uniform vec2 u_TexelSize;

float Luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec2 uv = v_UV;
    vec3 rgbM  = texture(u_Color, uv).rgb;
    vec3 rgbNW = texture(u_Color, uv + vec2(-1.0, -1.0) * u_TexelSize).rgb;
    vec3 rgbNE = texture(u_Color, uv + vec2( 1.0, -1.0) * u_TexelSize).rgb;
    vec3 rgbSW = texture(u_Color, uv + vec2(-1.0,  1.0) * u_TexelSize).rgb;
    vec3 rgbSE = texture(u_Color, uv + vec2( 1.0,  1.0) * u_TexelSize).rgb;
    float lumaM  = Luma(rgbM);
    float lumaNW = Luma(rgbNW);
    float lumaNE = Luma(rgbNE);
    float lumaSW = Luma(rgbSW);
    float lumaSE = Luma(rgbSE);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

    // Flat region: keep the original sample (exact passthrough).
    if (lumaMax - lumaMin < max(0.0312, lumaMax * 0.125)) {
        FragColor = vec4(rgbM, 1.0);
        return;
    }

    // Edge direction from the luma gradient of the 2x2 neighbourhood.
    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));
    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 / 8.0),
                          1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * u_TexelSize;

    // Two-tap average (rgbA) and a wider four-tap average (rgbB);
    // rgbB is only used when it stays inside the local luma range.
    vec3 rgbA = 0.5 * (texture(u_Color, uv + dir * (1.0 / 3.0 - 0.5)).rgb +
                      texture(u_Color, uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (texture(u_Color, uv + dir * -0.5).rgb +
                                    texture(u_Color, uv + dir *  0.5).rgb);
    float lumaB = Luma(rgbB);
    FragColor = vec4(
        (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB, 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_taa.frag  md5:f6d44b2feaf487191a810a4110547c3e
    { "post_taa.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
// TAA resolve (9.278): neighbourhood-clamped history blend.
// The history is clamped to the 3x3 min/max of the current frame,
// which kills ghosting from disoccluded or moving pixels without
// needing motion vectors; u_BlendFactor is the history weight
// (0 = current frame only, 1 = clamped history only).
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_Current;
layout(binding = 1) uniform sampler2D u_History;
in vec2 v_UV;
uniform vec2 u_TexelSize;
uniform float u_BlendFactor;

void main() {
    vec2 uv = v_UV;
    vec3 curr = texture(u_Current, uv).rgb;
    vec3 mn = curr;
    vec3 mx = curr;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            if (x == 0 && y == 0) continue;
            vec3 c = texture(u_Current, uv + vec2(x, y) * u_TexelSize).rgb;
            mn = min(mn, c);
            mx = max(mx, c);
        }
    }
    vec3 hist = clamp(texture(u_History, uv).rgb, mn, mx);
    FragColor = vec4(mix(curr, hist, clamp(u_BlendFactor, 0.0, 1.0)), 1.0);
}
)GLSL_EMBED_7F3A" },
    // assets/shaders/post_tonemap_aces.frag  md5:428b58d82ef8040bea565ea0bcd5b954
    { "post_tonemap_aces.frag",
      R"GLSL_EMBED_7F3A(#version 460 core
layout(location = 0) out vec4 FragColor;
layout(binding = 0) uniform sampler2D u_HDRColor;
in vec2 v_UV;
layout(std140, binding=0) uniform PostProcessUBO {
    float bloomIntensity; float bloomThreshold; float bloomRadius; float _pad0;
    float exposure; float gamma; float _pad1a; float _pad1b;  // scalar pads: std140 arrays stride 16B would diverge from the C++ 48B layout
    float brightness; float contrast; float saturation; float colorGradingStrength;
};
vec3 ACESFilm(vec3 x) {
    float a = 2.51; float b = 0.03;
    float c = 2.43; float d = 0.59; float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
void main() {
    vec3 hdr = texture(u_HDRColor, v_UV).rgb;
    hdr *= exposure;
    vec3 color = ACESFilm(hdr);
    color = pow(color, vec3(1.0 / gamma));
    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = mix(vec3(luma), color, saturation);
    color = (color - 0.5) * contrast + 0.5;
    color += brightness - 1.0;
    FragColor = vec4(color, 1.0);
}
)GLSL_EMBED_7F3A" },
};

/** 按文件名（含扩展，如 "3d_lit.vert"）查找图形着色器源码 */
inline const Entry* FindGraphics(std::string_view name) {
    for (const Entry& e : kGraphics)
        if (e.name == name) return &e;
    return nullptr;
}

} // namespace ShaderSources
} // namespace RHI
} // namespace Engine
