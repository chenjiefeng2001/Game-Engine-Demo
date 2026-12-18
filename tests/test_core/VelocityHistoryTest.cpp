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
