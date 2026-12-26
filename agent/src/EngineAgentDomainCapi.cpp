// EngineAgent domain adapter core C ABI (AI-6.3b / ABI v1.11).
//
// Opaque live-set handles over the existing header-only domain adapters:
// UV, material graph, animation, rig, sculpt and procedural mesh.

#include "engine_agent/capi.h"

#include "engine_agent/AgentAnimationAdapter.h"
#include "engine_agent/AgentMaterialGraphAdapter.h"
#include "engine_agent/AgentProceduralMeshAdapter.h"
#include "engine_agent/AgentRigAdapter.h"
#include "engine_agent/AgentSculptAdapter.h"
#include "engine_agent/AgentUvAdapter.h"
#include "Engine/Editor/MaterialGraph/MaterialGraphSerialization.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr uint32_t kMagicUv = 0x55563031u;
constexpr uint32_t kMagicMaterial = 0x4D473031u;
constexpr uint32_t kMagicAnimation = 0x414E3031u;
constexpr uint32_t kMagicRig = 0x52494731u;
constexpr uint32_t kMagicSculpt = 0x53433031u;
constexpr uint32_t kMagicMesh = 0x4D534831u;
constexpr uint32_t kMaxDomainVertices = ENGINE_AGENT_DOMAIN_MAX_VERTICES;

struct DomainHandleBase {
    uint32_t magic;
    explicit DomainHandleBase(uint32_t value) : magic(value) {}
    virtual ~DomainHandleBase() = default;
};

std::mutex g_DomainMutex;
std::unordered_set<DomainHandleBase*> g_LiveDomainHandles;

template <typename T>
T* FindDomainLocked(void* raw, uint32_t magic) {
    if (!raw) return nullptr;
    auto* base = static_cast<DomainHandleBase*>(raw);
    if (g_LiveDomainHandles.find(base) == g_LiveDomainHandles.end())
        return nullptr;
    if (base->magic != magic) return nullptr;
    return static_cast<T*>(raw);
}

bool RegisterDomainHandle(DomainHandleBase* handle) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        g_LiveDomainHandles.insert(handle);
        return true;
    } catch (...) {
        return false;
    }
}

void DestroyDomainHandle(void* raw, uint32_t magic) {
    if (!raw) return;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* base = static_cast<DomainHandleBase*>(raw);
        auto it = g_LiveDomainHandles.find(base);
        if (it == g_LiveDomainHandles.end() || base->magic != magic) return;
        g_LiveDomainHandles.erase(it);
        delete base;
    } catch (...) {
    }
}

struct UvDomainHandle : DomainHandleBase {
    Engine::Mesh mesh;
    Engine::UvDocument doc;
    std::unique_ptr<engine_agent::AgentUvAdapter> adapter;

    UvDomainHandle(Engine::Mesh m, Engine::UvDocument d)
        : DomainHandleBase(kMagicUv),
          mesh(std::move(m)),
          doc(std::move(d)) {
        adapter =
            std::make_unique<engine_agent::AgentUvAdapter>(mesh, doc);
    }
};

struct MaterialDomainHandle : DomainHandleBase {
    engine_agent::AgentMaterialGraphAdapter adapter;
    MaterialDomainHandle() : DomainHandleBase(kMagicMaterial) {}
};

struct AnimationDomainHandle : DomainHandleBase {
    engine_agent::AgentAnimationAdapter adapter;
    AnimationDomainHandle() : DomainHandleBase(kMagicAnimation) {}
};

struct RigDomainHandle : DomainHandleBase {
    engine_agent::AgentRigAdapter adapter;
    RigDomainHandle() : DomainHandleBase(kMagicRig) {}
};

struct SculptDomainHandle : DomainHandleBase {
    engine_agent::AgentSculptAdapter adapter;
    SculptDomainHandle() : DomainHandleBase(kMagicSculpt) {}
};

struct MeshDomainHandle : DomainHandleBase {
    engine_agent::AgentProceduralMeshAdapter adapter;
    MeshDomainHandle() : DomainHandleBase(kMagicMesh) {}
};

Engine::Vec3 ToEngineVec3(const EngineAgentVec3& value) {
    return Engine::Vec3(value.x, value.y, value.z);
}

EngineAgentVec3 ToAbiVec3(const Engine::Vec3& value) {
    return EngineAgentVec3{value.x, value.y, value.z};
}

void FillUvMetrics(const engine_agent::AgentUvMetrics& metrics,
                   EngineAgentUvMetrics& out) {
    out.degenerate_faces = metrics.degenerateFaces;
    out.overlapping_faces = metrics.overlappingFaces;
    out.max_area_distortion = metrics.maxAreaDistortion;
    out.max_angle_distortion_degrees =
        metrics.maxAngleDistortionDegrees;
    out.max_overlap_fraction = metrics.maxOverlapFraction;
}

bool WriteFixedField(char* destination, size_t capacity,
                     const std::string& value) {
    if (value.size() >= capacity) return false;
    std::memset(destination, 0, capacity);
    if (!value.empty()) std::memcpy(destination, value.data(), value.size());
    return true;
}

bool ValidateArrayOutput(const void* out, uint32_t capacity,
                         const uint32_t* outCount) {
    if (!outCount) return false;
    if (!out && capacity != 0) return false;
    return true;
}

template <typename T>
int32_t WriteDomainArray(const std::vector<T>& data, T* out,
                         uint32_t capacity, uint32_t* outCount) {
    if (!outCount) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (!out && capacity != 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (out && data.size() > capacity)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (out && !data.empty())
        std::memcpy(out, data.data(), data.size() * sizeof(T));
    *outCount = static_cast<uint32_t>(data.size());
    return ENGINE_AGENT_OK;
}

bool ValidateDomainVertices(const EngineAgentVec3* positions,
                            uint32_t count) {
    if (!positions || count == 0 || count > kMaxDomainVertices) return false;
    for (uint32_t i = 0; i < count; ++i) {
        if (!std::isfinite(positions[i].x) ||
            !std::isfinite(positions[i].y) ||
            !std::isfinite(positions[i].z))
            return false;
    }
    return true;
}

bool ValidateDomainIndices(const uint32_t* indices, uint32_t count,
                           uint32_t vertexCount) {
    if (!indices || count == 0 || count % 3u != 0u) return false;
    const uint64_t maxIndices =
        static_cast<uint64_t>(ENGINE_AGENT_DOMAIN_MAX_VERTICES) * 6ull;
    if (count > maxIndices) return false;
    for (uint32_t i = 0; i < count; ++i) {
        if (indices[i] >= vertexCount) return false;
    }
    return true;
}

bool ParseDomainKind(const char* kind, Engine::MaterialGraph::MaterialNodeKind& out) {
    if (!kind || kind[0] == '\0') return false;
    return Engine::MaterialGraph::ParseMaterialNodeKind(std::string(kind), out);
}

}  // namespace

/* ── UV adapter C ABI ─────────────────────────────────────────────────── */

ENGINE_AGENT_API EngineAgentUvHandle EngineAgent_UvCreate(
    const EngineAgentVec3* positions, uint32_t vertex_count,
    const uint32_t* indices, uint32_t index_count, const float* uvs) {
    try {
        if (!ValidateDomainVertices(positions, vertex_count) ||
            !ValidateDomainIndices(indices, index_count, vertex_count)) {
            return nullptr;
        }
        std::vector<Engine::Vertex3D> vertices;
        vertices.reserve(vertex_count);
        std::vector<Engine::Vec2> uvList;
        uvList.reserve(vertex_count);
        for (uint32_t i = 0; i < vertex_count; ++i) {
            Engine::Vertex3D vertex;
            vertex.position = ToEngineVec3(positions[i]);
            vertex.normal = Engine::Vec3(0.0f, 1.0f, 0.0f);
            Engine::Vec2 uv(0.0f, 0.0f);
            if (uvs) {
                uv = Engine::Vec2(uvs[i * 2u], uvs[i * 2u + 1u]);
                if (!std::isfinite(uv.x) || !std::isfinite(uv.y))
                    return nullptr;
            }
            vertex.texCoord = uv;
            uvList.push_back(uv);
            vertices.push_back(vertex);
        }
        Engine::Mesh mesh;
        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::vector<uint32_t>(indices, indices + index_count));
        Engine::UvDocument doc;
        doc.channel = 0;
        doc.uvs = std::move(uvList);
        doc.triangles.assign(indices, indices + index_count);
        if (!Engine::ValidateUvDocumentForMesh(mesh, doc)) return nullptr;
        auto handle = std::make_unique<UvDomainHandle>(std::move(mesh),
                                                       std::move(doc));
        if (!handle->adapter->IsValid()) return nullptr;
        if (!RegisterDomainHandle(handle.get())) return nullptr;
        return handle.release();
    } catch (...) {
        return nullptr;
    }
}

ENGINE_AGENT_API void EngineAgent_UvDestroy(EngineAgentUvHandle handle) {
    DestroyDomainHandle(handle, kMagicUv);
}

ENGINE_AGENT_API int32_t EngineAgent_UvAnalyze(
    EngineAgentUvHandle handle, EngineAgentUvMetrics* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<UvDomainHandle>(handle, kMagicUv);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        engine_agent::AgentUvMetrics metrics;
        if (!h->adapter->Analyze(metrics))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        FillUvMetrics(metrics, *out);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_UvRepair(
    EngineAgentUvHandle handle, int32_t projection, float padding,
    float max_area_distortion, float max_angle_distortion_degrees,
    float max_overlap_fraction, EngineAgentUvMetrics* out_metrics) {
    if (!out_metrics || projection < ENGINE_AGENT_UV_PROJECTION_BOX ||
        projection > ENGINE_AGENT_UV_PROJECTION_SPHERICAL_Z) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<UvDomainHandle>(handle, kMagicUv);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        engine_agent::AgentUvMetrics metrics;
        if (!h->adapter->Repair(
                static_cast<engine_agent::AgentUvProjection>(projection),
                padding, &metrics, max_area_distortion,
                max_angle_distortion_degrees, max_overlap_fraction)) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        FillUvMetrics(metrics, *out_metrics);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_UvGetUvs(
    EngineAgentUvHandle handle, float* out_uvs, uint32_t capacity_vertices,
    uint32_t* out_count) {
    if (!out_count || (!out_uvs && capacity_vertices != 0))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<UvDomainHandle>(handle, kMagicUv);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const size_t count = h->doc.uvs.size();
        if (out_uvs && capacity_vertices < count)
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        if (out_uvs) {
            for (size_t i = 0; i < count; ++i) {
                out_uvs[i * 2u] = h->doc.uvs[i].x;
                out_uvs[i * 2u + 1u] = h->doc.uvs[i].y;
            }
        }
        *out_count = static_cast<uint32_t>(count);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

/* ── Material graph C ABI ─────────────────────────────────────────────── */

ENGINE_AGENT_API EngineAgentMaterialGraphHandle
EngineAgent_MaterialGraphCreate(void) {
    try {
        auto handle = std::make_unique<MaterialDomainHandle>();
        if (!RegisterDomainHandle(handle.get())) return nullptr;
        return handle.release();
    } catch (...) {
        return nullptr;
    }
}

ENGINE_AGENT_API void EngineAgent_MaterialGraphDestroy(
    EngineAgentMaterialGraphHandle handle) {
    DestroyDomainHandle(handle, kMagicMaterial);
}

ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphAddNode(
    EngineAgentMaterialGraphHandle handle, const char* kind,
    const char* name, float x, float y, uint32_t* out_node_id) {
    if (!out_node_id) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    Engine::MaterialGraph::MaterialNodeKind nodeKind;
    if (!ParseDomainKind(kind, nodeKind))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MaterialDomainHandle>(
            handle, kMagicMaterial);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const uint32_t id = h->adapter.AddNode(
            nodeKind, Engine::Vec2(x, y), name ? name : "");
        if (id == 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        *out_node_id = id;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphAddLink(
    EngineAgentMaterialGraphHandle handle, uint32_t from_node,
    uint32_t from_output, uint32_t to_node, uint32_t to_input,
    uint32_t* out_link_id) {
    if (!out_link_id) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MaterialDomainHandle>(
            handle, kMagicMaterial);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const uint32_t id = h->adapter.AddLink(from_node, from_output,
                                               to_node, to_input);
        if (id == 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        *out_link_id = id;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphSetNodeValues(
    EngineAgentMaterialGraphHandle handle, uint32_t node_id,
    const float values[4]) {
    if (!values) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MaterialDomainHandle>(
            handle, kMagicMaterial);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        if (!h->adapter.SetNodeValues(
                node_id, {values[0], values[1], values[2], values[3]})) {
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphSetTexturePath(
    EngineAgentMaterialGraphHandle handle, uint32_t node_id,
    const char* path) {
    if (!path) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MaterialDomainHandle>(
            handle, kMagicMaterial);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        if (!h->adapter.SetTexturePath(node_id, path))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

namespace {

struct MaterialCompileOutput {
    bool compiled = false;
    std::string glsl;
    std::vector<EngineAgentMaterialIssue> issues;
};

void FillMaterialIssues(
    const std::vector<Engine::MaterialGraph::MaterialGraphIssue>& source,
    std::vector<EngineAgentMaterialIssue>& out) {
    out.clear();
    out.reserve(source.size());
    for (const auto& issue : source) {
        EngineAgentMaterialIssue entry{};
        entry.severity = static_cast<uint32_t>(issue.severity);
        entry.node_id = issue.nodeId;
        entry.link_id = issue.linkId;
        entry.reserved = 0;
        WriteFixedField(entry.code, sizeof(entry.code), issue.code);
        WriteFixedField(entry.message, sizeof(entry.message),
                        issue.message);
        out.push_back(entry);
    }
}

void FillCompiledOutput(
    const Engine::MaterialGraph::MaterialCompiledShader& shader,
    bool compiled, MaterialCompileOutput& out) {
    out.compiled = compiled;
    out.glsl = compiled ? shader.glsl : std::string();
    FillMaterialIssues(shader.issues, out.issues);
}

int32_t WriteMaterialCompileOutput(
    const MaterialCompileOutput& output, int32_t* out_compiled,
    char* out_glsl, int32_t glsl_cap, EngineAgentMaterialIssue* out_issues,
    uint32_t issue_capacity, uint32_t* out_issue_count) {
    if (!out_compiled || !out_issue_count) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (!out_issues && issue_capacity != 0)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (out_issues && issue_capacity < output.issues.size())
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (glsl_cap < 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (!out_glsl && glsl_cap != 0)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    if (out_glsl &&
        (glsl_cap <= 0 ||
         output.glsl.size() + 1u > static_cast<size_t>(glsl_cap))) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    if (out_issues && !output.issues.empty()) {
        std::memcpy(out_issues, output.issues.data(),
                    output.issues.size() * sizeof(EngineAgentMaterialIssue));
    }
    if (out_glsl) {
        std::memcpy(out_glsl, output.glsl.data(), output.glsl.size());
        out_glsl[output.glsl.size()] = '\0';
    }
    *out_compiled = output.compiled ? 1 : 0;
    *out_issue_count = static_cast<uint32_t>(output.issues.size());
    return ENGINE_AGENT_OK;
}

}  // namespace

ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphCompile(
    EngineAgentMaterialGraphHandle handle, int32_t* out_compiled,
    char* out_glsl, int32_t glsl_cap, EngineAgentMaterialIssue* out_issues,
    uint32_t issue_capacity, uint32_t* out_issue_count) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MaterialDomainHandle>(
            handle, kMagicMaterial);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::MaterialGraph::MaterialCompiledShader shader;
        const bool compiled = h->adapter.Compile(shader);
        MaterialCompileOutput output;
        FillCompiledOutput(shader, compiled, output);
        return WriteMaterialCompileOutput(
            output, out_compiled, out_glsl, glsl_cap, out_issues,
            issue_capacity, out_issue_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MaterialGraphAutoRepairCompile(
    EngineAgentMaterialGraphHandle handle, int32_t max_iterations,
    int32_t* out_compiled, char* out_glsl, int32_t glsl_cap,
    EngineAgentMaterialIssue* out_issues, uint32_t issue_capacity,
    uint32_t* out_issue_count) {
    if (max_iterations <= 0 || max_iterations > 64)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MaterialDomainHandle>(
            handle, kMagicMaterial);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        std::vector<uint32_t> repaired;
        Engine::MaterialGraph::MaterialCompiledShader shader;
        const bool ok = h->adapter.AutoRepairCompile(
            &repaired, &shader, max_iterations);
        MaterialCompileOutput output;
        if (ok) {
            FillCompiledOutput(shader, true, output);
        } else {
            Engine::MaterialGraph::MaterialCompiledShader current;
            h->adapter.Compile(current);
            FillCompiledOutput(current, false, output);
        }
        return WriteMaterialCompileOutput(
            output, out_compiled, out_glsl, glsl_cap, out_issues,
            issue_capacity, out_issue_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

/* ── Animation adapter C ABI ──────────────────────────────────────────── */

ENGINE_AGENT_API EngineAgentAnimationHandle EngineAgent_AnimationCreate(void) {
    try {
        auto handle = std::make_unique<AnimationDomainHandle>();
        if (!RegisterDomainHandle(handle.get())) return nullptr;
        return handle.release();
    } catch (...) {
        return nullptr;
    }
}

ENGINE_AGENT_API void EngineAgent_AnimationDestroy(
    EngineAgentAnimationHandle handle) {
    DestroyDomainHandle(handle, kMagicAnimation);
}

ENGINE_AGENT_API int32_t EngineAgent_AnimationAddTrack(
    EngineAgentAnimationHandle handle, const char* name,
    int32_t property_type, const char* target_path, const char* property,
    uint32_t* out_track_id) {
    if (!name || name[0] == '\0' || !out_track_id ||
        property_type < ENGINE_AGENT_ANIMATION_PROPERTY_FLOAT ||
        property_type > ENGINE_AGENT_ANIMATION_PROPERTY_VEC4) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<AnimationDomainHandle>(
            handle, kMagicAnimation);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const uint32_t id = h->adapter.AddTrack(
            name,
            static_cast<Engine::AnimationPropertyType>(property_type));
        if (id == 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        const std::string target = target_path ? target_path : "";
        const std::string prop = property ? property : "";
        if (!target.empty() || !prop.empty()) {
            if (!h->adapter.SetTrackTarget(id, target, prop)) {
                h->adapter.RemoveTrack(id);
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
            }
        }
        *out_track_id = id;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_AnimationAddKeyframe(
    EngineAgentAnimationHandle handle, uint32_t track_id, float time,
    const float values[4], uint32_t* out_keyframe_id) {
    if (!values || !out_keyframe_id)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<AnimationDomainHandle>(
            handle, kMagicAnimation);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const std::array<float, 4> array{
            values[0], values[1], values[2], values[3]};
        const uint32_t id = h->adapter.AddKeyframe(track_id, time, array);
        if (id == 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        *out_keyframe_id = id;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_AnimationSamplePose(
    EngineAgentAnimationHandle handle, const char* target_path, float time,
    EngineAgentAnimationPose* out_pose) {
    if (!target_path || !out_pose) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<AnimationDomainHandle>(
            handle, kMagicAnimation);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::Animation::EditorAnimationPose pose;
        if (!h->adapter.SamplePose(target_path, time, pose))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        EngineAgentAnimationPose output{};
        output.position = ToAbiVec3(pose.position);
        output.rotation = ToAbiVec3(pose.rotation);
        output.scale = ToAbiVec3(pose.scale);
        output.has_position = pose.hasPosition ? 1u : 0u;
        output.has_rotation = pose.hasRotation ? 1u : 0u;
        output.has_scale = pose.hasScale ? 1u : 0u;
        *out_pose = output;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_AnimationRetime(
    EngineAgentAnimationHandle handle, float scale, float offset) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<AnimationDomainHandle>(
            handle, kMagicAnimation);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        return h->adapter.Retime(scale, offset)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

/* ── Rig adapter C ABI ────────────────────────────────────────────────── */

ENGINE_AGENT_API EngineAgentRigHandle EngineAgent_RigCreate(void) {
    try {
        auto handle = std::make_unique<RigDomainHandle>();
        if (!RegisterDomainHandle(handle.get())) return nullptr;
        return handle.release();
    } catch (...) {
        return nullptr;
    }
}

ENGINE_AGENT_API void EngineAgent_RigDestroy(EngineAgentRigHandle handle) {
    DestroyDomainHandle(handle, kMagicRig);
}

ENGINE_AGENT_API int32_t EngineAgent_RigAddBone(
    EngineAgentRigHandle handle, const char* name, uint32_t parent_bone_id,
    const EngineAgentVec3* translation, const EngineAgentVec3* rotation,
    const EngineAgentVec3* scale, uint32_t* out_bone_id) {
    if (!name || !out_bone_id) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<RigDomainHandle>(handle, kMagicRig);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::Rig::EditorRigTransform transform;
        if (translation) transform.translation = ToEngineVec3(*translation);
        if (rotation) transform.rotation = ToEngineVec3(*rotation);
        if (scale) transform.scale = ToEngineVec3(*scale);
        const uint32_t id =
            h->adapter.AddBone(name, parent_bone_id, transform);
        if (id == 0) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        *out_bone_id = id;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_RigSetVertexPositions(
    EngineAgentRigHandle handle, const EngineAgentVec3* positions,
    uint32_t count) {
    if (!ValidateDomainVertices(positions, count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<RigDomainHandle>(handle, kMagicRig);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        std::vector<Engine::Vec3> converted;
        converted.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
            converted.push_back(ToEngineVec3(positions[i]));
        return h->adapter.SetVertexPositions(converted)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_RigAutoBind(
    EngineAgentRigHandle handle, uint32_t max_influences) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<RigDomainHandle>(handle, kMagicRig);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        return h->adapter.AutoBindFromBindPose(max_influences)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_RigSetBoneLocalPose(
    EngineAgentRigHandle handle, uint32_t bone_id,
    const EngineAgentVec3* translation, const EngineAgentVec3* rotation,
    const EngineAgentVec3* scale) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<RigDomainHandle>(handle, kMagicRig);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::Rig::EditorRigTransform transform;
        if (translation) transform.translation = ToEngineVec3(*translation);
        if (rotation) transform.rotation = ToEngineVec3(*rotation);
        if (scale) transform.scale = ToEngineVec3(*scale);
        return h->adapter.SetBoneLocalPose(bone_id, transform)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_RigResetPoseToBind(
    EngineAgentRigHandle handle) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<RigDomainHandle>(handle, kMagicRig);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        return h->adapter.ResetPoseToBind() ? ENGINE_AGENT_OK
                                            : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_RigDeformVertices(
    EngineAgentRigHandle handle, EngineAgentVec3* out_positions,
    uint32_t capacity, uint32_t* out_count) {
    if (!ValidateArrayOutput(out_positions, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<RigDomainHandle>(handle, kMagicRig);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        std::vector<Engine::Vec3> deformed;
        if (!h->adapter.DeformVertices(deformed))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        std::vector<EngineAgentVec3> output;
        output.reserve(deformed.size());
        for (const auto& value : deformed) output.push_back(ToAbiVec3(value));
        return WriteDomainArray(output, out_positions, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

/* ── Sculpt adapter C ABI ─────────────────────────────────────────────── */

ENGINE_AGENT_API EngineAgentSculptHandle EngineAgent_SculptCreateFromMesh(
    const EngineAgentVec3* positions, const EngineAgentVec3* normals,
    uint32_t vertex_count, const uint32_t* indices, uint32_t index_count,
    const char* name) {
    try {
        if (!ValidateDomainVertices(positions, vertex_count) ||
            !ValidateDomainIndices(indices, index_count, vertex_count)) {
            return nullptr;
        }
        std::vector<Engine::Vertex3D> vertices;
        vertices.reserve(vertex_count);
        for (uint32_t i = 0; i < vertex_count; ++i) {
            Engine::Vertex3D vertex;
            vertex.position = ToEngineVec3(positions[i]);
            if (normals) {
                vertex.normal = ToEngineVec3(normals[i]);
                if (!std::isfinite(vertex.normal.x) ||
                    !std::isfinite(vertex.normal.y) ||
                    !std::isfinite(vertex.normal.z))
                    return nullptr;
            } else {
                vertex.normal = Engine::Vec3(0.0f, 1.0f, 0.0f);
            }
            vertices.push_back(vertex);
        }
        Engine::Mesh mesh;
        mesh.SetVertices(std::move(vertices));
        mesh.SetIndices(std::vector<uint32_t>(indices, indices + index_count));
        auto handle = std::make_unique<SculptDomainHandle>();
        if (!handle->adapter.ImportMesh(mesh, name ? name : "SculptMesh"))
            return nullptr;
        if (!RegisterDomainHandle(handle.get())) return nullptr;
        return handle.release();
    } catch (...) {
        return nullptr;
    }
}

ENGINE_AGENT_API void EngineAgent_SculptDestroy(
    EngineAgentSculptHandle handle) {
    DestroyDomainHandle(handle, kMagicSculpt);
}

ENGINE_AGENT_API int32_t EngineAgent_SculptApplyBrush(
    EngineAgentSculptHandle handle, const EngineAgentSculptBrush* brush) {
    if (!brush || brush->type < ENGINE_AGENT_SCULPT_BRUSH_DRAW ||
        brush->type > ENGINE_AGENT_SCULPT_BRUSH_CREASE) {
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    }
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::Sculpt::SculptBrushParams params;
        params.type =
            static_cast<Engine::Sculpt::SculptBrushType>(brush->type);
        params.center = ToEngineVec3(brush->center);
        params.grabDelta = ToEngineVec3(brush->grab_delta);
        params.flattenNormal = ToEngineVec3(brush->flatten_normal);
        params.radius = brush->radius;
        params.strength = brush->strength;
        params.falloff = brush->falloff;
        params.mirrorMask = brush->mirror_mask;
        return h->adapter.ApplyBrush(params)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SculptSubdivide(
    EngineAgentSculptHandle handle, int32_t iterations) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        return h->adapter.Subdivide(iterations)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SculptSymmetrize(
    EngineAgentSculptHandle handle, int32_t axis, int32_t keep_positive,
    float epsilon) {
    if (axis < 0 || axis > 2) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        return h->adapter.Symmetrize(axis, keep_positive != 0, epsilon)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SculptSetLocked(
    EngineAgentSculptHandle handle, const uint32_t* indices, uint32_t count,
    int32_t locked) {
    if (!indices || count == 0 || count > kMaxDomainVertices)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const std::vector<uint32_t> values(indices, indices + count);
        return h->adapter.SetLocked(values, locked != 0)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SculptPaintMask(
    EngineAgentSculptHandle handle, const EngineAgentVec3* center,
    float radius, float value) {
    if (!center) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        return h->adapter.PaintMask(ToEngineVec3(*center), radius, value)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SculptGetCounts(
    EngineAgentSculptHandle handle, uint32_t* out_vertices,
    uint32_t* out_triangles) {
    if (!out_vertices || !out_triangles)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        *out_vertices =
            static_cast<uint32_t>(h->adapter.GetMesh().vertices.size());
        *out_triangles =
            static_cast<uint32_t>(h->adapter.GetMesh().TriangleCount());
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SculptExportVertices(
    EngineAgentSculptHandle handle, EngineAgentSculptVertex* out_vertices,
    uint32_t capacity, uint32_t* out_count) {
    if (!ValidateArrayOutput(out_vertices, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const auto& vertices = h->adapter.GetMesh().vertices;
        std::vector<EngineAgentSculptVertex> output;
        output.reserve(vertices.size());
        for (const auto& vertex : vertices) {
            EngineAgentSculptVertex entry{};
            entry.position = ToAbiVec3(vertex.position);
            entry.normal = ToAbiVec3(vertex.normal);
            entry.mask = vertex.mask;
            entry.locked = vertex.locked ? 1u : 0u;
            output.push_back(entry);
        }
        return WriteDomainArray(output, out_vertices, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_SculptExportIndices(
    EngineAgentSculptHandle handle, uint32_t* out_indices,
    uint32_t capacity, uint32_t* out_count) {
    if (!ValidateArrayOutput(out_indices, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<SculptDomainHandle>(handle, kMagicSculpt);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const auto& triangles = h->adapter.GetMesh().triangles;
        return WriteDomainArray(triangles, out_indices, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

/* ── Procedural mesh adapter C ABI ────────────────────────────────────── */

ENGINE_AGENT_API EngineAgentDomainMeshHandle EngineAgent_MeshCreate(void) {
    try {
        auto handle = std::make_unique<MeshDomainHandle>();
        if (!RegisterDomainHandle(handle.get())) return nullptr;
        return handle.release();
    } catch (...) {
        return nullptr;
    }
}

ENGINE_AGENT_API void EngineAgent_MeshDestroy(
    EngineAgentDomainMeshHandle handle) {
    DestroyDomainHandle(handle, kMagicMesh);
}

ENGINE_AGENT_API int32_t EngineAgent_MeshCreatePrimitive(
    EngineAgentDomainMeshHandle handle, int32_t primitive, float a, float b,
    int32_t segments) {
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        bool ok = false;
        switch (primitive) {
            case ENGINE_AGENT_MESH_PRIMITIVE_CUBE:
                ok = h->adapter.CreateCube(a);
                break;
            case ENGINE_AGENT_MESH_PRIMITIVE_SPHERE:
                ok = h->adapter.CreateSphere(a, segments);
                break;
            case ENGINE_AGENT_MESH_PRIMITIVE_PLANE:
                ok = h->adapter.CreatePlane(a, b);
                break;
            case ENGINE_AGENT_MESH_PRIMITIVE_CYLINDER:
                ok = h->adapter.CreateCylinder(a, b, segments);
                break;
            default:
                return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        }
        return ok ? ENGINE_AGENT_OK : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshAnalyze(
    EngineAgentDomainMeshHandle handle, EngineAgentDomainMeshStats* out) {
    if (!out) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::MeshStatistics stats;
        if (!h->adapter.Analyze(stats))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        EngineAgentDomainMeshStats result{};
        result.struct_size = static_cast<uint32_t>(sizeof(result));
        result.vertex_count = static_cast<uint32_t>(stats.vertexCount);
        result.triangle_count = static_cast<uint32_t>(stats.triangleCount);
        result.surface_area = stats.surfaceArea;
        result.signed_volume = stats.signedVolume;
        result.bounds_min = ToAbiVec3(stats.boundsMin);
        result.bounds_max = ToAbiVec3(stats.boundsMax);
        result.is_closed_manifold = stats.isClosedManifold ? 1u : 0u;
        *out = result;
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshCenterToOrigin(
    EngineAgentDomainMeshHandle handle, EngineAgentVec3* out_center) {
    if (!out_center) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::Vec3 center;
        if (!h->adapter.CenterToOrigin(&center))
            return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
        *out_center = ToAbiVec3(center);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshBakeTransform(
    EngineAgentDomainMeshHandle handle, const float matrix[16]) {
    if (!matrix) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        Engine::Mat4 transform;
        for (size_t i = 0; i < 16; ++i) transform.data[i] = matrix[i];
        return h->adapter.BakeTransform(transform)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshSubdivideFaces(
    EngineAgentDomainMeshHandle handle, const uint32_t* faces,
    uint32_t count) {
    if (!faces || count == 0 || count > kMaxDomainVertices)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const std::vector<uint32_t> values(faces, faces + count);
        return h->adapter.SubdivideFaces(values)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshSymmetrize(
    EngineAgentDomainMeshHandle handle, int32_t axis, int32_t keep_positive,
    float epsilon) {
    if (axis < 0 || axis > 2) return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        return h->adapter.Symmetrize(axis, keep_positive != 0, epsilon)
                   ? ENGINE_AGENT_OK
                   : ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshGetCounts(
    EngineAgentDomainMeshHandle handle, uint32_t* out_vertices,
    uint32_t* out_triangles) {
    if (!out_vertices || !out_triangles)
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        *out_vertices = static_cast<uint32_t>(
            h->adapter.GetMesh().GetVertices().size());
        *out_triangles = static_cast<uint32_t>(
            h->adapter.GetMesh().GetIndices().size() / 3u);
        return ENGINE_AGENT_OK;
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshExportPositions(
    EngineAgentDomainMeshHandle handle, EngineAgentVec3* out_positions,
    uint32_t capacity, uint32_t* out_count) {
    if (!ValidateArrayOutput(out_positions, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const auto& vertices = h->adapter.GetMesh().GetVertices();
        std::vector<EngineAgentVec3> output;
        output.reserve(vertices.size());
        for (const auto& vertex : vertices)
            output.push_back(ToAbiVec3(vertex.position));
        return WriteDomainArray(output, out_positions, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}

ENGINE_AGENT_API int32_t EngineAgent_MeshExportIndices(
    EngineAgentDomainMeshHandle handle, uint32_t* out_indices,
    uint32_t capacity, uint32_t* out_count) {
    if (!ValidateArrayOutput(out_indices, capacity, out_count))
        return ENGINE_AGENT_ERR_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(g_DomainMutex);
        auto* h = FindDomainLocked<MeshDomainHandle>(handle, kMagicMesh);
        if (!h) return ENGINE_AGENT_ERR_INVALID_HANDLE;
        const auto& indices = h->adapter.GetMesh().GetIndices();
        return WriteDomainArray(indices, out_indices, capacity, out_count);
    } catch (...) {
        return ENGINE_AGENT_ERR_RUNTIME_EXCEPTION;
    }
}
