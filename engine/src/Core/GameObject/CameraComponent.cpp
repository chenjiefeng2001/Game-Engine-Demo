#include "Engine/Core/GameObject/CameraComponent.h"
#include <nlohmann/json.hpp>
#include "Engine/Core/GameObject/ComponentRegistry_Go.h"
#include "Engine/Core/Renderer/OrthographicCamera.h"

#include <algorithm>
#include <cmath>

namespace Engine {

namespace {
    // 反射属性的固定索引（与 GetPropertyCount/GetPropertyDesc/Get/Set 对齐）
    enum : size_t {
        kPropEnabled = 0, kPropZoom = 1, kPropViewport = 2, kPropBounds = 3,
        kPropFov = 4, kPropNear = 5, kPropFar = 6,
    };

    constexpr float kMinNear = 1e-3f;
    constexpr float kMaxFar = 1e6f;
    constexpr float kMinFov = 1.0f;
    constexpr float kMaxFov = 179.0f;

    // Keep near strictly below far so the drawn frustum and any projection
    // that consumes the pair stay well formed.
    void NormalizeClipPlanes(float& nearPlane, float& farPlane) {
        if (!std::isfinite(nearPlane) || nearPlane < kMinNear)
            nearPlane = kMinNear;
        if (!std::isfinite(farPlane))
            farPlane = 1000.0f;
        farPlane = std::clamp(farPlane, nearPlane + kMinNear, kMaxFar);
    }
}

// ── 反射 / 元数据 ───────────────────────────────────────

bool CameraComponent::GetPropertyDesc(size_t index, ComponentPropertyDesc* out) const {
    if (!out) return false;
    switch (index) {
        case kPropEnabled:  *out = { "enabled",  ComponentValueType::Bool,   true }; return true;
        case kPropZoom:     *out = { "zoom",     ComponentValueType::Float,  true }; return true;
        case kPropViewport: *out = { "viewport", ComponentValueType::String, true }; return true;
        case kPropBounds:   *out = { "bounds",   ComponentValueType::String, true }; return true;
        case kPropFov:      *out = { "fov",      ComponentValueType::Float,  true }; return true;
        case kPropNear:     *out = { "near",     ComponentValueType::Float,  true }; return true;
        case kPropFar:      *out = { "far",      ComponentValueType::Float,  true }; return true;
        default: return false;
    }
}

bool CameraComponent::GetPropertyValue(size_t index, ComponentPropertyValue* out) const {
    if (!out) return false;
    switch (index) {
        case kPropEnabled:  out->type = ComponentValueType::Bool;   out->boolValue   = IsEnabled(); return true;
        case kPropZoom:     out->type = ComponentValueType::Float;  out->floatValue  = m_Zoom;      return true;
        case kPropViewport: out->type = ComponentValueType::String; out->stringValue = m_Viewport;  return true;
        case kPropBounds:   out->type = ComponentValueType::String; out->stringValue = m_Bounds;    return true;
        case kPropFov:      out->type = ComponentValueType::Float;  out->floatValue  = m_FieldOfView; return true;
        case kPropNear:     out->type = ComponentValueType::Float;  out->floatValue  = m_NearPlane;   return true;
        case kPropFar:      out->type = ComponentValueType::Float;  out->floatValue  = m_FarPlane;    return true;
        default: return false;
    }
}

bool CameraComponent::SetPropertyValue(size_t index, const ComponentPropertyValue& value) {
    switch (index) {
        case kPropEnabled:
            if (value.type != ComponentValueType::Bool) return false;
            SetEnabled(value.boolValue);
            return true;
        case kPropZoom:
            if (value.type != ComponentValueType::Float) return false;
            m_Zoom = value.floatValue;
            return true;
        case kPropViewport:
            if (value.type != ComponentValueType::String) return false;
            m_Viewport = value.stringValue;
            return true;
        case kPropBounds:
            if (value.type != ComponentValueType::String) return false;
            m_Bounds = value.stringValue;
            return true;
        case kPropFov:
            if (value.type != ComponentValueType::Float) return false;
            if (!std::isfinite(value.floatValue)) return false;
            m_FieldOfView = std::clamp(value.floatValue, kMinFov, kMaxFov);
            return true;
        case kPropNear:
            if (value.type != ComponentValueType::Float) return false;
            if (!std::isfinite(value.floatValue) || value.floatValue <= 0.0f)
                return false;
            m_NearPlane = std::max(value.floatValue, kMinNear);
            if (m_FarPlane <= m_NearPlane)
                m_FarPlane = m_NearPlane + kMinNear;
            return true;
        case kPropFar:
            if (value.type != ComponentValueType::Float) return false;
            if (!std::isfinite(value.floatValue)) return false;
            m_FarPlane = std::clamp(value.floatValue,
                                    m_NearPlane + kMinNear, kMaxFar);
            return true;
        default:
            return false;
    }
}

// ── 序列化 ───────────────────────────────────────────────

void CameraComponent::Serialize(nlohmann::json& json) const {
    json["enabled"]  = IsEnabled();
    json["zoom"]     = m_Zoom;
    json["viewport"] = m_Viewport;
    json["bounds"]   = m_Bounds;
    json["fov"]      = m_FieldOfView;
    json["near"]     = m_NearPlane;
    json["far"]      = m_FarPlane;
}

bool CameraComponent::Deserialize(const nlohmann::json& json) {
    if (!json.is_object()) return false;
    if (json.contains("enabled") && json["enabled"].is_boolean())
        SetEnabled(json["enabled"].get<bool>());
    if (json.contains("zoom") && json["zoom"].is_number())
        m_Zoom = json["zoom"].get<float>();
    if (json.contains("viewport") && json["viewport"].is_string())
        m_Viewport = json["viewport"].get<std::string>();
    if (json.contains("bounds") && json["bounds"].is_string())
        m_Bounds = json["bounds"].get<std::string>();
    if (json.contains("fov") && json["fov"].is_number()) {
        const float fov = json["fov"].get<float>();
        m_FieldOfView = std::isfinite(fov)
            ? std::clamp(fov, kMinFov, kMaxFov) : 60.0f;
    }
    if (json.contains("near") && json["near"].is_number()) {
        const float nearPlane = json["near"].get<float>();
        if (std::isfinite(nearPlane) && nearPlane > 0.0f)
            m_NearPlane = std::max(nearPlane, kMinNear);
    }
    if (json.contains("far") && json["far"].is_number()) {
        const float farPlane = json["far"].get<float>();
        if (std::isfinite(farPlane) && farPlane > 0.0f)
            m_FarPlane = std::max(farPlane, m_NearPlane + kMinNear);
    }
    NormalizeClipPlanes(m_NearPlane, m_FarPlane);
    return true;
}

// ── Runtime ──────────────────────────────────────────────

OrthographicCamera CameraComponent::MakeOrthographic(float aspectRatio) const {
    // 基础视野半高 0.9（镜像 OrthographicCamera 默认 16:9 视野）；zoom 缩放两者。
    const float halfH = 0.9f / m_Zoom;
    const float halfW = (aspectRatio > 0.0f) ? halfH * aspectRatio : halfH;
    return OrthographicCamera(-halfW, halfW, -halfH, halfH);
}

// ── 注册 ─────────────────────────────────────────────────

void RegisterCameraComponent() {
    ComponentRegistryGo::Register("Camera", []() -> std::shared_ptr<Component> {
        return std::make_shared<CameraComponent>();
    });
}

} // namespace Engine