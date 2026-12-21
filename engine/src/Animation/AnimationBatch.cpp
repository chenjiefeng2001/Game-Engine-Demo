/**
 * @file AnimationBatch.cpp
 * @brief 动画批量处理实现 — SoA 布局、热/冷分离、SIMD 接口预留
 */

#include "Engine/Animation/AnimationBatch.h"
#include "Engine/Animation/AnimationBlend.h"
#include "Engine/Animation/AnimationPose.h"
#include <algorithm>
#include <cstring>
#include <cmath>
#include <vector>

#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#define ENGINE_ANIMATION_BATCH_SSE 1
#include <immintrin.h>
#else
#define ENGINE_ANIMATION_BATCH_SSE 0
#endif

namespace Engine {

    // ============================================================
    // SoAPoseBuffer::BlendComponent — T/S 分量混合内核
    // ============================================================

    void SoAPoseBuffer::BlendComponent(float32* dst, const float32* src,
                                       int32 count, float32 w) {
        if (!dst || !src || count <= 0) return;

        int32 i = 0;
#if ENGINE_ANIMATION_BATCH_SSE
        const __m128 vw = _mm_set1_ps(w);
        for (; i + 4 <= count; i += 4) {
            // loadu：基址 16B 对齐，但 stride*4B 偏移未必对齐，勿用 load_ps。
            const __m128 a = _mm_loadu_ps(dst + i);
            const __m128 b = _mm_loadu_ps(src + i);
            // 与标量 a + t*(b-a) 相同运算序列，结果逐位一致。
#if defined(__FMA__)
            // FMA 可用时两处都显式使用，否则编译器可能只融合其中一处
            // （Jolt 把 -mfma 传播给整个 EngineCore；见 AnimationBlend::LERP）。
            const __m128 r = _mm_fmadd_ps(vw, _mm_sub_ps(b, a), a);
#else
            const __m128 r = _mm_add_ps(a, _mm_mul_ps(vw, _mm_sub_ps(b, a)));
#endif
            _mm_storeu_ps(dst + i, r);
        }
#endif
        for (; i < count; ++i) {
            dst[i] = AnimationBlend::LERP(dst[i], src[i], w);
        }
    }

    // ============================================================
    // 构造 / 析构
    // ============================================================

    AnimationBatch::AnimationBatch(int32 maxInstances, int32 maxBones)
        : m_MaxInstances(maxInstances)
        , m_MaxBones(maxBones) {

        // 分配热数据（16 字节对齐，SIMD 友好）
#ifdef _MSC_VER
        m_HotData = static_cast<InstanceHotData*>(
            _aligned_malloc(sizeof(InstanceHotData) * maxInstances, 16));
        m_LocalPoseTime = static_cast<float32*>(
            _aligned_malloc(sizeof(float32) * maxInstances, 16));
        m_Instances = static_cast<AnimationInstance**>(
            _aligned_malloc(sizeof(AnimationInstance*) * maxInstances, 16));
#else
        posix_memalign(reinterpret_cast<void**>(&m_HotData), 16,
                       sizeof(InstanceHotData) * maxInstances);
        posix_memalign(reinterpret_cast<void**>(&m_LocalPoseTime), 16,
                       sizeof(float32) * maxInstances);
        posix_memalign(reinterpret_cast<void**>(&m_Instances), 16,
                       sizeof(AnimationInstance*) * maxInstances);
#endif

        // 初始化
        std::memset(m_HotData, 0, sizeof(InstanceHotData) * maxInstances);
        std::memset(m_LocalPoseTime, 0, sizeof(float32) * maxInstances);
        std::memset(m_Instances, 0, sizeof(AnimationInstance*) * maxInstances);

        // 预分配 SoA 姿势缓冲区
        m_PoseBuffer.Resize(maxInstances, maxBones);
    }

    AnimationBatch::~AnimationBatch() {
#ifdef _MSC_VER
        _aligned_free(m_HotData);
        _aligned_free(m_LocalPoseTime);
        _aligned_free(m_Instances);
#else
        std::free(m_HotData);
        std::free(m_LocalPoseTime);
        std::free(m_Instances);
#endif
    }

    // ============================================================
    // 实例管理
    // ============================================================

    int32 AnimationBatch::AddInstance(AnimationInstance* instance) {
        if (!instance || m_InstanceCount >= m_MaxInstances) return -1;

        int32 idx = m_InstanceCount++;
        m_Instances[idx] = instance;

        // 初始化热数据
        auto& hot = m_HotData[idx];
        hot.localTime   = 0.0f;
        hot.timeScale   = 1.0f;
        hot.blendWeight = 1.0f;
        hot.state       = static_cast<uint8>(TimelineState::Playing);
        hot.loopMode    = static_cast<uint8>(AnimationLoopMode::Loop);

        return idx;
    }

    void AnimationBatch::RemoveInstance(int32 index) {
        if (index < 0 || index >= m_InstanceCount) return;

        // 用最后一个实例填补空缺
        m_InstanceCount--;
        if (index < m_InstanceCount) {
            m_Instances[index] = m_Instances[m_InstanceCount];
            m_HotData[index] = m_HotData[m_InstanceCount];
            m_LocalPoseTime[index] = m_LocalPoseTime[m_InstanceCount];
        }
    }

    void AnimationBatch::RemoveInstance(AnimationInstance* instance) {
        for (int32 i = 0; i < m_InstanceCount; ++i) {
            if (m_Instances[i] == instance) {
                RemoveInstance(i);
                return;
            }
        }
    }

    void AnimationBatch::Clear() {
        m_InstanceCount = 0;
    }

    // ============================================================
    // 热数据收集 / 结果回写
    // ============================================================

    void AnimationBatch::GatherHotData() {
        for (int32 i = 0; i < m_InstanceCount; ++i) {
            auto* inst = m_Instances[i];
            if (!inst) continue;

            auto& hot = m_HotData[i];

            // 收集片段状态（使用第一个活跃片段）
            const auto& clipStates = inst->GetClipStates();
            if (!clipStates.empty()) {
                const auto& cs = clipStates[0];
                hot.localTime   = cs.localTime;
                hot.timeScale   = cs.timeScale;
                hot.state       = static_cast<uint8>(cs.state);
                hot.loopMode    = static_cast<uint8>(cs.loop);
            }

            // 收集混合权重（使用第一个混合层）
            const auto& blendSpec = inst->GetBlendSpec();
            if (!blendSpec.IsEmpty()) {
                hot.blendWeight = blendSpec.layers[0].weight;
            }
        }
    }

    void AnimationBatch::ScatterResults() {
        for (int32 i = 0; i < m_InstanceCount; ++i) {
            auto* inst = m_Instances[i];
            if (!inst) continue;

            // 将 SoA 缓冲区中的姿势写回实例
            auto& localPose = inst->GetLocalPose();
            const auto& skeleton = *inst->GetResource()->skeleton;
            size_t boneCount = skeleton.GetBoneCount();

            // 从 SoA 读取并写入实例的 AoS PoseLocalData
            for (size_t b = 0; b < boneCount; ++b) {
                localPose.translations[b] = m_PoseBuffer.GetTranslation(i, static_cast<int32>(b));
                localPose.rotations[b]    = m_PoseBuffer.GetRotation(i, static_cast<int32>(b));
                localPose.scales[b]       = m_PoseBuffer.GetScale(i, static_cast<int32>(b));
            }

            // 写回片段状态
            auto& clipStates = inst->GetClipStates();
            if (!clipStates.empty()) {
                auto& cs = clipStates[0];
                cs.localTime = m_HotData[i].localTime;
                cs.state     = static_cast<TimelineState>(m_HotData[i].state);
            }

            // 触发完整的全局姿势 + 矩阵调色板生成
            inst->GenerateGlobalPose();
            inst->GenerateMatrixPalette();
        }
    }

    // ============================================================
    // 批量更新时间线
    // ============================================================

    void AnimationBatch::BatchUpdateTimelines(float32 dt) {
        // 缓存友好：连续遍历热数据数组
        for (int32 i = 0; i < m_InstanceCount; ++i) {
            auto& hot = m_HotData[i];
            if (hot.state != static_cast<uint8>(TimelineState::Playing))
                continue;

            // 推进时间
            hot.localTime += dt * hot.timeScale;

            // 获取骨骼和资源信息
            auto* inst = m_Instances[i];
            if (!inst) continue;
            auto resource = inst->GetResource();
            if (!resource) continue;

            // 获取片段时长（简化：使用第一个活跃片段）
            const auto& clipStates = inst->GetClipStates();
            if (clipStates.empty()) continue;

            auto clip = resource->GetClip(clipStates[0].clipName);
            float32 duration = clip ? clip->GetDuration() : 0.0f;
            if (duration <= 0.0f) continue;

            // 循环处理
            auto loop = static_cast<AnimationLoopMode>(hot.loopMode);
            switch (loop) {
                case AnimationLoopMode::Once:
                    if (hot.localTime >= duration) {
                        hot.localTime = duration;
                        hot.state = static_cast<uint8>(TimelineState::Stopped);
                    }
                    break;
                case AnimationLoopMode::Loop:
                    if (hot.localTime >= duration)
                        hot.localTime = std::fmod(hot.localTime, duration);
                    break;
                case AnimationLoopMode::PingPong: {
                    float32 cycle = std::fmod(hot.localTime, duration * 2.0f);
                    hot.localTime = (cycle < duration) ? cycle : duration * 2.0f - cycle;
                    break;
                }
            }
        }
    }

    // ============================================================
    // 批量更新主入口
    // ============================================================

    void AnimationBatch::UpdateAll(float32 dt) {
        if (m_InstanceCount == 0) return;

        // 1. 收集热数据（实例 → SoA 缓冲区）
        GatherHotData();

        // 2. 批量更新时间线
        BatchUpdateTimelines(dt);

        // 3. 批量解压姿势到 SoA 缓冲区
        //    对每个实例，从 clip 提取姿势并存入 SoA
        for (int32 i = 0; i < m_InstanceCount; ++i) {
            auto* inst = m_Instances[i];
            if (!inst || !inst->GetResource()) continue;

            // 使用实例的 ExtractPoses 方法求值
            inst->ExtractPoses();

            // 将 AoS 结果复制到 SoA 缓冲区
            const auto& localPose = inst->GetLocalPose();
            size_t boneCount = localPose.GetBoneCount();
            for (size_t b = 0; b < boneCount; ++b) {
                m_PoseBuffer.SetTranslation(i, static_cast<int32>(b), localPose.translations[b]);
                m_PoseBuffer.SetRotation(i, static_cast<int32>(b), localPose.rotations[b]);
                m_PoseBuffer.SetScale(i, static_cast<int32>(b), localPose.scales[b]);
            }
        }

        // 4. 批量混合（对 SoA 数据做 LERP/SLERP）
        //    T/S 走 BlendComponent SSE 内核（跨骨骼 4 宽），旋转 SLERP 标量。
        for (int32 i = 0; i < m_InstanceCount; ++i) {
            auto* inst = m_Instances[i];
            if (!inst) continue;

            // 如果有多个混合层，执行批量混合
            const auto& spec = inst->GetBlendSpec();
            if (spec.GetLayerCount() > 1) {
                // 对后续层混合
                for (size_t layer = 1; layer < spec.GetLayerCount(); ++layer) {
                    const auto& layerData = spec.layers[layer];
                    auto clip = inst->GetResource()->GetClip(layerData.clipName);
                    if (!clip) continue;

                    // 求值该层
                    PoseLocalData layerPose;
                    layerPose.Resize(inst->GetLocalPose().GetBoneCount());

                    float32 savedTime = clip->GetLocalTime();
                    float32 sampleTime = m_HotData[i].localTime;

                    // 使用 AnimationPose 求值（简化处理）
                    AnimationPose poseEval(inst->GetResource()->skeleton);
                    const_cast<AnimationLocalTimeline*>(clip.get())->Seek(sampleTime);
                    poseEval.EvaluateFromTimeline(*clip);

                    for (size_t b = 0; b < inst->GetLocalPose().GetBoneCount(); ++b) {
                        const Bone& bone = inst->GetResource()->skeleton->GetBone(static_cast<int32>(b));
                        layerPose.translations[b] = AnimationBlend::DecomposeTranslation(bone.localPoseMatrix);
                        layerPose.rotations[b]    = AnimationBlend::DecomposeRotation(bone.localPoseMatrix);
                        layerPose.scales[b]       = AnimationBlend::DecomposeScale(bone.localPoseMatrix);
                    }
                    const_cast<AnimationLocalTimeline*>(clip.get())->Seek(savedTime);

                    // 混合到 SoA 缓冲区：T/S 分量先在 AoS 层姿势与 SoA
                    // 布局之间转置到临时分量数组，再走 BlendComponent
                    // 的 SSE 内核（4 浮点/次，逐位等价标量 LERP）；旋转
                    // 的 SLERP 逐骨骼保留标量路径。
                    float32 w = layerData.weight;
                    const int32 boneCount = static_cast<int32>(
                        inst->GetLocalPose().GetBoneCount());
                    std::vector<float32> src(6 * static_cast<size_t>(boneCount));
                    for (int32 b = 0; b < boneCount; ++b) {
                        const size_t ub = static_cast<size_t>(b);
                        src[ub] = layerPose.translations[b].x;
                        src[boneCount + ub] = layerPose.translations[b].y;
                        src[2 * boneCount + ub] = layerPose.translations[b].z;
                        src[3 * boneCount + ub] = layerPose.scales[b].x;
                        src[4 * boneCount + ub] = layerPose.scales[b].y;
                        src[5 * boneCount + ub] = layerPose.scales[b].z;
                    }
                    float32* const baseT = m_PoseBuffer.transX.data() +
                        m_PoseBuffer.Index(i, 0);
                    float32* const baseTY = m_PoseBuffer.transY.data() +
                        m_PoseBuffer.Index(i, 0);
                    float32* const baseTZ = m_PoseBuffer.transZ.data() +
                        m_PoseBuffer.Index(i, 0);
                    float32* const baseS = m_PoseBuffer.scaleX.data() +
                        m_PoseBuffer.Index(i, 0);
                    float32* const baseSY = m_PoseBuffer.scaleY.data() +
                        m_PoseBuffer.Index(i, 0);
                    float32* const baseSZ = m_PoseBuffer.scaleZ.data() +
                        m_PoseBuffer.Index(i, 0);
                    SoAPoseBuffer::BlendComponent(baseT, src.data(), boneCount, w);
                    SoAPoseBuffer::BlendComponent(baseTY, src.data() + boneCount, boneCount, w);
                    SoAPoseBuffer::BlendComponent(baseTZ, src.data() + 2 * boneCount, boneCount, w);
                    SoAPoseBuffer::BlendComponent(baseS, src.data() + 3 * boneCount, boneCount, w);
                    SoAPoseBuffer::BlendComponent(baseSY, src.data() + 4 * boneCount, boneCount, w);
                    SoAPoseBuffer::BlendComponent(baseSZ, src.data() + 5 * boneCount, boneCount, w);

                    // 旋转：SLERP（逐骨骼标量）
                    for (int32 b = 0; b < boneCount; ++b) {
                        Quat blended = AnimationBlend::SLERP(
                            m_PoseBuffer.GetRotation(i, b),
                            layerPose.rotations[static_cast<size_t>(b)], w);
                        m_PoseBuffer.SetRotation(i, b, blended);
                    }
                }
            }
        }

        // 5. 结果回写
        ScatterResults();

        // 更新统计
        m_Stats.instanceCount   = m_InstanceCount;
        m_Stats.poseBufferBytes = m_PoseBuffer.transX.capacity() * sizeof(float32) * 11;
        m_Stats.hotDataBytes    = sizeof(InstanceHotData) * m_MaxInstances;
    }

} // namespace Engine
