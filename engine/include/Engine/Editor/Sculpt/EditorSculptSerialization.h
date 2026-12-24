#pragma once

/**
 * @file EditorSculptSerialization.h
 * @brief Sculpt diagnostics and serialization (9.438).
 */

#include "Engine/Editor/Sculpt/EditorSculptMesh.h"

#include <nlohmann/json.hpp>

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

    inline std::vector<SculptIssue> DiagnoseSculptMesh(const EditorSculptMesh& mesh) {
        std::vector<SculptIssue> issues;
        if (mesh.vertices.empty()) {
            SculptIssue issue{"empty_mesh", "Sculpt mesh has no vertices.", 0};
            issues.push_back(issue);
        }
        if (mesh.triangles.size() % 3 != 0) {
            SculptIssue issue{"bad_triangles", "Triangle index count is not divisible by 3.", 0};
            issues.push_back(issue);
        }
        for (size_t i = 0; i < mesh.triangles.size(); ++i) {
            if (mesh.triangles[i] >= mesh.vertices.size()) {
                SculptIssue issue{"invalid_index", "Triangle references an invalid vertex.", 0};
                issues.push_back(issue);
                break;
            }
        }
        for (size_t v = 0; v < mesh.vertices.size(); ++v) {
            const SculptVertex& vertex = mesh.vertices[v];
            if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) ||
                !std::isfinite(vertex.position.z)) {
                SculptIssue issue{"nonfinite_position", "Vertex position is non-finite.", static_cast<uint32>(v)};
                issues.push_back(issue);
            }
            if (!std::isfinite(vertex.mask)) {
                SculptIssue issue{"nonfinite_mask", "Vertex mask is non-finite.", static_cast<uint32>(v)};
                issues.push_back(issue);
            }
        }
        return issues;
    }

    inline bool SerializeSculptMeshToJson(const EditorSculptMesh& mesh,
                                         nlohmann::json& outJson) {
        if (!mesh.IsValid()) return false;
        nlohmann::json json = nlohmann::json::object();
        json["version"] = 1;
        json["name"] = mesh.name;
        nlohmann::json vertices = nlohmann::json::array();
        for (const SculptVertex& v : mesh.vertices) {
            nlohmann::json entry = nlohmann::json::object();
            entry["position"] = nlohmann::json::array({v.position.x, v.position.y, v.position.z});
            entry["normal"] = nlohmann::json::array({v.normal.x, v.normal.y, v.normal.z});
            entry["mask"] = v.mask;
            entry["locked"] = v.locked;
            vertices.push_back(std::move(entry));
        }
        json["vertices"] = std::move(vertices);
        nlohmann::json triangles = nlohmann::json::array();
        for (uint32 idx : mesh.triangles) triangles.push_back(idx);
        json["triangles"] = std::move(triangles);
        outJson = std::move(json);
        return true;
    }

    inline bool DeserializeSculptMeshFromJson(const nlohmann::json& json,
                                             EditorSculptMesh& outMesh) {
        if (!json.is_object() || !json.contains("version") ||
            !json["version"].is_number_integer() || json["version"].get<int>() != 1)
            return false;
        EditorSculptMesh mesh;
        if (!json.contains("name") || !json["name"].is_string()) return false;
        mesh.name = json["name"].get<std::string>();
        if (!json.contains("vertices") || !json["vertices"].is_array()) return false;
        for (const nlohmann::json& v : json["vertices"]) {
            if (!v.is_object()) return false;
            SculptVertex vertex;
            if (!v.contains("position") || !v["position"].is_array() ||
                v["position"].size() != 3)
                return false;
            for (size_t i = 0; i < 3; ++i) if (!v["position"][i].is_number()) return false;
            vertex.position = Vec3(v["position"][0].get<float>(),
                                  v["position"][1].get<float>(),
                                  v["position"][2].get<float>());
            if (!v.contains("normal") || !v["normal"].is_array() ||
                v["normal"].size() != 3)
                return false;
            for (size_t i = 0; i < 3; ++i) if (!v["normal"][i].is_number()) return false;
            vertex.normal = Vec3(v["normal"][0].get<float>(),
                                v["normal"][1].get<float>(),
                                v["normal"][2].get<float>());
            if (!v.contains("mask") || !v["mask"].is_number()) return false;
            vertex.mask = v["mask"].get<float>();
            if (!v.contains("locked") || !v["locked"].is_boolean()) return false;
            vertex.locked = v["locked"].get<bool>();
            if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) ||
                !std::isfinite(vertex.position.z) || !std::isfinite(vertex.normal.x) ||
                !std::isfinite(vertex.normal.y) || !std::isfinite(vertex.normal.z) ||
                !std::isfinite(vertex.mask))
                return false;
            mesh.vertices.push_back(vertex);
        }
        if (!json.contains("triangles") || !json["triangles"].is_array())
            return false;
        for (const nlohmann::json& t : json["triangles"]) {
            if (!t.is_number_unsigned()) return false;
            mesh.triangles.push_back(t.get<uint32>());
        }
        if (!mesh.IsValid()) return false;
        outMesh = mesh;
        return true;
    }

    inline bool SaveSculptMeshToFile(const EditorSculptMesh& mesh,
                                     const std::string& path) {
        nlohmann::json json;
        if (!SerializeSculptMeshToJson(mesh, json)) return false;
        std::ofstream output(path, std::ios::trunc);
        if (!output) return false;
        output << json.dump(2);
        return output.good();
    }
    inline bool LoadSculptMeshFromFile(const std::string& path,
                                       EditorSculptMesh& outMesh) {
        std::ifstream input(path);
        if (!input) return false;
        nlohmann::json json;
        try { input >> json; } catch (...) { return false; }
        return DeserializeSculptMeshFromJson(json, outMesh);
    }

} // namespace Sculpt
} // namespace Engine
