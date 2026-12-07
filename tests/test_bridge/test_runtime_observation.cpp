#include <gtest/gtest.h>
#include "editor_bridge/capi.h"
#include "EngineHost.h"

#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

struct ObservationProject {
    std::filesystem::path root;

    ObservationProject() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
               ("nova_runtime_observation_" + std::to_string(stamp));
        std::filesystem::create_directories(root / "assets" / "gp01");
        std::ofstream(root / "assets" / "gp01" / "manifest.json")
            << R"({"version":1,"assets":[]})";
        std::ofstream(root / "assets" / "gp01" / "Main.scene")
            << R"({"format":"engine.scene","version":2,"entities":[]})";
    }

    ~ObservationProject() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

class RuntimeObservationTest : public ::testing::Test {
protected:
    ObservationProject project;
    EngineHostHandle host = nullptr;
    RuntimeResult result{};

    void SetUp() override {
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        host = EngineHost_Create(&result);
        ASSERT_NE(host, nullptr);
        ASSERT_EQ(EngineHost_OpenProjectRooted(
                      host, project.root.string().c_str(),
                      "assets/gp01/manifest.json", "assets/gp01/Main.scene", &result),
                  0);
    }

    void TearDown() override {
        if (host) EngineHost_Destroy(host);
    }
};

TEST(RuntimeObservationAbi, AppendedOpsKeepTheFrozenTail) {
    EXPECT_EQ(ENGINE_HOST_ABI_VERSION, ((1 << 16) | 37));
    EXPECT_EQ(ENGINE_HOST_OP_COUNT, 93);
    EXPECT_EQ(ENGINE_HOST_OP_GET_GAME_VIEW_FRAME, 87);
    EXPECT_EQ(ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA, 88);
    EXPECT_EQ(ENGINE_HOST_OP_GET_TRANSPORT_STATE, 89);
    EXPECT_EQ(sizeof(RuntimeGameCameraStateV1), 48u);
    EXPECT_EQ(sizeof(TransportStateV1), 32u);
}

TEST_F(RuntimeObservationTest, TransportStateIsAuthoritativeAndReadOnly) {
    std::array<uint8_t, 32> buffer{};
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_TRANSPORT_STATE, 0,
                               nullptr, nullptr, nullptr,
                               buffer.data(), static_cast<int32_t>(buffer.size()), &result),
              static_cast<int32_t>(buffer.size()));

    TransportStateV1 state{};
    std::memcpy(&state, buffer.data(), sizeof(state));
    EXPECT_EQ(state.struct_size, 32u);
    EXPECT_EQ(state.version, 1u);
    EXPECT_EQ(state.state, 0u); // stopped after open
    EXPECT_EQ(state.play_count, 0u);
    EXPECT_EQ(state.stop_count, 0u);
}

TEST_F(RuntimeObservationTest, RuntimeGameCameraReportsFallbackWithoutASceneCamera) {
    std::array<uint8_t, 48> buffer{};
    ASSERT_EQ(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA, 0,
                               nullptr, nullptr, nullptr,
                               buffer.data(), static_cast<int32_t>(buffer.size()), &result),
              static_cast<int32_t>(buffer.size()));

    RuntimeGameCameraStateV1 state{};
    std::memcpy(&state, buffer.data(), sizeof(state));
    EXPECT_EQ(state.struct_size, 48u);
    EXPECT_EQ(state.version, 1u);
    EXPECT_EQ(state.has_runtime_camera, 0u);
    EXPECT_EQ(state.is_fallback, 1u);
    EXPECT_EQ(state.active_camera_id, 0u);
}

TEST_F(RuntimeObservationTest, UndersizedBufferIsRejected) {
    std::array<uint8_t, 16> small{};
    EXPECT_LT(EngineHost_Fetch(host, ENGINE_HOST_OP_GET_TRANSPORT_STATE, 0,
                               nullptr, nullptr, nullptr,
                               small.data(), static_cast<int32_t>(small.size()), &result),
              0);
}

} // namespace
