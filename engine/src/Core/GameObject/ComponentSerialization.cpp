// Out-of-line JSON serialization for component types whose declarations live
// in headers included by many translation units. Keeping the nlohmann/json
// bodies here means Component.h can use the lightweight json_fwd.hpp forward
// declaration instead of parsing the 944 KB json.hpp in every TU.

#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/GameObject/LightProbeComponent.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/GameObject/MeshRendererComponent.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cmath>
#include <string>

namespace Engine {

    void LightComponent::Serialize(nlohmann::json& json) const {
        json["type"] = Type == LightType::Point ? "Point" : "Directional";
        json["color"] = { Color.x, Color.y, Color.z };
        json["intensity"] = Intensity;
        json["radius"] = Radius;
    }

    bool LightComponent::Deserialize(const nlohmann::json& json) {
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

    void LightProbeComponent::Serialize(nlohmann::json& json) const {
        json["enabled"] = Enabled;
        json["range"] = Range;
    }

    bool LightProbeComponent::Deserialize(const nlohmann::json& json) {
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

    void MeshRendererComponent::Serialize(nlohmann::json& json) const {
        json["type"] = "MeshRendererComponent";
        auto& data = json["data"];
        data["meshPath"] = m_MeshPath;
        data["visible"] = m_Visible;
    }

    bool MeshRendererComponent::Deserialize(const nlohmann::json& json) {
        if (!json.contains("data")) return true;
        const auto& data = json["data"];
        if (data.contains("meshPath")) m_MeshPath = data["meshPath"].get<std::string>();
        if (data.contains("visible")) m_Visible = data["visible"];
        return true;
    }

    void MeshComponent::Serialize(nlohmann::json& json) const {
        if (!m_MeshGuid.IsNull()) json["meshGuid"] = m_MeshGuid.ToHex();
        if (!m_MaterialGuid.IsNull())
            json["materialGuid"] = m_MaterialGuid.ToHex();
        json["visible"] = m_Visible;
        json["roughness"] = m_Roughness;
        json["metallic"] = m_Metallic;
    }

    bool MeshComponent::Deserialize(const nlohmann::json& json) {
        m_MeshGuid = ResourceGUID::Null;
        m_MaterialGuid = ResourceGUID::Null;
        m_Visible = true; // legacy component data had no visible field
        m_Roughness = 0.5f;
        m_Metallic = 0.0f;
        bool visible = true;
        if (json.contains("visible")) {
            if (!json["visible"].is_boolean()) return false;
            visible = json["visible"].get<bool>();
        }
        // PBR factors are authored per mesh; absent keys mean legacy data
        // and keep the documented defaults.
        auto readFactor = [&](const char* key, float* out) {
            if (!json.contains(key)) return true;
            if (!json[key].is_number()) return false;
            const double parsed = json[key].get<double>();
            if (!std::isfinite(parsed) || parsed < 0.0 || parsed > 1.0)
                return false;
            *out = static_cast<float>(parsed);
            return true;
        };
        if (!readFactor("roughness", &m_Roughness) ||
            !readFactor("metallic", &m_Metallic))
            return false;
        auto readGuid = [&](const char* key, ResourceGUID* out) {
            if (!json.contains(key)) return true;
            if (!json[key].is_string()) return false;
            const std::string hex = json[key].get<std::string>();
            if (hex.size() != 32) return false;
            for (const char c : hex) {
                const unsigned char u = static_cast<unsigned char>(c);
                if (!std::isxdigit(u)) return false;
            }
            const ResourceGUID parsed = ResourceGUID::FromHex(hex);
            if (parsed.IsNull() &&
                hex.find_first_not_of('0') != std::string::npos)
                return false;
            *out = parsed;
            return true;
        };
        if (!readGuid("meshGuid", &m_MeshGuid) ||
            !readGuid("materialGuid", &m_MaterialGuid))
            return false;
        m_Visible = visible;
        return true;
    }

} // namespace Engine
