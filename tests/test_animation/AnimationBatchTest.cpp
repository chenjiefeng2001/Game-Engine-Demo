// AnimationBatch SoA 姿势缓冲区 + BlendComponent 内核不变量：
//   - Resize 必须设 m_StrideBones = boneCount（此前恒 1 导致多实例槽碰撞）
//   - 不同 (instance, bone) 槽互不干扰
//   - BlendComponent 与标量 AnimationBlend::LERP 逐位一致（含 SSE 尾巴长度）
//   - count<=0 / 空指针 no-op，w=0 恒等

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "Engine/Animation/AnimationBatch.h"
#include "Engine/Animation/AnimationBlend.h"

using namespace Engine;

namespace {

// 确定性伪随机数（LCG），值域约 [-10, 10]。
float NextValue(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return static_cast<float>((state >> 8) & 0xFFFF) / 6553.5f - 10.0f;
}

} // namespace

TEST(SoAPoseBufferTest, StrideEqualsBoneCountAfterResize) {
    SoAPoseBuffer buf;
    buf.Resize(3, 8);
    EXPECT_EQ(buf.StrideBones(), 8);
    EXPECT_EQ(buf.Index(0, 0), 0);
    EXPECT_EQ(buf.Index(1, 0), 8);
    EXPECT_EQ(buf.Index(2, 3), 19);
    EXPECT_EQ(buf.Index(2, 7), 23);
}

TEST(SoAPoseBufferTest, InstancesDoNotCollide) {
    SoAPoseBuffer buf;
    buf.Resize(4, 8);
    for (int32 inst = 0; inst < 4; ++inst) {
        for (int32 bone = 0; bone < 8; ++bone) {
            const float tag = static_cast<float>(inst * 100 + bone);
            buf.SetTranslation(inst, bone, Vec3(tag, tag + 0.25f, tag + 0.5f));
            buf.SetScale(inst, bone, Vec3(tag + 1.0f, tag + 2.0f, tag + 3.0f));
        }
    }
    for (int32 inst = 0; inst < 4; ++inst) {
        for (int32 bone = 0; bone < 8; ++bone) {
            const float tag = static_cast<float>(inst * 100 + bone);
            const Vec3 t = buf.GetTranslation(inst, bone);
            EXPECT_FLOAT_EQ(t.x, tag);
            EXPECT_FLOAT_EQ(t.y, tag + 0.25f);
            EXPECT_FLOAT_EQ(t.z, tag + 0.5f);
            const Vec3 s = buf.GetScale(inst, bone);
            EXPECT_FLOAT_EQ(s.x, tag + 1.0f);
            EXPECT_FLOAT_EQ(s.y, tag + 2.0f);
            EXPECT_FLOAT_EQ(s.z, tag + 3.0f);
        }
    }
}

TEST(SoAPoseBufferTest, BlendComponentMatchesScalarLerpBitExact) {
    for (int32 count : {1, 2, 3, 4, 5, 7, 8, 9, 16, 17}) {
        uint32_t state = 0x1234567u + static_cast<uint32_t>(count);
        std::vector<float32> dst(count), src(count), ref(count);
        for (int32 i = 0; i < count; ++i) {
            dst[i] = NextValue(state);
            src[i] = NextValue(state);
        }
        ref = dst;
        const float32 w = 0.37f;
        SoAPoseBuffer::BlendComponent(dst.data(), src.data(), count, w);
        for (int32 i = 0; i < count; ++i) {
            ref[i] = AnimationBlend::LERP(ref[i], src[i], w);
            ASSERT_EQ(dst[i], ref[i]) << "count=" << count << " i=" << i;
        }
    }
}

TEST(SoAPoseBufferTest, BlendComponentZeroWeightIsIdentity) {
    float32 dst[5] = {1.0f, -2.5f, 3.25f, 0.0f, 9.75f};
    const float32 src[5] = {10.0f, 20.0f, 30.0f, 40.0f, 50.0f};
    SoAPoseBuffer::BlendComponent(dst, src, 5, 0.0f);
    const float32 expected[5] = {1.0f, -2.5f, 3.25f, 0.0f, 9.75f};
    for (int i = 0; i < 5; ++i) EXPECT_EQ(dst[i], expected[i]);
}

TEST(SoAPoseBufferTest, BlendComponentGuardsAreNoOps) {
    float32 dst[3] = {1.0f, 2.0f, 3.0f};
    const float32 src[3] = {7.0f, 8.0f, 9.0f};
    EXPECT_NO_THROW(SoAPoseBuffer::BlendComponent(dst, src, 0, 0.5f));
    EXPECT_NO_THROW(SoAPoseBuffer::BlendComponent(dst, src, -4, 0.5f));
    EXPECT_NO_THROW(SoAPoseBuffer::BlendComponent(nullptr, src, 3, 0.5f));
    EXPECT_NO_THROW(SoAPoseBuffer::BlendComponent(dst, nullptr, 3, 0.5f));
    EXPECT_FLOAT_EQ(dst[0], 1.0f);
    EXPECT_FLOAT_EQ(dst[1], 2.0f);
    EXPECT_FLOAT_EQ(dst[2], 3.0f);
}
