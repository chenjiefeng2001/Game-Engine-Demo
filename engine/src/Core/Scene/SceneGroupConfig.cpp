#include "Engine/Core/Scene/SceneTypes.h"
#include "Engine/Core/Log.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <sstream>

namespace Engine {

    // ═══════════════════════════════════════════════════════════════
    // SceneGroupConfig 实现
    // ═══════════════════════════════════════════════════════════════

    bool SceneGroupConfig::TryLoadFromJson(const std::string& jsonContent,
                                           SceneGroupConfig& outConfig,
                                           std::string* outError) {
        auto fail = [&](const std::string& message) {
            if (outError) *outError = message;
            return false;
        };
        try {
            nlohmann::json root = nlohmann::json::parse(jsonContent);
            const nlohmann::json* groupsArray = nullptr;
            if (root.is_array()) {
                groupsArray = &root;
            } else if (root.is_object() && root.contains("groups") &&
                       root["groups"].is_array()) {
                groupsArray = &root["groups"];
            } else {
                return fail("expected a JSON array or an object with a 'groups' array");
            }

            SceneGroupConfig config;
            size_t index = 0;
            for (const auto& groupJson : *groupsArray) {
                const std::string prefix =
                    "groups[" + std::to_string(index) + "]";
                if (!groupJson.is_object())
                    return fail(prefix + " must be an object");
                SceneGroup group;
                auto it = groupJson.find("groupName");
                if (it == groupJson.end() || !it->is_string())
                    return fail(prefix + ".groupName must be a string");
                group.groupName = it->get<std::string>();
                it = groupJson.find("masterScene");
                if (it == groupJson.end() || !it->is_string())
                    return fail(prefix + ".masterScene must be a string");
                group.masterScene = it->get<std::string>();
                it = groupJson.find("description");
                if (it != groupJson.end()) {
                    if (!it->is_string())
                        return fail(prefix + ".description must be a string");
                    group.description = it->get<std::string>();
                }
                it = groupJson.find("boundingRadius");
                if (it != groupJson.end()) {
                    if (!it->is_number())
                        return fail(prefix + ".boundingRadius must be a number");
                    group.boundingRadius = it->get<float>();
                }
                it = groupJson.find("isStreaming");
                if (it != groupJson.end()) {
                    if (!it->is_boolean())
                        return fail(prefix + ".isStreaming must be a boolean");
                    group.isStreaming = it->get<bool>();
                }
                it = groupJson.find("subScenes");
                if (it != groupJson.end()) {
                    if (!it->is_array())
                        return fail(prefix + ".subScenes must be an array");
                    size_t subIndex = 0;
                    for (const auto& subJson : *it) {
                        const std::string subPrefix =
                            prefix + ".subScenes[" +
                            std::to_string(subIndex) + "]";
                        if (!subJson.is_object())
                            return fail(subPrefix + " must be an object");
                        SceneGroupEntry entry;
                        auto sub = subJson.find("sceneName");
                        if (sub == subJson.end() || !sub->is_string())
                            return fail(subPrefix +
                                        ".sceneName must be a string");
                        entry.sceneName = sub->get<std::string>();
                        sub = subJson.find("required");
                        if (sub != subJson.end()) {
                            if (!sub->is_boolean())
                                return fail(subPrefix +
                                            ".required must be a boolean");
                            entry.required = sub->get<bool>();
                        }
                        sub = subJson.find("loadAsync");
                        if (sub != subJson.end()) {
                            if (!sub->is_boolean())
                                return fail(subPrefix +
                                            ".loadAsync must be a boolean");
                            entry.loadAsync = sub->get<bool>();
                        }
                        sub = subJson.find("loadPriority");
                        if (sub != subJson.end()) {
                            if (!sub->is_number_integer())
                                return fail(subPrefix +
                                            ".loadPriority must be an integer");
                            entry.loadPriority = sub->get<int32>();
                        }
                        group.subScenes.push_back(std::move(entry));
                        ++subIndex;
                    }
                }
                config.groups.push_back(std::move(group));
                ++index;
            }

            std::string error;
            if (!ValidateSceneGroups(config.groups, &error))
                return fail(error);
            outConfig = std::move(config);
            if (outError) outError->clear();
            return true;
        } catch (const nlohmann::json::exception& e) {
            return fail(std::string("JSON error: ") + e.what());
        } catch (const std::exception& e) {
            return fail(std::string("Unexpected error: ") + e.what());
        }
    }

    SceneGroupConfig SceneGroupConfig::LoadFromJson(const std::string& jsonContent) {
        SceneGroupConfig config;
        std::string error;
        if (!TryLoadFromJson(jsonContent, config, &error)) {
            ENGINE_LOG_ERROR("SceneGroupConfig",
                             "Failed to parse scene groups: {}", error);
            return SceneGroupConfig{};
        }
        ENGINE_LOG_INFO("SceneGroupConfig", "Parsed {} scene groups from JSON",
                        config.groups.size());
        return config;
    }

    SceneGroupConfig SceneGroupConfig::LoadFromFile(const std::string& filePath) {
        std::ifstream file(filePath);
        if (!file.is_open()) {
            ENGINE_LOG_ERROR("SceneGroupConfig", "Cannot open file: {}", filePath);
            return SceneGroupConfig{};
        }

        std::stringstream buffer;
        buffer << file.rdbuf();
        return LoadFromJson(buffer.str());
    }

    std::string SceneGroupConfig::ToJson() const {
        nlohmann::json root;
        nlohmann::json groupsArray = nlohmann::json::array();

        for (const auto& group : groups) {
            nlohmann::json groupJson;
            groupJson["groupName"]      = group.groupName;
            groupJson["masterScene"]    = group.masterScene;
            groupJson["description"]    = group.description;
            groupJson["boundingRadius"] = group.boundingRadius;
            groupJson["isStreaming"]    = group.isStreaming;

            nlohmann::json subArray = nlohmann::json::array();
            for (const auto& entry : group.subScenes) {
                nlohmann::json entryJson;
                entryJson["sceneName"]    = entry.sceneName;
                entryJson["required"]     = entry.required;
                entryJson["loadAsync"]    = entry.loadAsync;
                entryJson["loadPriority"] = entry.loadPriority;
                subArray.push_back(std::move(entryJson));
            }
            groupJson["subScenes"] = std::move(subArray);

            groupsArray.push_back(std::move(groupJson));
        }

        root["groups"] = std::move(groupsArray);
        return root.dump(4);
    }

    const SceneGroup* SceneGroupConfig::FindGroup(const std::string& groupName) const {
        for (const auto& group : groups) {
            if (group.groupName == groupName) {
                return &group;
            }
        }
        return nullptr;
    }

    std::vector<const SceneGroup*> SceneGroupConfig::FindGroupsForScene(
        const std::string& sceneName) const
    {
        std::vector<const SceneGroup*> result;
        for (const auto& group : groups) {
            // 检查 masterScene 或 subScenes 中是否包含该场景
            if (group.masterScene == sceneName) {
                result.push_back(&group);
                continue;
            }
            for (const auto& entry : group.subScenes) {
                if (entry.sceneName == sceneName) {
                    result.push_back(&group);
                    break;
                }
            }
        }
        return result;
    }

} // namespace Engine