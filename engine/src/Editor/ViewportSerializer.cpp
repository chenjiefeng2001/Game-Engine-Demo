#include "Engine/Editor/ViewportSerializer.h"
#include <nlohmann/json.hpp>
#include "Engine/Core/Log.h"
#include <cmath>
#include <fstream>

namespace {
    Engine::Logger s_Log("ViewportSerializer");

    bool ParseMeasurementVec3(const nlohmann::json& value, Engine::Vec3& out) {
        if (!value.is_array() || value.size() != 3) return false;
        double components[3] = {};
        for (size_t i = 0; i < 3; ++i) {
            if (!value[i].is_number()) return false;
            components[i] = value[i].get<double>();
            if (!std::isfinite(components[i])) return false;
        }
        out = Engine::Vec3(static_cast<float>(components[0]),
                           static_cast<float>(components[1]),
                           static_cast<float>(components[2]));
        return true;
    }

    bool ParseMeasurementEntry(const nlohmann::json& entry,
                               Engine::MeasurementSegment& out) {
        if (!entry.is_object()) return false;
        if (!entry.contains("angle") || !entry["angle"].is_boolean() ||
            !entry.contains("start") || !entry.contains("vertex") ||
            !entry.contains("end"))
            return false;
        Engine::MeasurementSegment parsed;
        parsed.angle = entry["angle"].get<bool>();
        if (!ParseMeasurementVec3(entry["start"], parsed.start) ||
            !ParseMeasurementVec3(entry["vertex"], parsed.vertex) ||
            !ParseMeasurementVec3(entry["end"], parsed.end))
            return false;
        out = parsed;
        return true;
    }

    // 默认编辑器设置文件路径
    constexpr const char* kEditorSettingsPath = "engine/editor_settings.json";
    constexpr const char* kPresetsPath        = "engine/editor_presets.json";

    // ── 结构与类型校验 ──────────────────────────────────────────────
    //
    // 加载器必须在提取之前先校验：键存在但类型不符属于**坏输入**，
    // 既不能静默沿用默认值（会把坏文件伪装成一次成功加载），也不应
    // 放任 nlohmann::json::type_error 穿出到调用方。
    bool RequireObject(const nlohmann::json& parent, const char* key) {
        return parent.contains(key) && parent.at(key).is_object();
    }

    bool TypeOk(const nlohmann::json& parent, const char* key, nlohmann::json::value_t t) {
        return !parent.contains(key) || parent.at(key).type() == t;
    }

    // 数值字段接受任意 number 类型。刻意**不**用精确 value_t 比较：
    // nlohmann 的文本往返会把非负整数从 number_integer 重新解析成
    // number_unsigned（static_cast<int>(ViewMode::Normal)==0 即 dump 成 "0"），
    // 按精确类型判断会把自家 SaveToFile 写出的合法文件判为坏输入。
    bool NumOk(const nlohmann::json& parent, const char* key) {
        return !parent.contains(key) || parent.at(key).is_number();
    }

    // 整数字段：signed / unsigned 皆可，但仍拒绝浮点与其它类型
    bool IntOk(const nlohmann::json& parent, const char* key) {
        if (!parent.contains(key)) return true;
        const auto& v = parent.at(key);
        return v.is_number_integer() || v.is_number_unsigned();
    }

    // "Camera" 是必需键：缺失时旧代码走 const operator[]，属未定义行为。
    bool ValidateConfig(const nlohmann::json& json) {
        if (!json.is_object()) {
            s_Log.Error("Viewport config root is not an object");
            return false;
        }
        if (!RequireObject(json, "Camera")) {
            s_Log.Error("Viewport config missing object field 'Camera'");
            return false;
        }
        // Legacy fields "VisibilityMask" (removed in 9.309) and
        // "ShowPostProcessing"/"ShowSelectionOutline" (removed in 9.323,
        // stored-not-applied) are deliberately ignored on load: old files
        // stay readable without their types being enforced.
        if (!TypeOk(json, "Name", nlohmann::json::value_t::string) ||
            !TypeOk(json, "ShowGrid", nlohmann::json::value_t::boolean) ||
            !TypeOk(json, "ShowGizmos", nlohmann::json::value_t::boolean) ||
            !TypeOk(json, "ShowGridAxis", nlohmann::json::value_t::boolean) ||
            !TypeOk(json, "GizmoLocal", nlohmann::json::value_t::boolean) ||
            !TypeOk(json, "ActiveTool", nlohmann::json::value_t::string) ||
            !TypeOk(json, "SnapEnabled", nlohmann::json::value_t::boolean) ||
            !IntOk(json, "CurrentMode") ||
            !IntOk(json, "GizmoMode") ||
            !IntOk(json, "GridSubdivision") ||
            !NumOk(json, "SnapValue") ||
            !NumOk(json, "CameraFlySpeed") ||
            !NumOk(json, "GridSize") ||
            !NumOk(json, "GridCellSize") ||
            !IntOk(json, "PivotMode") ||
            !IntOk(json, "ProportionalFalloff") ||
            !NumOk(json, "RotationSnapDegrees") ||
            !NumOk(json, "ProportionalRadius") ||
            !TypeOk(json, "ProportionalEditingEnabled",
                    nlohmann::json::value_t::boolean) ||
            !TypeOk(json, "ProportionalConnectedOnly",
                    nlohmann::json::value_t::boolean) ||
            !TypeOk(json, "MeasureEnabled", nlohmann::json::value_t::boolean) ||
            !IntOk(json, "MeasureMode")) {
            s_Log.Error("Viewport config has a field with unexpected type");
            return false;
        }
        if (json.contains("SelectionFilter")) {
            const auto& filter = json.at("SelectionFilter");
            if (!filter.is_object()) {
                s_Log.Error("Viewport config 'SelectionFilter' must be an object");
                return false;
            }
            for (const char* key : {"AllowGeometry", "AllowLights",
                                    "AllowAudio", "AllowTriggers",
                                    "AllowParticles", "AllowCameras",
                                    "AllowColliders"}) {
                if (filter.contains(key) && !filter.at(key).is_boolean()) {
                    s_Log.Error("Viewport config SelectionFilter.{} must be boolean",
                                key);
                    return false;
                }
            }
        }
        if (json.contains("CursorPosition")) {
            Engine::Vec3 parsedCursor;
            if (!ParseMeasurementVec3(json.at("CursorPosition"), parsedCursor)) {
                s_Log.Error("Viewport config has an invalid CursorPosition");
                return false;
            }
        }

        const auto& cam = json.at("Camera");
        if (!IntOk(cam, "Type") ||
            !NumOk(cam, "FOV") ||
            !NumOk(cam, "NearClip") ||
            !NumOk(cam, "FarClip") ||
            !NumOk(cam, "PositionX") ||
            !NumOk(cam, "PositionY") ||
            !NumOk(cam, "PositionZ") ||
            !NumOk(cam, "Pitch") ||
            !NumOk(cam, "Yaw") ||
            !NumOk(cam, "Distance") ||
            !NumOk(cam, "Roll") ||
            !NumOk(cam, "OrthoSize")) {
            s_Log.Error("Viewport camera has a field with unexpected type");
            return false;
        }
        if (!TypeOk(json, "Measurements", nlohmann::json::value_t::array)) {
            s_Log.Error("Viewport config field 'Measurements' must be an array");
            return false;
        }
        if (json.contains("Measurements")) {
            for (const auto& entry : json.at("Measurements")) {
                Engine::MeasurementSegment parsed;
                if (!ParseMeasurementEntry(entry, parsed)) {
                    s_Log.Error("Viewport config has an invalid measurement entry");
                    return false;
                }
            }
        }
        return true;
    }
}

namespace Engine {

    // ============================================================
    // CameraConfig ↔ JSON
    // ============================================================

    nlohmann::json ViewportSerializer::SerializeCameraConfig(const CameraConfig& cam) {
        nlohmann::json doc = {
            {"FOV",          cam.FOV},
            {"NearClip",     cam.NearClip},
            {"FarClip",      cam.FarClip},
            {"Type",         static_cast<int>(cam.Type)},
            {"PositionX",    cam.PositionX},
            {"PositionY",    cam.PositionY},
            {"PositionZ",    cam.PositionZ},
            {"Pitch",        cam.Pitch},
            {"Yaw",          cam.Yaw},
            {"Distance",     cam.Distance},
        };
        if (std::isfinite(cam.Roll) && cam.Roll != 0.0f)
            doc["Roll"] = cam.Roll;
        if (std::isfinite(cam.OrthoSize) && cam.OrthoSize != 5.0f)
            doc["OrthoSize"] = cam.OrthoSize;
        return doc;
    }

    CameraConfig ViewportSerializer::DeserializeCameraConfig(const nlohmann::json& json) {
        CameraConfig cam;
        cam.FOV       = json.value("FOV",       60.0f);
        cam.NearClip  = json.value("NearClip",  0.1f);
        cam.FarClip   = json.value("FarClip",   1000.0f);
        cam.Type      = static_cast<ProjectionType>(json.value("Type", 0));
        cam.PositionX = json.value("PositionX", 0.0f);
        cam.PositionY = json.value("PositionY", 5.0f);
        cam.PositionZ = json.value("PositionZ", 10.0f);
        cam.Pitch     = json.value("Pitch",     -30.0f);
        cam.Yaw       = json.value("Yaw",       -45.0f);
        cam.Distance  = json.value("Distance",  10.0f);
        cam.Roll      = json.value("Roll",      0.0f);
        cam.OrthoSize = json.value("OrthoSize", 5.0f);
        return cam;
    }

    // ============================================================
    // ViewportConfig ↔ JSON
    // ============================================================

    nlohmann::json ViewportSerializer::Serialize(const ViewportConfig& config) {
        nlohmann::json doc = {
            {"Name",              config.Name},
            {"Camera",            SerializeCameraConfig(config.Camera)},
            {"ShowGrid",          config.ShowGrid},
            {"ShowGizmos",        config.ShowGizmos},
            {"ShowGridAxis",      config.ShowGridAxis},
            {"CurrentMode",       static_cast<int>(config.CurrentMode)},
            {"GizmoLocal",        config.GizmoLocal},
            {"GizmoMode",         config.GizmoMode},
            {"SnapEnabled",       config.SnapEnabled},
            {"SnapValue",         config.SnapValue},
            {"CameraFlySpeed",    config.CameraFlySpeed},
            {"GridSize",          config.GridSize},
            {"GridCellSize",      config.GridCellSize},
            {"GridSubdivision",   config.GridSubdivision},
        };
        if (!config.ActiveTool.empty())
            doc["ActiveTool"] = config.ActiveTool;
        if (config.PivotMode != 0)
            doc["PivotMode"] = config.PivotMode;
        if (std::isfinite(config.CursorPosition.x) &&
            std::isfinite(config.CursorPosition.y) &&
            std::isfinite(config.CursorPosition.z) &&
            (config.CursorPosition.x != 0.0f ||
             config.CursorPosition.y != 0.0f ||
             config.CursorPosition.z != 0.0f)) {
            doc["CursorPosition"] = {config.CursorPosition.x,
                                     config.CursorPosition.y,
                                     config.CursorPosition.z};
        }
        if (std::isfinite(config.RotationSnapDegrees) &&
            config.RotationSnapDegrees != 45.0f)
            doc["RotationSnapDegrees"] = config.RotationSnapDegrees;
        if (config.ProportionalEditingEnabled)
            doc["ProportionalEditingEnabled"] = true;
        if (config.ProportionalConnectedOnly)
            doc["ProportionalConnectedOnly"] = true;
        if (std::isfinite(config.ProportionalRadius) &&
            config.ProportionalRadius != 1.0f)
            doc["ProportionalRadius"] = config.ProportionalRadius;
        if (config.ProportionalFalloff != 5)
            doc["ProportionalFalloff"] = config.ProportionalFalloff;
        if (config.MeasureEnabled)
            doc["MeasureEnabled"] = true;
        if (config.MeasureMode != 0)
            doc["MeasureMode"] = config.MeasureMode;
        const SelectionMask& filter = config.SelectionFilter;
        if (!(filter.allowGeometry && filter.allowLights &&
              filter.allowAudio && filter.allowTriggers &&
              filter.allowParticles && filter.allowCameras &&
              !filter.allowColliders)) {
            doc["SelectionFilter"] = {
                {"AllowGeometry", filter.allowGeometry},
                {"AllowLights", filter.allowLights},
                {"AllowAudio", filter.allowAudio},
                {"AllowTriggers", filter.allowTriggers},
                {"AllowParticles", filter.allowParticles},
                {"AllowCameras", filter.allowCameras},
                {"AllowColliders", filter.allowColliders},
            };
        }
        if (!config.Measurements.empty()) {
            nlohmann::json measurements = nlohmann::json::array();
            for (const MeasurementSegment& segment : config.Measurements) {
                measurements.push_back(nlohmann::json{
                    {"angle", segment.angle},
                    {"start", {segment.start.x, segment.start.y, segment.start.z}},
                    {"vertex", {segment.vertex.x, segment.vertex.y, segment.vertex.z}},
                    {"end", {segment.end.x, segment.end.y, segment.end.z}},
                });
            }
            doc["Measurements"] = std::move(measurements);
        }
        return doc;
    }

    ViewportConfig ViewportSerializer::Deserialize(const nlohmann::json& json) {
        ViewportConfig config;
        config.Name               = json.value("Name", "Viewport");
        // 旧写法 json["Camera"] 在 const json 上对缺失键是未定义行为。
        // 这里做显式存在性检查：缺失时退回 CameraConfig 的结构体默认值。
        // 注意：加载路径上的"缺失 Camera → 失败"契约由 ValidateConfig
        // 负责（见 LoadFromFile），本函数没有失败返回通道。
        config.Camera             = DeserializeCameraConfig(
            json.contains("Camera") && json.at("Camera").is_object()
                ? json.at("Camera") : nlohmann::json::object());
        config.ShowGrid           = json.value("ShowGrid",            true);
        config.ShowGizmos         = json.value("ShowGizmos",          true);
        config.ShowGridAxis       = json.value("ShowGridAxis",        true);
        config.CurrentMode        = static_cast<ViewMode>(json.value("CurrentMode", 0));
        config.GizmoLocal         = json.value("GizmoLocal",          false);
        config.GizmoMode          = json.value("GizmoMode",           0);
        config.ActiveTool         = json.value("ActiveTool",          std::string());
        config.SnapEnabled        = json.value("SnapEnabled",         false);
        config.SnapValue          = json.value("SnapValue",           0.5f);
        config.PivotMode          = json.value("PivotMode",           0);
        config.CursorPosition     = Vec3(0.0f, 0.0f, 0.0f);
        if (json.contains("CursorPosition") &&
            json.at("CursorPosition").is_array()) {
            ParseMeasurementVec3(json.at("CursorPosition"), config.CursorPosition);
        }
        config.RotationSnapDegrees =
            json.value("RotationSnapDegrees", 45.0f);
        config.ProportionalEditingEnabled =
            json.value("ProportionalEditingEnabled", false);
        config.ProportionalConnectedOnly =
            json.value("ProportionalConnectedOnly", false);
        config.ProportionalRadius =
            json.value("ProportionalRadius", 1.0f);
        config.ProportionalFalloff =
            json.value("ProportionalFalloff", 5);
        config.MeasureEnabled = json.value("MeasureEnabled", false);
        config.MeasureMode = json.value("MeasureMode", 0);
        config.SelectionFilter = SelectionMask{};
        if (json.contains("SelectionFilter") &&
            json.at("SelectionFilter").is_object()) {
            const auto& filter = json.at("SelectionFilter");
            config.SelectionFilter.allowGeometry =
                filter.value("AllowGeometry", true);
            config.SelectionFilter.allowLights =
                filter.value("AllowLights", true);
            config.SelectionFilter.allowAudio =
                filter.value("AllowAudio", true);
            config.SelectionFilter.allowTriggers =
                filter.value("AllowTriggers", true);
            config.SelectionFilter.allowParticles =
                filter.value("AllowParticles", true);
            config.SelectionFilter.allowCameras =
                filter.value("AllowCameras", true);
            config.SelectionFilter.allowColliders =
                filter.value("AllowColliders", false);
        }
        config.CameraFlySpeed     = json.value("CameraFlySpeed",      5.0f);
        config.GridSize           = json.value("GridSize",            20.0f);
        config.GridCellSize       = json.value("GridCellSize",        1.0f);
        config.GridSubdivision    = json.value("GridSubdivision",     1);
        config.Measurements.clear();
        if (json.contains("Measurements") && json.at("Measurements").is_array()) {
            for (const auto& entry : json.at("Measurements")) {
                MeasurementSegment parsed;
                if (!ParseMeasurementEntry(entry, parsed)) continue;
                config.Measurements.push_back(parsed);
                if (config.Measurements.size() > MeasurementState::kMaxCompleted)
                    config.Measurements.erase(config.Measurements.begin());
            }
        }
        return config;
    }

    // ============================================================
    // 文件 I/O
    // ============================================================

    bool ViewportSerializer::SaveToFile(const ViewportConfig& config,
                                         const std::string& filePath) {
        nlohmann::json root = Serialize(config);
        std::ofstream file(filePath);
        if (!file.is_open()) {
            s_Log.Error("Failed to write: {}", filePath);
            return false;
        }
        file << root.dump(4);
        file.close();
        s_Log.Info("ViewportConfig saved: {}", filePath);
        return true;
    }

    bool ViewportSerializer::LoadFromFile(ViewportConfig& config,
                                           const std::string& filePath) {
        std::ifstream file(filePath);
        if (!file.is_open()) {
            s_Log.Error("Failed to read: {}", filePath);
            return false;
        }

        nlohmann::json root;
        try {
            file >> root;
        } catch (const nlohmann::json::parse_error& e) {
            s_Log.Error("Parse error: {}", e.what());
            return false;
        }

        // 类型错误不是"缺省值"级别的轻微问题：拒绝加载，而不是伪造一份配置
        if (!ValidateConfig(root)) {
            return false;
        }

        try {
            config = Deserialize(root);
        } catch (const nlohmann::json::type_error&) {
            // ValidateConfig 之后的兜底：语义上已不可达，
            // 但保证 type_error 永远不会穿出到调用方
            s_Log.Error("Unexpected type error while deserializing viewport config");
            return false;
        }
        return true;
    }

    // ============================================================
    // 多视口布局序列化
    // ============================================================

    nlohmann::json ViewportSerializer::SerializeLayout(
        const std::vector<ViewportConfig>& viewports) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& vp : viewports) {
            arr.push_back(Serialize(vp));
        }
        return arr;
    }

    std::vector<ViewportConfig> ViewportSerializer::DeserializeLayout(
        const nlohmann::json& json) {
        std::vector<ViewportConfig> result;
        if (!json.is_array()) return result;

        for (const auto& item : json) {
            if (!item.is_object()) {
                s_Log.Warn("Skipping non-object viewport layout entry");
                continue;
            }
            try {
                if (!ValidateConfig(item)) {
                    s_Log.Warn("Skipping malformed viewport layout entry");
                    continue;
                }
                result.push_back(Deserialize(item));
            } catch (const nlohmann::json::exception& e) {
                s_Log.Warn("Skipping invalid viewport layout entry: {}",
                           e.what());
            }
        }
        return result;
    }

    // ============================================================
    // 预设系统
    // ============================================================

    bool ViewportSerializer::SavePresetsToFile(const PresetMap& presets,
                                                const std::string& filePath) {
        nlohmann::json root;
        for (const auto& [name, config] : presets) {
            root[name] = Serialize(config);
        }

        std::ofstream file(filePath);
        if (!file.is_open()) {
            s_Log.Error("Failed to write presets: {}", filePath);
            return false;
        }
        file << root.dump(4);
        file.close();
        s_Log.Info("Presets saved ({} entries) to {}", presets.size(), filePath);
        return true;
    }

    ViewportSerializer::PresetMap ViewportSerializer::LoadPresetsFromFile(
        const std::string& filePath) {
        PresetMap presets;
        std::ifstream file(filePath);
        if (!file.is_open()) {
            s_Log.Warn("No presets file found: {}", filePath);
            return presets;
        }

        nlohmann::json root;
        try {
            file >> root;
        } catch (const nlohmann::json::exception& e) {
            s_Log.Error("Parse error: {}", e.what());
            return presets;
        }
        if (!root.is_object()) {
            s_Log.Error("Presets root is not an object: {}", filePath);
            return presets;
        }

        for (auto it = root.begin(); it != root.end(); ++it) {
            // 逐条校验：畸形 preset 被跳过并记日志，而不是抛异常或静默写成默认值
            if (!ValidateConfig(it.value())) {
                s_Log.Warn("Skipping malformed preset: {}", it.key());
                continue;
            }
            try {
                presets[it.key()] = Deserialize(it.value());
            } catch (const nlohmann::json::exception& e) {
                s_Log.Warn("Skipping invalid preset {}: {}", it.key(), e.what());
            }
        }

        s_Log.Info("Presets loaded ({} entries) from {}", presets.size(), filePath);
        return presets;
    }

    ViewportSerializer::PresetMap ViewportSerializer::GetDefaultPresets() {
        PresetMap presets;

        // ── Preset: Level Design（默认设置，实时光照 + 后期） ──
        {
            ViewportConfig cfg;
            cfg.Name = "Level Design";
            cfg.ShowGrid = true;
            cfg.ShowGizmos = true;
            cfg.CurrentMode = ViewMode::Normal;
            cfg.Camera.PositionX = 0.0f;
            cfg.Camera.PositionY = 10.0f;
            cfg.Camera.PositionZ = 15.0f;
            cfg.Camera.Pitch = -30.0f;
            cfg.Camera.Yaw = -45.0f;
            presets["Level Design"] = std::move(cfg);
        }

        // ── Preset: Physics Debug（线框 + 碰撞体可视化） ──
        {
            ViewportConfig cfg;
            cfg.Name = "Physics Debug";
            cfg.ShowGrid = true;
            cfg.ShowGizmos = false;
            cfg.CurrentMode = ViewMode::Wireframe;
            // 显示碰撞体层级
            presets["Physics Debug"] = std::move(cfg);
        }

        // ── Preset: Lighting Only（纯光照调试） ──
        {
            ViewportConfig cfg;
            cfg.Name = "Lighting Only";
            cfg.ShowGrid = false;
            cfg.CurrentMode = ViewMode::LightingOnly;
            cfg.Camera.PositionY = 5.0f;
            cfg.Camera.Pitch = -15.0f;
            presets["Lighting Only"] = std::move(cfg);
        }

        // ── Preset: Top-Down View（顶视图） ──
        {
            ViewportConfig cfg;
            cfg.Name = "Top-Down View";
            cfg.ShowGrid = true;
            cfg.Camera.PositionX = 0.0f;
            cfg.Camera.PositionY = 50.0f;
            cfg.Camera.PositionZ = 0.0f;
            cfg.Camera.Pitch = -89.0f;  // 几乎垂直向下
            cfg.Camera.Yaw = 0.0f;
            cfg.Camera.Distance = 50.0f;
            presets["Top-Down View"] = std::move(cfg);
        }

        // ── Preset: Full Overlays（全部开关打开） ──
        {
            ViewportConfig cfg;
            cfg.Name = "Full Debug";
            cfg.ShowGrid = true;
            cfg.ShowGizmos = true;
            cfg.ShowGridAxis = true;
            presets["Full Debug"] = std::move(cfg);
        }

        // ── Preset: Minimap（小地图，远距离俯瞰） ──
        {
            ViewportConfig cfg;
            cfg.Name = "Minimap";
            cfg.ShowGrid = false;
            cfg.ShowGizmos = false;
            cfg.Camera.PositionX = 0.0f;
            cfg.Camera.PositionY = 100.0f;
            cfg.Camera.PositionZ = 0.0f;
            cfg.Camera.Pitch = -90.0f;
            cfg.Camera.Yaw = 0.0f;
            cfg.Camera.Distance = 100.0f;
            cfg.Camera.FarClip = 5000.0f;
            presets["Minimap"] = std::move(cfg);
        }

        return presets;
    }

    // ============================================================
    // 编辑器设置文件管理
    // ============================================================

    nlohmann::json ViewportSerializer::SerializeSettings(
        const EditorSettings& settings) {
        return nlohmann::json{
            {"viewports",   SerializeLayout(settings.viewports)},
            {"activePreset", settings.activePreset},
            {"uiScale",     settings.uiScale},
        };
    }

    ViewportSerializer::EditorSettings ViewportSerializer::DeserializeSettings(
        const nlohmann::json& json) {
        EditorSettings settings;
        if (!json.is_object()) {
            s_Log.Warn("Editor settings root is not an object; using defaults");
            return settings;
        }
        if (json.contains("viewports")) {
            if (json.at("viewports").is_array())
                settings.viewports = DeserializeLayout(json.at("viewports"));
            else
                s_Log.Warn("Editor settings 'viewports' is not an array; ignoring");
        }
        if (json.contains("activePreset")) {
            if (json.at("activePreset").is_string())
                settings.activePreset =
                    json.at("activePreset").get<std::string>();
            else
                s_Log.Warn("Editor settings 'activePreset' is not a string; "
                           "using default");
        }
        if (json.contains("uiScale")) {
            if (json.at("uiScale").is_number()) {
                const double scale = json.at("uiScale").get<double>();
                if (std::isfinite(scale) && scale > 0.0)
                    settings.uiScale = static_cast<float>(scale);
                else
                    s_Log.Warn("Editor settings 'uiScale' must be positive; "
                               "using default");
            } else {
                s_Log.Warn("Editor settings 'uiScale' is not a number; "
                           "using default");
            }
        }
        return settings;
    }

    bool ViewportSerializer::SaveEditorSettings(const EditorSettings& settings) {
        return SaveEditorSettings(settings, kEditorSettingsPath);
    }

    bool ViewportSerializer::SaveEditorSettings(const EditorSettings& settings,
                                                const std::string& filePath) {
        if (filePath.empty()) {
            s_Log.Error("Failed to save editor settings: empty path");
            return false;
        }
        nlohmann::json root = SerializeSettings(settings);
        std::string text;
        try {
            text = root.dump(4);
        } catch (const nlohmann::json::exception& e) {
            s_Log.Error("Failed to serialize editor settings: {}", e.what());
            return false;
        }
        std::ofstream file(filePath);
        if (!file.is_open()) {
            s_Log.Error("Failed to save editor settings: {}", filePath);
            return false;
        }
        file << text;
        file.close();
        s_Log.Info("Editor settings saved to {}", filePath);
        return true;
    }

    ViewportSerializer::EditorSettings ViewportSerializer::LoadEditorSettings() {
        return LoadEditorSettings(kEditorSettingsPath);
    }

    ViewportSerializer::EditorSettings ViewportSerializer::LoadEditorSettings(
        const std::string& filePath) {
        const auto makeDefaults = []() {
            EditorSettings defaults;
            defaults.viewports.push_back(ViewportConfig{}); // 一个默认视口
            defaults.viewports.back().Name = "Viewport";
            defaults.activePreset = "Level Design";
            defaults.uiScale = 1.0f;
            return defaults;
        };
        if (filePath.empty()) {
            s_Log.Warn("Editor settings path is empty; using defaults");
            return makeDefaults();
        }
        std::ifstream file(filePath);
        if (!file.is_open()) {
            s_Log.Info("No editor settings found, using defaults");
            return makeDefaults();
        }

        nlohmann::json root;
        try {
            file >> root;
        } catch (const nlohmann::json::exception& e) {
            s_Log.Error("Parse error in editor settings: {}", e.what());
            return makeDefaults();
        }
        if (!root.is_object()) {
            s_Log.Error("Editor settings root is not an object");
            return makeDefaults();
        }
        try {
            return DeserializeSettings(root);
        } catch (const nlohmann::json::exception& e) {
            s_Log.Error("Failed to deserialize editor settings: {}", e.what());
            return makeDefaults();
        }
    }

} // namespace Engine