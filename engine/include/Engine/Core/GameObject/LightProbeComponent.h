#pragma once

/**
 * @file LightProbeComponent.h
 * @brief 光照探针组件 — 捕获探针点周围辐照度的烘焙探针数据（v1.50）
 *
 * 探针实体通过六面捕获烘焙当前位置的环境光（见
 * Application::BakeLightProbe）。烘焙结果驻留在 GPU 纹理中，不写场景
 * 文件；enabled/range 是可序列化作者数据，range 同时决定覆盖层球体半径。
 */

#include "Engine/Core/GameObject/Component.h"

#include <cmath>

namespace Engine {

    class LightProbeComponent : public Component {
    public:
        LightProbeComponent() = default;

        const char* GetTypeDisplayName() const override { return "Light Probe"; }
        const char* GetComponentTypeName() const override { return "LightProbe"; }

        bool Enabled = true;
        float Range = 5.0f; // influence radius in world units

        // Reflection surface (index-aligned with ColliderComponent pattern):
        // 0 = enabled (Bool), 1 = range (Float, must stay > 0).
        size_t GetPropertyCount() const override { return 2; }

        bool GetPropertyDesc(size_t index, ComponentPropertyDesc* out) const override {
            if (!out) return false;
            switch (index) {
                case 0: *out = {"enabled", ComponentValueType::Bool, true}; return true;
                case 1: *out = {"range", ComponentValueType::Float, true}; return true;
                default: return false;
            }
        }

        bool GetPropertyValue(size_t index, ComponentPropertyValue* out) const override {
            if (!out) return false;
            switch (index) {
                case 0:
                    out->type = ComponentValueType::Bool;
                    out->boolValue = Enabled;
                    return true;
                case 1:
                    out->type = ComponentValueType::Float;
                    out->floatValue = Range;
                    return true;
                default: return false;
            }
        }

        bool SetPropertyValue(size_t index, const ComponentPropertyValue& value) override {
            switch (index) {
                case 0:
                    if (value.type != ComponentValueType::Bool) return false;
                    Enabled = value.boolValue;
                    return true;
                case 1:
                    if (value.type != ComponentValueType::Float ||
                        !std::isfinite(value.floatValue) ||
                        value.floatValue <= 0.0f)
                        return false;
                    Range = value.floatValue;
                    return true;
                default: return false;
            }
        }

        void Serialize(nlohmann::json& json) const override {
            json["enabled"] = Enabled;
            json["range"] = Range;
        }

        bool Deserialize(const nlohmann::json& json) override {
            if (!json.is_object()) return false;
            if (json.contains("enabled") && json["enabled"].is_boolean())
                Enabled = json["enabled"].get<bool>();
            if (json.contains("range") && json["range"].is_number()) {
                const float range = json["range"].get<float>();
                if (std::isfinite(range) && range > 0.0f)
                    Range = range;
            }
            return true;
        }
    };

} // namespace Engine
