#pragma once

/**
 * @file EditorAnimationClipSerialization.h
 * @brief Deterministic JSON persistence for AnimationEditorPanel clips (9.598).
 *
 * AnimationEditorPanel's two Save affordances previously only wrote a log line
 * and OpenClip never read existing clip data from disk.  This header defines a
 * small, strictly validated clip document so Save Asset / OpenClip can round-
 * trip tracks, keyframes, tangents, events and clip metadata without ImGui.
 *
 * Validation is fail-closed: malformed JSON, unsupported versions, missing
 * required fields, non-finite numbers, out-of-range tangent modes, invalid
 * colors or empty GUIDs are rejected and leave the output untouched.
 */

#include "Engine/Editor/Animation/CurveEditor.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace Engine {
namespace Animation {

    inline constexpr const char* kEditorAnimClipFormat = "EngineAnimClip";
    inline constexpr int kEditorAnimClipVersion = 1;

    struct EditorAnimClipFile {
        std::string name;
        std::string guid;
        float duration = 2.0f;
        float fps = 30.0f;
        std::vector<AnimTrack> tracks;
        std::vector<AnimEvent> events;
    };

    inline bool IsValidEditorAnimClipFile(const EditorAnimClipFile& clip) {
        if (clip.guid.empty()) return false;
        if (!std::isfinite(clip.duration) || clip.duration <= 0.0f) return false;
        if (!std::isfinite(clip.fps) || clip.fps <= 0.0f) return false;
        for (const AnimTrack& track : clip.tracks) {
            if (!std::isfinite(track.minValue) ||
                !std::isfinite(track.maxValue)) {
                return false;
            }
            if (!std::isfinite(track.color.Value.x) ||
                !std::isfinite(track.color.Value.y) ||
                !std::isfinite(track.color.Value.z) ||
                !std::isfinite(track.color.Value.w)) {
                return false;
            }
            for (const Keyframe& kf : track.keyframes) {
                if (!std::isfinite(kf.time) || !std::isfinite(kf.value) ||
                    !std::isfinite(kf.inTangent) ||
                    !std::isfinite(kf.outTangent)) {
                    return false;
                }
                const int inMode = static_cast<int>(kf.inMode);
                const int outMode = static_cast<int>(kf.outMode);
                if (inMode < 0 || inMode > 4 || outMode < 0 || outMode > 4)
                    return false;
            }
        }
        for (const AnimEvent& ev : clip.events) {
            if (!std::isfinite(ev.time)) return false;
        }
        return true;
    }

    inline nlohmann::json EditorAnimClipToJson(const EditorAnimClipFile& clip) {
        nlohmann::json root = nlohmann::json::object();
        root["format"] = kEditorAnimClipFormat;
        root["version"] = kEditorAnimClipVersion;
        root["name"] = clip.name;
        root["guid"] = clip.guid;
        root["duration"] = clip.duration;
        root["fps"] = clip.fps;

        nlohmann::json tracks = nlohmann::json::array();
        for (const AnimTrack& track : clip.tracks) {
            nlohmann::json tj = nlohmann::json::object();
            tj["name"] = track.name;
            tj["path"] = track.path;
            tj["property"] = track.property;
            tj["minValue"] = track.minValue;
            tj["maxValue"] = track.maxValue;
            tj["expanded"] = track.expanded;
            tj["color"] = {track.color.Value.x, track.color.Value.y,
                           track.color.Value.z, track.color.Value.w};
            nlohmann::json keys = nlohmann::json::array();
            for (const Keyframe& kf : track.keyframes) {
                nlohmann::json kj = nlohmann::json::object();
                kj["time"] = kf.time;
                kj["value"] = kf.value;
                kj["inTangent"] = kf.inTangent;
                kj["outTangent"] = kf.outTangent;
                kj["inMode"] = static_cast<int>(kf.inMode);
                kj["outMode"] = static_cast<int>(kf.outMode);
                kj["selected"] = kf.selected;
                keys.push_back(std::move(kj));
            }
            tj["keyframes"] = std::move(keys);
            tracks.push_back(std::move(tj));
        }
        root["tracks"] = std::move(tracks);

        nlohmann::json events = nlohmann::json::array();
        for (const AnimEvent& ev : clip.events) {
            nlohmann::json ej = nlohmann::json::object();
            ej["time"] = ev.time;
            ej["name"] = ev.name;
            ej["parameter"] = ev.parameter;
            ej["selected"] = ev.selected;
            events.push_back(std::move(ej));
        }
        root["events"] = std::move(events);
        return root;
    }

    inline bool ParseEditorAnimClipJson(const nlohmann::json& root,
                                        EditorAnimClipFile& out) {
        if (!root.is_object()) return false;
        const auto formatIt = root.find("format");
        if (formatIt == root.end() || !formatIt->is_string() ||
            formatIt->get<std::string>() != kEditorAnimClipFormat) {
            return false;
        }
        const auto versionIt = root.find("version");
        if (versionIt == root.end() || !versionIt->is_number_integer() ||
            versionIt->get<int>() != kEditorAnimClipVersion) {
            return false;
        }
        const auto guidIt = root.find("guid");
        const auto nameIt = root.find("name");
        const auto durationIt = root.find("duration");
        const auto fpsIt = root.find("fps");
        const auto tracksIt = root.find("tracks");
        const auto eventsIt = root.find("events");
        if (guidIt == root.end() || !guidIt->is_string() ||
            guidIt->get<std::string>().empty()) {
            return false;
        }
        if (nameIt == root.end() || !nameIt->is_string()) return false;
        if (durationIt == root.end() || !durationIt->is_number()) return false;
        if (fpsIt == root.end() || !fpsIt->is_number()) return false;
        if (tracksIt == root.end() || !tracksIt->is_array()) return false;
        if (eventsIt == root.end() || !eventsIt->is_array()) return false;

        EditorAnimClipFile parsed;
        parsed.name = nameIt->get<std::string>();
        parsed.guid = guidIt->get<std::string>();
        parsed.duration = durationIt->get<float>();
        parsed.fps = fpsIt->get<float>();
        if (!std::isfinite(parsed.duration) || parsed.duration <= 0.0f)
            return false;
        if (!std::isfinite(parsed.fps) || parsed.fps <= 0.0f) return false;

        for (const auto& tj : *tracksIt) {
            if (!tj.is_object()) return false;
            const auto trackNameIt = tj.find("name");
            const auto keysIt = tj.find("keyframes");
            if (trackNameIt == tj.end() || !trackNameIt->is_string() ||
                keysIt == tj.end() || !keysIt->is_array()) {
                return false;
            }
            AnimTrack track;
            track.name = trackNameIt->get<std::string>();
            track.minValue = 0.0f;
            track.maxValue = 1.0f;
            track.expanded = true;
            track.color = ImColor(0.3f, 0.6f, 1.0f);
            for (const char* key : {"path", "property"}) {
                const auto it = tj.find(key);
                if (it == tj.end()) continue;
                if (!it->is_string()) return false;
                if (std::string(key) == "path") track.path = it->get<std::string>();
                else track.property = it->get<std::string>();
            }
            for (const char* key : {"minValue", "maxValue"}) {
                const auto it = tj.find(key);
                if (it == tj.end()) continue;
                if (!it->is_number()) return false;
                const float v = it->get<float>();
                if (!std::isfinite(v)) return false;
                if (std::string(key) == "minValue") track.minValue = v;
                else track.maxValue = v;
            }
            const auto expandedIt = tj.find("expanded");
            if (expandedIt != tj.end()) {
                if (!expandedIt->is_boolean()) return false;
                track.expanded = expandedIt->get<bool>();
            }
            const auto colorIt = tj.find("color");
            if (colorIt != tj.end()) {
                if (!colorIt->is_array() || colorIt->size() != 4) return false;
                float rgba[4] = {0.0f, 0.0f, 0.0f, 1.0f};
                for (size_t i = 0; i < 4; ++i) {
                    if (!(*colorIt)[i].is_number()) return false;
                    rgba[i] = (*colorIt)[i].get<float>();
                    if (!std::isfinite(rgba[i])) return false;
                }
                track.color = ImColor(rgba[0], rgba[1], rgba[2], rgba[3]);
            }
            for (const auto& kj : *keysIt) {
                if (!kj.is_object()) return false;
                Keyframe kf;
                const auto timeIt = kj.find("time");
                const auto valueIt = kj.find("value");
                const auto inTanIt = kj.find("inTangent");
                const auto outTanIt = kj.find("outTangent");
                if (timeIt == kj.end() || !timeIt->is_number() ||
                    valueIt == kj.end() || !valueIt->is_number() ||
                    inTanIt == kj.end() || !inTanIt->is_number() ||
                    outTanIt == kj.end() || !outTanIt->is_number()) {
                    return false;
                }
                kf.time = timeIt->get<float>();
                kf.value = valueIt->get<float>();
                kf.inTangent = inTanIt->get<float>();
                kf.outTangent = outTanIt->get<float>();
                if (!std::isfinite(kf.time) || !std::isfinite(kf.value) ||
                    !std::isfinite(kf.inTangent) ||
                    !std::isfinite(kf.outTangent)) {
                    return false;
                }
                auto parseMode = [&kj](const char* key,
                                       Keyframe::TangentMode& outMode) -> bool {
                    const auto it = kj.find(key);
                    if (it == kj.end() || !it->is_number_integer()) return false;
                    const int v = it->get<int>();
                    if (v < 0 || v > 4) return false;
                    outMode = static_cast<Keyframe::TangentMode>(v);
                    return true;
                };
                if (!parseMode("inMode", kf.inMode) ||
                    !parseMode("outMode", kf.outMode)) {
                    return false;
                }
                const auto selectedIt = kj.find("selected");
                if (selectedIt != kj.end()) {
                    if (!selectedIt->is_boolean()) return false;
                    kf.selected = selectedIt->get<bool>();
                }
                track.keyframes.push_back(std::move(kf));
            }
            parsed.tracks.push_back(std::move(track));
        }

        for (const auto& ej : *eventsIt) {
            if (!ej.is_object()) return false;
            AnimEvent ev;
            const auto timeIt = ej.find("time");
            const auto eventNameIt = ej.find("name");
            if (timeIt == ej.end() || !timeIt->is_number() ||
                eventNameIt == ej.end() || !eventNameIt->is_string()) {
                return false;
            }
            ev.time = timeIt->get<float>();
            if (!std::isfinite(ev.time)) return false;
            ev.name = eventNameIt->get<std::string>();
            for (const char* key : {"parameter", "selected"}) {
                const auto it = ej.find(key);
                if (it == ej.end()) continue;
                if (!it->is_string()) return false;
                if (std::string(key) == "parameter") ev.parameter = it->get<std::string>();
                else ev.selected = it->get<std::string>();
            }
            parsed.events.push_back(std::move(ev));
        }

        out = std::move(parsed);
        return true;
    }

    inline bool SaveEditorAnimClipToFile(const EditorAnimClipFile& clip,
                                         const std::string& path) {
        if (path.empty() || !IsValidEditorAnimClipFile(clip)) return false;
        try {
            std::ofstream file(path);
            if (!file.is_open()) return false;
            file << EditorAnimClipToJson(clip).dump(2);
            return file.good();
        } catch (...) {
            return false;
        }
    }

    inline bool LoadEditorAnimClipFromFile(const std::string& path,
                                           EditorAnimClipFile& out) {
        if (path.empty()) return false;
        try {
            std::ifstream file(path);
            if (!file.is_open()) return false;
            nlohmann::json root;
            file >> root;
            return ParseEditorAnimClipJson(root, out);
        } catch (...) {
            return false;
        }
    }

}  // namespace Animation
}  // namespace Engine
