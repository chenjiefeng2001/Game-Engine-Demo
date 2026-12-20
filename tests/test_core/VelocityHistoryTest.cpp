// VelocityHistory (9.310): per-entity prev-model lifecycle for the TAA
// velocity pass. First frame and any gap return the current model
// (zero velocity); consecutive frames return the stored previous one.

#include <gtest/gtest.h>

#include "Engine/Core/RHI/VelocityHistory.h"

using namespace Engine;
using namespace Engine::RHI;

namespace {

Mat4 ModelAt(float x) {
    Mat4 m;
    m.data[12] = x;
    return m;
}

} // namespace

TEST(VelocityHistory, FirstFrameIsZeroVelocity) {
    VelocityHistory history;
    history.BeginFrame();
    const Mat4 prev = history.PrevModelFor(7, ModelAt(5.0f));
    EXPECT_FLOAT_EQ(prev.data[12], 5.0f) << "first frame: prev = curr";
    history.EndFrame();
    EXPECT_EQ(history.TrackedCount(), 1u);
}

TEST(VelocityHistory, ConsecutiveFramesReturnTheStoredModel) {
    VelocityHistory history;
    history.BeginFrame();
    (void)history.PrevModelFor(7, ModelAt(1.0f));
    history.EndFrame();

    history.BeginFrame();
    const Mat4 prev = history.PrevModelFor(7, ModelAt(2.0f));
    EXPECT_FLOAT_EQ(prev.data[12], 1.0f) << "second frame sees the old model";
    history.EndFrame();

    history.BeginFrame();
    EXPECT_FLOAT_EQ(history.PrevModelFor(7, ModelAt(3.0f)).data[12], 2.0f);
    history.EndFrame();
}

TEST(VelocityHistory, AFrameGapResetsToZeroVelocity) {
    VelocityHistory history;
    history.BeginFrame();
    (void)history.PrevModelFor(7, ModelAt(1.0f));
    history.EndFrame();

    // Entity not drawn for one frame (hidden): pruned at EndFrame.
    history.BeginFrame();
    history.EndFrame();
    EXPECT_EQ(history.TrackedCount(), 0u);

    // Visible again: prev must be the current pose, not the stale one.
    history.BeginFrame();
    const Mat4 prev = history.PrevModelFor(7, ModelAt(9.0f));
    EXPECT_FLOAT_EQ(prev.data[12], 9.0f) << "hidden -> visible starts at zero";
    history.EndFrame();
}

TEST(VelocityHistory, MotionVectorInputCarriesReservedSkinAndMorphSlots) {
    VelocityHistory history;
    history.BeginFrame();
    const std::vector<Mat4> bones1 = {ModelAt(1.0f), ModelAt(2.0f)};
    const std::vector<float> morph1 = {0.25f, 0.75f};
    MotionVectorInput first =
        history.PrevMotionFor(3, ModelAt(4.0f), &bones1, &morph1);
    EXPECT_FLOAT_EQ(first.prevModel.data[12], 4.0f);
    EXPECT_TRUE(first.IsRigid()) << "first sight has no previous bone/morph data";
    history.EndFrame();

    history.BeginFrame();
    const std::vector<Mat4> bones2 = {ModelAt(5.0f), ModelAt(6.0f)};
    const std::vector<float> morph2 = {0.5f, 0.5f};
    MotionVectorInput second =
        history.PrevMotionFor(3, ModelAt(7.0f), &bones2, &morph2);
    EXPECT_FLOAT_EQ(second.prevModel.data[12], 4.0f);
    EXPECT_TRUE(second.HasSkinning());
    EXPECT_TRUE(second.HasMorphs());
    ASSERT_EQ(second.prevBoneMatrices.size(), 2u);
    EXPECT_FLOAT_EQ(second.prevBoneMatrices[1].data[12], 2.0f);
    ASSERT_EQ(second.prevMorphWeights.size(), 2u);
    EXPECT_FLOAT_EQ(second.prevMorphWeights[1], 0.75f);
    history.EndFrame();

    // Rigid calls clear the reserved slots on the next consecutive frame.
    history.BeginFrame();
    MotionVectorInput rigid = history.PrevMotionFor(3, ModelAt(8.0f));
    EXPECT_FLOAT_EQ(rigid.prevModel.data[12], 7.0f);
    EXPECT_TRUE(rigid.IsRigid());
    history.EndFrame();
}

TEST(VelocityHistory, UnseenEntriesArePrunedAndResetClears) {
    VelocityHistory history;
    history.BeginFrame();
    (void)history.PrevModelFor(1, ModelAt(0.0f));
    (void)history.PrevModelFor(2, ModelAt(0.0f));
    history.EndFrame();
    EXPECT_EQ(history.TrackedCount(), 2u);

    history.BeginFrame();
    (void)history.PrevModelFor(1, ModelAt(0.0f)); // entity 2 disappears
    history.EndFrame();
    EXPECT_EQ(history.TrackedCount(), 1u);

    history.Reset();
    EXPECT_EQ(history.TrackedCount(), 0u);
    EXPECT_EQ(history.FrameIndex(), 0u);
}
