#include <gtest/gtest.h>

#include "ViewportRuntimeContract.h"

using namespace editor_bridge;

TEST(ViewportRuntimeContract, SequencesAndResultMatching) {
    ViewportRuntimeCoordinator coordinator;
    const uint64_t a = coordinator.BeginRequest(7, ViewportRequestKind::CameraState, 0, 0);
    const uint64_t b = coordinator.BeginRequest(7, ViewportRequestKind::Resize, 0, 0);
    EXPECT_EQ(a, 1u);
    EXPECT_EQ(b, 2u);
    auto request = coordinator.FindOpen(ViewportRequestKind::CameraState);
    ASSERT_TRUE(request.has_value());
    EXPECT_EQ(request->request_sequence, a);
    auto result = coordinator.Complete(a, 7, 0, 0,
                                       ViewportCompletionStatus::Completed);
    EXPECT_TRUE(coordinator.IsResultCurrent(result, 7, 0, 0));
    EXPECT_FALSE(coordinator.IsResultCurrent(result, 8, 0, 0));
}

TEST(ViewportRuntimeContract, GenerationMismatchIsStale) {
    ViewportRuntimeCoordinator coordinator;
    coordinator.AdvanceSurfaceGeneration();
    const uint64_t request = coordinator.BeginRequest(3, ViewportRequestKind::Pick,
                                                       coordinator.SurfaceGeneration(),
                                                       coordinator.SceneGeneration());
    auto result = coordinator.Complete(request, 3, 0, 0,
                                       ViewportCompletionStatus::Stale);
    EXPECT_FALSE(coordinator.IsResultCurrent(
        result, 3, coordinator.SurfaceGeneration(), coordinator.SceneGeneration()));
    EXPECT_EQ(result.status, ViewportCompletionStatus::Stale);
}

TEST(ViewportRuntimeContract, LifecycleRejectsAfterClosing) {
    ViewportRuntimeCoordinator coordinator;
    EXPECT_TRUE(coordinator.CanAcceptRequests());
    coordinator.BeginRequest(1, ViewportRequestKind::CameraState, 0, 0);
    EXPECT_TRUE(coordinator.BeginClosing());
    EXPECT_FALSE(coordinator.CanAcceptRequests());
    EXPECT_EQ(coordinator.LastResult().status, ViewportCompletionStatus::Cancelled);
    EXPECT_TRUE(coordinator.MarkDestroyed());
    EXPECT_FALSE(coordinator.BeginClosing());
}

TEST(ViewportRuntimeContract, SceneSwitchInvalidatesOldGeneration) {
    ViewportRuntimeCoordinator coordinator;
    coordinator.AdvanceSceneGeneration();
    auto result = ViewportResultEnvelope{1, 4, 0, 0,
                                          ViewportCompletionStatus::Completed};
    EXPECT_FALSE(coordinator.IsResultCurrent(
        result, 4, 0, coordinator.SceneGeneration()));
}