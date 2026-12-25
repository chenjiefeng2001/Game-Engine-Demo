#pragma once

/**
 * @file EditorRigSkinSerialization.h
 * @brief Serialization and pose deformation helpers (9.432).
 */

#include "Engine/Editor/Rig/EditorRigHierarchy.h"
#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"

#include <nlohmann/json_fwd.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace Engine {
namespace Rig {

bool SerializeRigHierarchyToJson(const EditorRigHierarchy& rig, nlohmann::json& outJson);

bool DeserializeRigHierarchyFromJson(const nlohmann::json& json, EditorRigHierarchy& outRig);

bool SaveRigHierarchyToFile(const EditorRigHierarchy& rig, const std::string& path);
bool LoadRigHierarchyFromFile(const std::string& path, EditorRigHierarchy& outRig);

bool SerializeSkinWeightsToJson(const EditorSkinWeightDocument& doc, nlohmann::json& outJson);
bool DeserializeSkinWeightsFromJson(const nlohmann::json& json, EditorSkinWeightDocument& outDoc);

bool SaveSkinWeightsToFile(const EditorSkinWeightDocument& doc, const std::string& path);

bool LoadSkinWeightsFromFile(const std::string& path, EditorSkinWeightDocument& outDoc);

std::vector<Vec3> DeformSkinnedPositions( const EditorSkinWeightDocument& doc, const std::vector<Vec3>& boneWorldTranslations);

} // namespace Rig
} // namespace Engine
