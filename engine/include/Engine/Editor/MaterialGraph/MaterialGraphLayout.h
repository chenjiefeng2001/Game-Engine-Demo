#pragma once

/**
 * @file MaterialGraphLayout.h
 * @brief Deterministic DAG auto-layout, node catalog search and alignment tools
 *        for material graphs (9.418).
 *
 * All algorithms are pure CPU, deterministic and fail closed: invalid options,
 * invalid graphs, missing nodes/links, non-finite results or insufficient
 * space return false without modifying graph positions or output maps. The
 * catalog exposes every MaterialNodeKind with stable metadata for searchable
 * editor palettes.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Editor/MaterialGraph/MaterialGraph.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Engine {
namespace MaterialGraph {

    // ── Node metrics ─────────────────────────────────────────────────────

    struct MaterialNodeMetrics {
        float32 width = 220.0f;
        float32 headerHeight = 30.0f;
        float32 pinRowHeight = 20.0f;
        float32 footerPadding = 8.0f;
    };

    inline MaterialNodeMetrics DefaultMaterialNodeMetrics() {
        return MaterialNodeMetrics{};
    }

    inline uint32 MaterialNodePinRowCount(MaterialNodeKind kind) {
        const MaterialNodeDesc& desc = GetMaterialNodeDesc(kind);
        return (std::max)(
            static_cast<uint32>(1u),
            (std::max)(static_cast<uint32>(desc.inputs.size()),
                       static_cast<uint32>(desc.outputs.size())));
    }

    inline Vec2 GetMaterialNodeSize(MaterialNodeKind kind) {
        const MaterialNodeMetrics metrics = DefaultMaterialNodeMetrics();
        const float32 rows = static_cast<float32>(MaterialNodePinRowCount(kind));
        return Vec2(metrics.width,
                    metrics.headerHeight + rows * metrics.pinRowHeight +
                        metrics.footerPadding);
    }

    // ── Node catalog and search ──────────────────────────────────────────

    struct MaterialNodeCatalogEntry {
        MaterialNodeKind kind = MaterialNodeKind::Output;
        std::string name;
        std::string category;
    };

    inline std::string MaterialAsciiLower(const std::string& text) {
        std::string result = text;
        std::transform(result.begin(), result.end(), result.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        return result;
    }

    inline const std::vector<MaterialNodeCatalogEntry>& MaterialNodeCatalog() {
        static const std::vector<MaterialNodeCatalogEntry> kCatalog = [] {
            std::vector<MaterialNodeCatalogEntry> entries;
            entries.reserve(static_cast<size_t>(MaterialNodeKind::Count));
            for (uint32 i = 0;
                 i < static_cast<uint32>(MaterialNodeKind::Count); ++i) {
                const MaterialNodeKind kind = static_cast<MaterialNodeKind>(i);
                const MaterialNodeDesc& desc = GetMaterialNodeDesc(kind);
                MaterialNodeCatalogEntry entry;
                entry.kind = kind;
                entry.name = desc.name;
                entry.category = desc.category;
                entries.push_back(std::move(entry));
            }
            return entries;
        }();
        return kCatalog;
    }

    /// Case-insensitive, whitespace-separated token search over name and
    /// category. @p category filters exact category names case-insensitively
    /// when non-empty. Ordering matches MaterialNodeCatalog().
    inline std::vector<MaterialNodeCatalogEntry> SearchMaterialNodeCatalog(
        const std::string& query, const std::string& category = "") {
        std::vector<std::string> tokens;
        {
            std::string current;
            for (char c : query) {
                if (std::isspace(static_cast<unsigned char>(c))) {
                    if (!current.empty()) {
                        tokens.push_back(MaterialAsciiLower(current));
                        current.clear();
                    }
                } else {
                    current.push_back(c);
                }
            }
            if (!current.empty()) tokens.push_back(MaterialAsciiLower(current));
        }
        const std::string categoryFilter = MaterialAsciiLower(category);
        std::vector<MaterialNodeCatalogEntry> results;
        for (const MaterialNodeCatalogEntry& entry : MaterialNodeCatalog()) {
            const std::string entryCategory =
                MaterialAsciiLower(entry.category);
            if (!categoryFilter.empty() && entryCategory != categoryFilter)
                continue;
            const std::string haystack = MaterialAsciiLower(
                entry.name + " " + entry.category);
            bool matched = true;
            for (const std::string& token : tokens) {
                if (haystack.find(token) == std::string::npos) {
                    matched = false;
                    break;
                }
            }
            if (matched) results.push_back(entry);
        }
        return results;
    }

    // ── DAG auto-layout ──────────────────────────────────────────────────

    struct MaterialGraphLayoutOptions {
        float32 originX = 0.0f;
        float32 originY = 0.0f;
        /// Horizontal gap between node boxes.
        float32 columnSpacing = 60.0f;
        /// Vertical gap between node boxes within a layer.
        float32 rowSpacing = 36.0f;
        MaterialNodeMetrics metrics = DefaultMaterialNodeMetrics();
        /// Number of deterministic parent-barycenter sweeps (0..4).
        uint32 barycenterIterations = 2;
    };

    inline bool ValidateMaterialGraphLayoutOptions(
        const MaterialGraphLayoutOptions& options) {
        const float32 values[] = {options.originX, options.originY,
                                   options.columnSpacing, options.rowSpacing,
                                   options.metrics.width,
                                   options.metrics.headerHeight,
                                   options.metrics.pinRowHeight,
                                   options.metrics.footerPadding};
        for (float32 v : values) {
            if (!std::isfinite(v) || std::fabs(v) > 1000000.0f) return false;
        }
        if (options.columnSpacing < 0.0f || options.rowSpacing < 0.0f)
            return false;
        if (options.metrics.width <= 0.0f ||
            options.metrics.headerHeight < 0.0f ||
            options.metrics.pinRowHeight <= 0.0f ||
            options.metrics.footerPadding < 0.0f)
            return false;
        if (options.barycenterIterations > 4) return false;
        return true;
    }

    inline float32 MaterialGraphNodeHeight(
        MaterialNodeKind kind, const MaterialGraphLayoutOptions& options) {
        const float32 rows =
            static_cast<float32>(MaterialNodePinRowCount(kind));
        return options.metrics.headerHeight +
               rows * options.metrics.pinRowHeight +
               options.metrics.footerPadding;
    }

    /// Computes longest-path layers, orders each layer deterministically by
    /// parent barycenter and centers layers vertically. Writes positions only
    /// on success. Positions are node top-left corners.
    inline bool ComputeMaterialGraphAutoLayout(
        const MaterialGraph& graph, const MaterialGraphLayoutOptions& options,
        std::unordered_map<uint32, Vec2>& outPositions) {
        if (!ValidateMaterialGraphLayoutOptions(options)) return false;
        std::vector<MaterialGraphIssue> issues;
        if (!ValidateMaterialGraph(graph, issues)) return false;

        const size_t nodeCount = graph.nodes.size();
        std::unordered_map<uint32, size_t> indexById;
        indexById.reserve(nodeCount);
        for (size_t i = 0; i < nodeCount; ++i)
            indexById[graph.nodes[i].id] = i;

        std::vector<std::vector<size_t>> children(nodeCount);
        std::vector<std::vector<size_t>> parents(nodeCount);
        std::vector<int32> indegree(nodeCount, 0);
        for (const MaterialLink& link : graph.links) {
            const auto fromIt = indexById.find(link.fromNode);
            const auto toIt = indexById.find(link.toNode);
            if (fromIt == indexById.end() || toIt == indexById.end())
                return false;
            children[fromIt->second].push_back(toIt->second);
            parents[toIt->second].push_back(fromIt->second);
            ++indegree[toIt->second];
        }

        // Stable Kahn topological order with lowest array index first.
        std::vector<size_t> ready;
        for (size_t i = 0; i < nodeCount; ++i)
            if (indegree[i] == 0) ready.push_back(i);
        std::vector<size_t> topoOrder;
        topoOrder.reserve(nodeCount);
        while (!ready.empty()) {
            std::sort(ready.begin(), ready.end());
            const size_t current = ready.front();
            ready.erase(ready.begin());
            topoOrder.push_back(current);
            for (size_t child : children[current]) {
                if (--indegree[child] == 0) ready.push_back(child);
            }
        }
        if (topoOrder.size() != nodeCount) return false;

        std::vector<uint32> layer(nodeCount, 0);
        uint32 maxLayer = 0;
        for (size_t current : topoOrder) {
            for (size_t child : children[current]) {
                layer[child] = (std::max)(layer[child], layer[current] + 1);
                maxLayer = (std::max)(maxLayer, layer[child]);
            }
        }

        std::vector<std::vector<size_t>> layers(
            static_cast<size_t>(maxLayer) + 1u);
        for (size_t i = 0; i < nodeCount; ++i)
            layers[layer[i]].push_back(i);

        // Initial order: node array order. Sweep parent barycenters.
        for (uint32 iteration = 0; iteration < options.barycenterIterations;
             ++iteration) {
            std::vector<uint32> previousRank(nodeCount, 0);
            for (size_t l = 0; l < layers.size(); ++l) {
                for (size_t position = 0; position < layers[l].size();
                     ++position) {
                    previousRank[layers[l][position]] =
                        static_cast<uint32>(position);
                }
                if (l > 0) {
                    std::vector<size_t>& currentLayer = layers[l];
                    std::vector<std::pair<float32, size_t>> keys;
                    keys.reserve(currentLayer.size());
                    for (size_t nodeIndex : currentLayer) {
                        float32 sum = 0.0f;
                        size_t count = 0;
                        for (size_t parent : parents[nodeIndex]) {
                            if (layer[parent] != l - 1) continue;
                            sum += static_cast<float32>(previousRank[parent]);
                            ++count;
                        }
                        const float32 barycenter =
                            count > 0 ? sum / static_cast<float32>(count)
                                      : static_cast<float32>(nodeIndex);
                        keys.push_back({barycenter, nodeIndex});
                    }
                    std::sort(keys.begin(), keys.end(),
                              [](const auto& a, const auto& b) {
                                  if (a.first != b.first)
                                      return a.first < b.first;
                                  return a.second < b.second;
                              });
                    currentLayer.clear();
                    for (const auto& key : keys)
                        currentLayer.push_back(key.second);
                }
            }
        }

        // Compute layer heights for vertical centering.
        std::vector<float32> layerHeights(layers.size(), 0.0f);
        float32 maximumHeight = 0.0f;
        for (size_t l = 0; l < layers.size(); ++l) {
            float32 height = 0.0f;
            for (size_t i = 0; i < layers[l].size(); ++i) {
                const size_t nodeIndex = layers[l][i];
                height += MaterialGraphNodeHeight(graph.nodes[nodeIndex].kind,
                                                  options);
                if (i + 1 < layers[l].size())
                    height += options.rowSpacing;
            }
            layerHeights[l] = height;
            maximumHeight = (std::max)(maximumHeight, height);
        }

        std::unordered_map<uint32, Vec2> positions;
        positions.reserve(nodeCount);
        for (size_t l = 0; l < layers.size(); ++l) {
            const float32 x = options.originX +
                              static_cast<float32>(l) *
                                  (options.metrics.width +
                                   options.columnSpacing);
            float32 y = options.originY +
                        (maximumHeight - layerHeights[l]) * 0.5f;
            for (size_t nodeIndex : layers[l]) {
                const Vec2 position(x, y);
                if (!std::isfinite(position.x) || !std::isfinite(position.y))
                    return false;
                positions[graph.nodes[nodeIndex].id] = position;
                y += MaterialGraphNodeHeight(graph.nodes[nodeIndex].kind,
                                             options) +
                     options.rowSpacing;
            }
        }
        if (positions.size() != nodeCount) return false;
        outPositions = std::move(positions);
        return true;
    }

    /// Applies auto-layout positions atomically on success.
    inline bool AutoLayoutMaterialGraph(
        MaterialGraph& graph, const MaterialGraphLayoutOptions& options) {
        std::unordered_map<uint32, Vec2> positions;
        if (!ComputeMaterialGraphAutoLayout(graph, options, positions))
            return false;
        for (auto& entry : positions) {
            MaterialNode* node = FindMaterialNode(graph, entry.first);
            if (!node) return false;
        }
        for (const auto& entry : positions) {
            MaterialNode* node = FindMaterialNode(graph, entry.first);
            if (!node) return false;
            node->position = entry.second;
        }
        return true;
    }

    // ── Alignment and distribution ───────────────────────────────────────

    enum class MaterialNodeAlignMode : uint8 {
        Left = 0,
        Right,
        CenterX,
        Top,
        Bottom,
        CenterY,
        DistributeHorizontal,
        DistributeVertical
    };

    /// Computes aligned top-left positions for distinct valid node ids.
    /// Requires >= 2 nodes for edge/center alignment and >= 3 for distribution.
    /// Distribution preserves the extreme nodes and requires non-negative even
    /// gaps >= @p minimumSpacing.
    inline bool ComputeMaterialNodeAlignment(
        const MaterialGraph& graph, const std::vector<uint32>& nodeIds,
        MaterialNodeAlignMode mode, float32 minimumSpacing,
        std::unordered_map<uint32, Vec2>& outPositions) {
        if (!std::isfinite(minimumSpacing) || minimumSpacing < 0.0f ||
            minimumSpacing > 1000000.0f)
            return false;
        std::vector<const MaterialNode*> nodes;
        std::unordered_set<uint32> seen;
        for (uint32 id : nodeIds) {
            if (!seen.insert(id).second) return false;
            const MaterialNode* node = FindMaterialNode(graph, id);
            if (!node) return false;
            nodes.push_back(node);
        }
        const bool distribute = mode == MaterialNodeAlignMode::DistributeHorizontal ||
                                mode == MaterialNodeAlignMode::DistributeVertical;
        if (nodes.size() < 2) return false;
        if (distribute && nodes.size() < 3) return false;
        for (const MaterialNode* node : nodes) {
            if (!IsFiniteMaterialNodeParams(*node)) return false;
        }

        std::unordered_map<uint32, Vec2> positions;
        positions.reserve(nodes.size());
        if (!distribute) {
            float32 minX = nodes[0]->position.x;
            float32 maxX = nodes[0]->position.x;
            float32 minY = nodes[0]->position.y;
            float32 maxY = nodes[0]->position.y;
            float32 maxRight = nodes[0]->position.x +
                               GetMaterialNodeSize(nodes[0]->kind).x;
            float32 maxBottom = nodes[0]->position.y +
                                GetMaterialNodeSize(nodes[0]->kind).y;
            for (const MaterialNode* node : nodes) {
                const Vec2 size = GetMaterialNodeSize(node->kind);
                minX = (std::min)(minX, node->position.x);
                maxX = (std::max)(maxX, node->position.x);
                minY = (std::min)(minY, node->position.y);
                maxY = (std::max)(maxY, node->position.y);
                maxRight = (std::max)(maxRight, node->position.x + size.x);
                maxBottom = (std::max)(maxBottom, node->position.y + size.y);
            }
            for (const MaterialNode* node : nodes) {
                const Vec2 size = GetMaterialNodeSize(node->kind);
                Vec2 position = node->position;
                switch (mode) {
                    case MaterialNodeAlignMode::Left:
                        position.x = minX;
                        break;
                    case MaterialNodeAlignMode::Right:
                        position.x = maxRight - size.x;
                        break;
                    case MaterialNodeAlignMode::CenterX:
                        position.x =
                            minX + (maxRight - minX) * 0.5f - size.x * 0.5f;
                        break;
                    case MaterialNodeAlignMode::Top:
                        position.y = minY;
                        break;
                    case MaterialNodeAlignMode::Bottom:
                        position.y = maxBottom - size.y;
                        break;
                    case MaterialNodeAlignMode::CenterY:
                        position.y =
                            minY + (maxBottom - minY) * 0.5f - size.y * 0.5f;
                        break;
                    default:
                        return false;
                }
                positions[node->id] = position;
            }
        } else {
            const bool horizontal =
                mode == MaterialNodeAlignMode::DistributeHorizontal;
            std::vector<const MaterialNode*> ordered = nodes;
            std::sort(ordered.begin(), ordered.end(),
                      [&](const MaterialNode* a, const MaterialNode* b) {
                          const Vec2 sa = GetMaterialNodeSize(a->kind);
                          const Vec2 sb = GetMaterialNodeSize(b->kind);
                          const float32 ca =
                              horizontal ? a->position.x + sa.x * 0.5f
                                         : a->position.y + sa.y * 0.5f;
                          const float32 cb =
                              horizontal ? b->position.x + sb.x * 0.5f
                                         : b->position.y + sb.y * 0.5f;
                          if (ca != cb) return ca < cb;
                          return a->id < b->id;
                      });
            float32 start = 0.0f;
            float32 end = 0.0f;
            float32 totalExtent = 0.0f;
            for (const MaterialNode* node : ordered) {
                const Vec2 size = GetMaterialNodeSize(node->kind);
                const float32 extent = horizontal ? size.x : size.y;
                totalExtent += extent;
            }
            if (horizontal) {
                start = ordered.front()->position.x;
                end = ordered.back()->position.x +
                      GetMaterialNodeSize(ordered.back()->kind).x;
            } else {
                start = ordered.front()->position.y;
                end = ordered.back()->position.y +
                      GetMaterialNodeSize(ordered.back()->kind).y;
            }
            const float32 available = end - start - totalExtent;
            const float32 gap =
                available / static_cast<float32>(ordered.size() - 1);
            if (gap < 0.0f || gap + 1e-5f < minimumSpacing) return false;
            float32 cursor = start;
            for (const MaterialNode* node : ordered) {
                const Vec2 size = GetMaterialNodeSize(node->kind);
                Vec2 position = node->position;
                if (horizontal) {
                    position.x = cursor;
                    cursor += size.x + gap;
                } else {
                    position.y = cursor;
                    cursor += size.y + gap;
                }
                positions[node->id] = position;
            }
        }

        for (const auto& entry : positions) {
            if (!std::isfinite(entry.second.x) ||
                !std::isfinite(entry.second.y))
                return false;
        }
        outPositions = std::move(positions);
        return true;
    }

    /// Applies alignment positions atomically on success.
    inline bool AlignMaterialNodes(MaterialGraph& graph,
                                   const std::vector<uint32>& nodeIds,
                                   MaterialNodeAlignMode mode,
                                   float32 minimumSpacing = 0.0f) {
        std::unordered_map<uint32, Vec2> positions;
        if (!ComputeMaterialNodeAlignment(graph, nodeIds, mode,
                                          minimumSpacing, positions))
            return false;
        for (const auto& entry : positions) {
            if (!FindMaterialNode(graph, entry.first)) return false;
        }
        for (const auto& entry : positions) {
            MaterialNode* node = FindMaterialNode(graph, entry.first);
            if (!node) return false;
            node->position = entry.second;
        }
        return true;
    }

} // namespace MaterialGraph
} // namespace Engine
