#pragma once

/**
 * @file EditorRigSkinSerialization.h
 * @brief Serialization and pose deformation helpers (9.432).
 */

#include "Engine/Editor/Rig/EditorRigHierarchy.h"
#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace Engine {
namespace Rig {

    inline bool SerializeRigHierarchyToJson(const EditorRigHierarchy& rig,
                                            nlohmann::json& outJson) {
        if (!rig.IsValid() && !rig.bones.empty()) return false;
        nlohmann::json json = nlohmann::json::object();
        json["version"] = 1;
        json["name"] = rig.name;
        json["nextBoneId"] = rig.nextBoneId;
        nlohmann::json bones = nlohmann::json::array();
        for (const EditorRigBone& bone : rig.bones) {
            nlohmann::json entry = nlohmann::json::object();
            entry["id"] = bone.id;
            entry["name"] = bone.name;
            entry["parentIndex"] = bone.parentIndex;
            entry["bind"] = nlohmann::json::array(
                {bone.bindLocal.translation.x, bone.bindLocal.translation.y,
                 bone.bindLocal.translation.z, bone.bindLocal.rotation.x,
                 bone.bindLocal.rotation.y, bone.bindLocal.rotation.z,
                 bone.bindLocal.scale.x, bone.bindLocal.scale.y,
                 bone.bindLocal.scale.z});
            entry["pose"] = nlohmann::json::array(
                {bone.localPose.translation.x, bone.localPose.translation.y,
                 bone.localPose.translation.z, bone.localPose.rotation.x,
                 bone.localPose.rotation.y, bone.localPose.rotation.z,
                 bone.localPose.scale.x, bone.localPose.scale.y,
                 bone.localPose.scale.z});
            entry["enabled"] = bone.enabled;
            bones.push_back(std::move(entry));
        }
        json["bones"] = std::move(bones);
        outJson = std::move(json);
        return true;
    }

    inline bool DeserializeRigHierarchyFromJson(const nlohmann::json& json,
                                               EditorRigHierarchy& outRig) {
        if (!json.is_object() || !json.contains("version") ||
            !json["version"].is_number_integer() ||
            json["version"].get<int>() != 1)
            return false;
        EditorRigHierarchy rig;
        if (!json.contains("name") || !json["name"].is_string()) return false;
        rig.name = json["name"].get<std::string>();
        if (!json.contains("nextBoneId") || !json["nextBoneId"].is_number_unsigned())
            return false;
        rig.nextBoneId = json["nextBoneId"].get<uint32>();
        if (!json.contains("bones") || !json["bones"].is_array()) return false;
        for (const nlohmann::json& boneJson : json["bones"]) {
            if (!boneJson.is_object()) return false;
            EditorRigBone bone;
            if (!boneJson.contains("id") || !boneJson["id"].is_number_unsigned())
                return false;
            bone.id = boneJson["id"].get<uint32>();
            if (!boneJson.contains("name") || !boneJson["name"].is_string())
                return false;
            bone.name = boneJson["name"].get<std::string>();
            if (!boneJson.contains("parentIndex") ||
                !boneJson["parentIndex"].is_number_integer())
                return false;
            bone.parentIndex = boneJson["parentIndex"].get<int32>();
            if (!boneJson.contains("bind") || !boneJson["bind"].is_array() ||
                boneJson["bind"].size() != 9)
                return false;
            for (size_t i = 0; i < 9; ++i)
                if (!boneJson["bind"][i].is_number()) return false;
            bone.bindLocal.translation = Vec3(
                boneJson["bind"][0].get<float>(), boneJson["bind"][1].get<float>(),
                boneJson["bind"][2].get<float>());
            bone.bindLocal.rotation = Vec3(
                boneJson["bind"][3].get<float>(), boneJson["bind"][4].get<float>(),
                boneJson["bind"][5].get<float>());
            bone.bindLocal.scale = Vec3(
                boneJson["bind"][6].get<float>(), boneJson["bind"][7].get<float>(),
                boneJson["bind"][8].get<float>());
            if (!boneJson.contains("pose") || !boneJson["pose"].is_array() ||
                boneJson["pose"].size() != 9)
                return false;
            for (size_t i = 0; i < 9; ++i)
                if (!boneJson["pose"][i].is_number()) return false;
            bone.localPose.translation = Vec3(
                boneJson["pose"][0].get<float>(), boneJson["pose"][1].get<float>(),
                boneJson["pose"][2].get<float>());
            bone.localPose.rotation = Vec3(
                boneJson["pose"][3].get<float>(), boneJson["pose"][4].get<float>(),
                boneJson["pose"][5].get<float>());
            bone.localPose.scale = Vec3(
                boneJson["pose"][6].get<float>(), boneJson["pose"][7].get<float>(),
                boneJson["pose"][8].get<float>());
            if (!boneJson.contains("enabled") || !boneJson["enabled"].is_boolean())
                return false;
            bone.enabled = boneJson["enabled"].get<bool>();
            if (!bone.IsValid()) return false;
            rig.bones.push_back(bone);
        }
        if (!rig.IsValid() && !rig.bones.empty()) return false;
        outRig = rig;
        return true;
    }

    inline bool SaveRigHierarchyToFile(const EditorRigHierarchy& rig,
                                       const std::string& path) {
        nlohmann::json json;
        if (!SerializeRigHierarchyToJson(rig, json)) return false;
        std::ofstream output(path, std::ios::trunc);
        if (!output) return false;
        output << json.dump(2);
        return output.good();
    }
    inline bool LoadRigHierarchyFromFile(const std::string& path,
                                         EditorRigHierarchy& outRig) {
        std::ifstream input(path);
        if (!input) return false;
        nlohmann::json json;
        try { input >> json; } catch (...) { return false; }
        return DeserializeRigHierarchyFromJson(json, outRig);
    }

    inline bool SerializeSkinWeightsToJson(const EditorSkinWeightDocument& doc,
                                           nlohmann::json& outJson) {
        if (!doc.IsValid()) return false;
        nlohmann::json json = nlohmann::json::object();
        json["version"] = 1;
        json["boneCount"] = doc.boneCount;
        nlohmann::json positions = nlohmann::json::array();
        for (const Vec3& p : doc.vertexPositions)
            positions.push_back(nlohmann::json::array({p.x, p.y, p.z}));
        json["vertexPositions"] = std::move(positions);
        nlohmann::json indices = nlohmann::json::array();
        for (const auto& arr : doc.boneIndices)
            indices.push_back(nlohmann::json::array({arr[0], arr[1], arr[2], arr[3]}));
        json["boneIndices"] = std::move(indices);
        nlohmann::json weights = nlohmann::json::array();
        for (const auto& arr : doc.weights)
            weights.push_back(nlohmann::json::array({arr[0], arr[1], arr[2], arr[3]}));
        json["weights"] = std::move(weights);
        outJson = std::move(json);
        return true;
    }
    inline bool DeserializeSkinWeightsFromJson(const nlohmann::json& json,
                                              EditorSkinWeightDocument& outDoc) {
        if (!json.is_object() || !json.contains("version") ||
            !json["version"].is_number_integer() ||
            json["version"].get<int>() != 1)
            return false;
        EditorSkinWeightDocument doc;
        if (!json.contains("boneCount") || !json["boneCount"].is_number_unsigned())
            return false;
        doc.boneCount = json["boneCount"].get<uint32>();
        if (!json.contains("vertexPositions") || !json["vertexPositions"].is_array())
            return false;
        for (const nlohmann::json& p : json["vertexPositions"]) {
            if (!p.is_array() || p.size() != 3) return false;
            for (size_t i = 0; i < 3; ++i) if (!p[i].is_number()) return false;
            doc.vertexPositions.push_back(Vec3(p[0].get<float>(), p[1].get<float>(),
                                             p[2].get<float>()));
        }
        if (!json.contains("boneIndices") || !json["boneIndices"].is_array() ||
            json["boneIndices"].size() != doc.vertexPositions.size())
            return false;
        for (const nlohmann::json& arr : json["boneIndices"]) {
            if (!arr.is_array() || arr.size() != 4) return false;
            std::array<uint32, 4> values{};
            for (size_t i = 0; i < 4; ++i) {
                if (!arr[i].is_number_unsigned()) return false;
                values[i] = arr[i].get<uint32>();
            }
            doc.boneIndices.push_back(values);
        }
        if (!json.contains("weights") || !json["weights"].is_array() ||
            json["weights"].size() != doc.vertexPositions.size())
            return false;
        for (const nlohmann::json& arr : json["weights"]) {
            if (!arr.is_array() || arr.size() != 4) return false;
            std::array<float32, 4> values{};
            for (size_t i = 0; i < 4; ++i) {
                if (!arr[i].is_number()) return false;
                values[i] = arr[i].get<float>();
                if (!std::isfinite(values[i])) return false;
            }
            doc.weights.push_back(values);
        }
        if (!doc.IsValid()) return false;
        outDoc = doc;
        return true;
    }

    inline bool SaveSkinWeightsToFile(const EditorSkinWeightDocument& doc,
                                      const std::string& path) {
        nlohmann::json json;
        if (!SerializeSkinWeightsToJson(doc, json)) return false;
        std::ofstream output(path, std::ios::trunc);
        if (!output) return false;
        output << json.dump(2);
        return output.good();
    }

    inline bool LoadSkinWeightsFromFile(const std::string& path,
                                        EditorSkinWeightDocument& outDoc) {
        std::ifstream input(path);
        if (!input) return false;
        nlohmann::json json;
        try {
            input >> json;
        } catch (...) {
            return false;
        }
        EditorSkinWeightDocument doc;
        if (!DeserializeSkinWeightsFromJson(json, doc)) return false;
        outDoc = doc;
        return true;
    }

    inline std::vector<Vec3> DeformSkinnedPositions(
        const EditorSkinWeightDocument& doc,
        const std::vector<Vec3>& boneWorldTranslations) {
        std::vector<Vec3> result(doc.vertexPositions.size(), Vec3(0, 0, 0));
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            Vec3 deformed{0, 0, 0};
            float32 total = 0.0f;
            for (int s = 0; s < 4; ++s) {
                const uint32 bone = doc.boneIndices[v][s];
                const float32 w = doc.weights[v][s];
                if (w <= 0.0f) continue;
                if (bone >= boneWorldTranslations.size()) continue;
                deformed += boneWorldTranslations[bone] * w;
                total += w;
            }
            if (total > 0.0f) result[v] = deformed;
            else result[v] = doc.vertexPositions[v];
        }
        return result;
    }

} // namespace Rig
} // namespace Engine
