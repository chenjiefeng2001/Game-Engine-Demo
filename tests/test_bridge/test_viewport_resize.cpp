#include <gtest/gtest.h>
#include "editor_bridge/capi.h"
#include "EngineHost.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <vector>

namespace {

static void SetFailureFlag(const char* name, bool enabled) {
#ifdef _WIN32
    _putenv_s(name, enabled ? "1" : "");
#else
    if (enabled) setenv(name, "1", 1);
    else unsetenv(name);
#endif
}

static editor_bridge::EngineHost* AsHost(EngineHostHandle handle) {
    return static_cast<editor_bridge::EngineHost*>(handle);
}

} // namespace

TEST(EngineHostViewportResizeTest, InvalidDimensionsAreRejectedWithoutChangingTarget) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);

    struct Case { float w; float h; };
    const Case cases[] = {
        {0.0f, 600.0f},
        {800.0f, 0.0f},
        {-1.0f, 600.0f},
        {600.0f, -1.0f},
        {static_cast<float>(ENGINE_HOST_PRESENTATION_MAX_WIDTH) + 1.0f, 600.0f},
        {600.0f, static_cast<float>(ENGINE_HOST_PRESENTATION_MAX_HEIGHT) + 1.0f},
        {0.4f, 600.0f},
        {600.0f, 0.4f},
        {std::numeric_limits<float>::quiet_NaN(), 600.0f},
        {600.0f, std::numeric_limits<float>::infinity()},
    };

    for (const Case& c : cases) {
        float arg[2] = {c.w, c.h};
        auto r = RuntimeResult{};
        EXPECT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                     nullptr, nullptr, nullptr, arg, &r), -1)
            << "invalid size " << c.w << "x" << c.h << " must be rejected";
        EXPECT_EQ(r.status, ENGINE_HOST_STATUS_INVALID_STATE)
            << "invalid size must report INVALID_STATE";
        EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
        EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);
    }

    {
        auto r = RuntimeResult{};
        EXPECT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                     nullptr, nullptr, nullptr, nullptr, &r), -1);
        EXPECT_EQ(r.status, ENGINE_HOST_STATUS_INVALID_STATE);
    }

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, QueuedResizeRequestsResolveToTheLastValidRequest) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    float first[2] = {640.0f, 480.0f};
    float second[2] = {900.0f, 700.0f};
    auto r1 = RuntimeResult{};
    auto r2 = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, first, &r1), 0);
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, second, &r2), 0);

    auto frameResult = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frameResult), 0);

    EXPECT_EQ(host->PresentationTargetWidth(), 900);
    EXPECT_EQ(host->PresentationTargetHeight(), 700);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_BYTES, 0xCD);
    auto fetchResult = RuntimeResult{};
    const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                        0, nullptr, nullptr, nullptr,
                                        packet.data(),
                                        static_cast<int32_t>(packet.size()), &fetchResult);
    ASSERT_EQ(rc, ENGINE_HOST_FRAME_PACKET_BYTES_FOR(900, 700));
    ASSERT_EQ(fetchResult.status, ENGINE_HOST_STATUS_SUCCESS);
    int32_t width = 0, height = 0;
    std::memcpy(&width, packet.data() + 0, sizeof(int32_t));
    std::memcpy(&height, packet.data() + 4, sizeof(int32_t));
    EXPECT_EQ(width, 900);
    EXPECT_EQ(height, 700);

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, ResizeFailureIsFailClosedAndLaterRecovers) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_VIEWPORT_RESIZE", true);
    float requested[2] = {640.0f, 480.0f};
    auto dispatchResult = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, requested, &dispatchResult), 0);

    auto frameResult = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frameResult), 0);
    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);

    std::vector<uint8_t> before(ENGINE_HOST_FRAME_PACKET_BYTES, 0xCD);
    auto fetchResult = RuntimeResult{};
    const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                        0, nullptr, nullptr, nullptr,
                                        before.data(),
                                        static_cast<int32_t>(before.size()), &fetchResult);
    EXPECT_EQ(rc, 0);
    EXPECT_EQ(fetchResult.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);
    for (size_t i = 0; i < before.size(); ++i) {
        ASSERT_EQ(before[i], 0xCD) << "failed resize must not publish or overwrite a frame";
    }

    SetFailureFlag("EDITOR_BRIDGE_FAIL_VIEWPORT_RESIZE", false);
    float recovered[2] = {640.0f, 480.0f};
    auto recoverDispatch = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, recovered, &recoverDispatch), 0);
    auto recoverFrame = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &recoverFrame), 0);
    EXPECT_EQ(host->PresentationTargetWidth(), 640);
    EXPECT_EQ(host->PresentationTargetHeight(), 480);

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, ResizeIsNotAppliedWhenPumpFailsBeforeContextWork) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_RUNTIME_COMMAND", true);
    float requested[2] = {640.0f, 480.0f};
    auto dispatchResult = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, requested, &dispatchResult), 0);

    auto frameResult = RuntimeResult{};
    EXPECT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frameResult), -1);
    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_RUNTIME_COMMAND", false);

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, PendingPickIsInvalidatedByResize) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);

    float pick[2] = {12.0f, 34.0f};
    auto pickDispatch = RuntimeResult{};
    ASSERT_GT(EngineHost_Dispatch(handle, ENGINE_HOST_OP_PICK, 0, 0,
                                 nullptr, nullptr, nullptr, pick, &pickDispatch), 0);
    ASSERT_EQ(pickDispatch.status, ENGINE_HOST_STATUS_EDIT_ACCEPTED);

    float resize[2] = {640.0f, 480.0f};
    auto resizeDispatch = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, resize, &resizeDispatch), 0);

    auto frameResult = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frameResult), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    auto fetchResult = RuntimeResult{};
    const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr, nullptr,
                                        packet.data(), static_cast<int32_t>(packet.size()),
                                        &fetchResult);
    ASSERT_GE(rc, 0) << "status=" << fetchResult.status << " stage=" << fetchResult.stage;
    auto* pickPacket = reinterpret_cast<PickResultPacket*>(packet.data());
    EXPECT_EQ(pickPacket->status, ENGINE_HOST_PICK_NOT_READY)
        << "a pick whose coordinates belong to the pre-resize geometry must not be serviced";

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, SurfaceRecreateAtomicallySwapsAndRetiresWithFence) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    const uint64_t before = host->PresentationSurfaceGeneration();
    auto recreate = RuntimeResult{};
    ASSERT_EQ(host->RecreatePresentationSurface(&recreate), 0);
    auto frame = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    EXPECT_EQ(host->PresentationSurfaceGeneration(), before + 1);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u);
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);

    for (int i = 0; i < 8 && host->RetiredPresentationSurfaceCount() != 0; ++i) {
        auto pump = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &pump), 0);
    }
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 1u);

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, UnsynchronizedFenceDelaysReleaseUntilSignaled) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_SURFACE_FENCE", true);
    auto recreate = RuntimeResult{};
    ASSERT_EQ(host->RecreatePresentationSurface(&recreate), 0);
    auto frame = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 1u);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u);
    for (int i = 0; i < 10; ++i) {
        auto pump = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &pump), 0);
    }
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u)
        << "a missing fence must retain the old surface, not fall back to frame delay";
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 0u);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_SURFACE_FENCE", false);
    for (int i = 0; i < 8 && host->RetiredPresentationSurfaceCount() != 0; ++i) {
        auto pump = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &pump), 0);
    }
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 1u);

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, StaleSurfaceCandidateIsDiscarded) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_SURFACE_REQUEST_STALE", true);
    auto recreate = RuntimeResult{};
    ASSERT_EQ(host->RecreatePresentationSurface(&recreate), 0);
    auto frame = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 0u);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_SURFACE_REQUEST_STALE", false);
    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, FailedResizeKeepsOldSurfaceUsableForPick) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    float pick[2] = {12.0f, 34.0f};
    auto pickDispatch = RuntimeResult{};
    ASSERT_GT(EngineHost_Dispatch(handle, ENGINE_HOST_OP_PICK, 0, 0,
                                 nullptr, nullptr, nullptr, pick, &pickDispatch), 0);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_VIEWPORT_RESIZE", true);
    float resize[2] = {640.0f, 480.0f};
    auto resizeDispatch = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, resize, &resizeDispatch), 0);
    for (int i = 0; i < 10; ++i) {
        auto frame = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    }
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 0u);
    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);

    std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    auto fetchResult = RuntimeResult{};
    const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr, nullptr,
                                        packet.data(), static_cast<int32_t>(packet.size()),
                                        &fetchResult);
    ASSERT_GE(rc, 0) << "status=" << fetchResult.status << " stage=" << fetchResult.stage;
    auto* pickPacket = reinterpret_cast<PickResultPacket*>(packet.data());
    EXPECT_NE(pickPacket->status, ENGINE_HOST_PICK_NOT_READY)
        << "the untouched old surface must remain usable after candidate failure";

    SetFailureFlag("EDITOR_BRIDGE_FAIL_VIEWPORT_RESIZE", false);
    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, SurfaceRetirementParityDirectAndRenderGraph) {
    for (int renderGraph = 0; renderGraph <= 1; ++renderGraph) {
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        auto result = RuntimeResult{};
        EngineHostHandle handle = EngineHost_Create(&result);
        ASSERT_NE(handle, nullptr);
        auto* host = AsHost(handle);
        EngineHost_SetProductionUseRenderGraph(handle, renderGraph);

        ASSERT_EQ(host->RecreatePresentationSurface(&result), 0);
        auto frame = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
        EXPECT_EQ(host->PresentationSurfaceGeneration(), 1u);
        EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u);
        for (int i = 0; i < 8 && host->RetiredPresentationSurfaceCount() != 0; ++i) {
            auto pump = RuntimeResult{};
            ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &pump), 0);
        }
        EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
        EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 1u);

        EngineHost_SetProductionUseRenderGraph(handle, 0);
        EngineHost_Destroy(handle);
    }
}

TEST(EngineHostViewportResizeTest, RetiredSurfaceDrainsDuringShutdown) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    ASSERT_EQ(host->RecreatePresentationSurface(&result), 0);
    for (int i = 0; i < 400 && host->PresentationSurfaceGeneration() == 0; ++i) {
        auto frame = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    }
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 1u);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u);

    auto shutdown = RuntimeResult{};
    ASSERT_EQ(EngineHost_Shutdown(handle, &shutdown), 0);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u)
        << "shutdown must drain or safely abandon retired surfaces";
    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, SynchronousPickLeaseIsBalanced) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    float pick[2] = {12.0f, 34.0f};
    auto dispatch = RuntimeResult{};
    ASSERT_GT(EngineHost_Dispatch(handle, ENGINE_HOST_OP_PICK, 0, 0,
                                  nullptr, nullptr, nullptr, pick, &dispatch), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    auto fetch = RuntimeResult{};
    ASSERT_GE(EngineHost_Fetch(handle, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &fetch), 0);
    EXPECT_EQ(host->ActiveSurfaceLeaseCountForTest(), 0u);
    EXPECT_GE(host->PickLeaseAcquireCountForTest(), 1u);
    EXPECT_EQ(host->PickLeaseAcquireCountForTest(),
              host->PickLeaseReleaseCountForTest());
    const auto viewportResult = host->GetLastViewportResult();
    EXPECT_EQ(viewportResult.status, editor_bridge::ViewportCompletionStatus::Completed);

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, PickAndRecreateDoNotShareCriticalSection) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    float pick[2] = {12.0f, 34.0f};
    auto pickDispatch = RuntimeResult{};
    ASSERT_GT(EngineHost_Dispatch(handle, ENGINE_HOST_OP_PICK, 0, 0,
                                  nullptr, nullptr, nullptr, pick, &pickDispatch), 0);
    auto recreate = RuntimeResult{};
    ASSERT_EQ(host->RecreatePresentationSurface(&recreate), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);

    EXPECT_EQ(host->PresentationSurfaceGeneration(), 1u);
    EXPECT_EQ(host->ActiveSurfaceLeaseCountForTest(), 0u);
    EXPECT_EQ(host->PickLeaseAcquireCountForTest(),
              host->PickLeaseReleaseCountForTest());

    std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    auto fetch = RuntimeResult{};
    ASSERT_GE(EngineHost_Fetch(handle, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &fetch), 0);
    auto* pickPacket = reinterpret_cast<PickResultPacket*>(packet.data());
    EXPECT_EQ(pickPacket->status, ENGINE_HOST_PICK_NOT_READY);
    const auto viewportResult = host->GetLastViewportResult();
    EXPECT_EQ(viewportResult.status, editor_bridge::ViewportCompletionStatus::Stale);

    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, UnsafeShutdownDrainAbandonsWithoutRelease) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_SURFACE_FENCE", true);
    ASSERT_EQ(host->RecreatePresentationSurface(&result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u);

    auto shutdown = RuntimeResult{};
    ASSERT_EQ(EngineHost_Shutdown(handle, &shutdown), 0);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 0u)
        << "unconfirmed GPU completion must abandon, not release";

    SetFailureFlag("EDITOR_BRIDGE_FAIL_SURFACE_FENCE", false);
    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, UnsignaledGpuFenceSurvivesClosingUntilSafeDrain) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    SetFailureFlag("EDITOR_BRIDGE_FORCE_SURFACE_FENCE_UNSIGNALED", true);
    ASSERT_EQ(host->RecreatePresentationSurface(&result), 0);
    for (int i = 0; i < 400 && host->PresentationSurfaceGeneration() == 0; ++i) {
        auto frame = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    }
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 1u);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u);
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 0u);

    for (int i = 0; i < 8; ++i) {
        auto pump = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &pump), 0);
    }
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u)
        << "an in-flight GPU surface must not be released during Closing";
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 0u);

    auto shutdown = RuntimeResult{};
    ASSERT_EQ(EngineHost_Shutdown(handle, &shutdown), 0);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 0u)
        << "shutdown must abandon rather than delete an unconfirmed GPU surface";

    SetFailureFlag("EDITOR_BRIDGE_FORCE_SURFACE_FENCE_UNSIGNALED", false);
    EngineHost_Destroy(handle);
}

#if defined(_DEBUG) && !defined(NDEBUG)
TEST(EngineHostViewportResizeTest, DebugRecreateOnceUsesCoordinatorPath) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    SetFailureFlag("EDITOR_BRIDGE_DEBUG_RECREATE_ONCE", true);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    for (int i = 0; i < 400 && host->PresentationSurfaceGeneration() == 0; ++i) {
        auto frame = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    }
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 1u);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 1u);
    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);

    for (int i = 0; i < 8; ++i) {
        auto frame = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    }
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->ReleasedPresentationSurfaceCount(), 1u)
        << "the debug recreate must still use the normal fence retirement path";

    SetFailureFlag("EDITOR_BRIDGE_DEBUG_RECREATE_ONCE", false);
    EngineHost_Destroy(handle);
}

TEST(EngineHostViewportResizeTest, DebugCandidateFailureOnceKeepsOldSurfaceAndRecovers) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    SetFailureFlag("EDITOR_BRIDGE_DEBUG_FAIL_CANDIDATE_ONCE", true);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = AsHost(handle);

    for (int i = 0; i < 30; ++i) {
        auto frame = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frame), 0);
    }
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 0u)
        << "the one-shot flag must not fire without a candidate request";

    float resize[2] = {640.0f, 480.0f};
    auto dispatch = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, resize, &dispatch), 0);
    auto failureFrame = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &failureFrame), 0);
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 0u);
    EXPECT_EQ(host->RetiredPresentationSurfaceCount(), 0u);
    EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH);
    EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT);
    EXPECT_EQ(host->GetLastViewportResult().status,
              editor_bridge::ViewportCompletionStatus::Failed);

    auto oldFrame = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &oldFrame), 0);
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 0u)
        << "old surface must continue without an automatic candidate retry";

    auto recoverDispatch = RuntimeResult{};
    ASSERT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                 nullptr, nullptr, nullptr, resize, &recoverDispatch), 0);
    auto recoverFrame = RuntimeResult{};
    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &recoverFrame), 0);
    EXPECT_EQ(host->PresentationSurfaceGeneration(), 1u);
    EXPECT_EQ(host->PresentationTargetWidth(), 640);
    EXPECT_EQ(host->PresentationTargetHeight(), 480);
    EXPECT_EQ(host->GetLastViewportResult().status,
              editor_bridge::ViewportCompletionStatus::Completed);

    SetFailureFlag("EDITOR_BRIDGE_DEBUG_FAIL_CANDIDATE_ONCE", false);
    EngineHost_Destroy(handle);
}
#endif
