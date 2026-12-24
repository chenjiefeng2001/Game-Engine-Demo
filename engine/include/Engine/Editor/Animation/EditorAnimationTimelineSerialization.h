#pragma once

/**
 * @file EditorAnimationTimelineSerialization.h
 * @brief Deterministic JSON serialization for animation timelines (9.426).
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Types.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace Engine {
namespace Animation {

    inline const char* AnimationPropertyTypeName(AnimationPropertyType type) {
        switch (type) {
            case AnimationPropertyType::Float: return "Float";
            case AnimationPropertyType::Vec2: return "Vec2";
            case AnimationPropertyType::Vec3: return "Vec3";
            case AnimationPropertyType::Vec4: return "Vec4";
        }
        return "";
    }
    inline bool ParseAnimationPropertyType(const std::string& name,
                                          AnimationPropertyType& out) {
        if (name == "Float") { out = AnimationPropertyType::Float; return true; }
        if (name == "Vec2") { out = AnimationPropertyType::Vec2; return true; }
        if (name == "Vec3") { out = AnimationPropertyType::Vec3; return true; }
        if (name == "Vec4") { out = AnimationPropertyType::Vec4; return true; }
        return false;
    }
    inline const char* AnimationInterpolationName(AnimationInterpolation mode) {
        switch (mode) {
            case AnimationInterpolation::Step: return "Step";
            case AnimationInterpolation::Linear: return "Linear";
            case AnimationInterpolation::Smooth: return "Smooth";
        }
        return "";
    }
    inline bool ParseAnimationInterpolation(const std::string& name,
                                           AnimationInterpolation& out) {
        if (name == "Step") { out = AnimationInterpolation::Step; return true; }
        if (name == "Linear") { out = AnimationInterpolation::Linear; return true; }
        if (name == "Smooth") { out = AnimationInterpolation::Smooth; return true; }
        return false;
    }
    inline const char* AnimationLoopModeName(AnimationLoopMode mode) {
        switch (mode) {
            case AnimationLoopMode::Once: return "Once";
            case AnimationLoopMode::Loop: return "Loop";
            case AnimationLoopMode::PingPong: return "PingPong";
        }
        return "";
    }
    inline bool ParseAnimationLoopMode(const std::string& name,
                                       AnimationLoopMode& out) {
        if (name == "Once") { out = AnimationLoopMode::Once; return true; }
        if (name == "Loop") { out = AnimationLoopMode::Loop; return true; }
        if (name == "PingPong") { out = AnimationLoopMode::PingPong; return true; }
        return false;
    }
    inline const char* TangentModeName(EditorAnimationTangentMode mode) {
        switch (mode) {
            case EditorAnimationTangentMode::Auto: return "Auto";
            case EditorAnimationTangentMode::Free: return "Free";
            case EditorAnimationTangentMode::Linear: return "Linear";
            case EditorAnimationTangentMode::Stepped: return "Stepped";
            case EditorAnimationTangentMode::Constant: return "Constant";
        }
        return "";
    }
    inline bool ParseTangentMode(const std::string& name,
                                 EditorAnimationTangentMode& out) {
        if (name == "Auto") { out = EditorAnimationTangentMode::Auto; return true; }
        if (name == "Free") { out = EditorAnimationTangentMode::Free; return true; }
        if (name == "Linear") { out = EditorAnimationTangentMode::Linear; return true; }
        if (name == "Stepped") { out = EditorAnimationTangentMode::Stepped; return true; }
        if (name == "Constant") { out = EditorAnimationTangentMode::Constant; return true; }
        return false;
    }

    inline bool SerializeEditorAnimationTimelineToJson(
        const EditorAnimationTimeline& timeline, nlohmann::json& outJson) {
        if (!timeline.IsValid()) return false;
        nlohmann::json json = nlohmann::json::object();
        json["version"] = 1;
        json["name"] = timeline.name;
        json["duration"] = timeline.duration;
        json["frameRate"] = timeline.frameRate;
        json["loopMode"] = AnimationLoopModeName(timeline.loopMode);
        json["nextTrackId"] = timeline.nextTrackId;
        json["nextKeyframeId"] = timeline.nextKeyframeId;
        json["nextMarkerId"] = timeline.nextMarkerId;
        json["nextRangeId"] = timeline.nextRangeId;
        json["nextEventId"] = timeline.nextEventId;

        nlohmann::json tracks = nlohmann::json::array();
        for (const EditorAnimationTrack& track : timeline.tracks) {
            nlohmann::json entry = nlohmann::json::object();
            entry["id"] = track.id;
            entry["name"] = track.name;
            entry["targetPath"] = track.targetPath;
            entry["property"] = track.property;
            entry["type"] = AnimationPropertyTypeName(track.type);
            entry["interpolation"] = AnimationInterpolationName(track.interpolation);
            entry["muted"] = track.muted;
            entry["solo"] = track.solo;
            entry["locked"] = track.locked;
            entry["color"] = track.color;
            entry["minValue"] = track.minValue;
            entry["maxValue"] = track.maxValue;
            nlohmann::json keys = nlohmann::json::array();
            for (const EditorAnimationKeyframe& key : track.keyframes) {
                nlohmann::json k = nlohmann::json::object();
                k["id"] = key.id;
                k["time"] = key.time;
                k["value"] = nlohmann::json::array(
                    {key.value[0], key.value[1], key.value[2], key.value[3]});
                k["inTangent"] = nlohmann::json::array(
                    {key.inTangent[0], key.inTangent[1], key.inTangent[2],
                     key.inTangent[3]});
                k["outTangent"] = nlohmann::json::array(
                    {key.outTangent[0], key.outTangent[1], key.outTangent[2],
                     key.outTangent[3]});
                k["inMode"] = TangentModeName(key.inMode);
                k["outMode"] = TangentModeName(key.outMode);
                k["selected"] = key.selected;
                k["dimension"] = key.dimension;
                keys.push_back(std::move(k));
            }
            entry["keyframes"] = std::move(keys);
            tracks.push_back(std::move(entry));
        }
        json["tracks"] = std::move(tracks);

        nlohmann::json markers = nlohmann::json::array();
        for (const EditorAnimationMarker& marker : timeline.markers) {
            nlohmann::json m = nlohmann::json::object();
            m["id"] = marker.id;
            m["time"] = marker.time;
            m["name"] = marker.name;
            m["color"] = marker.color;
            markers.push_back(std::move(m));
        }
        json["markers"] = std::move(markers);

        nlohmann::json ranges = nlohmann::json::array();
        for (const EditorAnimationRange& range : timeline.ranges) {
            nlohmann::json r = nlohmann::json::object();
            r["id"] = range.id;
            r["startTime"] = range.startTime;
            r["endTime"] = range.endTime;
            r["name"] = range.name;
            ranges.push_back(std::move(r));
        }
        json["ranges"] = std::move(ranges);

        nlohmann::json events = nlohmann::json::array();
        for (const EditorAnimationEvent& event : timeline.events) {
            nlohmann::json e = nlohmann::json::object();
            e["id"] = event.id;
            e["time"] = event.time;
            e["name"] = event.name;
            e["payload"] = event.payload;
            events.push_back(std::move(e));
        }
        json["events"] = std::move(events);
        outJson = std::move(json);
        return true;
    }

    namespace Detail {
        inline bool ReadFloat(const nlohmann::json& parent, const char* key,
                              float32& out) {
            if (!parent.contains(key) || !parent[key].is_number()) return false;
            out = parent[key].get<float32>();
            return std::isfinite(out);
        }
        inline bool ReadUint(const nlohmann::json& parent, const char* key,
                             uint32& out) {
            if (!parent.contains(key) || !parent[key].is_number_unsigned())
                return false;
            out = parent[key].get<uint32>();
            return true;
        }
        inline bool ReadBool(const nlohmann::json& parent, const char* key,
                             bool& out) {
            if (!parent.contains(key) || !parent[key].is_boolean()) return false;
            out = parent[key].get<bool>();
            return true;
        }
        inline bool ReadString(const nlohmann::json& parent, const char* key,
                               std::string& out) {
            if (!parent.contains(key) || !parent[key].is_string()) return false;
            out = parent[key].get<std::string>();
            return true;
        }
        inline bool ReadFloatArray4(const nlohmann::json& parent,
                                    const char* key,
                                    std::array<float32, 4>& out) {
            if (!parent.contains(key) || !parent[key].is_array() ||
                parent[key].size() != 4)
                return false;
            for (size_t i = 0; i < 4; ++i) {
                if (!parent[key][i].is_number()) return false;
                out[i] = parent[key][i].get<float32>();
                if (!std::isfinite(out[i])) return false;
            }
            return true;
        }
    } // namespace Detail

    inline bool DeserializeEditorAnimationTimelineFromJson(
        const nlohmann::json& json, EditorAnimationTimeline& outTimeline) {
        if (!json.is_object()) return false;
        if (!json.contains("version") || !json["version"].is_number_integer() ||
            json["version"].get<int>() != 1)
            return false;

        EditorAnimationTimeline timeline;
        if (!Detail::ReadString(json, "name", timeline.name)) return false;
        if (!Detail::ReadFloat(json, "duration", timeline.duration)) return false;
        if (!Detail::ReadFloat(json, "frameRate", timeline.frameRate)) return false;
        std::string loopModeName;
        if (!Detail::ReadString(json, "loopMode", loopModeName)) return false;
        if (!ParseAnimationLoopMode(loopModeName, timeline.loopMode)) return false;
        if (!Detail::ReadUint(json, "nextTrackId", timeline.nextTrackId)) return false;
        if (!Detail::ReadUint(json, "nextKeyframeId", timeline.nextKeyframeId))
            return false;
        if (!Detail::ReadUint(json, "nextMarkerId", timeline.nextMarkerId)) return false;
        if (!Detail::ReadUint(json, "nextRangeId", timeline.nextRangeId)) return false;
        if (!Detail::ReadUint(json, "nextEventId", timeline.nextEventId)) return false;
        if (!json.contains("tracks") || !json["tracks"].is_array()) return false;
        if (!json.contains("markers") || !json["markers"].is_array()) return false;
        if (!json.contains("ranges") || !json["ranges"].is_array()) return false;
        if (!json.contains("events") || !json["events"].is_array()) return false;

        for (const nlohmann::json& trackJson : json["tracks"]) {
            if (!trackJson.is_object()) return false;
            EditorAnimationTrack track;
            if (!Detail::ReadUint(trackJson, "id", track.id)) return false;
            if (!Detail::ReadString(trackJson, "name", track.name)) return false;
            if (!Detail::ReadString(trackJson, "targetPath", track.targetPath))
                return false;
            if (!Detail::ReadString(trackJson, "property", track.property))
                return false;
            std::string typeName;
            if (!Detail::ReadString(trackJson, "type", typeName)) return false;
            if (!ParseAnimationPropertyType(typeName, track.type)) return false;
            std::string interpName;
            if (!Detail::ReadString(trackJson, "interpolation", interpName))
                return false;
            if (!ParseAnimationInterpolation(interpName, track.interpolation))
                return false;
            if (!Detail::ReadBool(trackJson, "muted", track.muted)) return false;
            if (!Detail::ReadBool(trackJson, "solo", track.solo)) return false;
            if (!Detail::ReadBool(trackJson, "locked", track.locked)) return false;
            if (!Detail::ReadUint(trackJson, "color", track.color)) return false;
            if (!Detail::ReadFloat(trackJson, "minValue", track.minValue))
                return false;
            if (!Detail::ReadFloat(trackJson, "maxValue", track.maxValue))
                return false;
            if (!trackJson.contains("keyframes") ||
                !trackJson["keyframes"].is_array())
                return false;
            for (const nlohmann::json& keyJson : trackJson["keyframes"]) {
                if (!keyJson.is_object()) return false;
                EditorAnimationKeyframe key;
                if (!Detail::ReadUint(keyJson, "id", key.id)) return false;
                if (!Detail::ReadFloat(keyJson, "time", key.time)) return false;
                if (!Detail::ReadFloatArray4(keyJson, "value", key.value))
                    return false;
                if (!Detail::ReadFloatArray4(keyJson, "inTangent", key.inTangent))
                    return false;
                if (!Detail::ReadFloatArray4(keyJson, "outTangent", key.outTangent))
                    return false;
                std::string inModeName;
                if (!Detail::ReadString(keyJson, "inMode", inModeName)) return false;
                if (!ParseTangentMode(inModeName, key.inMode)) return false;
                std::string outModeName;
                if (!Detail::ReadString(keyJson, "outMode", outModeName))
                    return false;
                if (!ParseTangentMode(outModeName, key.outMode)) return false;
                if (!Detail::ReadBool(keyJson, "selected", key.selected))
                    return false;
                uint32 dimension = 0;
                if (!Detail::ReadUint(keyJson, "dimension", dimension) ||
                    dimension < 1 || dimension > 4)
                    return false;
                key.dimension = static_cast<uint8>(dimension);
                track.keyframes.push_back(key);
            }
            SortEditorAnimationTrackKeyframes(track);
            timeline.tracks.push_back(track);
        }

        for (const nlohmann::json& markerJson : json["markers"]) {
            if (!markerJson.is_object()) return false;
            EditorAnimationMarker marker;
            if (!Detail::ReadUint(markerJson, "id", marker.id)) return false;
            if (!Detail::ReadFloat(markerJson, "time", marker.time)) return false;
            if (!Detail::ReadString(markerJson, "name", marker.name)) return false;
            if (!Detail::ReadUint(markerJson, "color", marker.color)) return false;
            timeline.markers.push_back(marker);
        }
        for (const nlohmann::json& rangeJson : json["ranges"]) {
            if (!rangeJson.is_object()) return false;
            EditorAnimationRange range;
            if (!Detail::ReadUint(rangeJson, "id", range.id)) return false;
            if (!Detail::ReadFloat(rangeJson, "startTime", range.startTime))
                return false;
            if (!Detail::ReadFloat(rangeJson, "endTime", range.endTime))
                return false;
            if (!Detail::ReadString(rangeJson, "name", range.name)) return false;
            timeline.ranges.push_back(range);
        }
        for (const nlohmann::json& eventJson : json["events"]) {
            if (!eventJson.is_object()) return false;
            EditorAnimationEvent event;
            if (!Detail::ReadUint(eventJson, "id", event.id)) return false;
            if (!Detail::ReadFloat(eventJson, "time", event.time)) return false;
            if (!Detail::ReadString(eventJson, "name", event.name)) return false;
            if (!Detail::ReadString(eventJson, "payload", event.payload))
                return false;
            timeline.events.push_back(event);
        }

        if (!timeline.IsValid()) return false;
        outTimeline = timeline;
        return true;
    }

    inline bool SaveEditorAnimationTimelineToFile(
        const EditorAnimationTimeline& timeline, const std::string& path) {
        nlohmann::json json;
        if (!SerializeEditorAnimationTimelineToJson(timeline, json)) return false;
        std::ofstream output(path, std::ios::trunc);
        if (!output) return false;
        output << json.dump(2);
        return output.good();
    }

    inline bool LoadEditorAnimationTimelineFromFile(
        const std::string& path, EditorAnimationTimeline& outTimeline) {
        std::ifstream input(path);
        if (!input) return false;
        nlohmann::json json;
        try {
            input >> json;
        } catch (...) {
            return false;
        }
        EditorAnimationTimeline timeline;
        if (!DeserializeEditorAnimationTimelineFromJson(json, timeline))
            return false;
        outTimeline = timeline;
        return true;
    }

} // namespace Animation
} // namespace Engine
