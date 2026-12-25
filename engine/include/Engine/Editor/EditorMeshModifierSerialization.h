#pragma once

/**
 * @file EditorMeshModifierSerialization.h
 * @brief Deterministic JSON/file persistence for mesh modifier stacks (9.450).
 *
 * Schema version 1 with stable field ordering and string type names.
 * Serialization validates the stack first; deserialization is strict (wrong
 * types, unknown kinds, non-finite/out-of-range values or invalid stack
 * entries are rejected without touching the output stack).
 */

#include "Engine/Editor/EditorMeshEdit.h"

#include <nlohmann/json_fwd.hpp>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace Engine {

const char* MeshModifierTypeName(MeshModifierType type);

bool ParseMeshModifierType(const std::string& name, MeshModifierType& outType);

bool ValidateMeshModifier(const MeshModifier& modifier);

bool ValidateMeshModifierStack( const std::vector<MeshModifier>& stack);

bool SerializeMeshModifierStackToJson( const std::vector<MeshModifier>& stack, nlohmann::json& outJson);


bool DeserializeMeshModifierStackFromJson( const nlohmann::json& json, std::vector<MeshModifier>& outStack);

bool SaveMeshModifierStackToFile( const std::vector<MeshModifier>& stack, const std::string& path);

bool LoadMeshModifierStackFromFile( const std::string& path, std::vector<MeshModifier>& outStack);

bool SerializeMeshModifierStackToJson( const MeshModifierStack& stack, nlohmann::json& outJson);

bool DeserializeMeshModifierStackFromJson( const nlohmann::json& json, MeshModifierStack& outStack);

bool SaveMeshModifierStackToFile(const MeshModifierStack& stack, const std::string& path);

bool LoadMeshModifierStackFromFile(const std::string& path, MeshModifierStack& outStack);

} // namespace Engine
