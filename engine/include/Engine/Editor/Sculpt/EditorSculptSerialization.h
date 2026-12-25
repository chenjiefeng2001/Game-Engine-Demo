#pragma once

/**
 * @file EditorSculptSerialization.h
 * @brief Sculpt diagnostics and serialization (9.438).
 */

#include "Engine/Editor/Sculpt/EditorSculptMesh.h"

#include <nlohmann/json_fwd.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace Engine {
namespace Sculpt {

    struct SculptIssue {
        std::string code;
        std::string message;
        uint32 vertexIndex = 0;
    };

std::vector<SculptIssue> DiagnoseSculptMesh(const EditorSculptMesh& mesh);

bool SerializeSculptMeshToJson(const EditorSculptMesh& mesh, nlohmann::json& outJson);

bool DeserializeSculptMeshFromJson(const nlohmann::json& json, EditorSculptMesh& outMesh);

bool SaveSculptMeshToFile(const EditorSculptMesh& mesh, const std::string& path);
bool LoadSculptMeshFromFile(const std::string& path, EditorSculptMesh& outMesh);

} // namespace Sculpt
} // namespace Engine
