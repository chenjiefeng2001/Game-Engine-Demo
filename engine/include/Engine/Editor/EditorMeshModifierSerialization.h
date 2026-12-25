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

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace Engine {

    inline const char* MeshModifierTypeName(MeshModifierType type) {
        switch (type) {
            case MeshModifierType::Subdivide: return "Subdivide";
            case MeshModifierType::WeldByDistance: return "WeldByDistance";
            case MeshModifierType::FlipFaces: return "FlipFaces";
            case MeshModifierType::BoxProjectUvs: return "BoxProjectUvs";
            case MeshModifierType::Mirror: return "Mirror";
            case MeshModifierType::Array: return "Array";
            case MeshModifierType::Bevel: return "Bevel";
            case MeshModifierType::Smooth: return "Smooth";
            case MeshModifierType::Inflate: return "Inflate";
            case MeshModifierType::FillHoles: return "FillHoles";
            case MeshModifierType::Poke: return "Poke";
            case MeshModifierType::Solidify: return "Solidify";
            case MeshModifierType::Twist: return "Twist";
            case MeshModifierType::Taper: return "Taper";
            case MeshModifierType::RadialArray: return "RadialArray";
            case MeshModifierType::Bend: return "Bend";
            case MeshModifierType::Decimate: return "Decimate";
            case MeshModifierType::SubdivisionSurface:
                return "SubdivisionSurface";
            case MeshModifierType::Cast: return "Cast";
            case MeshModifierType::Shear: return "Shear";
            case MeshModifierType::Displace: return "Displace";
            case MeshModifierType::Screw: return "Screw";
            case MeshModifierType::EdgeSplit: return "EdgeSplit";
            case MeshModifierType::ConvexHull: return "ConvexHull";
        }
        return "";
    }

    inline bool ParseMeshModifierType(const std::string& name,
                                      MeshModifierType& outType) {
        for (uint32 i = 0;
             i <= static_cast<uint32>(MeshModifierType::ConvexHull); ++i) {
            const MeshModifierType type = static_cast<MeshModifierType>(i);
            if (name == MeshModifierTypeName(type)) {
                outType = type;
                return true;
            }
        }
        return false;
    }

    inline bool ValidateMeshModifier(const MeshModifier& modifier) {
        if (!IsValidMeshModifierType(modifier.type) ||
            !std::isfinite(modifier.amount) || modifier.axis < 0 ||
            modifier.axis > 2 || modifier.count == 0u ||
            modifier.count > 256u || modifier.segments == 0u ||
            modifier.segments > 16u || !std::isfinite(modifier.frequency) ||
            modifier.frequency <= 0.0f ||
            !std::isfinite(modifier.screwOffset))
            return false;
        switch (modifier.type) {
            case MeshModifierType::WeldByDistance:
            case MeshModifierType::BoxProjectUvs:
                return modifier.amount > 0.0f;
            case MeshModifierType::Mirror:
                return modifier.amount >= 0.0f;
            case MeshModifierType::Bevel:
                return modifier.amount > 0.0f && modifier.amount < 1.0f;
            case MeshModifierType::Smooth:
                return modifier.amount > 0.0f && modifier.amount <= 1.0f;
            case MeshModifierType::Inflate:
                return modifier.amount != 0.0f;
            case MeshModifierType::Solidify:
                return modifier.amount > 0.0f;
            case MeshModifierType::Twist:
                return modifier.amount != 0.0f;
            case MeshModifierType::Taper:
                return modifier.amount > 0.0f && modifier.amount != 1.0f;
            case MeshModifierType::RadialArray:
                return modifier.amount != 0.0f;
            case MeshModifierType::Bend:
                return modifier.amount != 0.0f;
            case MeshModifierType::Decimate:
                return modifier.amount > 0.0f;
            case MeshModifierType::SubdivisionSurface:
                return modifier.segments >= 1u && modifier.segments <= 4u;
            case MeshModifierType::Cast:
                return modifier.amount > 0.0f && modifier.amount <= 1.0f;
            case MeshModifierType::Shear:
                return modifier.amount != 0.0f;
            case MeshModifierType::Displace:
                return modifier.amount != 0.0f;
            case MeshModifierType::Screw:
                return modifier.amount != 0.0f ||
                       modifier.screwOffset != 0.0f;
            case MeshModifierType::EdgeSplit:
                return modifier.amount >= 0.0f &&
                       modifier.amount <= 180.0f;
            case MeshModifierType::ConvexHull:
                return true;
            case MeshModifierType::Subdivide:
            case MeshModifierType::FlipFaces:
            case MeshModifierType::Array:
            case MeshModifierType::FillHoles:
            case MeshModifierType::Poke:
                return true;
        }
        return false;
    }

    inline bool ValidateMeshModifierStack(
        const std::vector<MeshModifier>& stack) {
        for (const MeshModifier& modifier : stack) {
            if (!ValidateMeshModifier(modifier)) return false;
        }
        return true;
    }

    inline bool SerializeMeshModifierStackToJson(
        const std::vector<MeshModifier>& stack, nlohmann::json& outJson) {
        if (!ValidateMeshModifierStack(stack)) return false;
        nlohmann::json json = nlohmann::json::object();
        json["version"] = 1;
        nlohmann::json modifiers = nlohmann::json::array();
        for (const MeshModifier& modifier : stack) {
            nlohmann::json entry = nlohmann::json::object();
            entry["type"] = MeshModifierTypeName(modifier.type);
            entry["enabled"] = modifier.enabled;
            entry["amount"] = modifier.amount;
            entry["axis"] = modifier.axis;
            entry["count"] = modifier.count;
            entry["segments"] = modifier.segments;
            entry["frequency"] = modifier.frequency;
            entry["screwOffset"] = modifier.screwOffset;
            modifiers.push_back(std::move(entry));
        }
        json["modifiers"] = std::move(modifiers);
        outJson = std::move(json);
        return true;
    }

    namespace MeshModifierSerializationDetail {
        inline bool ReadInteger(const nlohmann::json& object, const char* key,
                                int64& out) {
            if (!object.contains(key)) return false;
            const nlohmann::json& value = object[key];
            if (!value.is_number_integer() && !value.is_number_unsigned())
                return false;
            const int64 parsed = value.get<int64>();
            out = parsed;
            return true;
        }
    } // namespace MeshModifierSerializationDetail

    inline bool DeserializeMeshModifierStackFromJson(
        const nlohmann::json& json, std::vector<MeshModifier>& outStack) {
        if (!json.is_object() || !json.contains("version") ||
            !json["version"].is_number_integer() ||
            json["version"].get<int>() != 1)
            return false;
        if (!json.contains("modifiers") || !json["modifiers"].is_array())
            return false;
        std::vector<MeshModifier> stack;
        for (const nlohmann::json& entry : json["modifiers"]) {
            if (!entry.is_object()) return false;
            if (!entry.contains("type") || !entry["type"].is_string())
                return false;
            MeshModifier modifier;
            if (!ParseMeshModifierType(entry["type"].get<std::string>(),
                                       modifier.type))
                return false;
            if (!entry.contains("enabled") || !entry["enabled"].is_boolean())
                return false;
            modifier.enabled = entry["enabled"].get<bool>();
            if (!entry.contains("amount") || !entry["amount"].is_number())
                return false;
            modifier.amount = entry["amount"].get<float32>();
            if (!std::isfinite(modifier.amount)) return false;
            if (entry.contains("frequency")) {
                if (!entry["frequency"].is_number()) return false;
                modifier.frequency = entry["frequency"].get<float32>();
                if (!std::isfinite(modifier.frequency) ||
                    modifier.frequency <= 0.0f)
                    return false;
            }
            if (entry.contains("screwOffset")) {
                if (!entry["screwOffset"].is_number()) return false;
                modifier.screwOffset = entry["screwOffset"].get<float32>();
                if (!std::isfinite(modifier.screwOffset)) return false;
            }
            int64 axis = 0;
            int64 count = 0;
            int64 segments = 0;
            if (!MeshModifierSerializationDetail::ReadInteger(entry, "axis",
                                                              axis) ||
                axis < 0 || axis > 2)
                return false;
            if (!MeshModifierSerializationDetail::ReadInteger(entry, "count",
                                                              count) ||
                count < 1 || count > 256)
                return false;
            if (!MeshModifierSerializationDetail::ReadInteger(
                    entry, "segments", segments) ||
                segments < 1 || segments > 16)
                return false;
            modifier.axis = static_cast<int32>(axis);
            modifier.count = static_cast<uint32>(count);
            modifier.segments = static_cast<uint32>(segments);
            if (!ValidateMeshModifier(modifier)) return false;
            stack.push_back(modifier);
        }
        if (!ValidateMeshModifierStack(stack)) return false;
        outStack = std::move(stack);
        return true;
    }

    inline bool SaveMeshModifierStackToFile(
        const std::vector<MeshModifier>& stack, const std::string& path) {
        nlohmann::json json;
        if (!SerializeMeshModifierStackToJson(stack, json)) return false;
        std::ofstream output(path, std::ios::trunc);
        if (!output) return false;
        output << json.dump(2);
        return output.good();
    }

    inline bool LoadMeshModifierStackFromFile(
        const std::string& path, std::vector<MeshModifier>& outStack) {
        std::ifstream input(path);
        if (!input) return false;
        nlohmann::json json;
        try {
            input >> json;
        } catch (...) {
            return false;
        }
        std::vector<MeshModifier> stack;
        if (!DeserializeMeshModifierStackFromJson(json, stack)) return false;
        outStack = std::move(stack);
        return true;
    }

    inline bool SerializeMeshModifierStackToJson(
        const MeshModifierStack& stack, nlohmann::json& outJson) {
        return SerializeMeshModifierStackToJson(stack.modifiers, outJson);
    }

    inline bool DeserializeMeshModifierStackFromJson(
        const nlohmann::json& json, MeshModifierStack& outStack) {
        std::vector<MeshModifier> modifiers;
        if (!DeserializeMeshModifierStackFromJson(json, modifiers))
            return false;
        outStack.modifiers = std::move(modifiers);
        return true;
    }

    inline bool SaveMeshModifierStackToFile(const MeshModifierStack& stack,
                                            const std::string& path) {
        return SaveMeshModifierStackToFile(stack.modifiers, path);
    }

    inline bool LoadMeshModifierStackFromFile(const std::string& path,
                                              MeshModifierStack& outStack) {
        std::vector<MeshModifier> modifiers;
        if (!LoadMeshModifierStackFromFile(path, modifiers)) return false;
        outStack.modifiers = std::move(modifiers);
        return true;
    }

} // namespace Engine
