#pragma once

/**
 * @file EditorViewportDropTools.h
 * @brief Pure asset-drop payload, naming and world-position helpers for
 *        ViewportPanel (9.587).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include <cctype>
#include <cmath>
#include <string>

namespace Engine {

    struct EditorViewportDropResult {
        bool valid = false;
        bool hitGroundPlane = false;
        Vec3 position{ 0.0f, 0.0f, 0.0f };
    };

    /// Extracts a NUL-terminated, non-blank asset path from an ImGui
    /// drag-drop payload. Rejects null/empty/unterminated buffers and trims
    /// surrounding whitespace.
    inline std::string ExtractViewportDropAssetPath(const char* data,
                                                    int size) {
        if (!data || size <= 0) return "";
        int length = 0;
        while (length < size && data[length] != '\0') ++length;
        if (length == 0 || length == size) return "";
        size_t begin = 0;
        size_t end = static_cast<size_t>(length);
        while (begin < end &&
               std::isspace(static_cast<unsigned char>(data[begin])))
            ++begin;
        while (end > begin &&
               std::isspace(static_cast<unsigned char>(data[end - 1])))
            --end;
        if (begin >= end) return "";
        return std::string(data + begin, data + end);
    }

    /// Derives a default entity name from an asset path (filename without its
    /// final extension; "Dropped Asset" when no usable stem exists).
    inline std::string DeriveViewportDropEntityName(const std::string& path) {
        const size_t slash = path.find_last_of("/\\");
        const std::string filename =
            slash == std::string::npos ? path : path.substr(slash + 1);
        if (filename.empty()) return "Dropped Asset";
        const size_t dot = filename.find_last_of('.');
        const std::string stem =
            dot == std::string::npos || dot == 0
                ? filename
                : filename.substr(0, dot);
        return stem.empty() ? "Dropped Asset" : stem;
    }

    /// Computes a world-space drop point from a mouse ray. Prefers the
    /// intersection with the horizontal plane y = @p groundY; otherwise
    /// projects @p fallbackDistance along the normalized ray. Non-finite
    /// inputs, zero-length directions and negative fallback distances fail
    /// closed with valid=false.
    inline EditorViewportDropResult ComputeEditorViewportDropPosition(
        const Vec3& rayOrigin, const Vec3& rayDirection, float groundY,
        float fallbackDistance) {
        EditorViewportDropResult result;
        const auto finite3 = [](const Vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) &&
                   std::isfinite(v.z);
        };
        if (!finite3(rayOrigin) || !finite3(rayDirection) ||
            !std::isfinite(groundY) || !std::isfinite(fallbackDistance) ||
            fallbackDistance < 0.0f)
            return result;

        const double lenSq =
            static_cast<double>(rayDirection.x) * rayDirection.x +
            static_cast<double>(rayDirection.y) * rayDirection.y +
            static_cast<double>(rayDirection.z) * rayDirection.z;
        if (!std::isfinite(lenSq) || lenSq <= 1e-12) return result;
        const double invLen = 1.0 / std::sqrt(lenSq);
        const Vec3 direction(
            static_cast<float>(rayDirection.x * invLen),
            static_cast<float>(rayDirection.y * invLen),
            static_cast<float>(rayDirection.z * invLen));

        if (std::fabs(direction.y) > 1e-6f) {
            const double t =
                (static_cast<double>(groundY) - rayOrigin.y) /
                static_cast<double>(direction.y);
            if (std::isfinite(t) && t >= 0.0) {
                result.position = Vec3(
                    static_cast<float>(rayOrigin.x + direction.x * t),
                    static_cast<float>(rayOrigin.y + direction.y * t),
                    static_cast<float>(rayOrigin.z + direction.z * t));
                if (std::isfinite(result.position.x) &&
                    std::isfinite(result.position.y) &&
                    std::isfinite(result.position.z)) {
                    result.valid = true;
                    result.hitGroundPlane = true;
                    return result;
                }
            }
        }

        result.position = Vec3(
            rayOrigin.x + direction.x * fallbackDistance,
            rayOrigin.y + direction.y * fallbackDistance,
            rayOrigin.z + direction.z * fallbackDistance);
        result.valid = std::isfinite(result.position.x) &&
                       std::isfinite(result.position.y) &&
                       std::isfinite(result.position.z);
        result.hitGroundPlane = false;
        return result;
    }

} // namespace Engine
