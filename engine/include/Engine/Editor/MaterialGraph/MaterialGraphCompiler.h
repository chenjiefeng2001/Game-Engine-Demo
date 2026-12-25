#pragma once

/**
 * @file MaterialGraphCompiler.h
 * @brief Material graph CPU evaluator and deterministic GLSL emitter (9.414).
 *
 * EvaluateMaterialGraph runs the DAG in topological order, converts pin types
 * with explicit scalar/vector/color broadcast rules, and resolves the Output
 * node into a PBR surface. Texture Sample nodes require a caller-provided
 * sampler; missing providers or invalid graphs fail closed without touching
 * the output surface.
 *
 * CompileMaterialGraphToGlsl emits a self-contained GLSL 330 function plus a
 * deterministic list of texture sampler slots. Emission validates the graph,
 * rejects texture nodes without a path, sorts nodes topologically and produces
 * byte-identical output for identical graphs.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Editor/MaterialGraph/MaterialGraph.h"
#include "Engine/Core/StringID.h"
#include "Engine/Rendering/PBRTypes.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine {
namespace MaterialGraph {

    // ── Pin conversion ───────────────────────────────────────────────────

    inline uint32 MaterialTypeDimension(MaterialValueType type) {
        switch (type) {
            case MaterialValueType::Float: return 1;
            case MaterialValueType::Bool: return 1;
            case MaterialValueType::Vec2: return 2;
            case MaterialValueType::Vec3: return 3;
            case MaterialValueType::Vec4:
            case MaterialValueType::Color: return 4;
            case MaterialValueType::Texture2D: return 4;
        }
        return 1;
    }

    inline void StoreMaterialValue(MaterialValueType type, const Vec4& value,
                                   Vec4& out) {
        out = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
        switch (type) {
            case MaterialValueType::Float:
            case MaterialValueType::Bool:
                out.x = value.x;
                break;
            case MaterialValueType::Vec2:
                out.x = value.x;
                out.y = value.y;
                break;
            case MaterialValueType::Vec3:
                out.x = value.x;
                out.y = value.y;
                out.z = value.z;
                break;
            case MaterialValueType::Vec4:
            case MaterialValueType::Color:
            case MaterialValueType::Texture2D:
                out = value;
                break;
        }
    }

    /// Converts a canonical source value (only the components meaningful for
    /// @p from are populated) into the target pin type's broadcast rules.
    inline Vec4 ConvertMaterialValue(MaterialValueType from,
                                     MaterialValueType to,
                                     const Vec4& value) {
        if (from == to) return value;
        const float32 x = value.x;
        const float32 y = value.y;
        const float32 z = value.z;
        const float32 w = value.w;
        const uint32 dim = MaterialTypeDimension(from);
        switch (to) {
            case MaterialValueType::Float:
                return Vec4(x, 0.0f, 0.0f, 0.0f);
            case MaterialValueType::Bool:
                return Vec4(x != 0.0f ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
            case MaterialValueType::Vec2:
                return dim >= 2 ? Vec4(x, y, 0.0f, 0.0f)
                                : Vec4(x, x, 0.0f, 0.0f);
            case MaterialValueType::Vec3:
                if (dim == 1) return Vec4(x, x, x, 0.0f);
                if (dim == 2) return Vec4(x, y, 0.0f, 0.0f);
                return Vec4(x, y, z, 0.0f);
            case MaterialValueType::Vec4:
                if (dim == 1) return Vec4(x, x, x, x);
                if (dim == 2) return Vec4(x, y, 0.0f, 0.0f);
                if (dim == 3) return Vec4(x, y, z, 0.0f);
                return Vec4(x, y, z, w);
            case MaterialValueType::Color:
                if (dim == 1) return Vec4(x, x, x, 1.0f);
                if (dim == 2) return Vec4(x, y, 0.0f, 1.0f);
                if (dim == 3) return Vec4(x, y, z, 1.0f);
                return Vec4(x, y, z, w);
            case MaterialValueType::Texture2D:
                return Vec4(x, y, z, w);
        }
        return value;
    }

    inline bool IsFiniteVec4(const Vec4& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) &&
               std::isfinite(v.z) && std::isfinite(v.w);
    }

    /// Deterministic 2D value noise shared by the CPU evaluator and the GLSL
    /// emitter (integer hash + smoothstep interpolation, range [0, 1]).
    inline float32 MaterialNoiseHash2D(int32 x, int32 y) {
        uint32 h = static_cast<uint32>(x) * 374761393u +
                   static_cast<uint32>(y) * 668265263u;
        h = (h ^ (h >> 13u)) * 1274126177u;
        h ^= h >> 16u;
        return static_cast<float32>(h & 0x00FFFFFFu) / 16777215.0f;
    }

    inline float32 MaterialValueNoise2D(float32 u, float32 v) {
        if (!std::isfinite(u) || !std::isfinite(v) ||
            u < -2147483000.0f || u > 2147483000.0f ||
            v < -2147483000.0f || v > 2147483000.0f)
            return 0.0f;
        const float32 fi = std::floor(u);
        const float32 fj = std::floor(v);
        const int32 ix = static_cast<int32>(fi);
        const int32 iy = static_cast<int32>(fj);
        const float32 tx = u - fi;
        const float32 ty = v - fj;
        const float32 sx = tx * tx * (3.0f - 2.0f * tx);
        const float32 sy = ty * ty * (3.0f - 2.0f * ty);
        const float32 a = MaterialNoiseHash2D(ix, iy);
        const float32 b = MaterialNoiseHash2D(ix + 1, iy);
        const float32 c = MaterialNoiseHash2D(ix, iy + 1);
        const float32 d = MaterialNoiseHash2D(ix + 1, iy + 1);
        const float32 top = a + (b - a) * sx;
        const float32 bottom = c + (d - c) * sx;
        return top + (bottom - top) * sy;
    }

    /// Schlick-style fresnel term shared by the CPU evaluator and GLSL: the
    /// normal/view vectors fall back to (0,0,1) when degenerate or zero,
    /// N·V is clamped to [0,1], the base is 1 - N·V and exponent <= 0 yields 1.
    inline float32 MaterialFresnel3D(const Vec3& normal, const Vec3& viewDir,
                                     float32 exponent) {
        if (!std::isfinite(exponent)) return 0.0f;
        Vec3 n = normal;
        const float32 nLength = Vec3::Length(n);
        if (nLength > 1e-8f && std::isfinite(nLength))
            n = n / nLength;
        else
            n = Vec3(0.0f, 0.0f, 1.0f);
        Vec3 v = viewDir;
        const float32 vLength = Vec3::Length(v);
        if (vLength > 1e-8f && std::isfinite(vLength))
            v = v / vLength;
        else
            v = Vec3(0.0f, 0.0f, 1.0f);
        float32 ndv = Vec3::Dot(n, v);
        ndv = (std::max)(0.0f, (std::min)(1.0f, ndv));
        const float32 base = (std::max)(0.0f, (std::min)(1.0f, 1.0f - ndv));
        if (exponent <= 0.0f) return 1.0f;
        const float32 result = std::pow(base, exponent);
        return std::isfinite(result) ? result : 0.0f;
    }

    /// Deterministic 2D checker parity: floor(uv * scale) cell sum modulo 2
    /// gives 0 or 1. Non-finite inputs and coordinates whose scaled floor
    /// exceeds +/-1e6 safely return 0 (matching the GLSL helper guard).
    inline float32 MaterialCheckerValue2D(float32 u, float32 v,
                                          float32 scale) {
        if (!std::isfinite(u) || !std::isfinite(v) || !std::isfinite(scale))
            return 0.0f;
        const float32 fu = std::floor(u * scale);
        const float32 fv = std::floor(v * scale);
        if (!std::isfinite(fu) || !std::isfinite(fv) ||
            std::fabs(fu) > 1.0e6f || std::fabs(fv) > 1.0e6f)
            return 0.0f;
        const int64 ix = static_cast<int64>(fu);
        const int64 iy = static_cast<int64>(fv);
        return ((ix + iy) % 2 != 0) ? 1.0f : 0.0f;
    }

    // ── Surface result ───────────────────────────────────────────────────

    struct MaterialSurface {
        Vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
        float32 metallic = 0.0f;
        float32 roughness = 0.5f;
        Vec3 normal{0.0f, 0.0f, 1.0f};
        Vec4 emissive{0.0f, 0.0f, 0.0f, 0.0f};
        float32 ao = 1.0f;
        float32 alpha = 1.0f;

        bool IsFinite() const {
            return IsFiniteVec4(baseColor) && std::isfinite(metallic) &&
                   std::isfinite(roughness) && std::isfinite(normal.x) &&
                   std::isfinite(normal.y) && std::isfinite(normal.z) &&
                   IsFiniteVec4(emissive) && std::isfinite(ao) &&
                   std::isfinite(alpha);
        }
    };

    struct MaterialEvaluationContext {
        Vec2 uv{0.0f, 0.0f};
        float32 time = 0.0f;
        /// World-space surface normal used by Fresnel when its Normal input
        /// is left unconnected.
        Vec3 normal{0.0f, 0.0f, 1.0f};
        /// World-space direction from the surface toward the viewer.
        Vec3 viewDirection{0.0f, 0.0f, 1.0f};
        /// Returns true and writes RGBA when the texture sample succeeds.
        std::function<bool(const std::string& texturePath, const Vec2& uv,
                           Vec4& outRgba)>
            sampleTexture;
    };

    inline Vec4 DefaultMaterialInput(MaterialNodeKind kind, uint32 input,
                                     const MaterialEvaluationContext& ctx) {
        if (kind == MaterialNodeKind::Output) {
            switch (input) {
                case 0: return Vec4(1.0f, 1.0f, 1.0f, 1.0f);
                case 1: return Vec4(0.0f, 0.0f, 0.0f, 0.0f);
                case 2: return Vec4(0.5f, 0.0f, 0.0f, 0.0f);
                case 3: return Vec4(0.0f, 0.0f, 1.0f, 0.0f);
                case 4: return Vec4(0.0f, 0.0f, 0.0f, 0.0f);
                case 5: return Vec4(1.0f, 0.0f, 0.0f, 0.0f);
                case 6: return Vec4(1.0f, 0.0f, 0.0f, 0.0f);
                default: return Vec4(0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
        if (kind == MaterialNodeKind::Fresnel && input == 0) {
            return Vec4(ctx.normal.x, ctx.normal.y, ctx.normal.z, 0.0f);
        }
        if ((kind == MaterialNodeKind::TextureSample ||
             kind == MaterialNodeKind::Panner ||
             kind == MaterialNodeKind::Noise ||
             kind == MaterialNodeKind::Checker) &&
            input == 0) {
            return Vec4(ctx.uv.x, ctx.uv.y, 0.0f, 0.0f);
        }
        return Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    }

    // ── CPU evaluation ───────────────────────────────────────────────────

    struct PreparedMaterialEvaluation {
        std::vector<size_t> order;
        std::unordered_map<uint32, size_t> indexById;
        /// Per node index and input pin, the index into graph.links or -1.
        std::vector<std::vector<int32>> inputLinkIndex;
        uint32 outputId = 0;
    };

    /// Validates, topologically sorts and indexes a graph once so it can be
    /// evaluated many times (preview pixels) without per-sample graph work.
    inline bool PrepareMaterialGraphEvaluation(
        const MaterialGraph& graph, PreparedMaterialEvaluation& outPrepared) {
        std::vector<MaterialGraphIssue> issues;
        if (!ValidateMaterialGraph(graph, issues)) return false;
        const MaterialNode* outputNode = FindMaterialOutputNode(graph);
        if (!outputNode) return false;

        PreparedMaterialEvaluation prepared;
        for (size_t i = 0; i < graph.nodes.size(); ++i)
            prepared.indexById[graph.nodes[i].id] = i;
        std::vector<std::vector<uint32>> adjacency(graph.nodes.size());
        std::vector<uint32> indegree(graph.nodes.size(), 0);
        for (const MaterialLink& link : graph.links) {
            const auto fromIt = prepared.indexById.find(link.fromNode);
            const auto toIt = prepared.indexById.find(link.toNode);
            if (fromIt == prepared.indexById.end() ||
                toIt == prepared.indexById.end())
                return false;
            adjacency[fromIt->second].push_back(link.toNode);
            ++indegree[toIt->second];
        }
        std::vector<size_t> ready;
        for (size_t i = 0; i < graph.nodes.size(); ++i)
            if (indegree[i] == 0) ready.push_back(i);
        prepared.order.reserve(graph.nodes.size());
        while (!ready.empty()) {
            std::sort(ready.begin(), ready.end());
            const size_t current = ready.front();
            ready.erase(ready.begin());
            prepared.order.push_back(current);
            for (uint32 nextId : adjacency[current]) {
                const size_t next = prepared.indexById[nextId];
                if (--indegree[next] == 0) ready.push_back(next);
            }
        }
        if (prepared.order.size() != graph.nodes.size()) return false;

        prepared.inputLinkIndex.resize(graph.nodes.size());
        for (size_t i = 0; i < graph.nodes.size(); ++i) {
            const MaterialNodeDesc& desc =
                GetMaterialNodeDesc(graph.nodes[i].kind);
            prepared.inputLinkIndex[i].assign(desc.inputs.size(), -1);
        }
        for (size_t linkIndex = 0; linkIndex < graph.links.size(); ++linkIndex) {
            const MaterialLink& link = graph.links[linkIndex];
            const auto toIt = prepared.indexById.find(link.toNode);
            if (toIt == prepared.indexById.end()) return false;
            if (link.toInput >=
                prepared.inputLinkIndex[toIt->second].size())
                return false;
            prepared.inputLinkIndex[toIt->second][link.toInput] =
                static_cast<int32>(linkIndex);
        }
        prepared.outputId = outputNode->id;
        outPrepared = std::move(prepared);
        return true;
    }

    /// Evaluates a prepared graph. @p graph must be unchanged since
    /// PrepareMaterialGraphEvaluation produced @p prepared.
    inline bool EvaluatePreparedMaterialGraph(
        const MaterialGraph& graph,
        const PreparedMaterialEvaluation& prepared,
        const MaterialEvaluationContext& context, MaterialSurface& outSurface) {
        if (!std::isfinite(context.uv.x) || !std::isfinite(context.uv.y) ||
            !std::isfinite(context.time))
            return false;
        if (prepared.order.size() != graph.nodes.size() ||
            prepared.inputLinkIndex.size() != graph.nodes.size() ||
            prepared.outputId == 0)
            return false;

        std::vector<std::vector<Vec4>> outputs(graph.nodes.size());
        for (size_t i = 0; i < graph.nodes.size(); ++i) {
            const MaterialNodeDesc& desc =
                GetMaterialNodeDesc(graph.nodes[i].kind);
            if (prepared.inputLinkIndex[i].size() != desc.inputs.size())
                return false;
            outputs[i].assign(desc.outputs.size(),
                              Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        }
        const auto readInput = [&](const MaterialNode& node, size_t nodeIndex,
                                   uint32 inputIndex, Vec4& out) -> bool {
            const MaterialNodeDesc& desc = GetMaterialNodeDesc(node.kind);
            if (inputIndex >= desc.inputs.size()) return false;
            const int32 linkIndex =
                prepared.inputLinkIndex[nodeIndex][inputIndex];
            if (linkIndex < 0) {
                out = DefaultMaterialInput(node.kind, inputIndex, context);
                return true;
            }
            if (static_cast<size_t>(linkIndex) >= graph.links.size())
                return false;
            const MaterialLink& link = graph.links[linkIndex];
            const MaterialNode* from = FindMaterialNode(graph, link.fromNode);
            if (!from) return false;
            const auto fromIndexIt = prepared.indexById.find(from->id);
            if (fromIndexIt == prepared.indexById.end()) return false;
            const MaterialNodeDesc& fromDesc =
                GetMaterialNodeDesc(from->kind);
            if (link.fromOutput >= fromDesc.outputs.size() ||
                link.fromOutput >= outputs[fromIndexIt->second].size())
                return false;
            const Vec4 raw = outputs[fromIndexIt->second][link.fromOutput];
            out = ConvertMaterialValue(fromDesc.outputs[link.fromOutput].type,
                                       desc.inputs[inputIndex].type, raw);
            return true;
        };

        for (size_t nodeIndex : prepared.order) {
            if (nodeIndex >= graph.nodes.size()) return false;
            const MaterialNode& node = graph.nodes[nodeIndex];
            const MaterialNodeDesc& desc = GetMaterialNodeDesc(node.kind);
            std::vector<Vec4> inputs(desc.inputs.size(),
                                     Vec4(0.0f, 0.0f, 0.0f, 0.0f));
            for (uint32 i = 0; i < desc.inputs.size(); ++i) {
                if (!readInput(node, nodeIndex, i, inputs[i])) return false;
            }
            std::vector<Vec4>& nodeOutputs = outputs[nodeIndex];
            if (!node.enabled) continue;
            const auto store = [&](uint32 slot, MaterialValueType type,
                                   const Vec4& value) {
                if (slot < nodeOutputs.size())
                    StoreMaterialValue(type, value, nodeOutputs[slot]);
            };
            switch (node.kind) {
                case MaterialNodeKind::Output:
                    break;
                case MaterialNodeKind::ConstantFloat:
                    store(0, MaterialValueType::Float,
                          Vec4(node.values[0], 0.0f, 0.0f, 0.0f));
                    break;
                case MaterialNodeKind::Color:
                case MaterialNodeKind::VectorParameter:
                    store(0, desc.outputs[0].type,
                          Vec4(node.values[0], node.values[1], node.values[2],
                               node.values[3]));
                    break;
                case MaterialNodeKind::UV: {
                    const float32 u = context.uv.x * node.values[0] +
                                      node.values[2];
                    const float32 v = context.uv.y * node.values[1] +
                                      node.values[3];
                    store(0, MaterialValueType::Vec2, Vec4(u, v, 0.0f, 0.0f));
                    break;
                }
                case MaterialNodeKind::TextureSample: {
                    if (node.texturePath.empty() || !context.sampleTexture)
                        return false;
                    const float32 u = inputs[0].x * node.values[0];
                    const float32 v = inputs[0].y * node.values[1];
                    Vec4 rgba;
                    if (!context.sampleTexture(node.texturePath, Vec2(u, v),
                                               rgba))
                        return false;
                    if (!IsFiniteVec4(rgba)) return false;
                    store(0, MaterialValueType::Color, rgba);
                    store(1, MaterialValueType::Float,
                          Vec4(rgba.w, 0.0f, 0.0f, 0.0f));
                    break;
                }
                case MaterialNodeKind::Time:
                    store(0, MaterialValueType::Float,
                          Vec4(context.time, 0.0f, 0.0f, 0.0f));
                    break;
                case MaterialNodeKind::Panner: {
                    const float32 u = inputs[0].x + context.time * node.values[0];
                    const float32 v = inputs[0].y + context.time * node.values[1];
                    store(0, MaterialValueType::Vec2, Vec4(u, v, 0.0f, 0.0f));
                    break;
                }
                case MaterialNodeKind::Add:
                case MaterialNodeKind::Subtract:
                case MaterialNodeKind::Multiply:
                case MaterialNodeKind::Divide: {
                    const float32 a[4] = {inputs[0].x, inputs[0].y,
                                          inputs[0].z, inputs[0].w};
                    const float32 b[4] = {inputs[1].x, inputs[1].y,
                                          inputs[1].z, inputs[1].w};
                    float32 result[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    for (int c = 0; c < 4; ++c) {
                        switch (node.kind) {
                            case MaterialNodeKind::Add:
                                result[c] = a[c] + b[c]; break;
                            case MaterialNodeKind::Subtract:
                                result[c] = a[c] - b[c]; break;
                            case MaterialNodeKind::Multiply:
                                result[c] = a[c] * b[c]; break;
                            case MaterialNodeKind::Divide:
                                result[c] = std::fabs(b[c]) < 1e-8f
                                                ? 0.0f
                                                : a[c] / b[c];
                                break;
                            default: break;
                        }
                    }
                    store(0, MaterialValueType::Vec4,
                          Vec4(result[0], result[1], result[2], result[3]));
                    break;
                }
                case MaterialNodeKind::Lerp: {
                    const float32 t = inputs[2].x;
                    const float32 a[4] = {inputs[0].x, inputs[0].y,
                                          inputs[0].z, inputs[0].w};
                    const float32 b[4] = {inputs[1].x, inputs[1].y,
                                          inputs[1].z, inputs[1].w};
                    float32 result[4];
                    for (int c = 0; c < 4; ++c)
                        result[c] = a[c] + (b[c] - a[c]) * t;
                    store(0, MaterialValueType::Vec4,
                          Vec4(result[0], result[1], result[2], result[3]));
                    break;
                }
                case MaterialNodeKind::Clamp: {
                    const float32 lo = (std::min)(node.values[0], node.values[1]);
                    const float32 hi = (std::max)(node.values[0], node.values[1]);
                    store(0, MaterialValueType::Vec4,
                          Vec4((std::max)(lo, (std::min)(hi, inputs[0].x)),
                               (std::max)(lo, (std::min)(hi, inputs[0].y)),
                               (std::max)(lo, (std::min)(hi, inputs[0].z)),
                               (std::max)(lo, (std::min)(hi, inputs[0].w))));
                    break;
                }
                case MaterialNodeKind::OneMinus:
                    store(0, MaterialValueType::Vec4,
                          Vec4(1.0f - inputs[0].x, 1.0f - inputs[0].y,
                               1.0f - inputs[0].z, 1.0f - inputs[0].w));
                    break;
                case MaterialNodeKind::Power: {
                    const float32 exponent = node.values[0];
                    const auto safePow = [&](float32 base) {
                        return std::pow((std::max)(base, 0.0f), exponent);
                    };
                    store(0, MaterialValueType::Vec4,
                          Vec4(safePow(inputs[0].x), safePow(inputs[0].y),
                               safePow(inputs[0].z), safePow(inputs[0].w)));
                    break;
                }
                case MaterialNodeKind::Sine:
                    store(0, MaterialValueType::Vec4,
                          Vec4(std::sin(inputs[0].x), std::sin(inputs[0].y),
                               std::sin(inputs[0].z), std::sin(inputs[0].w)));
                    break;
                case MaterialNodeKind::Dot: {
                    const float32 d = inputs[0].x * inputs[1].x +
                                      inputs[0].y * inputs[1].y +
                                      inputs[0].z * inputs[1].z +
                                      inputs[0].w * inputs[1].w;
                    store(0, MaterialValueType::Float, Vec4(d, 0.0f, 0.0f, 0.0f));
                    break;
                }
                case MaterialNodeKind::Normalize: {
                    const float32 len = std::sqrt(inputs[0].x * inputs[0].x +
                                                  inputs[0].y * inputs[0].y +
                                                  inputs[0].z * inputs[0].z);
                    if (len > 1e-8f) {
                        store(0, MaterialValueType::Vec3,
                              Vec4(inputs[0].x / len, inputs[0].y / len,
                                   inputs[0].z / len, 0.0f));
                    } else {
                        store(0, MaterialValueType::Vec3,
                              Vec4(0.0f, 0.0f, 0.0f, 0.0f));
                    }
                    break;
                }
                case MaterialNodeKind::Fract:
                    store(0, MaterialValueType::Vec4,
                          Vec4(inputs[0].x - std::floor(inputs[0].x),
                               inputs[0].y - std::floor(inputs[0].y),
                               inputs[0].z - std::floor(inputs[0].z),
                               inputs[0].w - std::floor(inputs[0].w)));
                    break;
                case MaterialNodeKind::Noise: {
                    const float32 scale =
                        std::isfinite(node.values[0]) ? node.values[0] : 1.0f;
                    const float32 value = MaterialValueNoise2D(
                        inputs[0].x * scale, inputs[0].y * scale);
                    if (!std::isfinite(value)) return false;
                    store(0, MaterialValueType::Float,
                          Vec4(value, 0.0f, 0.0f, 0.0f));
                    break;
                }
                case MaterialNodeKind::Fresnel: {
                    if (!std::isfinite(inputs[0].x) ||
                        !std::isfinite(inputs[0].y) ||
                        !std::isfinite(inputs[0].z) ||
                        !std::isfinite(context.viewDirection.x) ||
                        !std::isfinite(context.viewDirection.y) ||
                        !std::isfinite(context.viewDirection.z))
                        return false;
                    const float32 exponent =
                        std::isfinite(node.values[0])
                            ? (std::max)(0.0f, node.values[0])
                            : 5.0f;
                    const float32 value = MaterialFresnel3D(
                        Vec3(inputs[0].x, inputs[0].y, inputs[0].z),
                        context.viewDirection, exponent);
                    if (!std::isfinite(value)) return false;
                    store(0, MaterialValueType::Float,
                          Vec4(value, 0.0f, 0.0f, 0.0f));
                    break;
                }
                case MaterialNodeKind::Checker: {
                    const float32 scale =
                        std::isfinite(node.values[0]) ? node.values[0] : 4.0f;
                    const float32 value = MaterialCheckerValue2D(
                        inputs[0].x, inputs[0].y, scale);
                    if (!std::isfinite(value)) return false;
                    store(0, MaterialValueType::Float,
                          Vec4(value, 0.0f, 0.0f, 0.0f));
                    store(1, MaterialValueType::Color,
                          Vec4(value, value, value, 1.0f));
                    break;
                }
                case MaterialNodeKind::Abs:
                    store(0, MaterialValueType::Vec4,
                          Vec4(std::fabs(inputs[0].x),
                               std::fabs(inputs[0].y),
                               std::fabs(inputs[0].z),
                               std::fabs(inputs[0].w)));
                    break;
                case MaterialNodeKind::Saturate:
                    store(0, MaterialValueType::Vec4,
                          Vec4((std::max)(0.0f, (std::min)(1.0f, inputs[0].x)),
                               (std::max)(0.0f, (std::min)(1.0f, inputs[0].y)),
                               (std::max)(0.0f, (std::min)(1.0f, inputs[0].z)),
                               (std::max)(0.0f, (std::min)(1.0f, inputs[0].w))));
                    break;
                case MaterialNodeKind::Step: {
                    const float32 edge =
                        std::isfinite(node.values[0]) ? node.values[0] : 0.5f;
                    store(0, MaterialValueType::Vec4,
                          Vec4(inputs[0].x >= edge ? 1.0f : 0.0f,
                               inputs[0].y >= edge ? 1.0f : 0.0f,
                               inputs[0].z >= edge ? 1.0f : 0.0f,
                               inputs[0].w >= edge ? 1.0f : 0.0f));
                    break;
                }
                case MaterialNodeKind::ComponentMask: {
                    float32 mask[4];
                    for (int c = 0; c < 4; ++c)
                        mask[c] = node.values[c] > 0.5f ? 1.0f : 0.0f;
                    store(0, MaterialValueType::Vec4,
                          Vec4(inputs[0].x * mask[0], inputs[0].y * mask[1],
                               inputs[0].z * mask[2], inputs[0].w * mask[3]));
                    break;
                }
                case MaterialNodeKind::Swizzle: {
                    const float32 source[4] = {inputs[0].x, inputs[0].y,
                                               inputs[0].z, inputs[0].w};
                    float32 picked[4];
                    for (int c = 0; c < 4; ++c) {
                        const float32 raw = std::isfinite(node.values[c])
                                                ? node.values[c]
                                                : static_cast<float32>(c);
                        int channel = static_cast<int>(raw + 0.5f);
                        if (channel < 0) channel = 0;
                        if (channel > 3) channel = 3;
                        picked[c] = source[channel];
                    }
                    store(0, MaterialValueType::Vec4,
                          Vec4(picked[0], picked[1], picked[2], picked[3]));
                    break;
                }
                case MaterialNodeKind::Min:
                    store(0, MaterialValueType::Vec4,
                          Vec4((std::min)(inputs[0].x, inputs[1].x),
                               (std::min)(inputs[0].y, inputs[1].y),
                               (std::min)(inputs[0].z, inputs[1].z),
                               (std::min)(inputs[0].w, inputs[1].w)));
                    break;
                case MaterialNodeKind::Max:
                    store(0, MaterialValueType::Vec4,
                          Vec4((std::max)(inputs[0].x, inputs[1].x),
                               (std::max)(inputs[0].y, inputs[1].y),
                               (std::max)(inputs[0].z, inputs[1].z),
                               (std::max)(inputs[0].w, inputs[1].w)));
                    break;
                case MaterialNodeKind::Append:
                    store(0, MaterialValueType::Vec4,
                          Vec4(inputs[0].x, inputs[0].y, inputs[0].z,
                               inputs[1].x));
                    break;
                case MaterialNodeKind::Count:
                    return false;
            }
        }

        const auto outputIndexIt = prepared.indexById.find(prepared.outputId);
        if (outputIndexIt == prepared.indexById.end()) return false;
        const size_t outputIndex = outputIndexIt->second;
        const MaterialNode& output = graph.nodes[outputIndex];
        const MaterialNodeDesc& outDesc = GetMaterialNodeDesc(output.kind);
        std::vector<Vec4> finalInputs(outDesc.inputs.size(),
                                      Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        for (uint32 i = 0; i < outDesc.inputs.size(); ++i) {
            if (!readInput(output, outputIndex, i, finalInputs[i]))
                return false;
        }
        MaterialSurface surface;
        surface.baseColor = finalInputs[0];
        surface.metallic = finalInputs[1].x;
        surface.roughness = finalInputs[2].x;
        surface.normal = Vec3(finalInputs[3].x, finalInputs[3].y,
                              finalInputs[3].z);
        surface.emissive = finalInputs[4];
        surface.ao = finalInputs[5].x;
        surface.alpha = finalInputs[6].x;

        surface.metallic = (std::max)(0.0f, (std::min)(1.0f, surface.metallic));
        surface.roughness =
            (std::max)(0.0f, (std::min)(1.0f, surface.roughness));
        surface.ao = (std::max)(0.0f, (std::min)(1.0f, surface.ao));
        surface.alpha = (std::max)(0.0f, (std::min)(1.0f, surface.alpha));
        const float32 normalLength = Vec3::Length(surface.normal);
        if (normalLength > 1e-8f)
            surface.normal = surface.normal / normalLength;
        else
            surface.normal = Vec3(0.0f, 0.0f, 1.0f);
        if (!surface.IsFinite()) return false;
        outSurface = surface;
        return true;
    }

    inline bool EvaluateMaterialGraph(
        const MaterialGraph& graph, const MaterialEvaluationContext& context,
        MaterialSurface& outSurface) {
        PreparedMaterialEvaluation prepared;
        if (!PrepareMaterialGraphEvaluation(graph, prepared)) return false;
        return EvaluatePreparedMaterialGraph(graph, prepared, context,
                                             outSurface);
    }

    inline void ApplyMaterialSurfaceToPbr(const MaterialSurface& surface,
                                          Rendering::PBRMaterialParams& outParams) {
        outParams.baseColor[0] = surface.baseColor.x;
        outParams.baseColor[1] = surface.baseColor.y;
        outParams.baseColor[2] = surface.baseColor.z;
        outParams.baseColor[3] = surface.baseColor.w;
        outParams.metallic = surface.metallic;
        outParams.roughness = surface.roughness;
        outParams.ao = surface.ao;
        outParams.emissive[0] = surface.emissive.x;
        outParams.emissive[1] = surface.emissive.y;
        outParams.emissive[2] = surface.emissive.z;
        outParams.emissive[3] = surface.emissive.w;
    }

    // ── GLSL emission ────────────────────────────────────────────────────

    struct MaterialCompiledShader {
        std::string glsl;
        std::vector<std::string> textureSlots;
        std::vector<MaterialGraphIssue> issues;
    };

    namespace CompilerDetail {

        inline std::string FloatLiteral(float32 value) {
            std::ostringstream stream;
            stream.setf(std::ios::fixed, std::ios::floatfield);
            stream << std::setprecision(7) << value;
            std::string text = stream.str();
            if (text == "-0.0000000") text = "0.0000000";
            return text;
        }

        inline std::string Vec4Literal(const Vec4& v) {
            return "vec4(" + FloatLiteral(v.x) + ", " + FloatLiteral(v.y) +
                   ", " + FloatLiteral(v.z) + ", " + FloatLiteral(v.w) + ")";
        }

        inline std::string DefaultLiteral(MaterialNodeKind kind, uint32 input) {
            if (kind == MaterialNodeKind::Output) {
                switch (input) {
                    case 0: return "vec4(1.0, 1.0, 1.0, 1.0)";
                    case 1: return "vec4(0.0, 0.0, 0.0, 0.0)";
                    case 2: return "vec4(0.5, 0.0, 0.0, 0.0)";
                    case 3: return "vec4(0.0, 0.0, 1.0, 0.0)";
                    case 4: return "vec4(0.0, 0.0, 0.0, 0.0)";
                    case 5: return "vec4(1.0, 0.0, 0.0, 0.0)";
                    case 6: return "vec4(1.0, 0.0, 0.0, 0.0)";
                    default: return "vec4(0.0)";
                }
            }
            if (kind == MaterialNodeKind::Fresnel && input == 0)
                return "vec4(uMaterialNormal, 0.0)";
            if ((kind == MaterialNodeKind::TextureSample ||
                 kind == MaterialNodeKind::Panner ||
                 kind == MaterialNodeKind::Noise ||
                 kind == MaterialNodeKind::Checker) &&
                input == 0) {
                return "vec4(vUV, 0.0, 0.0)";
            }
            return "vec4(0.0)";
        }

        inline std::string ConvertExpression(const std::string& source,
                                             MaterialValueType from,
                                             MaterialValueType to) {
            const bool canonicalVec4 =
                from == MaterialValueType::Vec4 ||
                from == MaterialValueType::Color ||
                from == MaterialValueType::Texture2D;
            if (from == to && canonicalVec4) return source;
            const uint32 dim = MaterialTypeDimension(from);
            switch (to) {
                case MaterialValueType::Float:
                    return "(" + source + ").x";
                case MaterialValueType::Bool:
                    return "((" + source + ").x != 0.0 ? 1.0 : 0.0)";
                case MaterialValueType::Vec2:
                    return dim >= 2 ? "(" + source + ").xy"
                                    : "(" + source + ").xx";
                case MaterialValueType::Vec3:
                    if (dim == 1) return "(" + source + ").xxx";
                    if (dim == 2)
                        return "vec3((" + source + ").xy, 0.0)";
                    return "(" + source + ").xyz";
                case MaterialValueType::Vec4:
                    if (dim == 1) return "(" + source + ").xxxx";
                    if (dim == 2)
                        return "vec4((" + source + ").xy, 0.0, 0.0)";
                    if (dim == 3)
                        return "vec4((" + source + ").xyz, 0.0)";
                    return source;
                case MaterialValueType::Color:
                    if (dim == 1)
                        return "vec4((" + source + ").xxx, 1.0)";
                    if (dim == 2)
                        return "vec4((" + source + ").x, (" + source +
                               ").y, 0.0, 1.0)";
                    if (dim == 3)
                        return "vec4((" + source + ").xyz, 1.0)";
                    return source;
                case MaterialValueType::Texture2D:
                    return source;
            }
            return source;
        }

    } // namespace CompilerDetail

    inline bool CompileMaterialGraphToGlsl(const MaterialGraph& graph,
                                           MaterialCompiledShader& outShader) {
        using namespace CompilerDetail;
        MaterialCompiledShader result;
        if (!ValidateMaterialGraph(graph, result.issues)) {
            outShader = std::move(result);
            return false;
        }
        const MaterialNode* outputNode = FindMaterialOutputNode(graph);
        if (!outputNode) {
            result.issues.push_back(
                {MaterialIssueSeverity::Error, "compile.output.missing", 0, 0,
                 "Material graph requires an Output node."});
            outShader = std::move(result);
            return false;
        }

        // Topological order, stable by node array order.
        std::unordered_map<uint32, size_t> indexById;
        for (size_t i = 0; i < graph.nodes.size(); ++i)
            indexById[graph.nodes[i].id] = i;
        std::vector<std::vector<uint32>> adjacency(graph.nodes.size());
        std::vector<uint32> indegree(graph.nodes.size(), 0);
        for (const MaterialLink& link : graph.links) {
            const auto fromIt = indexById.find(link.fromNode);
            const auto toIt = indexById.find(link.toNode);
            if (fromIt == indexById.end() || toIt == indexById.end()) {
                result.issues.push_back(
                    {MaterialIssueSeverity::Error, "compile.link.invalid", 0,
                     link.id, "Link references a missing node."});
                outShader = std::move(result);
                return false;
            }
            adjacency[fromIt->second].push_back(link.toNode);
            ++indegree[toIt->second];
        }
        std::vector<size_t> ready;
        for (size_t i = 0; i < graph.nodes.size(); ++i)
            if (indegree[i] == 0) ready.push_back(i);
        std::vector<size_t> order;
        order.reserve(graph.nodes.size());
        while (!ready.empty()) {
            std::sort(ready.begin(), ready.end());
            const size_t current = ready.front();
            ready.erase(ready.begin());
            order.push_back(current);
            for (uint32 nextId : adjacency[current]) {
                const size_t next = indexById[nextId];
                if (--indegree[next] == 0) ready.push_back(next);
            }
        }
        if (order.size() != graph.nodes.size()) {
            result.issues.push_back(
                {MaterialIssueSeverity::Error, "compile.cycle", 0, 0,
                 "Material graph contains a cycle."});
            outShader = std::move(result);
            return false;
        }

        // Texture slots in deterministic node-id order.
        std::unordered_map<uint32, uint32> textureSlotByNode;
        std::vector<const MaterialNode*> textureNodes;
        for (const MaterialNode& node : graph.nodes) {
            if (node.kind == MaterialNodeKind::TextureSample)
                textureNodes.push_back(&node);
        }
        std::sort(textureNodes.begin(), textureNodes.end(),
                  [](const MaterialNode* a, const MaterialNode* b) {
                      return a->id < b->id;
                  });
        for (const MaterialNode* node : textureNodes) {
            if (node->texturePath.empty()) {
                result.issues.push_back(
                    {MaterialIssueSeverity::Error, "compile.texture.missingPath",
                     node->id, 0,
                     "Texture Sample node requires a texture path."});
                outShader = std::move(result);
                return false;
            }
            const uint32 slot = static_cast<uint32>(result.textureSlots.size());
            textureSlotByNode[node->id] = slot;
            result.textureSlots.push_back(node->texturePath);
        }

        const auto readInput = [&](const MaterialNode& node, uint32 input,
                                   std::string& outExpr) -> bool {
            const MaterialNodeDesc& desc = GetMaterialNodeDesc(node.kind);
            if (input >= desc.inputs.size()) return false;
            const MaterialLink* link =
                FindMaterialInputLink(graph, node.id, input);
            if (!link) {
                outExpr = ConvertExpression(DefaultLiteral(node.kind, input),
                                            MaterialValueType::Vec4,
                                            desc.inputs[input].type);
                return true;
            }
            const MaterialNode* from = FindMaterialNode(graph, link->fromNode);
            if (!from) return false;
            const MaterialNodeDesc& fromDesc = GetMaterialNodeDesc(from->kind);
            if (link->fromOutput >= fromDesc.outputs.size()) return false;
            const std::string variable = "n" + std::to_string(from->id) + "_o" +
                                         std::to_string(link->fromOutput);
            outExpr = ConvertExpression(variable,
                                        fromDesc.outputs[link->fromOutput].type,
                                        desc.inputs[input].type);
            return true;
        };

        std::ostringstream out;
        out << "// Generated from MaterialGraph (9.414)\n";
        out << "struct MaterialGraphSurface {\n"
            << "    vec4 baseColor;\n"
            << "    float metallic;\n"
            << "    float roughness;\n"
            << "    vec3 normal;\n"
            << "    vec4 emissive;\n"
            << "    float ao;\n"
            << "    float alpha;\n"
            << "};\n";
        const bool hasNoise = std::any_of(
            graph.nodes.begin(), graph.nodes.end(),
            [](const MaterialNode& node) {
                return node.kind == MaterialNodeKind::Noise;
            });
        if (hasNoise) {
            out << "float MgMaterialNoiseHash(ivec2 p) {\n"
                << "    uint h = uint(p.x) * 374761393u + uint(p.y) * 668265263u;\n"
                << "    h = (h ^ (h >> 13u)) * 1274126177u;\n"
                << "    h ^= (h >> 16u);\n"
                << "    return float(h & 0x00FFFFFFu) / 16777215.0;\n"
                << "}\n"
                << "float MgMaterialValueNoise(vec2 uv) {\n"
                << "    vec2 i = floor(uv);\n"
                << "    ivec2 ii = ivec2(i);\n"
                << "    vec2 f = uv - i;\n"
                << "    vec2 s = f * f * (3.0 - 2.0 * f);\n"
                << "    float a = MgMaterialNoiseHash(ii);\n"
                << "    float b = MgMaterialNoiseHash(ii + ivec2(1, 0));\n"
                << "    float c = MgMaterialNoiseHash(ii + ivec2(0, 1));\n"
                << "    float d = MgMaterialNoiseHash(ii + ivec2(1, 1));\n"
                << "    return mix(mix(a, b, s.x), mix(c, d, s.x), s.y);\n"
                << "}\n";
        }
        const bool hasFresnel = std::any_of(
            graph.nodes.begin(), graph.nodes.end(),
            [](const MaterialNode& node) {
                return node.kind == MaterialNodeKind::Fresnel;
            });
        if (hasFresnel) {
            out << "uniform vec3 uMaterialNormal;\n"
                << "uniform vec3 uMaterialViewDir;\n"
                << "float MgMaterialFresnel(vec3 normal, vec3 viewDir, float exponent) {\n"
                << "    vec3 n = length(normal) > 1e-8 ? normalize(normal) : vec3(0.0, 0.0, 1.0);\n"
                << "    vec3 v = length(viewDir) > 1e-8 ? normalize(viewDir) : vec3(0.0, 0.0, 1.0);\n"
                << "    float base = clamp(1.0 - clamp(dot(n, v), 0.0, 1.0), 0.0, 1.0);\n"
                << "    return exponent <= 0.0 ? 1.0 : pow(base, exponent);\n"
                << "}\n";
        }
        const bool hasChecker = std::any_of(
            graph.nodes.begin(), graph.nodes.end(),
            [](const MaterialNode& node) {
                return node.kind == MaterialNodeKind::Checker;
            });
        if (hasChecker) {
            out << "float MgMaterialChecker(vec2 uv, float scale) {\n"
                << "    vec2 p = floor(uv * scale);\n"
                << "    if (any(isnan(p)) || any(isinf(p))) return 0.0;\n"
                << "    if (abs(p.x) > 1.0e6 || abs(p.y) > 1.0e6) return 0.0;\n"
                << "    return abs(mod(p.x + p.y, 2.0));\n"
                << "}\n";
        }
        for (size_t slot = 0; slot < result.textureSlots.size(); ++slot) {
            out << "// texture slot " << slot << ": "
                << result.textureSlots[slot] << "\n";
            out << "uniform sampler2D uMaterialTexture" << slot << ";\n";
        }
        out << "MaterialGraphSurface EvaluateMaterialGraph(vec2 vUV, float vTime) {\n";

        for (size_t nodeIndex : order) {
            const MaterialNode& node = graph.nodes[nodeIndex];
            if (node.kind == MaterialNodeKind::Output) continue;
            const MaterialNodeDesc& desc = GetMaterialNodeDesc(node.kind);
            std::vector<std::string> inputs(desc.inputs.size());
            for (uint32 i = 0; i < desc.inputs.size(); ++i) {
                if (!readInput(node, i, inputs[i])) {
                    result.issues.push_back(
                        {MaterialIssueSeverity::Error, "compile.input.invalid",
                         node.id, 0, "Failed to resolve node input."});
                    outShader = std::move(result);
                    return false;
                }
            }
            const std::string prefix = "n" + std::to_string(node.id);
            if (!node.enabled) {
                for (uint32 o = 0; o < desc.outputs.size(); ++o) {
                    out << "    vec4 " << prefix << "_o" << o
                        << " = vec4(0.0);\n";
                }
                continue;
            }
            switch (node.kind) {
                case MaterialNodeKind::ConstantFloat:
                    out << "    vec4 " << prefix << "_o0 = vec4("
                        << FloatLiteral(node.values[0])
                        << ", 0.0, 0.0, 0.0);\n";
                    break;
                case MaterialNodeKind::Color:
                case MaterialNodeKind::VectorParameter:
                    out << "    vec4 " << prefix << "_o0 = "
                        << Vec4Literal(Vec4(node.values[0], node.values[1],
                                            node.values[2], node.values[3]))
                        << ";\n";
                    break;
                case MaterialNodeKind::UV:
                    out << "    vec4 " << prefix << "_o0 = vec4(vUV * vec2("
                        << FloatLiteral(node.values[0]) << ", "
                        << FloatLiteral(node.values[1]) << ") + vec2("
                        << FloatLiteral(node.values[2]) << ", "
                        << FloatLiteral(node.values[3]) << "), 0.0, 0.0);\n";
                    break;
                case MaterialNodeKind::TextureSample: {
                    const uint32 slot = textureSlotByNode[node.id];
                    out << "    vec4 " << prefix << "_tex = texture(uMaterialTexture"
                        << slot << ", (" << inputs[0] << ") * vec2("
                        << FloatLiteral(node.values[0]) << ", "
                        << FloatLiteral(node.values[1]) << "));\n";
                    out << "    vec4 " << prefix << "_o0 = " << prefix
                        << "_tex;\n";
                    out << "    vec4 " << prefix << "_o1 = vec4(" << prefix
                        << "_tex.a, 0.0, 0.0, 0.0);\n";
                    break;
                }
                case MaterialNodeKind::Time:
                    out << "    vec4 " << prefix << "_o0 = vec4(vTime, 0.0, 0.0, 0.0);\n";
                    break;
                case MaterialNodeKind::Panner:
                    out << "    vec4 " << prefix << "_o0 = vec4((" << inputs[0]
                        << ") + vTime * vec2("
                        << FloatLiteral(node.values[0]) << ", "
                        << FloatLiteral(node.values[1]) << "), 0.0, 0.0);\n";
                    break;
                case MaterialNodeKind::Add:
                    out << "    vec4 " << prefix << "_o0 = (" << inputs[0]
                        << ") + (" << inputs[1] << ");\n";
                    break;
                case MaterialNodeKind::Subtract:
                    out << "    vec4 " << prefix << "_o0 = (" << inputs[0]
                        << ") - (" << inputs[1] << ");\n";
                    break;
                case MaterialNodeKind::Multiply:
                    out << "    vec4 " << prefix << "_o0 = (" << inputs[0]
                        << ") * (" << inputs[1] << ");\n";
                    break;
                case MaterialNodeKind::Divide:
                    out << "    vec4 " << prefix << "_o0 = (" << inputs[0]
                        << ") / mix((" << inputs[1]
                        << "), vec4(1.0), lessThan(abs((" << inputs[1]
                        << ")), vec4(1e-8)));\n";
                    break;
                case MaterialNodeKind::Lerp:
                    out << "    vec4 " << prefix << "_o0 = mix((" << inputs[0]
                        << "), (" << inputs[1] << "), " << inputs[2] << ");\n";
                    break;
                case MaterialNodeKind::Clamp:
                    out << "    vec4 " << prefix << "_o0 = clamp(("
                        << inputs[0] << "), "
                        << FloatLiteral((std::min)(node.values[0], node.values[1]))
                        << ", "
                        << FloatLiteral((std::max)(node.values[0], node.values[1]))
                        << ");\n";
                    break;
                case MaterialNodeKind::OneMinus:
                    out << "    vec4 " << prefix << "_o0 = vec4(1.0) - ("
                        << inputs[0] << ");\n";
                    break;
                case MaterialNodeKind::Power:
                    out << "    vec4 " << prefix << "_o0 = pow(max(("
                        << inputs[0] << "), vec4(0.0)), vec4("
                        << FloatLiteral(node.values[0]) << "));\n";
                    break;
                case MaterialNodeKind::Sine:
                    out << "    vec4 " << prefix << "_o0 = sin(" << inputs[0]
                        << ");\n";
                    break;
                case MaterialNodeKind::Dot:
                    out << "    vec4 " << prefix << "_o0 = vec4(dot(("
                        << inputs[0] << "), (" << inputs[1]
                        << ")), 0.0, 0.0, 0.0);\n";
                    break;
                case MaterialNodeKind::Normalize:
                    out << "    vec4 " << prefix << "_o0 = vec4(normalize(("
                        << inputs[0] << ")), 0.0);\n";
                    break;
                case MaterialNodeKind::Fract:
                    out << "    vec4 " << prefix << "_o0 = fract(" << inputs[0]
                        << ");\n";
                    break;
                case MaterialNodeKind::Noise:
                    out << "    vec4 " << prefix
                        << "_o0 = vec4(MgMaterialValueNoise((" << inputs[0]
                        << ") * " << FloatLiteral(node.values[0])
                        << "), 0.0, 0.0, 0.0);\n";
                    break;
                case MaterialNodeKind::Fresnel: {
                    const float32 exponent =
                        std::isfinite(node.values[0])
                            ? (std::max)(0.0f, node.values[0])
                            : 5.0f;
                    out << "    vec4 " << prefix
                        << "_o0 = vec4(MgMaterialFresnel((" << inputs[0]
                        << "), uMaterialViewDir, " << FloatLiteral(exponent)
                        << "), 0.0, 0.0, 0.0);\n";
                    break;
                }
                case MaterialNodeKind::Checker: {
                    const float32 scale =
                        std::isfinite(node.values[0]) ? node.values[0] : 4.0f;
                    out << "    vec4 " << prefix
                        << "_c = vec4(MgMaterialChecker((" << inputs[0]
                        << "), " << FloatLiteral(scale)
                        << "), 0.0, 0.0, 0.0);\n";
                    out << "    vec4 " << prefix << "_o0 = " << prefix
                        << "_c;\n";
                    out << "    vec4 " << prefix << "_o1 = vec4(" << prefix
                        << "_c.x, " << prefix << "_c.x, " << prefix
                        << "_c.x, 1.0);\n";
                    break;
                }
                case MaterialNodeKind::Abs:
                    out << "    vec4 " << prefix << "_o0 = abs("
                        << inputs[0] << ");\n";
                    break;
                case MaterialNodeKind::Saturate:
                    out << "    vec4 " << prefix << "_o0 = clamp("
                        << inputs[0] << ", vec4(0.0), vec4(1.0));\n";
                    break;
                case MaterialNodeKind::Step: {
                    const float32 edge =
                        std::isfinite(node.values[0]) ? node.values[0] : 0.5f;
                    out << "    vec4 " << prefix << "_o0 = step(vec4("
                        << FloatLiteral(edge) << "), " << inputs[0]
                        << ");\n";
                    break;
                }
                case MaterialNodeKind::ComponentMask: {
                    float32 mask[4];
                    for (int c = 0; c < 4; ++c)
                        mask[c] = node.values[c] > 0.5f ? 1.0f : 0.0f;
                    out << "    vec4 " << prefix << "_o0 = ("
                        << inputs[0] << ") * vec4("
                        << FloatLiteral(mask[0]) << ", "
                        << FloatLiteral(mask[1]) << ", "
                        << FloatLiteral(mask[2]) << ", "
                        << FloatLiteral(mask[3]) << ");\n";
                    break;
                }
                case MaterialNodeKind::Swizzle: {
                    static const char kChannels[4] = {'x', 'y', 'z', 'w'};
                    std::string swizzle;
                    swizzle.reserve(4);
                    for (int c = 0; c < 4; ++c) {
                        const float32 raw = std::isfinite(node.values[c])
                                                ? node.values[c]
                                                : static_cast<float32>(c);
                        int channel = static_cast<int>(raw + 0.5f);
                        if (channel < 0) channel = 0;
                        if (channel > 3) channel = 3;
                        swizzle.push_back(kChannels[channel]);
                    }
                    out << "    vec4 " << prefix << "_o0 = ("
                        << inputs[0] << ")." << swizzle << ";\n";
                    break;
                }
                case MaterialNodeKind::Min:
                    out << "    vec4 " << prefix << "_o0 = min(("
                        << inputs[0] << "), (" << inputs[1] << "));\n";
                    break;
                case MaterialNodeKind::Max:
                    out << "    vec4 " << prefix << "_o0 = max(("
                        << inputs[0] << "), (" << inputs[1] << "));\n";
                    break;
                case MaterialNodeKind::Append:
                    out << "    vec4 " << prefix << "_o0 = vec4(("
                        << inputs[0] << ").xyz, (" << inputs[1] << ").x);\n";
                    break;
                case MaterialNodeKind::Output:
                case MaterialNodeKind::Count:
                    break;
            }
        }

        const MaterialNodeDesc& outDesc = GetMaterialNodeDesc(outputNode->kind);
        std::vector<std::string> outInputs(outDesc.inputs.size());
        for (uint32 i = 0; i < outDesc.inputs.size(); ++i) {
            if (!readInput(*outputNode, i, outInputs[i])) {
                result.issues.push_back(
                    {MaterialIssueSeverity::Error, "compile.output.invalid", 0,
                     0, "Failed to resolve output inputs."});
                outShader = std::move(result);
                return false;
            }
        }
        out << "    MaterialGraphSurface s;\n";
        out << "    s.baseColor = vec4((" << outInputs[0]
            << ").xyz, " << outInputs[6] << ");\n";
        out << "    s.metallic = clamp(" << outInputs[1] << ", 0.0, 1.0);\n";
        out << "    s.roughness = clamp(" << outInputs[2] << ", 0.0, 1.0);\n";
        out << "    s.normal = length(" << outInputs[3]
            << ") > 1e-8 ? normalize(" << outInputs[3]
            << ") : vec3(0.0, 0.0, 1.0);\n";
        out << "    s.emissive = " << outInputs[4] << ";\n";
        out << "    s.ao = clamp(" << outInputs[5] << ", 0.0, 1.0);\n";
        out << "    s.alpha = clamp(" << outInputs[6] << ", 0.0, 1.0);\n";
        out << "    return s;\n";
        out << "}\n";
        result.glsl = out.str();
        outShader = std::move(result);
        return true;
    }

} // namespace MaterialGraph
} // namespace Engine
