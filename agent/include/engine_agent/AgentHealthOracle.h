#pragma once

/**
 * @file AgentHealthOracle.h
 * @brief Scene and asset health diagnostic oracle (AI-2 / 9.448).
 *
 * Aggregates objective, structured problems with suggested repair action IDs:
 *   - missing / broken asset GUID references
 *   - zero-weight / non-normalized skin vertices
 *   - UV overlap / excessive stretch
 *   - flipped normals / non-manifold edges
 *   - GLSL compile errors keyed by NodeId
 *   - degenerate / tiny / huge entity scales
 *
 * Results are sorted deterministically by (entityId, code, subject, detail).
 * Invalid queries (non-finite thresholds, duplicate entity ids, empty shader
 * message, negative node id, issue overflow) fail closed without touching the
 * output list.
 */

#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace engine_agent {

inline constexpr size_t kAgentHealthNameMaxLength = 127;
inline constexpr size_t kAgentHealthDetailMaxLength = 255;
inline constexpr size_t kAgentHealthMaxIssues = 4096;

enum class AgentHealthSeverity : uint8_t {
    Info = 0,
    Warning = 1,
    Error = 2
};

enum class AgentHealthIssueCode : uint8_t {
    MissingAssetGuid = 1,
    BrokenAssetReference = 2,
    ZeroWeightVertex = 3,
    NonNormalizedWeight = 4,
    UvOverlap = 5,
    UvStretch = 6,
    FlippedNormal = 7,
    NonManifoldEdge = 8,
    ShaderCompileError = 9,
    LargeScale = 10,
    InvalidScale = 11
};

inline const char* AgentHealthIssueCodeName(AgentHealthIssueCode code) {
    switch (code) {
        case AgentHealthIssueCode::MissingAssetGuid: return "MissingAssetGuid";
        case AgentHealthIssueCode::BrokenAssetReference:
            return "BrokenAssetReference";
        case AgentHealthIssueCode::ZeroWeightVertex: return "ZeroWeightVertex";
        case AgentHealthIssueCode::NonNormalizedWeight:
            return "NonNormalizedWeight";
        case AgentHealthIssueCode::UvOverlap: return "UvOverlap";
        case AgentHealthIssueCode::UvStretch: return "UvStretch";
        case AgentHealthIssueCode::FlippedNormal: return "FlippedNormal";
        case AgentHealthIssueCode::NonManifoldEdge: return "NonManifoldEdge";
        case AgentHealthIssueCode::ShaderCompileError:
            return "ShaderCompileError";
        case AgentHealthIssueCode::LargeScale: return "LargeScale";
        case AgentHealthIssueCode::InvalidScale: return "InvalidScale";
    }
    return "Unknown";
}

struct AgentHealthIssue {
    uint64_t entityId = 0;
    AgentHealthSeverity severity = AgentHealthSeverity::Warning;
    AgentHealthIssueCode code = AgentHealthIssueCode::MissingAssetGuid;
    std::string subject;
    std::string detail;
    std::string suggestedActionId;
};

struct AgentHealthEntity {
    uint64_t entityId = 0;
    std::string name;
    Engine::Vec3 scale{1.0f, 1.0f, 1.0f};
    std::size_t missingAssetRefs = 0;
    std::size_t brokenAssetRefs = 0;
    std::size_t zeroWeightVertices = 0;
    std::size_t nonNormalizedWeightVertices = 0;
    std::size_t uvOverlapCount = 0;
    float uvMaxStretch = 1.0f;
    std::size_t flippedNormals = 0;
    std::size_t nonManifoldEdges = 0;
};

struct AgentHealthShaderError {
    int32_t nodeId = 0;
    std::string message;
};

struct AgentHealthQuery {
    std::vector<AgentHealthEntity> entities;
    std::vector<AgentHealthShaderError> shaderErrors;
    float scaleMin = 0.001f;
    float scaleMax = 100.0f;
    float maxUvStretch = 3.0f;
};

inline bool ValidateAgentHealthQuery(const AgentHealthQuery& query) {
    if (!std::isfinite(query.scaleMin) || query.scaleMin <= 0.0f)
        return false;
    if (!std::isfinite(query.scaleMax) ||
        query.scaleMax < query.scaleMin) {
        return false;
    }
    if (!std::isfinite(query.maxUvStretch) || query.maxUvStretch < 0.0f)
        return false;
    std::unordered_set<uint64_t> ids;
    for (const AgentHealthEntity& entity : query.entities) {
        if (entity.entityId == 0) return false;
        if (!ids.insert(entity.entityId).second) return false;
        if (entity.name.size() > kAgentHealthNameMaxLength) return false;
        if (!std::isfinite(entity.uvMaxStretch) || entity.uvMaxStretch < 0.0f)
            return false;
    }
    for (const AgentHealthShaderError& error : query.shaderErrors) {
        if (error.nodeId < 0) return false;
        if (error.message.empty() ||
            error.message.size() > kAgentHealthDetailMaxLength) {
            return false;
        }
    }
    return true;
}

inline bool CollectAgentHealthIssues(const AgentHealthQuery& query,
                                     std::vector<AgentHealthIssue>& outIssues) {
    if (!ValidateAgentHealthQuery(query)) return false;
    std::vector<AgentHealthIssue> issues;

    auto append = [&issues](uint64_t entityId, AgentHealthSeverity severity,
                            AgentHealthIssueCode code, const char* subject,
                            std::string detail,
                            const char* actionId) -> bool {
        if (issues.size() >= kAgentHealthMaxIssues) return false;
        AgentHealthIssue issue;
        issue.entityId = entityId;
        issue.severity = severity;
        issue.code = code;
        issue.subject = subject ? subject : "";
        issue.detail = std::move(detail);
        issue.suggestedActionId = actionId ? actionId : "";
        issues.push_back(std::move(issue));
        return true;
    };

    for (const AgentHealthEntity& entity : query.entities) {
        const auto& s = entity.scale;
        const bool finiteScale = std::isfinite(s.x) && std::isfinite(s.y) &&
                                 std::isfinite(s.z);
        if (!finiteScale ||
            std::fabs(s.x) < query.scaleMin ||
            std::fabs(s.y) < query.scaleMin ||
            std::fabs(s.z) < query.scaleMin) {
            if (!append(entity.entityId, AgentHealthSeverity::Error,
                        AgentHealthIssueCode::InvalidScale, "scale",
                        finiteScale ? "scale magnitude below minimum"
                                    : "non-finite scale",
                        "reset_entity_scale")) {
                return false;
            }
        } else if (std::fabs(s.x) > query.scaleMax ||
                   std::fabs(s.y) > query.scaleMax ||
                   std::fabs(s.z) > query.scaleMax) {
            if (!append(entity.entityId, AgentHealthSeverity::Warning,
                        AgentHealthIssueCode::LargeScale, "scale",
                        "scale magnitude exceeds maximum",
                        "normalize_entity_scale")) {
                return false;
            }
        }
        if (entity.missingAssetRefs > 0) {
            if (!append(entity.entityId, AgentHealthSeverity::Warning,
                        AgentHealthIssueCode::MissingAssetGuid, "asset_refs",
                        std::to_string(entity.missingAssetRefs) +
                            " missing GUID reference(s)",
                        "relink_missing_assets")) {
                return false;
            }
        }
        if (entity.brokenAssetRefs > 0) {
            if (!append(entity.entityId, AgentHealthSeverity::Error,
                        AgentHealthIssueCode::BrokenAssetReference,
                        "asset_refs",
                        std::to_string(entity.brokenAssetRefs) +
                            " broken asset reference(s)",
                        "repair_broken_asset_references")) {
                return false;
            }
        }
        if (entity.zeroWeightVertices > 0) {
            if (!append(entity.entityId, AgentHealthSeverity::Error,
                        AgentHealthIssueCode::ZeroWeightVertex, "skin_weights",
                        std::to_string(entity.zeroWeightVertices) +
                            " zero-weight vertex(es)",
                        "fix_zero_weight_vertices")) {
                return false;
            }
        }
        if (entity.nonNormalizedWeightVertices > 0) {
            if (!append(entity.entityId, AgentHealthSeverity::Warning,
                        AgentHealthIssueCode::NonNormalizedWeight,
                        "skin_weights",
                        std::to_string(entity.nonNormalizedWeightVertices) +
                            " non-normalized vertex(es)",
                        "normalize_skin_weights")) {
                return false;
            }
        }
        if (entity.uvOverlapCount > 0) {
            if (!append(entity.entityId, AgentHealthSeverity::Warning,
                        AgentHealthIssueCode::UvOverlap, "uv",
                        std::to_string(entity.uvOverlapCount) +
                            " overlapping UV triangle pair(s)",
                        "repack_uv_islands")) {
                return false;
            }
        }
        if (entity.uvMaxStretch > query.maxUvStretch) {
            if (!append(entity.entityId, AgentHealthSeverity::Warning,
                        AgentHealthIssueCode::UvStretch, "uv",
                        "UV stretch exceeds threshold",
                        "unwrap_uv_selected")) {
                return false;
            }
        }
        if (entity.flippedNormals > 0) {
            if (!append(entity.entityId, AgentHealthSeverity::Error,
                        AgentHealthIssueCode::FlippedNormal, "mesh_normals",
                        std::to_string(entity.flippedNormals) +
                            " flipped normal(s)",
                        "recalculate_normals_outside")) {
                return false;
            }
        }
        if (entity.nonManifoldEdges > 0) {
            if (!append(entity.entityId, AgentHealthSeverity::Error,
                        AgentHealthIssueCode::NonManifoldEdge,
                        "mesh_topology",
                        std::to_string(entity.nonManifoldEdges) +
                            " non-manifold edge(s)",
                        "repair_non_manifold_edges")) {
                return false;
            }
        }
    }

    for (const AgentHealthShaderError& error : query.shaderErrors) {
        if (!append(0, AgentHealthSeverity::Error,
                    AgentHealthIssueCode::ShaderCompileError,
                    ("node:" + std::to_string(error.nodeId)).c_str(),
                    error.message, "fix_shader_compile_error")) {
            return false;
        }
    }

    std::sort(issues.begin(), issues.end(),
              [](const AgentHealthIssue& a, const AgentHealthIssue& b) {
                  if (a.entityId != b.entityId) return a.entityId < b.entityId;
                  if (a.code != b.code) {
                      return static_cast<uint8_t>(a.code) <
                             static_cast<uint8_t>(b.code);
                  }
                  if (a.subject != b.subject) return a.subject < b.subject;
                  return a.detail < b.detail;
              });
    outIssues = std::move(issues);
    return true;
}

}  // namespace engine_agent
