#include <gtest/gtest.h>
#include "editor_bridge/capi.h"

#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
struct ScratchProject {
    std::filesystem::path root;
    ScratchProject() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
            ("engine_vp_camera_" + std::to_string(stamp));
        std::filesystem::create_directories(root / "assets" / "gp01");
        std::ofstream(root / "assets" / "gp01" / "manifest.json")
            << "{\"version\":1,\"assets\":[]}";
        std::ofstream(root / "assets" / "gp01" / "Main.scene")
            << "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}";
    }
    ~ScratchProject() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
};

void FillPerspective(EditorCameraState& state) {
    state.struct_size = sizeof(EditorCameraState);
    state.state_revision = 0;
    state.projection = 0;
    state.position_x = 10.0f;
    state.position_y = 20.0f;
    state.position_z = 30.0f;
    state.focus_x = 1.0f;
    state.focus_y = 2.0f;
    state.focus_z = 3.0f;
    state.yaw = 0.5f;
    state.pitch = 0.25f;
    state.distance = 12.0f;
    state.field_of_view = 55.0f;
    state.orthographic_size = 17.0f;
    state.near_plane = 0.2f;
    state.far_plane = 500.0f;
}
void FillOrtho(EditorCameraState& state) {
    FillPerspective(state);
    state.projection = 1;
    state.orthographic_size = 9.5f;
    state.near_plane = 0.05f;
    state.far_plane = 200.0f;
}
bool Near(float a, float b) { return std::abs(a - b) <= 1e-3f; }
void ExpectedPosition(const EditorCameraState& state, float& x, float& y, float& z) {
    const float pi = 3.14159265358979323846f;
    const float yaw = state.yaw * pi / 180.0f;
    const float pitch = state.pitch * pi / 180.0f;
    x = state.focus_x - std::cos(pitch) * std::cos(yaw) * state.distance;
    y = state.focus_y - std::sin(pitch) * state.distance;
    z = state.focus_z - std::cos(pitch) * std::sin(yaw) * state.distance;
}
} // namespace

TEST(EngineHostViewportCameraRuntimeRelease, SetGetAndLatestWinsUseRuntimePump) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result{};
    ScratchProject project;
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState initial{};
    initial.struct_size = sizeof(initial);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &initial), 0);
    EXPECT_EQ(initial.struct_size, sizeof(EditorCameraState));

    EditorCameraState perspective{};
    FillPerspective(perspective);
    ASSERT_EQ(EngineHost_SetEditorCameraState(host, &perspective), 0);
    EditorCameraState beforePump{};
    beforePump.struct_size = sizeof(beforePump);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &beforePump), 0);
    EXPECT_EQ(beforePump.state_revision, initial.state_revision)
        << "GET must not publish the pending state";

    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EditorCameraState applied{};
    applied.struct_size = sizeof(applied);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &applied), 0);
    EXPECT_EQ(applied.projection, 0);
    float expectedX = 0.0f, expectedY = 0.0f, expectedZ = 0.0f;
    ExpectedPosition(applied, expectedX, expectedY, expectedZ);
    EXPECT_TRUE(Near(applied.position_x, expectedX));
    EXPECT_TRUE(Near(applied.position_y, expectedY));
    EXPECT_TRUE(Near(applied.position_z, expectedZ));
    EXPECT_TRUE(Near(applied.focus_z, 3.0f));
    EXPECT_TRUE(Near(applied.yaw, 0.5f));
    EXPECT_TRUE(Near(applied.pitch, 0.25f));
    EXPECT_TRUE(Near(applied.distance, 12.0f));
    EXPECT_TRUE(Near(applied.field_of_view, 55.0f));
    EXPECT_TRUE(Near(applied.near_plane, 0.2f));
    EXPECT_TRUE(Near(applied.far_plane, 500.0f));
    EXPECT_GT(applied.state_revision, initial.state_revision);

    EditorCameraState ortho{};
    FillOrtho(ortho);
    ASSERT_EQ(EngineHost_SetEditorCameraState(host, &ortho), 0);
    EditorCameraState latest{};
    FillOrtho(latest);
    latest.orthographic_size = 13.25f;
    latest.yaw = 0.75f;
    ASSERT_EQ(EngineHost_SetEditorCameraState(host, &latest), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState final{};
    final.struct_size = sizeof(final);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &final), 0);
    EXPECT_EQ(final.projection, 1);
    EXPECT_TRUE(Near(final.orthographic_size, 13.25f));
    EXPECT_TRUE(Near(final.yaw, 0.75f));
    EXPECT_TRUE(Near(final.near_plane, 0.05f));
    EXPECT_TRUE(Near(final.far_plane, 200.0f));
    EXPECT_GT(final.state_revision, applied.state_revision);

    EditorCameraState repeat{};
    repeat.struct_size = sizeof(repeat);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &repeat), 0);
    EXPECT_EQ(repeat.state_revision, final.state_revision)
        << "GET must not mutate the hosted camera state";

    EngineHost_Destroy(host);
}
TEST(EngineHostViewportCameraRuntimeRelease, NativeNavigationUpdatesPublishedRevision) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState before{};
    before.struct_size = sizeof(before);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &before), 0);
    const uint32_t beforeRevision = before.state_revision;
    const float beforeYaw = before.yaw;

    float input[19] = {};
    input[0] = 12.0f;   // mouseDeltaX
    input[3] = 1.0f;    // rightDown
    input[18] = 0.016f; // deltaTime
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 0, 0,
                                  nullptr, nullptr, nullptr, input, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState after{};
    after.struct_size = sizeof(after);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &after), 0);
    EXPECT_GT(after.state_revision, beforeRevision)
        << "native navigation must publish a newer camera revision";
    EXPECT_GT(after.yaw, beforeYaw);

    EngineHost_Destroy(host);
}
TEST(EngineHostViewportCameraRuntimeRelease, CursorPivotSuffixParsesAndRejectsBadPayloads) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    float input[39] = {};
    input[18] = 0.016f;
    input[22] = 1.0f; // selection count
    input[23] = 1.0f; // legacy float id (ignored when strArg is present)

    // bit3 extension marker + bit6 cursor pivot, tool 0
    const int32_t gizmoFlags = 0x8 | 0x40;
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 2,
                                  gizmoFlags, "1;c=1.5,-2,3.25", nullptr, nullptr,
                                  input, &result), 0);
    EXPECT_EQ(ENGINE_HOST_STATUS_SUCCESS, result.status);

    ASSERT_NE(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 2,
                                  gizmoFlags, "1;c=1.5,-2", nullptr, nullptr,
                                  input, &result), 0)
        << "a cursor suffix missing one component must be rejected";
    EXPECT_EQ(ENGINE_HOST_STATUS_INVALID_STATE, result.status);

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportCameraRuntimeRelease, GimbalBasisSuffixParsesAndRejectsBadPayloads) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    float input[39] = {};
    input[18] = 0.016f;
    input[22] = 1.0f;
    input[23] = 1.0f;

    ASSERT_EQ(EngineHost_Dispatch(
                  host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 2, 0,
                  "1;g=0,0,-1,0,1,0,1,0,0", nullptr, nullptr, input, &result),
              0);
    EXPECT_EQ(ENGINE_HOST_STATUS_SUCCESS, result.status);

    ASSERT_EQ(EngineHost_Dispatch(
                  host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 2, 0,
                  "1;c=1,2,3;g=0,0,-1,0,1,0,1,0,0", nullptr, nullptr, input,
                  &result),
              0)
        << "cursor and basis suffixes must coexist";

    ASSERT_NE(EngineHost_Dispatch(
                  host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 2, 0,
                  "1;g=0,0,-1", nullptr, nullptr, input, &result),
              0)
        << "a basis suffix missing six components must be rejected";
    EXPECT_EQ(ENGINE_HOST_STATUS_INVALID_STATE, result.status);

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportCameraRuntimeRelease, RollRoundTripsThroughTheCameraState) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState state{};
    state.struct_size = sizeof(state);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &state), 0);
    state.roll = 45.0f;
    ASSERT_EQ(EngineHost_SetEditorCameraState(host, &state), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState after{};
    after.struct_size = sizeof(after);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &after), 0);
    EXPECT_NEAR(45.0f, after.roll, 1e-4f);

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportCameraRuntimeRelease, ViewportPickDetailIsInvalidOnAnEmptyScene) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    ViewportPickDetailV1 detail{};
    detail.struct_size = sizeof(detail);
    ASSERT_EQ(EngineHost_GetViewportPickDetail(host, 10.0f, 10.0f, &detail), 0);
    EXPECT_EQ(sizeof(ViewportPickDetailV1), detail.struct_size);
    EXPECT_EQ(1u, detail.version);
    EXPECT_EQ(0u, detail.valid);
    EXPECT_EQ(0ull, detail.entity_id);

    ViewportSnapDetailV1 snap{};
    snap.struct_size = sizeof(snap);
    ASSERT_EQ(EngineHost_GetViewportSnapDetail(host, 10.0f, 10.0f, &snap), 0);
    EXPECT_EQ(sizeof(ViewportSnapDetailV1), snap.struct_size);
    EXPECT_EQ(1u, snap.version);
    EXPECT_EQ(0u, snap.valid);
    EXPECT_EQ(0ull, snap.entity_id);

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportCameraRuntimeRelease, CameraMovementUsesActualFrameDelta) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState before{};
    before.struct_size = sizeof(before);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &before), 0);

    float input[19] = {};
    input[3] = 1.0f;   // rightDown
    input[8] = 1.0f;   // keyW
    input[18] = 0.016f;
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 0, 0,
                                  nullptr, nullptr, nullptr, input, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EditorCameraState first{};
    first.struct_size = sizeof(first);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &first), 0);

    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 0, 0,
                                  nullptr, nullptr, nullptr, input, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.032f, &result), 0);
    EditorCameraState second{};
    second.struct_size = sizeof(second);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &second), 0);

    const auto distance = [](const EditorCameraState& a, const EditorCameraState& b) {
        const float dx = b.focus_x - a.focus_x;
        const float dy = b.focus_y - a.focus_y;
        const float dz = b.focus_z - a.focus_z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };
    const float firstMove = distance(before, first);
    const float secondMove = distance(first, second);
    ASSERT_GT(firstMove, 1e-5f);
    EXPECT_NEAR(secondMove / firstMove, 2.0f, 0.08f)
        << "camera movement must scale with the actual frame delta";

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportCameraRuntimeRelease, AltLeftOrbitsWhileMiddlePans) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState initial{};
    initial.struct_size = sizeof(initial);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &initial), 0);

    float orbit[19] = {};
    orbit[0] = 10.0f;  // mouseDeltaX
    orbit[5] = 1.0f;   // leftDown
    orbit[6] = 1.0f;   // altHeld
    orbit[18] = 0.016f;
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 0, 0,
                                  nullptr, nullptr, nullptr, orbit, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EditorCameraState orbited{};
    orbited.struct_size = sizeof(orbited);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &orbited), 0);
    EXPECT_GT(orbited.yaw, initial.yaw);
    EXPECT_NEAR(orbited.focus_x, initial.focus_x, 1e-5f);
    EXPECT_NEAR(orbited.focus_y, initial.focus_y, 1e-5f);
    EXPECT_NEAR(orbited.focus_z, initial.focus_z, 1e-5f);

    float pan[19] = {};
    pan[0] = 10.0f;  // mouseDeltaX
    pan[4] = 1.0f;   // middleDown
    pan[18] = 0.016f;
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 0, 0,
                                  nullptr, nullptr, nullptr, pan, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EditorCameraState panned{};
    panned.struct_size = sizeof(panned);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &panned), 0);
    EXPECT_NEAR(panned.yaw, orbited.yaw, 1e-5f);
    EXPECT_GT(std::abs(panned.focus_x - orbited.focus_x) +
              std::abs(panned.focus_y - orbited.focus_y) +
              std::abs(panned.focus_z - orbited.focus_z), 1e-5f);

    EngineHost_Destroy(host);
}

TEST(EngineHostViewportCameraRuntimeRelease, RightMouseWasdMovesFocusAndReleaseStopsMotion) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    ScratchProject project;
    RuntimeResult result{};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    ASSERT_EQ(EngineHost_OpenProjectRooted(host, project.root.string().c_str(),
                                           "assets/gp01/manifest.json",
                                           "assets/gp01/Main.scene", &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState before{};
    before.struct_size = sizeof(before);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &before), 0);

    float input[19] = {};
    input[3] = 1.0f;    // rightDown (free look)
    input[8] = 1.0f;    // keyW
    input[18] = 0.05f;
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 0, 0,
                                  nullptr, nullptr, nullptr, input, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);

    EditorCameraState moved{};
    moved.struct_size = sizeof(moved);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &moved), 0);
    EXPECT_GT(moved.state_revision, before.state_revision);
    EXPECT_TRUE(std::abs(moved.focus_x - before.focus_x) > 1e-3f ||
                std::abs(moved.focus_y - before.focus_y) > 1e-3f ||
                std::abs(moved.focus_z - before.focus_z) > 1e-3f)
        << "WASD free-look must move the focus point";

    float released[19] = {};
    released[18] = 0.05f;
    ASSERT_EQ(EngineHost_Dispatch(host, ENGINE_HOST_OP_SET_CAMERA_INPUT, 0, 0,
                                  nullptr, nullptr, nullptr, released, &result), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.05f, &result), 0);
    EditorCameraState afterRelease{};
    afterRelease.struct_size = sizeof(afterRelease);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &afterRelease), 0);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.05f, &result), 0);
    EditorCameraState idle{};
    idle.struct_size = sizeof(idle);
    ASSERT_EQ(EngineHost_GetEditorCameraState(host, &idle), 0);
    EXPECT_FLOAT_EQ(idle.focus_x, afterRelease.focus_x);
    EXPECT_FLOAT_EQ(idle.focus_y, afterRelease.focus_y);
    EXPECT_FLOAT_EQ(idle.focus_z, afterRelease.focus_z);

    EngineHost_Destroy(host);
}