// P1: ViewportSerializer 测试
//
// 对应 engine/include/Engine/Editor/ViewportSerializer.h（103 行头）
// 与 engine/src/Editor/ViewportSerializer.cpp（365 行实现），此前零直接测试。
//
// 依赖准入结论（审计确认）：传递闭包只有
//     ViewportSerializer.h -> ViewportConfig.h -> Types.h + ViewMode.h
//     ViewportSerializer.cpp -> Log.h + <fstream> + nlohmann/json
// 无窗口系统 / OpenGL / GLFW / Avalonia / 设备上下文 / 资源管理器依赖，
// 全部入口都是 static 且按参数收发数据 —— 因此可在 headless 下**原样**测试，
// 不需要为可测性做任何重构。
//
// 覆盖面：
//   - ViewportConfig <-> JSON 的结构、默认值与往返
//   - 多视口布局 SerializeLayout / DeserializeLayout
//   - 预设库（显式路径）：保存 / 加载 / 内置预设
//   - EditorSettings 的纯序列化（SerializeSettings / DeserializeSettings）
//   - 显式路径文件 I/O 的失败契约
//
// 刻意排除 SaveEditorSettings / LoadEditorSettings：
//   它们写死相对路径 "engine/editor_settings.json"，把当前工作目录变成
//   隐式进程状态（同 test_pick_transport 的 manifest 问题）。
//   不为了制造确定性而在本单元测试里操纵 CWD；该依赖记为 observation。
//
// 关于 json.value() 的类型行为：
//   下方"标量类型校验契约"一节的用例全部使用 EXPECT_FALSE —— 即修复后的
//   正式契约。修复前三个 loader 只捕获 parse_error，Deserialize 的
//   json.value(key, default) 在"键存在但类型不符"时会抛 type_error 并穿出
//   loader；缺失 "Camera" 更会走 const operator[] 进入未定义行为。
//   下面只对**已定义**的行为写断言：Deserialize 自身在缺失 Camera 时退回
//   CameraConfig 结构体默认值（无 UB），失败信号由 LoadFromFile 承担。
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Engine/Editor/ViewportSerializer.h"

using namespace Engine;

namespace {

class TempViewportFile {
public:
    explicit TempViewportFile(const char* tag) {
        const auto dir = std::filesystem::temp_directory_path() / "engine_viewport_tests";
        std::filesystem::create_directories(dir);
        m_Path = (dir / (std::string(tag) + ".json")).string();
        std::error_code ec;
        std::filesystem::remove(m_Path, ec);
    }
    ~TempViewportFile() {
        std::error_code ec;
        std::filesystem::remove(m_Path, ec);
    }
    const std::string& path() const { return m_Path; }
    bool exists() const { return std::filesystem::exists(m_Path); }
    void writeText(const std::string& t) const {
        std::ofstream out(m_Path, std::ios::binary | std::ios::trunc);
        out << t;
    }

private:
    std::string m_Path;
};

// 始终带上 "Camera"：Deserialize 对缺失该键是未定义行为，本文件不进入该路径
nlohmann::json JsonWithCamera(const nlohmann::json& rest = nlohmann::json::object()) {
    nlohmann::json j = rest;
    if (!j.contains("Camera")) j["Camera"] = nlohmann::json::object();
    return j;
}

ViewportConfig MakeConfig(const std::string& name) {
    ViewportConfig c;
    c.Name = name;
    return c;
}

} // namespace

// ── Serialize 结构 ─────────────────────────────────────────────────────
TEST(ViewportSerializerTest, Serialize_EmitsFourteenTopLevelKeys)
{
    const auto j = ViewportSerializer::Serialize(ViewportConfig{});
    EXPECT_EQ(j.size(), 14u); // 16 minus the 2 dead stored-only flags removed in 9.323
    EXPECT_TRUE(j.contains("Name"));
    EXPECT_TRUE(j.contains("Camera"));
    EXPECT_TRUE(j.contains("ShowGrid"));
    EXPECT_TRUE(j.contains("CurrentMode"));
    EXPECT_FALSE(j.contains("VisibilityMask"))
        << "the removed layer mask must not be serialized";
    EXPECT_TRUE(j.contains("GridSubdivision"));
}

TEST(ViewportSerializerTest, Serialize_CameraSectionEmitsTenKeys)
{
    const auto cam = ViewportSerializer::Serialize(ViewportConfig{})["Camera"];
    EXPECT_EQ(cam.size(), 10u);
    EXPECT_TRUE(cam.contains("FOV"));
    EXPECT_TRUE(cam.contains("NearClip"));
    EXPECT_TRUE(cam.contains("FarClip"));
    EXPECT_TRUE(cam.contains("Type"));
    EXPECT_TRUE(cam.contains("Distance"));
}

TEST(ViewportSerializerTest, Serialize_StoresProjectionTypeAsInteger)
{
    ViewportConfig c;
    c.Camera.Type = ProjectionType::Orthographic;
    const auto j = ViewportSerializer::Serialize(c);
    EXPECT_TRUE(j["Camera"]["Type"].is_number_integer());
    EXPECT_EQ(j["Camera"]["Type"].get<int>(), static_cast<int>(ProjectionType::Orthographic));
}

TEST(ViewportSerializerTest, Serialize_DefaultCameraMatchesStructDefaults)
{
    const auto cam = ViewportSerializer::Serialize(ViewportConfig{})["Camera"];
    EXPECT_FLOAT_EQ(cam["FOV"].get<float>(), 60.0f);
    EXPECT_FLOAT_EQ(cam["NearClip"].get<float>(), 0.1f);
    EXPECT_FLOAT_EQ(cam["FarClip"].get<float>(), 1000.0f);
    EXPECT_FLOAT_EQ(cam["PositionY"].get<float>(), 5.0f);
    EXPECT_FLOAT_EQ(cam["PositionZ"].get<float>(), 10.0f);
    EXPECT_FLOAT_EQ(cam["Pitch"].get<float>(), -30.0f);
    EXPECT_FLOAT_EQ(cam["Yaw"].get<float>(), -45.0f);
    EXPECT_FLOAT_EQ(cam["Distance"].get<float>(), 10.0f);
}

// ── Deserialize 默认值 ─────────────────────────────────────────────────
TEST(ViewportSerializerTest, Deserialize_EmptyCameraObject_UsesDocumentedDefaults)
{
    const auto c = ViewportSerializer::Deserialize(JsonWithCamera());
    EXPECT_EQ(c.Name, "Viewport");
    EXPECT_TRUE(c.ShowGrid);
    EXPECT_TRUE(c.ShowGizmos);
    EXPECT_TRUE(c.ShowGridAxis);
    EXPECT_EQ(c.CurrentMode, ViewMode::Normal);
    EXPECT_FALSE(c.GizmoLocal);
    EXPECT_EQ(c.GizmoMode, 0);
    EXPECT_FALSE(c.SnapEnabled);
    EXPECT_FLOAT_EQ(c.SnapValue, 0.5f);
    EXPECT_FLOAT_EQ(c.CameraFlySpeed, 5.0f);
    EXPECT_FLOAT_EQ(c.GridSize, 20.0f);
    EXPECT_FLOAT_EQ(c.GridCellSize, 1.0f);
    EXPECT_EQ(c.GridSubdivision, 1);
}

TEST(ViewportSerializerTest, Deserialize_EmptyCamera_UsesCameraStructDefaults)
{
    const auto c = ViewportSerializer::Deserialize(JsonWithCamera());
    EXPECT_FLOAT_EQ(c.Camera.FOV, 60.0f);
    EXPECT_FLOAT_EQ(c.Camera.NearClip, 0.1f);
    EXPECT_FLOAT_EQ(c.Camera.FarClip, 1000.0f);
    EXPECT_EQ(c.Camera.Type, ProjectionType::Perspective);
    EXPECT_FLOAT_EQ(c.Camera.PositionX, 0.0f);
    EXPECT_FLOAT_EQ(c.Camera.PositionY, 5.0f);
    EXPECT_FLOAT_EQ(c.Camera.PositionZ, 10.0f);
    EXPECT_FLOAT_EQ(c.Camera.Pitch, -30.0f);
    EXPECT_FLOAT_EQ(c.Camera.Yaw, -45.0f);
    EXPECT_FLOAT_EQ(c.Camera.Distance, 10.0f);
}

TEST(ViewportSerializerTest, Deserialize_PartialObject_KeepsDefaultsForAbsentKeys)
{
    nlohmann::json j;
    j["Name"] = "partial";
    j["ShowGrid"] = false;
    j["Camera"] = nlohmann::json::object();
    j["Camera"]["FOV"] = 90.0f;

    const auto c = ViewportSerializer::Deserialize(j);
    EXPECT_EQ(c.Name, "partial");
    EXPECT_FALSE(c.ShowGrid);
    EXPECT_FLOAT_EQ(c.Camera.FOV, 90.0f);
    // 未提供的键仍为默认
    EXPECT_TRUE(c.ShowGizmos);
    EXPECT_FLOAT_EQ(c.GridSize, 20.0f);
}

// ── 往返 ───────────────────────────────────────────────────────────────
TEST(ViewportSerializerTest, RoundTrip_AllFieldsPreserved)
{
    ViewportConfig src;
    src.Name = "full";
    src.ShowGrid = false;
    src.ShowGizmos = false;
    src.ShowGridAxis = false;
    src.CurrentMode = ViewMode::Wireframe;
    src.GizmoLocal = true;
    src.GizmoMode = 2;
    src.SnapEnabled = true;
    src.SnapValue = 0.25f;
    src.CameraFlySpeed = 12.5f;
    src.GridSize = 64.0f;
    src.GridCellSize = 2.0f;
    src.GridSubdivision = 4;
    src.Camera.FOV = 75.0f;
    src.Camera.NearClip = 0.05f;
    src.Camera.FarClip = 5000.0f;
    src.Camera.Type = ProjectionType::Orthographic;
    src.Camera.PositionX = 1.0f;
    src.Camera.PositionY = 2.0f;
    src.Camera.PositionZ = 3.0f;
    src.Camera.Pitch = -15.0f;
    src.Camera.Yaw = 45.0f;
    src.Camera.Distance = 33.0f;

    const auto c = ViewportSerializer::Deserialize(ViewportSerializer::Serialize(src));
    EXPECT_EQ(c.Name, "full");
    EXPECT_FALSE(c.ShowGrid);
    EXPECT_FALSE(c.ShowGizmos);
    EXPECT_FALSE(c.ShowGridAxis);
    EXPECT_EQ(c.CurrentMode, ViewMode::Wireframe);
    EXPECT_TRUE(c.GizmoLocal);
    EXPECT_EQ(c.GizmoMode, 2);
    EXPECT_TRUE(c.SnapEnabled);
    EXPECT_FLOAT_EQ(c.SnapValue, 0.25f);
    EXPECT_FLOAT_EQ(c.CameraFlySpeed, 12.5f);
    EXPECT_FLOAT_EQ(c.GridSize, 64.0f);
    EXPECT_FLOAT_EQ(c.GridCellSize, 2.0f);
    EXPECT_EQ(c.GridSubdivision, 4);
    EXPECT_FLOAT_EQ(c.Camera.FOV, 75.0f);
    EXPECT_FLOAT_EQ(c.Camera.NearClip, 0.05f);
    EXPECT_FLOAT_EQ(c.Camera.FarClip, 5000.0f);
    EXPECT_EQ(c.Camera.Type, ProjectionType::Orthographic);
    EXPECT_FLOAT_EQ(c.Camera.PositionX, 1.0f);
    EXPECT_FLOAT_EQ(c.Camera.PositionY, 2.0f);
    EXPECT_FLOAT_EQ(c.Camera.PositionZ, 3.0f);
    EXPECT_FLOAT_EQ(c.Camera.Pitch, -15.0f);
    EXPECT_FLOAT_EQ(c.Camera.Yaw, 45.0f);
    EXPECT_FLOAT_EQ(c.Camera.Distance, 33.0f);
}

TEST(ViewportSerializerTest, Deserialize_LegacyVisibilityMaskIsIgnored)
{
    // The layer mask was stored-not-applied and removed (9.309); files
    // written by older builds still contain it and must stay readable.
    ViewportConfig src;
    auto json = ViewportSerializer::Serialize(src); // already a json object
    json["VisibilityMask"] = 0x00000001u;
    // Removed in 9.323: stored-only flags stay readable but ignored.
    json["ShowPostProcessing"] = false;
    json["ShowSelectionOutline"] = false;
    const auto c = ViewportSerializer::Deserialize(json);
    EXPECT_EQ(c.Name, src.Name);
    EXPECT_EQ(c.CurrentMode, src.CurrentMode);
    auto saved = ViewportSerializer::Serialize(c);
    EXPECT_FALSE(saved.contains("ShowPostProcessing"));
    EXPECT_FALSE(saved.contains("ShowSelectionOutline"));
}

TEST(ViewportSerializerTest, RoundTrip_HighViewModeValue)
{
    ViewportConfig src;
    src.CurrentMode = ViewMode::CollisionDebug;  // 静态值 32
    const auto c = ViewportSerializer::Deserialize(ViewportSerializer::Serialize(src));
    EXPECT_EQ(c.CurrentMode, ViewMode::CollisionDebug);
}

TEST(ViewportSerializerTest, MeasurementsRoundTripAndDefaultKeyOmitted)
{
    ViewportConfig empty;
    EXPECT_FALSE(ViewportSerializer::Serialize(empty).contains("Measurements"))
        << "empty annotations keep the legacy 14-key config shape";

    MeasurementSegment distance;
    distance.start = Vec3(0.0f, 0.0f, 0.0f);
    distance.end = Vec3(3.0f, 4.0f, 0.0f);
    MeasurementSegment angle;
    angle.angle = true;
    angle.start = Vec3(1.0f, 0.0f, 0.0f);
    angle.vertex = Vec3(0.0f, 0.0f, 0.0f);
    angle.end = Vec3(0.0f, 2.0f, 0.0f);

    ViewportConfig src;
    src.Measurements = {distance, angle};
    const auto json = ViewportSerializer::Serialize(src);
    ASSERT_TRUE(json.contains("Measurements"));
    ASSERT_EQ(json["Measurements"].size(), 2u);
    EXPECT_FALSE(json["Measurements"][0]["angle"].get<bool>());
    EXPECT_TRUE(json["Measurements"][1]["angle"].get<bool>());

    const ViewportConfig restored = ViewportSerializer::Deserialize(json);
    ASSERT_EQ(restored.Measurements.size(), 2u);
    EXPECT_FALSE(restored.Measurements[0].angle);
    EXPECT_NEAR(restored.Measurements[0].Length(), 5.0f, 1e-5f);
    EXPECT_TRUE(restored.Measurements[1].angle);
    EXPECT_NEAR(restored.Measurements[1].start.x, 1.0f, 1e-6f);
    EXPECT_NEAR(restored.Measurements[1].end.y, 2.0f, 1e-6f);
}

TEST(ViewportSerializerTest, LoadFromFile_InvalidMeasurements_Rejected)
{
    TempViewportFile wrongArray("vp_measure_type");
    wrongArray.writeText(R"({"Camera":{},"Measurements":42})");
    ViewportConfig c;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, wrongArray.path()));

    TempViewportFile badEntry("vp_measure_entry");
    badEntry.writeText(
        R"({"Camera":{},"Measurements":[{"angle":false,"start":[0,0],"vertex":[0,0,0],"end":[1,0,0]}]})");
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, badEntry.path()));

    TempViewportFile badAngle("vp_measure_angle");
    badAngle.writeText(
        R"({"Camera":{},"Measurements":[{"angle":"no","start":[0,0,0],"vertex":[0,0,0],"end":[1,0,0]}]})");
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, badAngle.path()));
}

TEST(ViewportSerializerTest, CameraRollOptionalRoundTripAndTypeValidated)
{
    ViewportConfig defaultConfig;
    EXPECT_FALSE(ViewportSerializer::Serialize(defaultConfig)["Camera"].contains("Roll"))
        << "default camera keeps its original 10 serialized fields";

    ViewportConfig banked;
    banked.Camera.Roll = 12.5f;
    const auto json = ViewportSerializer::Serialize(banked);
    ASSERT_TRUE(json["Camera"].contains("Roll"));
    EXPECT_FLOAT_EQ(json["Camera"]["Roll"].get<float>(), 12.5f);
    const auto restored = ViewportSerializer::Deserialize(json);
    EXPECT_FLOAT_EQ(restored.Camera.Roll, 12.5f);

    std::string error;
    TempViewportFile badRoll("vp_bad_roll");
    badRoll.writeText(R"({"Camera":{"Roll":"tilt"}})");
    ViewportConfig untouched;
    untouched.Camera.Roll = 7.0f;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(untouched, badRoll.path()));
    EXPECT_FLOAT_EQ(untouched.Camera.Roll, 7.0f);
}

TEST(ViewportSerializerTest, CameraOrthoSizeOptionalRoundTripAndTypeValidated)
{
    ViewportConfig defaultConfig;
    const auto defaultCam =
        ViewportSerializer::Serialize(defaultConfig)["Camera"];
    EXPECT_EQ(defaultCam.size(), 10u)
        << "default camera still omits optional Roll and OrthoSize";
    EXPECT_FALSE(defaultCam.contains("OrthoSize"));
    EXPECT_FALSE(defaultCam.contains("Roll"));

    ViewportConfig ortho;
    ortho.Camera.Type = ProjectionType::Orthographic;
    ortho.Camera.OrthoSize = 12.5f;
    const auto json = ViewportSerializer::Serialize(ortho);
    ASSERT_TRUE(json["Camera"].contains("OrthoSize"));
    EXPECT_FLOAT_EQ(json["Camera"]["OrthoSize"].get<float>(), 12.5f);
    const auto restored = ViewportSerializer::Deserialize(json);
    EXPECT_EQ(restored.Camera.Type, ProjectionType::Orthographic);
    EXPECT_FLOAT_EQ(restored.Camera.OrthoSize, 12.5f);

    TempViewportFile badSize("vp_bad_ortho_size");
    badSize.writeText(R"({"Camera":{"OrthoSize":"wide"}})");
    ViewportConfig untouched;
    untouched.Camera.OrthoSize = 7.0f;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(untouched, badSize.path()));
    EXPECT_FLOAT_EQ(untouched.Camera.OrthoSize, 7.0f);
}

TEST(ViewportSerializerTest, ActiveToolOptionalRoundTripAndTypeValidated)
{
    ViewportConfig defaultConfig;
    const auto defaultJson = ViewportSerializer::Serialize(defaultConfig);
    EXPECT_EQ(defaultJson.size(), 14u);
    EXPECT_FALSE(defaultJson.contains("ActiveTool"));

    ViewportConfig hand;
    hand.GizmoMode = 0; // legacy mirror of non-rotate/scale tools
    hand.ActiveTool = "Hand";
    const auto json = ViewportSerializer::Serialize(hand);
    ASSERT_TRUE(json.contains("ActiveTool"));
    EXPECT_EQ(json["ActiveTool"].get<std::string>(), "Hand");
    const auto restored = ViewportSerializer::Deserialize(json);
    EXPECT_EQ(restored.ActiveTool, "Hand");
    EXPECT_EQ(restored.GizmoMode, 0);

    TempViewportFile badTool("vp_bad_active_tool");
    badTool.writeText(R"({"Camera":{},"ActiveTool":42})");
    ViewportConfig untouched;
    untouched.ActiveTool = "Select";
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(untouched, badTool.path()));
    EXPECT_EQ(untouched.ActiveTool, "Select");
}

TEST(ViewportSerializerTest, ObjectModeStateOptionalRoundTripAndValidation)
{
    ViewportConfig defaultConfig;
    const auto defaultJson = ViewportSerializer::Serialize(defaultConfig);
    EXPECT_EQ(defaultJson.size(), 14u);
    for (const char* key : {"PivotMode", "CursorPosition",
                            "RotationSnapDegrees",
                            "ProportionalEditingEnabled",
                            "ProportionalRadius", "ProportionalFalloff"}) {
        EXPECT_FALSE(defaultJson.contains(key)) << key;
    }

    ViewportConfig src;
    src.PivotMode = 4;
    src.CursorPosition = Vec3(1.5f, -2.25f, 3.0f);
    src.RotationSnapDegrees = 15.0f;
    src.ProportionalEditingEnabled = true;
    src.ProportionalRadius = 4.5f;
    src.ProportionalFalloff = 1;
    const auto json = ViewportSerializer::Serialize(src);
    ASSERT_EQ(json["PivotMode"].get<int>(), 4);
    ASSERT_TRUE(json["CursorPosition"].is_array());
    ASSERT_EQ(json["CursorPosition"].size(), 3u);
    EXPECT_NEAR(json["CursorPosition"][0].get<float>(), 1.5f, 1e-6f);
    EXPECT_NEAR(json["CursorPosition"][1].get<float>(), -2.25f, 1e-6f);
    EXPECT_NEAR(json["CursorPosition"][2].get<float>(), 3.0f, 1e-6f);
    EXPECT_FLOAT_EQ(json["RotationSnapDegrees"].get<float>(), 15.0f);
    EXPECT_TRUE(json["ProportionalEditingEnabled"].get<bool>());
    EXPECT_FLOAT_EQ(json["ProportionalRadius"].get<float>(), 4.5f);
    EXPECT_EQ(json["ProportionalFalloff"].get<int>(), 1);

    const auto restored = ViewportSerializer::Deserialize(json);
    EXPECT_EQ(restored.PivotMode, 4);
    EXPECT_NEAR(restored.CursorPosition.x, 1.5f, 1e-6f);
    EXPECT_NEAR(restored.CursorPosition.y, -2.25f, 1e-6f);
    EXPECT_NEAR(restored.CursorPosition.z, 3.0f, 1e-6f);
    EXPECT_FLOAT_EQ(restored.RotationSnapDegrees, 15.0f);
    EXPECT_TRUE(restored.ProportionalEditingEnabled);
    EXPECT_FLOAT_EQ(restored.ProportionalRadius, 4.5f);
    EXPECT_EQ(restored.ProportionalFalloff, 1);

    TempViewportFile badCursor("vp_bad_cursor");
    badCursor.writeText(R"({"Camera":{},"CursorPosition":[1,2]})");
    ViewportConfig untouched;
    untouched.CursorPosition = Vec3(7.0f, 8.0f, 9.0f);
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(untouched, badCursor.path()));
    EXPECT_NEAR(untouched.CursorPosition.x, 7.0f, 1e-6f);

    badCursor.writeText(R"({"Camera":{},"CursorPosition":[1,"x",3]})");
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(untouched, badCursor.path()));
    EXPECT_NEAR(untouched.CursorPosition.x, 7.0f, 1e-6f);

    TempViewportFile badPivot("vp_bad_pivot");
    badPivot.writeText(R"({"Camera":{},"PivotMode":"cursor"})");
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(untouched, badPivot.path()));

    TempViewportFile badProportional("vp_bad_proportional");
    badProportional.writeText(R"({"Camera":{},"ProportionalEditingEnabled":1})");
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(
        untouched, badProportional.path()));
}

TEST(ViewportSerializerTest, SelectionFilterAndMeasureStateOptionalRoundTripAndValidation)
{
    ViewportConfig defaultConfig;
    const auto defaultJson = ViewportSerializer::Serialize(defaultConfig);
    EXPECT_EQ(defaultJson.size(), 14u);
    EXPECT_FALSE(defaultJson.contains("SelectionFilter"));
    EXPECT_FALSE(defaultJson.contains("MeasureEnabled"));
    EXPECT_FALSE(defaultJson.contains("MeasureMode"));

    ViewportConfig src;
    src.SelectionFilter.allowGeometry = false;
    src.SelectionFilter.allowLights = false;
    src.SelectionFilter.allowColliders = true;
    src.MeasureEnabled = true;
    src.MeasureMode = 1;
    const auto json = ViewportSerializer::Serialize(src);
    ASSERT_TRUE(json["SelectionFilter"].is_object());
    EXPECT_FALSE(json["SelectionFilter"]["AllowGeometry"].get<bool>());
    EXPECT_FALSE(json["SelectionFilter"]["AllowLights"].get<bool>());
    EXPECT_TRUE(json["SelectionFilter"]["AllowAudio"].get<bool>());
    EXPECT_TRUE(json["SelectionFilter"]["AllowColliders"].get<bool>());
    EXPECT_TRUE(json["MeasureEnabled"].get<bool>());
    EXPECT_EQ(json["MeasureMode"].get<int>(), 1);

    const auto restored = ViewportSerializer::Deserialize(json);
    EXPECT_FALSE(restored.SelectionFilter.allowGeometry);
    EXPECT_FALSE(restored.SelectionFilter.allowLights);
    EXPECT_TRUE(restored.SelectionFilter.allowAudio);
    EXPECT_TRUE(restored.SelectionFilter.allowTriggers);
    EXPECT_TRUE(restored.SelectionFilter.allowParticles);
    EXPECT_TRUE(restored.SelectionFilter.allowCameras);
    EXPECT_TRUE(restored.SelectionFilter.allowColliders);
    EXPECT_TRUE(restored.MeasureEnabled);
    EXPECT_EQ(restored.MeasureMode, 1);

    ViewportConfig untouched;
    untouched.MeasureMode = 1;
    untouched.MeasureEnabled = true;
    TempViewportFile bad("vp_bad_filter_measure");
    for (const char* text : {
             R"({"Camera":{},"SelectionFilter":[]})",
             R"({"Camera":{},"SelectionFilter":{"AllowGeometry":1}})",
             R"({"Camera":{},"MeasureEnabled":1})",
             R"({"Camera":{},"MeasureMode":"angle"})",
         }) {
        bad.writeText(text);
        EXPECT_FALSE(ViewportSerializer::LoadFromFile(untouched, bad.path()))
            << text;
    }
    EXPECT_TRUE(untouched.SelectionFilter.allowGeometry);
    EXPECT_FALSE(untouched.SelectionFilter.allowColliders);
    EXPECT_TRUE(untouched.MeasureEnabled);
    EXPECT_EQ(untouched.MeasureMode, 1);
}

TEST(ViewportSerializerTest, RoundTrip_DefaultConfig)
{
    ViewportConfig src;
    const auto c = ViewportSerializer::Deserialize(ViewportSerializer::Serialize(src));
    EXPECT_FLOAT_EQ(c.Camera.FOV, 60.0f);
}

// ── 多视口布局 ─────────────────────────────────────────────────────────
TEST(ViewportSerializerTest, SerializeLayout_EmptyVectorProducesEmptyArray)
{
    const auto arr = ViewportSerializer::SerializeLayout({});
    EXPECT_TRUE(arr.is_array());
    EXPECT_EQ(arr.size(), 0u);
}

TEST(ViewportSerializerTest, SerializeLayout_PreservesCountAndOrder)
{
    std::vector<ViewportConfig> v;
    v.push_back(MakeConfig("a"));
    v.push_back(MakeConfig("b"));
    v.push_back(MakeConfig("c"));
    const auto arr = ViewportSerializer::SerializeLayout(v);
    ASSERT_EQ(arr.size(), 3u);
    EXPECT_EQ(arr[0]["Name"].get<std::string>(), "a");
    EXPECT_EQ(arr[1]["Name"].get<std::string>(), "b");
    EXPECT_EQ(arr[2]["Name"].get<std::string>(), "c");
}

TEST(ViewportSerializerTest, DeserializeLayout_NonArray_ReturnsEmpty)
{
    nlohmann::json notArray = nlohmann::json::object();
    notArray["x"] = 1;
    EXPECT_TRUE(ViewportSerializer::DeserializeLayout(notArray).empty());
}

TEST(ViewportSerializerTest, DeserializeLayout_RoundTripsAllViewportsIndependently)
{
    std::vector<ViewportConfig> v;
    ViewportConfig a = MakeConfig("alpha");
    a.GridSize = 11.0f;
    ViewportConfig b = MakeConfig("beta");
    b.GridSize = 22.0f;
    v.push_back(a);
    v.push_back(b);

    const auto out = ViewportSerializer::DeserializeLayout(ViewportSerializer::SerializeLayout(v));
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].Name, "alpha");
    EXPECT_FLOAT_EQ(out[0].GridSize, 11.0f);
    EXPECT_EQ(out[1].Name, "beta");
    EXPECT_FLOAT_EQ(out[1].GridSize, 22.0f);
}

TEST(ViewportSerializerTest, DeserializeLayout_EmptyArrayYieldsEmptyVector)
{
    EXPECT_TRUE(ViewportSerializer::DeserializeLayout(nlohmann::json::array()).empty());
}

// ── 预设库（显式路径）─────────────────────────────────────────────────
TEST(ViewportSerializerTest, SavePresetsToFile_WritesParseableJson)
{
    TempViewportFile f("presets_ok");
    ViewportSerializer::PresetMap p;
    p["one"] = MakeConfig("one");
    ASSERT_TRUE(ViewportSerializer::SavePresetsToFile(p, f.path()));
    std::ifstream in(f.path());
    nlohmann::json parsed;
    in >> parsed;
    ASSERT_TRUE(parsed.contains("one"));
    EXPECT_EQ(parsed["one"]["Name"].get<std::string>(), "one");
}

TEST(ViewportSerializerTest, SavePresetsToFile_UnwritablePath_ReturnsFalse)
{
    ViewportSerializer::PresetMap p;
    const std::string bad = (std::filesystem::temp_directory_path() /
                             "engine_viewport_tests" / "no_such_dir_xyz" / "p.json").string();
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::temp_directory_path() /
                                    "engine_viewport_tests" / "no_such_dir_xyz", ec);
    EXPECT_FALSE(ViewportSerializer::SavePresetsToFile(p, bad));
}

TEST(ViewportSerializerTest, LoadPresetsFromFile_MissingFile_ReturnsEmptyMap)
{
    TempViewportFile f("presets_missing");
    ASSERT_FALSE(f.exists());
    EXPECT_TRUE(ViewportSerializer::LoadPresetsFromFile(f.path()).empty());
}

TEST(ViewportSerializerTest, LoadPresetsFromFile_MalformedJson_ReturnsEmptyMap)
{
    TempViewportFile f("presets_bad");
    f.writeText("{ not json ]]");
    EXPECT_TRUE(ViewportSerializer::LoadPresetsFromFile(f.path()).empty());
}

TEST(ViewportSerializerTest, LoadPresetsFromFile_RoundTripsAllEntries)
{
    TempViewportFile f("presets_rt");
    ViewportSerializer::PresetMap src;
    ViewportConfig a = MakeConfig("level");
    a.GridSize = 33.0f;
    a.CurrentMode = ViewMode::Unlit;
    src["level"] = a;
    ViewportConfig b = MakeConfig("physics");
    src["physics"] = b;
    ASSERT_TRUE(ViewportSerializer::SavePresetsToFile(src, f.path()));

    const auto out = ViewportSerializer::LoadPresetsFromFile(f.path());
    ASSERT_EQ(out.size(), 2u);
    ASSERT_TRUE(out.contains("level"));
    EXPECT_EQ(out.at("level").Name, "level");
    EXPECT_FLOAT_EQ(out.at("level").GridSize, 33.0f);
    EXPECT_EQ(out.at("level").CurrentMode, ViewMode::Unlit);
}

TEST(ViewportSerializerTest, GetDefaultPresets_ReturnsSixNamedPresets)
{
    const auto p = ViewportSerializer::GetDefaultPresets();
    EXPECT_EQ(p.size(), 6u);
    EXPECT_TRUE(p.contains("Level Design"));
    EXPECT_TRUE(p.contains("Physics Debug"));
    EXPECT_TRUE(p.contains("Lighting Only"));
    EXPECT_TRUE(p.contains("Top-Down View"));
    EXPECT_TRUE(p.contains("Full Debug"));
    EXPECT_TRUE(p.contains("Minimap"));
}

TEST(ViewportSerializerTest, GetDefaultPresets_ReturnsIndependentInstancesPerCall)
{
    auto a = ViewportSerializer::GetDefaultPresets();
    auto b = ViewportSerializer::GetDefaultPresets();
    a["Level Design"].GridSize = 999.0f;
    EXPECT_FLOAT_EQ(b.at("Level Design").GridSize, 20.0f);
}

TEST(ViewportSerializerTest, GetDefaultPresets_LevelDesign_ExpectedCameraAndToggles)
{
    const auto p = ViewportSerializer::GetDefaultPresets();
    const auto& c = p.at("Level Design");
    EXPECT_EQ(c.Name, "Level Design");
    EXPECT_TRUE(c.ShowGrid);
    EXPECT_TRUE(c.ShowGizmos);
    EXPECT_FLOAT_EQ(c.Camera.PositionY, 10.0f);
    EXPECT_FLOAT_EQ(c.Camera.PositionZ, 15.0f);
    EXPECT_FLOAT_EQ(c.Camera.Pitch, -30.0f);
    EXPECT_FLOAT_EQ(c.Camera.Yaw, -45.0f);
}

TEST(ViewportSerializerTest, GetDefaultPresets_PhysicsDebug_Toggles)
{
    const auto p = ViewportSerializer::GetDefaultPresets();
    const auto& c = p.at("Physics Debug");
    EXPECT_EQ(c.CurrentMode, ViewMode::Wireframe);
    EXPECT_TRUE(c.ShowGrid);
    EXPECT_FALSE(c.ShowGizmos);
}

TEST(ViewportSerializerTest, GetDefaultPresets_TopDown_HasVerticalCamera)
{
    const auto p = ViewportSerializer::GetDefaultPresets();
    const auto& c = p.at("Top-Down View");
    EXPECT_FLOAT_EQ(c.Camera.PositionY, 50.0f);
    EXPECT_FLOAT_EQ(c.Camera.PositionZ, 0.0f);
    EXPECT_FLOAT_EQ(c.Camera.Pitch, -89.0f);
    EXPECT_FLOAT_EQ(c.Camera.Yaw, 0.0f);
    EXPECT_FLOAT_EQ(c.Camera.Distance, 50.0f);
}

TEST(ViewportSerializerTest, GetDefaultPresets_Minimap_SingleLayerAndFarClip)
{
    const auto p = ViewportSerializer::GetDefaultPresets();
    const auto& c = p.at("Minimap");
    EXPECT_FLOAT_EQ(c.Camera.FarClip, 5000.0f);
    EXPECT_FLOAT_EQ(c.Camera.Pitch, -90.0f);
    EXPECT_FALSE(c.ShowGrid);
}

TEST(ViewportSerializerTest, GetDefaultPresets_LightingOnly_HasNoGrid)
{
    const auto p = ViewportSerializer::GetDefaultPresets();
    const auto& c = p.at("Lighting Only");
    EXPECT_FALSE(c.ShowGrid);
    EXPECT_EQ(c.CurrentMode, ViewMode::LightingOnly);
    EXPECT_FLOAT_EQ(c.Camera.Pitch, -15.0f);
}

TEST(ViewportSerializerTest, GetDefaultPresets_AreThemselvesSerializable)
{
    for (const auto& [name, cfg] : ViewportSerializer::GetDefaultPresets()) {
        const auto back = ViewportSerializer::Deserialize(ViewportSerializer::Serialize(cfg));
        EXPECT_EQ(back.Name, name) << "preset " << name;
    }
}

// ── EditorSettings（纯序列化，不含硬编码路径）─────────────────────────
TEST(ViewportSerializerTest, SerializeSettings_EmitsThreeKeys)
{
    ViewportSerializer::EditorSettings s;
    s.activePreset = "Physics Debug";
    s.uiScale = 1.5f;
    const auto j = ViewportSerializer::SerializeSettings(s);
    EXPECT_EQ(j.size(), 3u);
    EXPECT_TRUE(j.contains("viewports"));
    EXPECT_TRUE(j.contains("activePreset"));
    EXPECT_TRUE(j.contains("uiScale"));
    EXPECT_EQ(j["activePreset"].get<std::string>(), "Physics Debug");
    EXPECT_FLOAT_EQ(j["uiScale"].get<float>(), 1.5f);
}

TEST(ViewportSerializerTest, DeserializeSettings_UsesDocumentedDefaults)
{
    const auto s = ViewportSerializer::DeserializeSettings(nlohmann::json::object());
    EXPECT_TRUE(s.viewports.empty());
    EXPECT_EQ(s.activePreset, "Level Design");
    EXPECT_FLOAT_EQ(s.uiScale, 1.0f);
}

TEST(ViewportSerializerTest, DeserializeLayout_SkipsMalformedEntries)
{
    nlohmann::json arr = nlohmann::json::array();
    arr.push_back(nlohmann::json{{"Name", "ok"},
                                 {"Camera", nlohmann::json::object()}});
    arr.push_back(42);
    arr.push_back(nlohmann::json{{"Name", "bad"}, {"Camera", 7}});
    arr.push_back(nlohmann::json{{"Name", "ok2"},
                                 {"Camera", nlohmann::json::object()}});
    const auto out = ViewportSerializer::DeserializeLayout(arr);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].Name, "ok");
    EXPECT_EQ(out[1].Name, "ok2");
}

TEST(ViewportSerializerTest, DeserializeSettings_InvalidFieldsFallBackSafely)
{
    const auto nonObject = ViewportSerializer::DeserializeSettings(
        nlohmann::json::array({1, 2, 3}));
    EXPECT_TRUE(nonObject.viewports.empty());
    EXPECT_EQ(nonObject.activePreset, "Level Design");
    EXPECT_FLOAT_EQ(nonObject.uiScale, 1.0f);

    nlohmann::json j = nlohmann::json::object();
    nlohmann::json viewports = nlohmann::json::array();
    viewports.push_back(nlohmann::json{{"Name", "good"},
                                       {"Camera", nlohmann::json::object()}});
    viewports.push_back(42);
    viewports.push_back(nlohmann::json{{"Name", "no_camera"}});
    viewports.push_back(nlohmann::json{{"Name", 5},
                                       {"Camera", nlohmann::json::object()}});
    viewports.push_back(nlohmann::json{{"Name", "also_good"},
                                       {"Camera", nlohmann::json::object()},
                                       {"GridSize", 44.0}});
    j["viewports"] = viewports;
    j["activePreset"] = 42;
    j["uiScale"] = "huge";
    const auto s = ViewportSerializer::DeserializeSettings(j);
    ASSERT_EQ(s.viewports.size(), 2u);
    EXPECT_EQ(s.viewports[0].Name, "good");
    EXPECT_EQ(s.viewports[1].Name, "also_good");
    EXPECT_FLOAT_EQ(s.viewports[1].GridSize, 44.0f);
    EXPECT_EQ(s.activePreset, "Level Design");
    EXPECT_FLOAT_EQ(s.uiScale, 1.0f);

    nlohmann::json j2 = nlohmann::json::object();
    j2["viewports"] = "nope";
    j2["activePreset"] = "Custom";
    j2["uiScale"] = 0.0;
    const auto s2 = ViewportSerializer::DeserializeSettings(j2);
    EXPECT_TRUE(s2.viewports.empty());
    EXPECT_EQ(s2.activePreset, "Custom");
    EXPECT_FLOAT_EQ(s2.uiScale, 1.0f);
}

TEST(ViewportSerializerTest, EditorSettings_ExplicitPathRoundTripAndMalformedFallback)
{
    TempViewportFile file("settings_roundtrip");
    ViewportSerializer::EditorSettings src;
    ViewportConfig one = MakeConfig("one");
    one.ActiveTool = "Hand";
    one.PivotMode = 3;
    ViewportConfig two = MakeConfig("two");
    two.GridSize = 48.0f;
    two.Camera.OrthoSize = 3.0f;
    src.viewports = {one, two};
    src.activePreset = "Minimap";
    src.uiScale = 1.5f;
    ASSERT_TRUE(ViewportSerializer::SaveEditorSettings(src, file.path()));

    const auto loaded =
        ViewportSerializer::LoadEditorSettings(file.path());
    ASSERT_EQ(loaded.viewports.size(), 2u);
    EXPECT_EQ(loaded.viewports[0].Name, "one");
    EXPECT_EQ(loaded.viewports[0].ActiveTool, "Hand");
    EXPECT_EQ(loaded.viewports[0].PivotMode, 3);
    EXPECT_EQ(loaded.viewports[1].Name, "two");
    EXPECT_FLOAT_EQ(loaded.viewports[1].GridSize, 48.0f);
    EXPECT_EQ(loaded.activePreset, "Minimap");
    EXPECT_FLOAT_EQ(loaded.uiScale, 1.5f);

    // Malformed root falls back to one default viewport instead of throwing.
    file.writeText("[1,2,3]");
    const auto badRoot = ViewportSerializer::LoadEditorSettings(file.path());
    ASSERT_EQ(badRoot.viewports.size(), 1u);
    EXPECT_EQ(badRoot.viewports[0].Name, "Viewport");
    EXPECT_EQ(badRoot.activePreset, "Level Design");
    EXPECT_FLOAT_EQ(badRoot.uiScale, 1.0f);

    // Valid root with wrong field types keeps safe defaults.
    file.writeText(R"({"viewports":"nope","activePreset":42,"uiScale":"big"})");
    const auto badFields =
        ViewportSerializer::LoadEditorSettings(file.path());
    EXPECT_TRUE(badFields.viewports.empty());
    EXPECT_EQ(badFields.activePreset, "Level Design");
    EXPECT_FLOAT_EQ(badFields.uiScale, 1.0f);

    // Missing file and empty path also return the documented fallback.
    TempViewportFile missing("settings_missing");
    const auto missingLoaded =
        ViewportSerializer::LoadEditorSettings(missing.path());
    ASSERT_EQ(missingLoaded.viewports.size(), 1u);
    EXPECT_EQ(missingLoaded.viewports[0].Name, "Viewport");
    const auto emptyPath = ViewportSerializer::LoadEditorSettings("");
    ASSERT_EQ(emptyPath.viewports.size(), 1u);
    EXPECT_FALSE(ViewportSerializer::SaveEditorSettings(src, ""));
}

TEST(ViewportSerializerTest, LoadPresetsFromFile_NonObjectRoot_ReturnsEmptyMap)
{
    TempViewportFile f("presets_array_root");
    f.writeText(R"([{"Name":"x","Camera":{}}, 42, "str"])");
    EXPECT_TRUE(ViewportSerializer::LoadPresetsFromFile(f.path()).empty());
}

TEST(ViewportSerializerTest, RoundTrip_Settings)
{
    ViewportSerializer::EditorSettings src;
    src.viewports.push_back(MakeConfig("one"));
    ViewportConfig two = MakeConfig("two");
    two.GridSize = 48.0f;
    src.viewports.push_back(two);
    src.activePreset = "Minimap";
    src.uiScale = 2.0f;

    const auto s = ViewportSerializer::DeserializeSettings(
        ViewportSerializer::SerializeSettings(src));
    ASSERT_EQ(s.viewports.size(), 2u);
    EXPECT_EQ(s.viewports[0].Name, "one");
    EXPECT_EQ(s.viewports[1].Name, "two");
    EXPECT_FLOAT_EQ(s.viewports[1].GridSize, 48.0f);
    EXPECT_EQ(s.activePreset, "Minimap");
    EXPECT_FLOAT_EQ(s.uiScale, 2.0f);
}

// ── 显式路径文件 I/O ──────────────────────────────────────────────────
TEST(ViewportSerializerTest, SaveToFile_WritesParseableJson)
{
    TempViewportFile f("vp_ok");
    ViewportConfig c = MakeConfig("saved");
    ASSERT_TRUE(ViewportSerializer::SaveToFile(c, f.path()));
    std::ifstream in(f.path());
    nlohmann::json parsed;
    in >> parsed;
    EXPECT_EQ(parsed["Name"].get<std::string>(), "saved");
}

TEST(ViewportSerializerTest, SaveToFile_UnwritablePath_ReturnsFalse)
{
    const std::string bad = (std::filesystem::temp_directory_path() /
                             "engine_viewport_tests" / "no_such_dir_xyz" / "v.json").string();
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::temp_directory_path() /
                                    "engine_viewport_tests" / "no_such_dir_xyz", ec);
    EXPECT_FALSE(ViewportSerializer::SaveToFile(ViewportConfig{}, bad));
}

TEST(ViewportSerializerTest, LoadFromFile_MissingFile_ReturnsFalse_AndLeavesConfigUnchanged)
{
    TempViewportFile f("vp_missing");
    ASSERT_FALSE(f.exists());
    ViewportConfig c = MakeConfig("untouched");
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
    EXPECT_EQ(c.Name, "untouched");
}

TEST(ViewportSerializerTest, LoadFromFile_MalformedJson_ReturnsFalse)
{
    TempViewportFile f("vp_bad");
    f.writeText("{ broken ]]");
    ViewportConfig c;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
}

TEST(ViewportSerializerTest, LoadFromFile_ValidFile_ReturnsTrueAndPopulates)
{
    TempViewportFile f("vp_load");
    ViewportConfig src = MakeConfig("loaded");
    src.GridCellSize = 8.0f;
    ASSERT_TRUE(ViewportSerializer::SaveToFile(src, f.path()));

    ViewportConfig dst;
    ASSERT_TRUE(ViewportSerializer::LoadFromFile(dst, f.path()));
    EXPECT_EQ(dst.Name, "loaded");
    EXPECT_FLOAT_EQ(dst.GridCellSize, 8.0f);
}

TEST(ViewportSerializerTest, LoadFromFile_ValidTypes_StillSucceed)
{
    // 反向对照：修复后必须仍然接受合法输入
    TempViewportFile f("vp_right");
    f.writeText(R"({"Name":"ok","Camera":{"FOV":70.0},"ShowGrid":false,"GridSubdivision":3})");
    ViewportConfig c;
    ASSERT_TRUE(ViewportSerializer::LoadFromFile(c, f.path()));
    EXPECT_EQ(c.Name, "ok");
    EXPECT_FLOAT_EQ(c.Camera.FOV, 70.0f);
    EXPECT_FALSE(c.ShowGrid);
    EXPECT_EQ(c.GridSubdivision, 3);
}

// ── 标量类型校验契约 ──────────────────────────────────────────────────
//
// 三个 loader 过去只捕获 file >> root 的 parse_error，而 Deserialize 用
// json.value(key, default) 取值 —— 键存在但类型不符时抛 type_error，且
// 调用发生在 catch 之外，于是异常直接穿出 loader 抛给调用方。
// 修复后的契约与 JsonSerializer（cf1570c）一致：
//     JSON 语法错误 → false
//     标量类型错误 → false（缺失 Camera 同样 → false）
//     合法 JSON     → 正常加载
// 不做 std::exception 一网打尽，也不把"存在但类型错"的字段静默换成本地值。

TEST(ViewportSerializerTest, LoadFromFile_WrongTypedName_ReturnsFalse)
{
    TempViewportFile f("wrong_name");
    f.writeText(R"({"Name":123,"Camera":{}})");
    ViewportConfig c;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
}

TEST(ViewportSerializerTest, LoadFromFile_WrongTypedBool_ReturnsFalse)
{
    TempViewportFile f("wrong_bool");
    f.writeText(R"({"ShowGrid":"yes","Camera":{}})");
    ViewportConfig c;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
}

TEST(ViewportSerializerTest, LoadFromFile_WrongTypedCameraField_ReturnsFalse)
{
    TempViewportFile f("wrong_cam");
    f.writeText(R"({"Camera":{"FOV":"wide"}})");
    ViewportConfig c;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
}

TEST(ViewportSerializerTest, LoadFromFile_MissingCamera_ReturnsFalse)
{
    // 旧代码走 const operator[] 取缺失键，属未定义行为；
    // 契约是明确的失败，而不是编造一份默认相机配置。
    TempViewportFile f("no_camera");
    f.writeText(R"({"Name":"no_cam"})");
    ViewportConfig c = MakeConfig("untouched");
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
    EXPECT_EQ(c.Name, "untouched");
}

TEST(ViewportSerializerTest, LoadFromFile_CameraWrongType_ReturnsFalse)
{
    TempViewportFile f("cam_not_object");
    f.writeText(R"({"Camera":42})");
    ViewportConfig c;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
}

TEST(ViewportSerializerTest, LoadFromFile_RootNotAnObject_ReturnsFalse)
{
    TempViewportFile f("root_array");
    f.writeText(R"([1,2,3])");
    ViewportConfig c;
    EXPECT_FALSE(ViewportSerializer::LoadFromFile(c, f.path()));
}

TEST(ViewportSerializerTest, Deserialize_MissingCamera_IsDefinedAndDoesNotCrash)
{
    // Deserialize 本身没有失败返回通道，因此缺失 Camera 时必须至少是
    // **已定义**行为（退回 CameraConfig 结构体默认值），绝不能是 UB。
    const auto c = ViewportSerializer::Deserialize(nlohmann::json::object());
    EXPECT_EQ(c.Name, "Viewport");
    EXPECT_FLOAT_EQ(c.Camera.FOV, 60.0f);
}

TEST(ViewportSerializerTest, LoadPresetsFromFile_WrongTypedEntry_IsSkippedNotFatal)
{
    // LoadPresetsFromFile 返回 PresetMap 而非 bool，没有失败通道；
    // 因此畸形条目被跳过并记日志，而不是抛异常。
    TempViewportFile f("wrong_preset");
    f.writeText(R"({"bad":{"Name":42,"Camera":{}},"good":{"Name":"ok","Camera":{}}})");
    const auto p = ViewportSerializer::LoadPresetsFromFile(f.path());
    EXPECT_EQ(p.size(), 1u);
    ASSERT_TRUE(p.contains("good"));
    EXPECT_EQ(p.at("good").Name, "ok");
}