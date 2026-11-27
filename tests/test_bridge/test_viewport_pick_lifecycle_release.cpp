#include <gtest/gtest.h>
#include "editor_bridge/capi.h"
#include "EngineHost.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace {
editor_bridge::EngineHost* AsHost(EngineHostHandle h) {
    return static_cast<editor_bridge::EngineHost*>(h);
}
PickResultPacket DecodePick(const std::vector<uint8_t>& bytes) {
    PickResultPacket packet{};
    std::memcpy(&packet, bytes.data(), sizeof(packet));
    return packet;
}
} // namespace

TEST(EngineHostViewportPickLifecycleRelease, RequestPumpLeaseAndFetchExactlyOnce) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    float xy[2] = {12.0f, 34.0f};
    ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                  nullptr, nullptr, nullptr, xy, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_EDIT_ACCEPTED);
    const uint64_t requestId = result.operation_id;
    ASSERT_GT(requestId, 0u);

    std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    auto early = RuntimeResult{};
    EXPECT_LT(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &early), 0);

    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    auto fetch = RuntimeResult{};
    ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &fetch), 0);
    const PickResultPacket decoded = DecodePick(packet);
    EXPECT_EQ(decoded.struct_size, ENGINE_HOST_PICK_RESULT_PACKET_BYTES);
    EXPECT_EQ(decoded.request_id, requestId);
    EXPECT_GT(decoded.frame_id, 0u);
    EXPECT_NE(decoded.status, ENGINE_HOST_PICK_FAULT);
    EXPECT_TRUE(decoded.status == ENGINE_HOST_PICK_HIT ||
                decoded.status == ENGINE_HOST_PICK_NO_HIT)
        << "the focused surface lifecycle test accepts the documented NO_HIT result";

    EXPECT_EQ(AsHost(host)->ActiveSurfaceLeaseCountForTest(), 0u);
    EXPECT_GE(AsHost(host)->PickLeaseAcquireCountForTest(), 1u);
    EXPECT_EQ(AsHost(host)->PickLeaseAcquireCountForTest(),
              AsHost(host)->PickLeaseReleaseCountForTest());

    auto secondFetch = RuntimeResult{};
    EXPECT_LT(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &secondFetch), 0)
        << "each pick request must publish exactly one fetchable result";

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportPickLifecycleRelease, ResizeInvalidatesOldPickAndKeepsLeaseBalanced) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    float xy[2] = {12.0f, 34.0f};
    ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                  nullptr, nullptr, nullptr, xy, &result), 0);
    float resize[2] = {640.0f, 480.0f};
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 0, 0,
                                  nullptr, nullptr, nullptr, resize, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    auto fetch = RuntimeResult{};
    ASSERT_GE(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &fetch), 0);
    const PickResultPacket decoded = DecodePick(packet);
    EXPECT_EQ(decoded.status, ENGINE_HOST_PICK_NOT_READY);
    EXPECT_EQ(AsHost(host)->ActiveSurfaceLeaseCountForTest(), 0u);
    EXPECT_EQ(AsHost(host)->PickLeaseAcquireCountForTest(),
              AsHost(host)->PickLeaseReleaseCountForTest());

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportPickLifecycleRelease, ClosingCancelsPendingPick) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    float xy[2] = {12.0f, 34.0f};
    ASSERT_GT(EngineHost_Dispatch(host, ENGINE_HOST_OP_PICK, 0, 0,
                                  nullptr, nullptr, nullptr, xy, &result), 0);
    EngineHost_Shutdown(host, &result);

    std::vector<uint8_t> packet(ENGINE_HOST_PICK_RESULT_PACKET_BYTES, 0xCD);
    auto fetch = RuntimeResult{};
    EXPECT_LT(EngineHost_Fetch(host, ENGINE_HOST_OP_PICK, 0, nullptr, nullptr,
                               nullptr, packet.data(),
                               static_cast<int32_t>(packet.size()), &fetch), 0)
        << "Closing must cancel a pending pick rather than produce a result";
    EngineHost_Destroy(host);
}