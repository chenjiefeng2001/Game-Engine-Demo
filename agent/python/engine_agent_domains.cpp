// EngineAgent Python domain adapter bindings (AI-6.3).
//
// Direct pybind11 bindings over the header-only C++ domain adapters:
//   UvAdapter, MaterialGraphAdapter, AnimationAdapter, RigAdapter,
//   SculptAdapter, ProceduralMeshAdapter.

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include "engine_agent_py_common.hpp"
#include "engine_agent/AgentAnimationAdapter.h"
#include "engine_agent/AgentMaterialGraphAdapter.h"
#include "engine_agent/AgentProceduralMeshAdapter.h"
#include "engine_agent/AgentRigAdapter.h"
#include "engine_agent/AgentSculptAdapter.h"
#include "engine_agent/AgentUvAdapter.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphSerialization.h"

#include <Python.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace py = pybind11;
using engine_agent_py::EngineAgentError;

namespace {

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return text;
}

[[noreturn]] void Fail(const std::string& message, int code = -1) {
    throw EngineAgentError(code, message);
}

void Require(bool condition, const std::string& message) {
    if (!condition) Fail(message);
}

double ParseNumber(py::handle object, const char* label,
                   bool allowNonFinite = false) {
    if (PyBool_Check(object.ptr()) || !PyNumber_Check(object.ptr()))
        Fail(std::string(label) + " must be a number");
    double value = PyFloat_AsDouble(object.ptr());
    if (value == -1.0 && PyErr_Occurred()) {
        PyErr_Clear();
        Fail(std::string(label) + " is not numeric");
    }
    if (!allowNonFinite && !std::isfinite(value))
        Fail(std::string(label) + " must be finite");
    return value;
}

std::string ParseString(py::handle object, const char* label) {
    if (!py::isinstance<py::str>(object))
        Fail(std::string(label) + " must be a string");
    return py::cast<std::string>(object);
}

uint32_t ParseU32(py::handle object, const char* label) {
    if (PyBool_Check(object.ptr()) || !PyLong_Check(object.ptr()))
        Fail(std::string(label) + " must be an integer");
    unsigned long long value = PyLong_AsUnsignedLongLong(object.ptr());
    if (value == static_cast<unsigned long long>(-1) && PyErr_Occurred()) {
        PyErr_Clear();
        Fail(std::string(label) + " is out of range");
    }
    if (value > 0xFFFFFFFFull)
        Fail(std::string(label) + " exceeds 32-bit range");
    return static_cast<uint32_t>(value);
}

int32_t ParseI32(py::handle object, const char* label) {
    if (PyBool_Check(object.ptr()) || !PyLong_Check(object.ptr()))
        Fail(std::string(label) + " must be an integer");
    long long value = PyLong_AsLongLong(object.ptr());
    if (value == -1 && PyErr_Occurred()) {
        PyErr_Clear();
        Fail(std::string(label) + " is out of range");
    }
    if (value < INT32_MIN || value > INT32_MAX)
        Fail(std::string(label) + " exceeds 32-bit range");
    return static_cast<int32_t>(value);
}

std::array<float, 2> ParseVec2(py::handle object, const char* label) {
    if (PyUnicode_Check(object.ptr()) || PyBytes_Check(object.ptr()) ||
        !PySequence_Check(object.ptr()) ||
        PySequence_Size(object.ptr()) != 2) {
        Fail(std::string(label) + " must be a 2-element sequence");
    }
    py::sequence sequence = py::reinterpret_borrow<py::sequence>(object);
    return {static_cast<float>(ParseNumber(sequence[0], label)),
            static_cast<float>(ParseNumber(sequence[1], label))};
}

std::array<float, 3> ParseVec3(py::handle object, const char* label,
                               bool allowNonFinite = false) {
    if (PyUnicode_Check(object.ptr()) || PyBytes_Check(object.ptr()) ||
        !PySequence_Check(object.ptr()) ||
        PySequence_Size(object.ptr()) != 3) {
        Fail(std::string(label) + " must be a 3-element sequence");
    }
    py::sequence sequence = py::reinterpret_borrow<py::sequence>(object);
    return {
        static_cast<float>(ParseNumber(sequence[0], label, allowNonFinite)),
        static_cast<float>(ParseNumber(sequence[1], label, allowNonFinite)),
        static_cast<float>(ParseNumber(sequence[2], label, allowNonFinite))};
}

std::vector<float> ParseFloatList(py::handle object, const char* label) {
    std::vector<float> result;
    for (py::handle item : py::reinterpret_borrow<py::iterable>(object)) {
        result.push_back(
            static_cast<float>(ParseNumber(item, label, true)));
    }
    return result;
}

std::vector<uint32_t> ParseU32List(py::handle object, const char* label) {
    std::vector<uint32_t> result;
    for (py::handle item : py::reinterpret_borrow<py::iterable>(object)) {
        result.push_back(ParseU32(item, label));
    }
    return result;
}

std::vector<Engine::Vec3> ParseVec3List(py::handle object,
                                        const char* label) {
    std::vector<Engine::Vec3> result;
    for (py::handle item : py::reinterpret_borrow<py::iterable>(object)) {
        const auto v = ParseVec3(item, label);
        result.emplace_back(v[0], v[1], v[2]);
    }
    return result;
}

Engine::Mat4 ParseMat4(py::handle object, const char* label) {
    const auto values = ParseFloatList(object, label);
    Require(values.size() == 16,
            std::string(label) + " must have 16 elements");
    Engine::Mat4 matrix;
    for (size_t i = 0; i < 16; ++i) matrix.data[i] = values[i];
    return matrix;
}

py::tuple Vec3Tuple(const Engine::Vec3& value) {
    return py::make_tuple(value.x, value.y, value.z);
}

py::tuple Vec2Tuple(const Engine::Vec2& value) {
    return py::make_tuple(value.x, value.y);
}

Engine::Rig::EditorRigTransform ParseRigTransform(
    py::object translation, py::object rotation, py::object scale) {
    Engine::Rig::EditorRigTransform transform;
    const auto t = ParseVec3(translation, "translation");
    const auto r = ParseVec3(rotation, "rotation");
    const auto s = ParseVec3(scale, "scale");
    transform.translation = Engine::Vec3(t[0], t[1], t[2]);
    transform.rotation = Engine::Vec3(r[0], r[1], r[2]);
    transform.scale = Engine::Vec3(s[0], s[1], s[2]);
    return transform;
}

std::vector<Engine::Vertex3D> MakeVertices(
    const std::vector<Engine::Vec3>& positions,
    const std::vector<Engine::Vec2>& uvs) {
    std::vector<Engine::Vertex3D> vertices;
    vertices.reserve(positions.size());
    for (size_t i = 0; i < positions.size(); ++i) {
        Engine::Vertex3D vertex;
        vertex.position = positions[i];
        vertex.normal = Engine::Vec3(0.0f, 1.0f, 0.0f);
        vertex.texCoord = Engine::Vec2(0.0f, 0.0f);
        if (i < uvs.size()) vertex.texCoord = uvs[i];
        vertices.push_back(vertex);
    }
    return vertices;
}

Engine::Mesh MakeMesh(const std::vector<Engine::Vec3>& positions,
                      const std::vector<uint32_t>& indices) {
    Require(!positions.empty() && positions.size() <= 0xFFFFFFFFu,
            "positions must be non-empty");
    Require(!indices.empty() && indices.size() % 3u == 0u,
            "indices must be a non-empty triangle list");
    for (uint32_t index : indices)
        Require(index < positions.size(), "index out of range");
    Engine::Mesh mesh;
    mesh.SetVertices(MakeVertices(positions, {}));
    mesh.SetIndices(indices);
    return mesh;
}

// ── UV adapter ──────────────────────────────────────────────────────────

engine_agent::AgentUvProjection ParseUvProjection(const std::string& name) {
    const std::string key = Lower(name);
    if (key == "box") return engine_agent::AgentUvProjection::Box;
    if (key == "planar_x") return engine_agent::AgentUvProjection::PlanarX;
    if (key == "planar_y") return engine_agent::AgentUvProjection::PlanarY;
    if (key == "planar_z") return engine_agent::AgentUvProjection::PlanarZ;
    if (key == "cylindrical_x")
        return engine_agent::AgentUvProjection::CylindricalX;
    if (key == "cylindrical_y")
        return engine_agent::AgentUvProjection::CylindricalY;
    if (key == "cylindrical_z")
        return engine_agent::AgentUvProjection::CylindricalZ;
    if (key == "spherical_x")
        return engine_agent::AgentUvProjection::SphericalX;
    if (key == "spherical_y")
        return engine_agent::AgentUvProjection::SphericalY;
    if (key == "spherical_z")
        return engine_agent::AgentUvProjection::SphericalZ;
    Fail("unknown UV projection: " + name);
}

py::dict UvMetricsDict(const engine_agent::AgentUvMetrics& metrics) {
    py::dict result;
    result["degenerate_faces"] = metrics.degenerateFaces;
    result["overlapping_faces"] = metrics.overlappingFaces;
    result["max_area_distortion"] = metrics.maxAreaDistortion;
    result["max_angle_distortion_degrees"] =
        metrics.maxAngleDistortionDegrees;
    result["max_overlap_fraction"] = metrics.maxOverlapFraction;
    return result;
}

class PyUvAdapter {
public:
    PyUvAdapter(py::object positionsObject, py::object indicesObject,
                py::object uvsObject = py::none()) {
        const auto positions = ParseVec3List(positionsObject, "positions");
        const auto indices = ParseU32List(indicesObject, "indices");
        m_Mesh = MakeMesh(positions, indices);
        std::vector<Engine::Vec2> uvs(positions.size(),
                                      Engine::Vec2(0.0f, 0.0f));
        if (!uvsObject.is_none()) {
            std::vector<Engine::Vec2> parsed;
            for (py::handle item :
                 py::reinterpret_borrow<py::iterable>(uvsObject)) {
                const auto uv = ParseVec2(item, "uv");
                parsed.emplace_back(uv[0], uv[1]);
            }
            Require(parsed.size() == positions.size(),
                    "uvs length must match positions");
            uvs = std::move(parsed);
        }
        m_Mesh.SetVertices(MakeVertices(positions, uvs));
        m_Doc.channel = 0;
        m_Doc.uvs = uvs;
        m_Doc.triangles = indices;
        Require(Engine::ValidateUvDocumentForMesh(m_Mesh, m_Doc),
                "invalid UV document");
        m_Adapter =
            std::make_unique<engine_agent::AgentUvAdapter>(m_Mesh, m_Doc);
    }

    py::dict analyze() const {
        engine_agent::AgentUvMetrics metrics;
        Require(m_Adapter->Analyze(metrics), "UV analyze failed");
        return UvMetricsDict(metrics);
    }

    void unwrap(const std::string& projection, float tileSize = 1.0f) {
        Require(m_Adapter->Unwrap(ParseUvProjection(projection), tileSize),
                "UV unwrap failed");
    }

    void pack(float padding = 0.01f, bool allowRotation = false) {
        Require(m_Adapter->Pack(padding, allowRotation), "UV pack failed");
    }

    py::dict repair(const std::string& projection, float padding = 0.01f,
                    float maxAreaDistortion = 1.0f,
                    float maxAngleDistortionDegrees = 15.0f,
                    float maxOverlapFraction = 1e-4f) {
        engine_agent::AgentUvMetrics metrics;
        Require(m_Adapter->Repair(
                    ParseUvProjection(projection), padding, &metrics,
                    maxAreaDistortion, maxAngleDistortionDegrees,
                    maxOverlapFraction),
                "UV repair failed (thresholds not met or invalid input)");
        return UvMetricsDict(metrics);
    }

    void pin(py::object indices) {
        Require(m_Adapter->PinVertices(ParseU32List(indices, "indices")),
                "UV pin failed");
    }

    void clear_pins() { m_Adapter->ClearPins(); }

    void write_to_mesh(uint32_t channel = 0) {
        Require(m_Adapter->WriteToMesh(channel), "UV write_to_mesh failed");
    }

    py::list uvs() const {
        py::list result;
        for (const Engine::Vec2& uv : m_Doc.uvs)
            result.append(Vec2Tuple(uv));
        return result;
    }

    py::dict export_mesh() const {
        py::dict result;
        py::list positions;
        py::list normals;
        py::list uvsList;
        py::list indicesList;
        const auto& vertices = m_Mesh.GetVertices();
        for (size_t i = 0; i < vertices.size(); ++i) {
            positions.append(Vec3Tuple(vertices[i].position));
            normals.append(Vec3Tuple(vertices[i].normal));
            uvsList.append(Vec2Tuple(
                i < m_Doc.uvs.size() ? m_Doc.uvs[i] : Engine::Vec2{}));
        }
        for (uint32_t index : m_Doc.triangles) indicesList.append(index);
        result["positions"] = std::move(positions);
        result["normals"] = std::move(normals);
        result["uvs"] = std::move(uvsList);
        result["indices"] = std::move(indicesList);
        return result;
    }

    size_t vertex_count() const { return m_Mesh.GetVertices().size(); }
    size_t triangle_count() const { return m_Mesh.GetIndices().size() / 3u; }

private:
    Engine::Mesh m_Mesh;
    Engine::UvDocument m_Doc;
    std::unique_ptr<engine_agent::AgentUvAdapter> m_Adapter;
};

// ── Material graph adapter ──────────────────────────────────────────────

py::list MaterialIssuesToPython(
    const std::vector<Engine::MaterialGraph::MaterialGraphIssue>& issues) {
    py::list result;
    for (const auto& issue : issues) {
        py::dict entry;
        entry["severity"] = static_cast<int>(issue.severity);
        entry["code"] = issue.code;
        entry["node_id"] = issue.nodeId;
        entry["link_id"] = issue.linkId;
        entry["message"] = issue.message;
        result.append(std::move(entry));
    }
    return result;
}

Engine::MaterialGraph::MaterialNodeKind ParseMaterialKind(
    const std::string& name) {
    const std::string lowered = Lower(name);
    for (uint32_t i = 0;
         i < static_cast<uint32_t>(
                 Engine::MaterialGraph::MaterialNodeKind::Count);
         ++i) {
        const auto kind =
            static_cast<Engine::MaterialGraph::MaterialNodeKind>(i);
        const char* canonical =
            Engine::MaterialGraph::MaterialNodeKindName(kind);
        if (canonical != nullptr && Lower(canonical) == lowered)
            return kind;
    }
    Fail("unknown material node kind: " + name);
}

class PyMaterialGraphAdapter {
public:
    uint32_t add_node(const std::string& kind, float x, float y,
                      const std::string& name = "") {
        const uint32_t id = m_Adapter.AddNode(
            ParseMaterialKind(kind), Engine::Vec2(x, y), name);
        Require(id != 0, "add_node failed");
        return id;
    }

    void remove_node(uint32_t nodeId) {
        Require(m_Adapter.RemoveNode(nodeId), "remove_node failed");
    }

    uint32_t add_link(uint32_t fromNode, uint32_t fromOutput,
                      uint32_t toNode, uint32_t toInput) {
        const uint32_t id = m_Adapter.AddLink(fromNode, fromOutput, toNode,
                                              toInput);
        Require(id != 0, "add_link failed");
        return id;
    }

    void remove_link(uint32_t linkId) {
        Require(m_Adapter.RemoveLink(linkId), "remove_link failed");
    }

    void set_node_values(uint32_t nodeId, py::object valuesObject) {
        const auto values = ParseFloatList(valuesObject, "values");
        Require(values.size() == 4, "values must have 4 elements");
        const float raw[4] = {values[0], values[1], values[2], values[3]};
        Require(m_Adapter.SetNodeValues(nodeId, {raw[0], raw[1], raw[2],
                                                 raw[3]}),
                "set_node_values failed");
    }

    void set_texture_path(uint32_t nodeId, const std::string& path) {
        Require(m_Adapter.SetTexturePath(nodeId, path),
                "set_texture_path failed");
    }

    py::list validate() const {
        std::vector<Engine::MaterialGraph::MaterialGraphIssue> issues;
        m_Adapter.Validate(&issues);
        return MaterialIssuesToPython(issues);
    }

    py::dict compile() const {
        Engine::MaterialGraph::MaterialCompiledShader shader;
        const bool ok = m_Adapter.Compile(shader);
        py::dict result;
        result["ok"] = ok;
        result["glsl"] = shader.glsl;
        py::list slots;
        for (const std::string& slot : shader.textureSlots)
            slots.append(slot);
        result["texture_slots"] = std::move(slots);
        result["issues"] = MaterialIssuesToPython(shader.issues);
        return result;
    }

    py::dict auto_repair_compile(int maxIterations = 8) {
        Require(maxIterations > 0 && maxIterations <= 64,
                "max_iterations must be in [1, 64]");
        std::vector<uint32_t> repaired;
        Engine::MaterialGraph::MaterialCompiledShader shader;
        const bool ok = m_Adapter.AutoRepairCompile(&repaired, &shader,
                                                    maxIterations);
        py::dict result;
        result["ok"] = ok;
        py::list repairedIds;
        for (uint32_t id : repaired) repairedIds.append(id);
        result["repaired_node_ids"] = std::move(repairedIds);
        if (ok) {
            result["glsl"] = shader.glsl;
            py::list slots;
            for (const std::string& slot : shader.textureSlots)
                slots.append(slot);
            result["texture_slots"] = std::move(slots);
            result["issues"] = MaterialIssuesToPython(shader.issues);
        } else {
            Engine::MaterialGraph::MaterialCompiledShader current;
            m_Adapter.Compile(current);
            result["glsl"] = std::string();
            result["texture_slots"] = py::list();
            result["issues"] = MaterialIssuesToPython(current.issues);
        }
        return result;
    }

    py::dict render_preview(uint32_t width = 64, uint32_t height = 64) {
        Engine::MaterialGraph::MaterialPreviewSettings settings;
        settings.width = width;
        settings.height = height;
        Engine::MaterialGraph::MaterialPreviewImage image;
        std::vector<Engine::MaterialGraph::MaterialGraphIssue> issues;
        Require(m_Adapter.RenderPreview(settings, image, &issues),
                "render_preview failed");
        py::dict result;
        result["width"] = image.width;
        result["height"] = image.height;
        result["rgba"] = py::bytes(
            reinterpret_cast<const char*>(image.rgba.data()),
            image.rgba.size());
        return result;
    }

    py::list nodes() const {
        py::list result;
        for (const auto& node : m_Adapter.Graph().nodes) {
            py::dict entry;
            entry["id"] = node.id;
            entry["kind"] =
                Engine::MaterialGraph::MaterialNodeKindName(node.kind);
            entry["name"] = node.name;
            entry["position"] = py::make_tuple(node.position.x,
                                               node.position.y);
            entry["values"] = py::make_tuple(
                node.values[0], node.values[1], node.values[2],
                node.values[3]);
            entry["texture_path"] = node.texturePath;
            entry["enabled"] = node.enabled;
            result.append(std::move(entry));
        }
        return result;
    }

    py::list links() const {
        py::list result;
        for (const auto& link : m_Adapter.Graph().links) {
            py::dict entry;
            entry["id"] = link.id;
            entry["from_node"] = link.fromNode;
            entry["from_output"] = link.fromOutput;
            entry["to_node"] = link.toNode;
            entry["to_input"] = link.toInput;
            result.append(std::move(entry));
        }
        return result;
    }

    size_t node_count() const { return m_Adapter.Graph().nodes.size(); }
    size_t link_count() const { return m_Adapter.Graph().links.size(); }

private:
    engine_agent::AgentMaterialGraphAdapter m_Adapter;
};

// ── Animation adapter ───────────────────────────────────────────────────

Engine::AnimationPropertyType ParsePropertyType(const std::string& name) {
    const std::string key = Lower(name);
    if (key == "float") return Engine::AnimationPropertyType::Float;
    if (key == "vec2") return Engine::AnimationPropertyType::Vec2;
    if (key == "vec3") return Engine::AnimationPropertyType::Vec3;
    if (key == "vec4") return Engine::AnimationPropertyType::Vec4;
    Fail("unknown animation property type: " + name);
}

Engine::AnimationInterpolation ParseInterpolation(const std::string& name) {
    const std::string key = Lower(name);
    if (key == "step") return Engine::AnimationInterpolation::Step;
    if (key == "linear") return Engine::AnimationInterpolation::Linear;
    if (key == "smooth") return Engine::AnimationInterpolation::Smooth;
    Fail("unknown interpolation mode: " + name);
}

Engine::AnimationLoopMode ParseLoopMode(const std::string& name) {
    const std::string key = Lower(name);
    if (key == "once") return Engine::AnimationLoopMode::Once;
    if (key == "loop") return Engine::AnimationLoopMode::Loop;
    if (key == "pingpong")
        return Engine::AnimationLoopMode::PingPong;
    Fail("unknown loop mode: " + name);
}

class PyAnimationAdapter {
public:
    uint32_t add_track(const std::string& name,
                       const std::string& type = "float") {
        const uint32_t id =
            m_Adapter.AddTrack(name, ParsePropertyType(type));
        Require(id != 0, "add_track failed");
        return id;
    }

    void remove_track(uint32_t trackId) {
        Require(m_Adapter.RemoveTrack(trackId), "remove_track failed");
    }

    void set_track_target(uint32_t trackId, const std::string& targetPath,
                          const std::string& property) {
        Require(m_Adapter.SetTrackTarget(trackId, targetPath, property),
                "set_track_target failed");
    }

    void set_track_interpolation(uint32_t trackId,
                                 const std::string& mode) {
        Require(m_Adapter.SetTrackInterpolation(trackId,
                                                ParseInterpolation(mode)),
                "set_track_interpolation failed");
    }

    uint32_t add_keyframe(uint32_t trackId, float time, py::object values) {
        const auto parsed = ParseFloatList(values, "values");
        Require(!parsed.empty() && parsed.size() <= 4,
                "values must have 1..4 elements");
        std::array<float, 4> padded{0.0f, 0.0f, 0.0f, 0.0f};
        for (size_t i = 0; i < parsed.size(); ++i) padded[i] = parsed[i];
        const uint32_t id = m_Adapter.AddKeyframe(trackId, time, padded);
        Require(id != 0, "add_keyframe failed");
        return id;
    }

    void remove_keyframe(uint32_t trackId, uint32_t keyframeId) {
        Require(m_Adapter.RemoveKeyframe(trackId, keyframeId),
                "remove_keyframe failed");
    }

    py::tuple sample_track(uint32_t trackId, float time) const {
        std::array<float, 4> values{};
        Require(m_Adapter.SampleTrack(trackId, time, values),
                "sample_track failed");
        return py::make_tuple(values[0], values[1], values[2], values[3]);
    }

    py::dict sample_pose(const std::string& targetPath, float time) const {
        Engine::Animation::EditorAnimationPose pose;
        Require(m_Adapter.SamplePose(targetPath, time, pose),
                "sample_pose failed");
        py::dict result;
        result["position"] = Vec3Tuple(pose.position);
        result["rotation"] = Vec3Tuple(pose.rotation);
        result["scale"] = Vec3Tuple(pose.scale);
        result["has_position"] = pose.hasPosition;
        result["has_rotation"] = pose.hasRotation;
        result["has_scale"] = pose.hasScale;
        return result;
    }

    void retime(float scale, float offset) {
        Require(m_Adapter.Retime(scale, offset), "retime failed");
    }

    size_t reduce_track_keys(uint32_t trackId, float tolerance) {
        size_t remaining = 0;
        Require(m_Adapter.ReduceTrackKeys(trackId, tolerance, &remaining),
                "reduce_track_keys failed");
        return remaining;
    }

    void quantize_track(uint32_t trackId, float step) {
        Require(m_Adapter.QuantizeTrack(trackId, step),
                "quantize_track failed");
    }

    void set_loop_mode(const std::string& mode) {
        Require(m_Adapter.SetLoopMode(ParseLoopMode(mode)),
                "set_loop_mode failed");
    }

    float duration() const { return m_Adapter.Timeline().duration; }
    size_t track_count() const { return m_Adapter.Timeline().tracks.size(); }

private:
    engine_agent::AgentAnimationAdapter m_Adapter;
};

// ── Rig adapter ─────────────────────────────────────────────────────────

class PyRigAdapter {
public:
    uint32_t add_bone(const std::string& name, uint32_t parentId = 0,
                      py::object translation = py::make_tuple(0, 0, 0),
                      py::object rotation = py::make_tuple(0, 0, 0),
                      py::object scale = py::make_tuple(1, 1, 1)) {
        const uint32_t id = m_Adapter.AddBone(
            name, parentId,
            ParseRigTransform(translation, rotation, scale));
        Require(id != 0, "add_bone failed");
        return id;
    }

    void remove_bone(uint32_t boneId) {
        Require(m_Adapter.RemoveBone(boneId), "remove_bone failed");
    }

    void rename_bone(uint32_t boneId, const std::string& name) {
        Require(m_Adapter.RenameBone(boneId, name), "rename_bone failed");
    }

    void set_parent(uint32_t boneId, uint32_t parentId = 0) {
        Require(m_Adapter.SetParent(boneId, parentId),
                "set_parent failed");
    }

    void set_bone_local_pose(
        uint32_t boneId, py::object translation, py::object rotation,
        py::object scale = py::make_tuple(1, 1, 1)) {
        Require(m_Adapter.SetBoneLocalPose(
                    boneId,
                    ParseRigTransform(translation, rotation, scale)),
                "set_bone_local_pose failed");
    }

    void reset_pose_to_bind() {
        Require(m_Adapter.ResetPoseToBind(), "reset_pose_to_bind failed");
    }

    void set_vertex_positions(py::object verticesObject) {
        const auto vertices = ParseVec3List(verticesObject, "vertices");
        Require(m_Adapter.SetVertexPositions(vertices),
                "set_vertex_positions failed");
    }

    void auto_bind(uint32_t maxInfluences = 4) {
        Require(m_Adapter.AutoBindFromBindPose(maxInfluences),
                "auto_bind failed");
    }

    size_t normalize_weights() {
        size_t changed = 0;
        Require(m_Adapter.NormalizeWeights(&changed),
                "normalize_weights failed (already normalized or invalid)");
        return changed;
    }

    py::list diagnose_weights() const {
        std::vector<Engine::Rig::SkinWeightIssue> issues;
        Require(m_Adapter.DiagnoseWeights(issues),
                "diagnose_weights failed");
        py::list result;
        for (const auto& issue : issues) {
            py::dict entry;
            entry["code"] = issue.code;
            entry["message"] = issue.message;
            entry["vertex_index"] = issue.vertexIndex;
            entry["bone_id"] = issue.boneId;
            result.append(std::move(entry));
        }
        return result;
    }

    void cleanup_weights(float minWeight, uint32_t maxInfluences) {
        Require(m_Adapter.CleanupWeights(minWeight, maxInfluences),
                "cleanup_weights failed");
    }

    void smooth_weights(py::object triangles, uint32_t iterations,
                        float factor) {
        const auto values = ParseU32List(triangles, "triangles");
        Require(m_Adapter.SmoothWeights(values, iterations, factor),
                "smooth_weights failed");
    }

    size_t mirror_weights(int32_t axis, float tolerance) {
        size_t mirrored = 0;
        Require(m_Adapter.MirrorWeights(axis, tolerance, &mirrored),
                "mirror_weights failed");
        return mirrored;
    }

    py::dict evaluate_pose() const {
        std::vector<Engine::Mat4> world;
        std::vector<Engine::Mat4> skinning;
        Require(m_Adapter.EvaluatePose(world, skinning),
                "evaluate_pose failed");
        py::dict result;
        result["world"] = Mat4List(world);
        result["skinning"] = Mat4List(skinning);
        return result;
    }

    py::list deform_vertices() const {
        std::vector<Engine::Vec3> positions;
        Require(m_Adapter.DeformVertices(positions),
                "deform_vertices failed");
        py::list result;
        for (const auto& position : positions)
            result.append(Vec3Tuple(position));
        return result;
    }

    py::dict build_runtime_skeleton() const {
        Engine::Skeleton skeleton;
        Require(m_Adapter.BuildRuntimeSkeleton(skeleton),
                "build_runtime_skeleton failed");
        py::dict result;
        result["bone_count"] = skeleton.GetBoneCount();
        result["skinning_count"] = skeleton.GetSkinningMatrices().size();
        return result;
    }

    py::dict skin_snapshot() const {
        const auto& skin = m_Adapter.Skin();
        py::dict result;
        result["bone_count"] = skin.boneCount;
        py::list weights;
        py::list indices;
        for (size_t i = 0; i < skin.vertexPositions.size(); ++i) {
            py::list w;
            py::list idx;
            for (int s = 0; s < 4; ++s) {
                w.append(skin.weights[i][s]);
                idx.append(skin.boneIndices[i][s]);
            }
            weights.append(std::move(w));
            indices.append(std::move(idx));
        }
        result["weights"] = std::move(weights);
        result["bone_indices"] = std::move(indices);
        result["vertex_count"] = skin.vertexPositions.size();
        return result;
    }

    size_t bone_count() const { return m_Adapter.Rig().bones.size(); }

private:
    static py::list Mat4List(const std::vector<Engine::Mat4>& matrices) {
        py::list result;
        for (const Engine::Mat4& matrix : matrices) {
            py::list values;
            for (int i = 0; i < 16; ++i) values.append(matrix.data[i]);
            result.append(std::move(values));
        }
        return result;
    }

    engine_agent::AgentRigAdapter m_Adapter;
};

// ── Sculpt adapter ──────────────────────────────────────────────────────

Engine::Sculpt::SculptBrushType ParseSculptBrushType(
    const std::string& name) {
    const std::string key = Lower(name);
    using T = Engine::Sculpt::SculptBrushType;
    if (key == "draw") return T::Draw;
    if (key == "inflate") return T::Inflate;
    if (key == "smooth") return T::Smooth;
    if (key == "pinch") return T::Pinch;
    if (key == "flatten") return T::Flatten;
    if (key == "grab") return T::Grab;
    if (key == "clay") return T::Clay;
    if (key == "scrape") return T::Scrape;
    if (key == "mask") return T::Mask;
    if (key == "crease") return T::Crease;
    Fail("unknown sculpt brush type: " + name);
}

class PySculptAdapter {
public:
    PySculptAdapter(py::object positionsObject, py::object indicesObject,
                    const std::string& name = "SculptMesh") {
        const auto positions = ParseVec3List(positionsObject, "positions");
        const auto indices = ParseU32List(indicesObject, "indices");
        Engine::Mesh mesh = MakeMesh(positions, indices);
        Require(m_Adapter.ImportMesh(mesh, name), "sculpt import failed");
    }

    void brush(const std::string& type, py::object center, float radius,
               float strength, float falloff = 2.0f,
               py::object grabDelta = py::make_tuple(0, 0, 0),
               py::object flattenNormal = py::make_tuple(0, 1, 0),
               uint32_t mirrorMask = 0) {
        Engine::Sculpt::SculptBrushParams params;
        params.type = ParseSculptBrushType(type);
        const auto c = ParseVec3(center, "center");
        const auto g = ParseVec3(grabDelta, "grab_delta");
        const auto n = ParseVec3(flattenNormal, "flatten_normal");
        params.center = Engine::Vec3(c[0], c[1], c[2]);
        params.grabDelta = Engine::Vec3(g[0], g[1], g[2]);
        params.flattenNormal = Engine::Vec3(n[0], n[1], n[2]);
        params.radius = radius;
        params.strength = strength;
        params.falloff = falloff;
        params.mirrorMask = mirrorMask;
        Require(m_Adapter.ApplyBrush(params), "sculpt brush failed");
    }

    void paint_mask(py::object center, float radius, float value) {
        const auto c = ParseVec3(center, "center");
        Require(m_Adapter.PaintMask(Engine::Vec3(c[0], c[1], c[2]), radius,
                                    value),
                "paint_mask failed");
    }
    void clear_mask() { Require(m_Adapter.ClearMask(), "clear_mask failed"); }
    void invert_mask() {
        Require(m_Adapter.InvertMask(), "invert_mask failed");
    }
    void blur_mask(int iterations) {
        Require(m_Adapter.BlurMask(iterations), "blur_mask failed");
    }
    void grow_mask(int iterations, float strength = 1.0f) {
        Require(m_Adapter.GrowMask(iterations, strength),
                "grow_mask failed");
    }
    void shrink_mask(int iterations, float strength = 1.0f) {
        Require(m_Adapter.ShrinkMask(iterations, strength),
                "shrink_mask failed");
    }
    void set_locked(py::object indices, bool locked = true) {
        Require(m_Adapter.SetLocked(ParseU32List(indices, "indices"),
                                    locked),
                "set_locked failed");
    }
    void smooth(int iterations) {
        Require(m_Adapter.Smooth(iterations), "smooth failed");
    }
    void subdivide(int iterations = 1) {
        Require(m_Adapter.Subdivide(iterations), "subdivide failed");
    }
    void decimate(float cellSize) {
        Require(m_Adapter.Decimate(cellSize), "decimate failed");
    }
    void symmetrize(int32_t axis, bool keepPositive = true,
                    float epsilon = 1e-4f) {
        Require(m_Adapter.Symmetrize(axis, keepPositive, epsilon),
                "symmetrize failed");
    }
    void recompute_normals() {
        Require(m_Adapter.RecomputeNormals(), "recompute_normals failed");
    }

    py::list diagnose() const {
        py::list result;
        for (const auto& issue : m_Adapter.Diagnose()) {
            py::dict entry;
            entry["code"] = issue.code;
            entry["message"] = issue.message;
            entry["vertex_index"] = issue.vertexIndex;
            result.append(std::move(entry));
        }
        return result;
    }

    py::dict mesh() const {
        const auto& mesh = m_Adapter.GetMesh();
        py::dict result;
        result["name"] = mesh.name;
        py::list vertices;
        for (const auto& vertex : mesh.vertices) {
            py::dict entry;
            entry["position"] = Vec3Tuple(vertex.position);
            entry["normal"] = Vec3Tuple(vertex.normal);
            entry["mask"] = vertex.mask;
            entry["locked"] = vertex.locked;
            vertices.append(std::move(entry));
        }
        py::list triangles;
        for (uint32_t index : mesh.triangles) triangles.append(index);
        result["vertices"] = std::move(vertices);
        result["triangles"] = std::move(triangles);
        return result;
    }

    size_t vertex_count() const {
        return m_Adapter.GetMesh().vertices.size();
    }
    size_t triangle_count() const {
        return m_Adapter.GetMesh().TriangleCount();
    }
    bool is_valid() const { return m_Adapter.IsValid(); }

private:
    engine_agent::AgentSculptAdapter m_Adapter;
};

// ── Procedural mesh adapter ─────────────────────────────────────────────

Engine::ProportionalFalloff ParseFalloff(const std::string& name) {
    const std::string key = Lower(name);
    if (key == "constant") return Engine::ProportionalFalloff::Constant;
    if (key == "linear") return Engine::ProportionalFalloff::Linear;
    if (key == "sharp") return Engine::ProportionalFalloff::Sharp;
    if (key == "sphere") return Engine::ProportionalFalloff::Sphere;
    if (key == "root") return Engine::ProportionalFalloff::Root;
    if (key == "smooth") return Engine::ProportionalFalloff::Smooth;
    Fail("unknown proportional falloff: " + name);
}

py::dict MeshStatsDict(const Engine::MeshStatistics& stats) {
    py::dict result;
    result["vertex_count"] = stats.vertexCount;
    result["triangle_count"] = stats.triangleCount;
    result["edge_count"] = stats.edgeCount;
    result["boundary_edge_count"] = stats.boundaryEdgeCount;
    result["non_manifold_edge_count"] = stats.nonManifoldEdgeCount;
    result["winding_conflict_edge_count"] = stats.windingConflictEdgeCount;
    result["loose_vertex_count"] = stats.looseVertexCount;
    result["connected_component_count"] = stats.connectedComponentCount;
    result["degenerate_triangle_count"] = stats.degenerateTriangleCount;
    result["euler_characteristic"] = stats.eulerCharacteristic;
    result["surface_area"] = stats.surfaceArea;
    result["signed_volume"] = stats.signedVolume;
    result["bounds_min"] = Vec3Tuple(stats.boundsMin);
    result["bounds_max"] = Vec3Tuple(stats.boundsMax);
    result["bounds_size"] = Vec3Tuple(stats.boundsSize);
    result["is_closed_manifold"] = stats.isClosedManifold;
    return result;
}

class PyProceduralMeshAdapter {
public:
    void set_mesh(py::object positionsObject, py::object indicesObject) {
        const auto positions = ParseVec3List(positionsObject, "positions");
        const auto indices = ParseU32List(indicesObject, "indices");
        Require(m_Adapter.SetMesh(MakeMesh(positions, indices)),
                "set_mesh failed");
    }

    void create_cube(float size) {
        Require(m_Adapter.CreateCube(size), "create_cube failed");
    }
    void create_sphere(float radius, int32_t segments = 16) {
        Require(m_Adapter.CreateSphere(radius, segments),
                "create_sphere failed");
    }
    void create_plane(float width, float height) {
        Require(m_Adapter.CreatePlane(width, height),
                "create_plane failed");
    }
    void create_cylinder(float radius, float height,
                         int32_t segments = 16) {
        Require(m_Adapter.CreateCylinder(radius, height, segments),
                "create_cylinder failed");
    }

    py::dict analyze() const {
        Engine::MeshStatistics stats;
        Require(m_Adapter.Analyze(stats), "analyze failed");
        return MeshStatsDict(stats);
    }

    py::dict cleanup(bool weldByDistance = true,
                     float weldThreshold = 0.001f,
                     bool removeDegenerateFaces = true,
                     bool removeDuplicateFaces = true,
                     bool removeInteriorFaces = true,
                     bool removeLooseVertices = true) {
        Engine::MeshCleanupOptions options;
        options.weldByDistance = weldByDistance;
        options.weldThreshold = weldThreshold;
        options.removeDegenerateFaces = removeDegenerateFaces;
        options.removeDuplicateFaces = removeDuplicateFaces;
        options.removeInteriorFaces = removeInteriorFaces;
        options.removeLooseVertices = removeLooseVertices;
        Engine::MeshCleanupReport report;
        Require(m_Adapter.Cleanup(options, &report), "cleanup failed");
        py::dict result;
        result["vertices_before"] = report.verticesBefore;
        result["vertices_after"] = report.verticesAfter;
        result["faces_before"] = report.facesBefore;
        result["faces_after"] = report.facesAfter;
        result["removed_degenerate_faces"] =
            report.removedDegenerateFaces;
        result["removed_duplicate_faces"] = report.removedDuplicateFaces;
        result["removed_interior_faces"] = report.removedInteriorFaces;
        return result;
    }

    py::tuple center_to_origin() {
        Engine::Vec3 center;
        Require(m_Adapter.CenterToOrigin(&center),
                "center_to_origin failed");
        return Vec3Tuple(center);
    }

    void bake_transform(py::object matrixObject) {
        Require(m_Adapter.BakeTransform(
                    ParseMat4(matrixObject, "matrix")),
                "bake_transform failed");
    }

    void recalculate_normals() {
        Require(m_Adapter.RecalculateNormals(),
                "recalculate_normals failed");
    }

    void proportional_translate(py::object selectedObject,
                                py::object deltaObject, float radius,
                                const std::string& falloff = "linear",
                                bool connectedOnly = false) {
        const auto selected = ParseU32List(selectedObject, "selected");
        const auto d = ParseVec3(deltaObject, "delta");
        Require(m_Adapter.ProportionalTranslate(
                    selected, Engine::Vec3(d[0], d[1], d[2]), radius,
                    ParseFalloff(falloff), connectedOnly),
                "proportional_translate failed");
    }

    void subdivide_faces(py::object facesObject) {
        Require(m_Adapter.SubdivideFaces(
                    ParseU32List(facesObject, "faces")),
                "subdivide_faces failed");
    }

    void extrude_faces(py::object facesObject, py::object offsetObject) {
        const auto o = ParseVec3(offsetObject, "offset");
        Require(m_Adapter.ExtrudeFaces(
                    ParseU32List(facesObject, "faces"),
                    Engine::Vec3(o[0], o[1], o[2])),
                "extrude_faces failed");
    }

    void extrude_faces_along_normals(py::object facesObject,
                                     float distance) {
        Require(m_Adapter.ExtrudeFacesAlongNormals(
                    ParseU32List(facesObject, "faces"), distance),
                "extrude_faces_along_normals failed");
    }

    void bevel_faces(py::object facesObject, float insetFraction,
                     float depth, uint32_t segments = 1) {
        Require(m_Adapter.BevelFaces(
                    ParseU32List(facesObject, "faces"), insetFraction, depth,
                    segments),
                "bevel_faces failed");
    }

    void symmetrize(int32_t axis, bool keepPositive = true,
                    float epsilon = 1e-4f) {
        Require(m_Adapter.Symmetrize(axis, keepPositive, epsilon),
                "symmetrize failed");
    }

    py::list split_components() const {
        std::vector<Engine::Mesh> parts;
        Require(m_Adapter.SplitComponents(parts), "split_components failed");
        py::list result;
        for (const Engine::Mesh& part : parts) {
            py::dict entry;
            entry["vertex_count"] = part.GetVertices().size();
            entry["triangle_count"] = part.GetIndices().size() / 3u;
            result.append(std::move(entry));
        }
        return result;
    }

    void remove_small_components(uint32_t minVertices) {
        Require(m_Adapter.RemoveSmallComponents(minVertices),
                "remove_small_components failed");
    }

    void keep_largest_component() {
        Require(m_Adapter.KeepLargestComponent(),
                "keep_largest_component failed");
    }

    py::dict mesh() const {
        const Engine::Mesh& mesh = m_Adapter.GetMesh();
        py::dict result;
        py::list positions;
        py::list normals;
        py::list indices;
        for (const auto& vertex : mesh.GetVertices()) {
            positions.append(Vec3Tuple(vertex.position));
            normals.append(Vec3Tuple(vertex.normal));
        }
        for (uint32_t index : mesh.GetIndices()) indices.append(index);
        result["positions"] = std::move(positions);
        result["normals"] = std::move(normals);
        result["indices"] = std::move(indices);
        return result;
    }

    size_t vertex_count() const {
        return m_Adapter.GetMesh().GetVertices().size();
    }
    size_t triangle_count() const {
        return m_Adapter.GetMesh().GetIndices().size() / 3u;
    }
    bool is_valid() const { return m_Adapter.IsValid(); }

private:
    engine_agent::AgentProceduralMeshAdapter m_Adapter;
};

}  // namespace

void BindEngineAgentDomains(py::module_& m) {
    py::class_<PyUvAdapter>(m, "UvAdapter")
        .def(py::init<py::object, py::object, py::object>(),
             py::arg("positions"), py::arg("indices"),
             py::arg("uvs") = py::none())
        .def("analyze", &PyUvAdapter::analyze)
        .def("unwrap", &PyUvAdapter::unwrap, py::arg("projection"),
             py::arg("tile_size") = 1.0f)
        .def("pack", &PyUvAdapter::pack, py::arg("padding") = 0.01f,
             py::arg("allow_rotation") = false)
        .def("repair", &PyUvAdapter::repair, py::arg("projection"),
             py::arg("padding") = 0.01f,
             py::arg("max_area_distortion") = 1.0f,
             py::arg("max_angle_distortion_degrees") = 15.0f,
             py::arg("max_overlap_fraction") = 1e-4f)
        .def("pin", &PyUvAdapter::pin)
        .def("clear_pins", &PyUvAdapter::clear_pins)
        .def("write_to_mesh", &PyUvAdapter::write_to_mesh,
             py::arg("channel") = 0u)
        .def("uvs", &PyUvAdapter::uvs)
        .def("export_mesh", &PyUvAdapter::export_mesh)
        .def_property_readonly("vertex_count", &PyUvAdapter::vertex_count)
        .def_property_readonly("triangle_count",
                               &PyUvAdapter::triangle_count);

    py::class_<PyMaterialGraphAdapter>(m, "MaterialGraphAdapter")
        .def(py::init<>())
        .def("add_node", &PyMaterialGraphAdapter::add_node,
             py::arg("kind"), py::arg("x") = 0.0f, py::arg("y") = 0.0f,
             py::arg("name") = "")
        .def("remove_node", &PyMaterialGraphAdapter::remove_node)
        .def("add_link", &PyMaterialGraphAdapter::add_link)
        .def("remove_link", &PyMaterialGraphAdapter::remove_link)
        .def("set_node_values", &PyMaterialGraphAdapter::set_node_values)
        .def("set_texture_path",
             &PyMaterialGraphAdapter::set_texture_path)
        .def("validate", &PyMaterialGraphAdapter::validate)
        .def("compile", &PyMaterialGraphAdapter::compile)
        .def("auto_repair_compile",
             &PyMaterialGraphAdapter::auto_repair_compile,
             py::arg("max_iterations") = 8)
        .def("render_preview", &PyMaterialGraphAdapter::render_preview,
             py::arg("width") = 64u, py::arg("height") = 64u)
        .def("nodes", &PyMaterialGraphAdapter::nodes)
        .def("links", &PyMaterialGraphAdapter::links)
        .def_property_readonly("node_count",
                               &PyMaterialGraphAdapter::node_count)
        .def_property_readonly("link_count",
                               &PyMaterialGraphAdapter::link_count);

    py::class_<PyAnimationAdapter>(m, "AnimationAdapter")
        .def(py::init<>())
        .def("add_track", &PyAnimationAdapter::add_track,
             py::arg("name"), py::arg("type") = "float")
        .def("remove_track", &PyAnimationAdapter::remove_track)
        .def("set_track_target", &PyAnimationAdapter::set_track_target)
        .def("set_track_interpolation",
             &PyAnimationAdapter::set_track_interpolation)
        .def("add_keyframe", &PyAnimationAdapter::add_keyframe)
        .def("remove_keyframe", &PyAnimationAdapter::remove_keyframe)
        .def("sample_track", &PyAnimationAdapter::sample_track)
        .def("sample_pose", &PyAnimationAdapter::sample_pose)
        .def("retime", &PyAnimationAdapter::retime)
        .def("reduce_track_keys",
             &PyAnimationAdapter::reduce_track_keys)
        .def("quantize_track", &PyAnimationAdapter::quantize_track)
        .def("set_loop_mode", &PyAnimationAdapter::set_loop_mode)
        .def_property_readonly("duration",
                               &PyAnimationAdapter::duration)
        .def_property_readonly("track_count",
                               &PyAnimationAdapter::track_count);

    py::class_<PyRigAdapter>(m, "RigAdapter")
        .def(py::init<>())
        .def("add_bone", &PyRigAdapter::add_bone, py::arg("name"),
             py::arg("parent_id") = 0u,
             py::arg("translation") = py::make_tuple(0, 0, 0),
             py::arg("rotation") = py::make_tuple(0, 0, 0),
             py::arg("scale") = py::make_tuple(1, 1, 1))
        .def("remove_bone", &PyRigAdapter::remove_bone)
        .def("rename_bone", &PyRigAdapter::rename_bone)
        .def("set_parent", &PyRigAdapter::set_parent,
             py::arg("bone_id"), py::arg("parent_id") = 0u)
        .def("set_bone_local_pose",
             &PyRigAdapter::set_bone_local_pose, py::arg("bone_id"),
             py::arg("translation"), py::arg("rotation"),
             py::arg("scale") = py::make_tuple(1, 1, 1))
        .def("reset_pose_to_bind", &PyRigAdapter::reset_pose_to_bind)
        .def("set_vertex_positions",
             &PyRigAdapter::set_vertex_positions)
        .def("auto_bind", &PyRigAdapter::auto_bind,
             py::arg("max_influences") = 4u)
        .def("normalize_weights", &PyRigAdapter::normalize_weights)
        .def("diagnose_weights", &PyRigAdapter::diagnose_weights)
        .def("cleanup_weights", &PyRigAdapter::cleanup_weights)
        .def("smooth_weights", &PyRigAdapter::smooth_weights)
        .def("mirror_weights", &PyRigAdapter::mirror_weights)
        .def("evaluate_pose", &PyRigAdapter::evaluate_pose)
        .def("deform_vertices", &PyRigAdapter::deform_vertices)
        .def("build_runtime_skeleton",
             &PyRigAdapter::build_runtime_skeleton)
        .def("skin_snapshot", &PyRigAdapter::skin_snapshot)
        .def_property_readonly("bone_count", &PyRigAdapter::bone_count);

    py::class_<PySculptAdapter>(m, "SculptAdapter")
        .def(py::init<py::object, py::object, const std::string&>(),
             py::arg("positions"), py::arg("indices"),
             py::arg("name") = "SculptMesh")
        .def("brush", &PySculptAdapter::brush, py::arg("type"),
             py::arg("center"), py::arg("radius"), py::arg("strength"),
             py::arg("falloff") = 2.0f,
             py::arg("grab_delta") = py::make_tuple(0, 0, 0),
             py::arg("flatten_normal") = py::make_tuple(0, 1, 0),
             py::arg("mirror_mask") = 0u)
        .def("paint_mask", &PySculptAdapter::paint_mask)
        .def("clear_mask", &PySculptAdapter::clear_mask)
        .def("invert_mask", &PySculptAdapter::invert_mask)
        .def("blur_mask", &PySculptAdapter::blur_mask)
        .def("grow_mask", &PySculptAdapter::grow_mask,
             py::arg("iterations"), py::arg("strength") = 1.0f)
        .def("shrink_mask", &PySculptAdapter::shrink_mask,
             py::arg("iterations"), py::arg("strength") = 1.0f)
        .def("set_locked", &PySculptAdapter::set_locked,
             py::arg("indices"), py::arg("locked") = true)
        .def("smooth", &PySculptAdapter::smooth)
        .def("subdivide", &PySculptAdapter::subdivide,
             py::arg("iterations") = 1)
        .def("decimate", &PySculptAdapter::decimate)
        .def("symmetrize", &PySculptAdapter::symmetrize,
             py::arg("axis"), py::arg("keep_positive") = true,
             py::arg("epsilon") = 1e-4f)
        .def("recompute_normals", &PySculptAdapter::recompute_normals)
        .def("diagnose", &PySculptAdapter::diagnose)
        .def("mesh", &PySculptAdapter::mesh)
        .def_property_readonly("vertex_count",
                               &PySculptAdapter::vertex_count)
        .def_property_readonly("triangle_count",
                               &PySculptAdapter::triangle_count)
        .def_property_readonly("is_valid", &PySculptAdapter::is_valid);

    py::class_<PyProceduralMeshAdapter>(m, "ProceduralMeshAdapter")
        .def(py::init<>())
        .def("set_mesh", &PyProceduralMeshAdapter::set_mesh)
        .def("create_cube", &PyProceduralMeshAdapter::create_cube)
        .def("create_sphere", &PyProceduralMeshAdapter::create_sphere,
             py::arg("radius"), py::arg("segments") = 16)
        .def("create_plane", &PyProceduralMeshAdapter::create_plane)
        .def("create_cylinder", &PyProceduralMeshAdapter::create_cylinder,
             py::arg("radius"), py::arg("height"),
             py::arg("segments") = 16)
        .def("analyze", &PyProceduralMeshAdapter::analyze)
        .def("cleanup", &PyProceduralMeshAdapter::cleanup,
             py::arg("weld_by_distance") = true,
             py::arg("weld_threshold") = 0.001f,
             py::arg("remove_degenerate_faces") = true,
             py::arg("remove_duplicate_faces") = true,
             py::arg("remove_interior_faces") = true,
             py::arg("remove_loose_vertices") = true)
        .def("center_to_origin",
             &PyProceduralMeshAdapter::center_to_origin)
        .def("bake_transform", &PyProceduralMeshAdapter::bake_transform)
        .def("recalculate_normals",
             &PyProceduralMeshAdapter::recalculate_normals)
        .def("proportional_translate",
             &PyProceduralMeshAdapter::proportional_translate,
             py::arg("selected"), py::arg("delta"), py::arg("radius"),
             py::arg("falloff") = "linear",
             py::arg("connected_only") = false)
        .def("subdivide_faces",
             &PyProceduralMeshAdapter::subdivide_faces)
        .def("extrude_faces", &PyProceduralMeshAdapter::extrude_faces)
        .def("extrude_faces_along_normals",
             &PyProceduralMeshAdapter::extrude_faces_along_normals)
        .def("bevel_faces", &PyProceduralMeshAdapter::bevel_faces,
             py::arg("faces"), py::arg("inset_fraction"), py::arg("depth"),
             py::arg("segments") = 1u)
        .def("symmetrize", &PyProceduralMeshAdapter::symmetrize,
             py::arg("axis"), py::arg("keep_positive") = true,
             py::arg("epsilon") = 1e-4f)
        .def("split_components",
             &PyProceduralMeshAdapter::split_components)
        .def("remove_small_components",
             &PyProceduralMeshAdapter::remove_small_components)
        .def("keep_largest_component",
             &PyProceduralMeshAdapter::keep_largest_component)
        .def("mesh", &PyProceduralMeshAdapter::mesh)
        .def_property_readonly("vertex_count",
                               &PyProceduralMeshAdapter::vertex_count)
        .def_property_readonly("triangle_count",
                               &PyProceduralMeshAdapter::triangle_count)
        .def_property_readonly("is_valid",
                               &PyProceduralMeshAdapter::is_valid);
}
