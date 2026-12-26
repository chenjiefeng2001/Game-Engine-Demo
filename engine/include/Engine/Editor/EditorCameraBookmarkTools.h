#pragma once

/**
 * @file EditorCameraBookmarkTools.h
 * @brief Pure validation and JSON persistence for camera bookmarks (9.599).
 *
 * Camera bookmarks were kept only in the process-local CameraBookmarkManager
 * (Ctrl+1-9 / 1-9), so the "Saved bookmark" log was lost on every restart.
 * This header defines a small versioned document plus strict validation:
 *
 *   - fields must be finite and inside camera ranges (pitch [-90, 90],
 *     FOV (0, 180), positive distance/ortho size/near plane, far > near)
 *   - slot indices must be 0..9 with no duplicates
 *   - malformed JSON / unsupported versions / missing fields reject the whole
 *     file fail-closed and leave the output table untouched
 */

#include "Engine/Editor/EditorDefs.h"

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <fstream>
#include <string>
#include <utility>

namespace Engine {

    inline constexpr int kCameraBookmarkSlotCount = 10;
    inline constexpr const char* kCameraBookmarkFormat = "EngineCameraBookmarks";
    inline constexpr int kCameraBookmarkVersion = 1;

    using CameraBookmarkTable =
        std::array<CameraBookmark, kCameraBookmarkSlotCount>;

    inline bool IsValidCameraBookmark(const CameraBookmark& b) {
        auto finite3 = [](const Vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) &&
                   std::isfinite(v.z);
        };
        if (!b.valid || !finite3(b.position) || !finite3(b.focusPoint))
            return false;
        if (!std::isfinite(b.distance) || b.distance <= 0.0f) return false;
        if (!std::isfinite(b.yaw) || !std::isfinite(b.pitch) ||
            !std::isfinite(b.roll) || !std::isfinite(b.orbitYaw) ||
            !std::isfinite(b.orbitPitch))
            return false;
        if (b.pitch < -90.0f || b.pitch > 90.0f) return false;
        if (!std::isfinite(b.fieldOfView) || b.fieldOfView <= 0.0f ||
            b.fieldOfView >= 180.0f)
            return false;
        if (!std::isfinite(b.orthographicSize) || b.orthographicSize <= 0.0f)
            return false;
        if (!std::isfinite(b.nearPlane) || !std::isfinite(b.farPlane) ||
            b.nearPlane <= 0.0f || b.farPlane <= b.nearPlane)
            return false;
        return true;
    }

    inline CameraBookmarkTable MakeDefaultCameraBookmarkTable() {
        CameraBookmarkTable table;
        for (int i = 0; i < kCameraBookmarkSlotCount; ++i) {
            table[i] = CameraBookmark{};
            table[i].name = "Bookmark " + std::to_string(i + 1);
        }
        return table;
    }

    inline nlohmann::json CameraBookmarkTableToJson(
        const CameraBookmarkTable& table) {
        nlohmann::json root = nlohmann::json::object();
        root["format"] = kCameraBookmarkFormat;
        root["version"] = kCameraBookmarkVersion;
        nlohmann::json bookmarks = nlohmann::json::array();
        for (int i = 0; i < kCameraBookmarkSlotCount; ++i) {
            const CameraBookmark& b = table[i];
            if (!IsValidCameraBookmark(b)) continue;
            nlohmann::json entry = nlohmann::json::object();
            entry["index"] = i;
            entry["name"] = b.name;
            entry["position"] = {b.position.x, b.position.y, b.position.z};
            entry["focusPoint"] = {b.focusPoint.x, b.focusPoint.y,
                                   b.focusPoint.z};
            entry["distance"] = b.distance;
            entry["yaw"] = b.yaw;
            entry["pitch"] = b.pitch;
            entry["orbitYaw"] = b.orbitYaw;
            entry["orbitPitch"] = b.orbitPitch;
            entry["roll"] = b.roll;
            entry["fieldOfView"] = b.fieldOfView;
            entry["orthographicSize"] = b.orthographicSize;
            entry["nearPlane"] = b.nearPlane;
            entry["farPlane"] = b.farPlane;
            entry["orthographic"] = b.orthographic;
            bookmarks.push_back(std::move(entry));
        }
        root["bookmarks"] = std::move(bookmarks);
        return root;
    }

    inline bool ParseCameraBookmarkTableJson(const nlohmann::json& root,
                                             CameraBookmarkTable& out) {
        if (!root.is_object()) return false;
        const auto formatIt = root.find("format");
        if (formatIt == root.end() || !formatIt->is_string() ||
            formatIt->get<std::string>() != kCameraBookmarkFormat) {
            return false;
        }
        const auto versionIt = root.find("version");
        if (versionIt == root.end() || !versionIt->is_number_integer() ||
            versionIt->get<int>() != kCameraBookmarkVersion) {
            return false;
        }
        const auto bookmarksIt = root.find("bookmarks");
        if (bookmarksIt == root.end() || !bookmarksIt->is_array())
            return false;

        CameraBookmarkTable parsed = MakeDefaultCameraBookmarkTable();
        std::array<bool, kCameraBookmarkSlotCount> seen{};
        for (const auto& entry : *bookmarksIt) {
            if (!entry.is_object()) return false;
            const auto indexIt = entry.find("index");
            if (indexIt == entry.end() || !indexIt->is_number_integer())
                return false;
            const int index = indexIt->get<int>();
            if (index < 0 || index >= kCameraBookmarkSlotCount ||
                seen[index]) {
                return false;
            }
            seen[index] = true;

            auto readString = [&entry](const char* key,
                                       std::string& outString) -> bool {
                const auto it = entry.find(key);
                if (it == entry.end() || !it->is_string()) return false;
                outString = it->get<std::string>();
                return true;
            };
            auto readFloat = [&entry](const char* key, float& outFloat) -> bool {
                const auto it = entry.find(key);
                if (it == entry.end() || !it->is_number()) return false;
                const float value = it->get<float>();
                if (!std::isfinite(value)) return false;
                outFloat = value;
                return true;
            };
            auto readVec3 = [&entry](const char* key, Vec3& outVec) -> bool {
                const auto it = entry.find(key);
                if (it == entry.end() || !it->is_array() ||
                    it->size() != 3) {
                    return false;
                }
                float v[3] = {0.0f, 0.0f, 0.0f};
                for (size_t i = 0; i < 3; ++i) {
                    if (!(*it)[i].is_number()) return false;
                    v[i] = (*it)[i].get<float>();
                    if (!std::isfinite(v[i])) return false;
                }
                outVec = Vec3(v[0], v[1], v[2]);
                return true;
            };

            CameraBookmark bm;
            if (!readString("name", bm.name)) return false;
            if (!readVec3("position", bm.position)) return false;
            if (!readVec3("focusPoint", bm.focusPoint)) return false;
            if (!readFloat("distance", bm.distance)) return false;
            if (!readFloat("yaw", bm.yaw)) return false;
            if (!readFloat("pitch", bm.pitch)) return false;
            if (!readFloat("orbitYaw", bm.orbitYaw)) return false;
            if (!readFloat("orbitPitch", bm.orbitPitch)) return false;
            if (!readFloat("roll", bm.roll)) return false;
            if (!readFloat("fieldOfView", bm.fieldOfView)) return false;
            if (!readFloat("orthographicSize", bm.orthographicSize))
                return false;
            if (!readFloat("nearPlane", bm.nearPlane)) return false;
            if (!readFloat("farPlane", bm.farPlane)) return false;
            const auto orthoIt = entry.find("orthographic");
            if (orthoIt == entry.end() || !orthoIt->is_boolean())
                return false;
            bm.orthographic = orthoIt->get<bool>();
            bm.valid = true;
            if (!IsValidCameraBookmark(bm)) return false;
            parsed[static_cast<size_t>(index)] = std::move(bm);
        }
        out = std::move(parsed);
        return true;
    }

    inline bool SaveCameraBookmarkTableToFile(const CameraBookmarkTable& table,
                                              const std::string& path) {
        if (path.empty()) return false;
        try {
            std::ofstream file(path);
            if (!file.is_open()) return false;
            file << CameraBookmarkTableToJson(table).dump(2);
            return file.good();
        } catch (...) {
            return false;
        }
    }

    inline bool LoadCameraBookmarkTableFromFile(const std::string& path,
                                                CameraBookmarkTable& out) {
        if (path.empty()) return false;
        try {
            std::ifstream file(path);
            if (!file.is_open()) return false;
            nlohmann::json root;
            file >> root;
            return ParseCameraBookmarkTableJson(root, out);
        } catch (...) {
            return false;
        }
    }

}  // namespace Engine
