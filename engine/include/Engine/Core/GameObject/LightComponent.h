#pragma once

/**
 * @file LightComponent.h
 * @brief 光照组件 — 方向光/点光源数据
 */

#include "Engine/Core/GameObject/Component.h"
#include "Engine/Core/RHI/MathTypes.h"

namespace Engine {

    enum class LightType : uint8 {
        Directional,
        Point
    };

    class LightComponent : public Component {
    public:
        LightComponent() = default;

        const char* GetTypeDisplayName() const override { return "Light"; }
        const char* GetComponentTypeName() const override { return "Light"; }

        LightType Type      = LightType::Directional;
        Vec3      Color     = { 1.0f, 1.0f, 1.0f };
        float     Intensity = 1.0f;
        float     Radius    = 10.0f; // 仅对 Point Light 生效

        void Serialize(nlohmann::json& json) const override {
            json["type"] = Type == LightType::Point ? "Point" : "Directional";
            json["color"] = { Color.x, Color.y, Color.z };
            json["intensity"] = Intensity;
            json["radius"] = Radius;
        }

        bool Deserialize(const nlohmann::json& json) override {
            if (!json.is_object()) return false;
            if (json.contains("type") && json["type"].is_string())
                Type = json["type"].get<std::string>() == "Point"
                    ? LightType::Point : LightType::Directional;
            if (json.contains("color") && json["color"].is_array() &&
                json["color"].size() >= 3) {
                Color = { json["color"][0].get<float>(),
                          json["color"][1].get<float>(),
                          json["color"][2].get<float>() };
            }
            if (json.contains("intensity") && json["intensity"].is_number())
                Intensity = json["intensity"].get<float>();
            if (json.contains("radius") && json["radius"].is_number())
                Radius = json["radius"].get<float>();
            return true;
        }
    };

} // namespace Engine