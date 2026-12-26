#pragma once

/**
 * @file ShaderGraphLayoutTools.h
 * @brief Pure node alignment/distribution and catalog quick-search helpers
 *        for the shader graph panel (9.569).
 */

#include "Engine/Editor/ShaderGraph/ShaderNodes.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Engine {
namespace ShaderGraph {

    namespace ShaderGraphLayoutDetail {

        inline std::string Lower(std::string value) {
            for (char& ch : value)
                ch = static_cast<char>(
                    std::tolower(static_cast<unsigned char>(ch)));
            return value;
        }

        inline std::string Trim(const std::string& value) {
            size_t begin = 0;
            size_t end = value.size();
            while (begin < end &&
                   std::isspace(static_cast<unsigned char>(value[begin])))
                ++begin;
            while (end > begin &&
                   std::isspace(static_cast<unsigned char>(value[end - 1])))
                --end;
            return value.substr(begin, end - begin);
        }

        inline bool ResolveNodes(ShaderGraph& graph,
                                 const std::vector<uint32>& nodeIds,
                                 std::vector<ShaderNode*>& outNodes) {
            outNodes.clear();
            std::unordered_set<uint32> seen;
            for (uint32 id : nodeIds) {
                if (id == 0 || !seen.insert(id).second) continue;
                ShaderNode* node = graph.GetNode(id);
                if (!node) return false;
                const float px = node->GetPosX();
                const float py = node->GetPosY();
                const float sx = node->GetSizeX();
                const float sy = node->GetSizeY();
                if (!std::isfinite(px) || !std::isfinite(py) ||
                    !std::isfinite(sx) || !std::isfinite(sy) ||
                    sx < 0.0f || sy < 0.0f)
                    return false;
                outNodes.push_back(node);
            }
            return true;
        }

        inline bool ApplyTargets(
            ShaderGraph& graph, const std::vector<ShaderNode*>& nodes,
            const std::vector<std::pair<float, float>>& targets,
            uint32* outMovedCount) {
            if (nodes.size() != targets.size()) return false;
            for (const auto& target : targets) {
                if (!std::isfinite(target.first) ||
                    !std::isfinite(target.second))
                    return false;
            }
            uint32 moved = 0;
            for (size_t i = 0; i < nodes.size(); ++i) {
                if (nodes[i]->GetPosX() != targets[i].first ||
                    nodes[i]->GetPosY() != targets[i].second)
                    ++moved;
            }
            if (moved == 0) {
                if (outMovedCount) *outMovedCount = 0;
                return false;
            }
            for (size_t i = 0; i < nodes.size(); ++i)
                nodes[i]->SetPosition(targets[i].first, targets[i].second);
            graph.MarkDirty();
            if (outMovedCount) *outMovedCount = moved;
            return true;
        }

    } // namespace ShaderGraphLayoutDetail

    /// Aligns selected nodes' top edges (min Y). Requires >= 2 valid unique
    /// node ids, finite geometry and an actual position change; otherwise
    /// fails closed without modifying the graph.
    inline bool AlignShaderGraphNodesTop(ShaderGraph& graph,
                                         const std::vector<uint32>& nodeIds,
                                         uint32* outMovedCount = nullptr) {
        std::vector<ShaderNode*> nodes;
        if (!ShaderGraphLayoutDetail::ResolveNodes(graph, nodeIds, nodes) ||
            nodes.size() < 2)
            return false;
        float minY = nodes[0]->GetPosY();
        for (ShaderNode* node : nodes)
            minY = (std::min)(minY, node->GetPosY());
        if (!std::isfinite(minY)) return false;
        std::vector<std::pair<float, float>> targets;
        targets.reserve(nodes.size());
        for (ShaderNode* node : nodes)
            targets.emplace_back(node->GetPosX(), minY);
        return ShaderGraphLayoutDetail::ApplyTargets(graph, nodes, targets,
                                                     outMovedCount);
    }

    /// Aligns selected nodes' left edges (min X).
    inline bool AlignShaderGraphNodesLeft(ShaderGraph& graph,
                                          const std::vector<uint32>& nodeIds,
                                          uint32* outMovedCount = nullptr) {
        std::vector<ShaderNode*> nodes;
        if (!ShaderGraphLayoutDetail::ResolveNodes(graph, nodeIds, nodes) ||
            nodes.size() < 2)
            return false;
        float minX = nodes[0]->GetPosX();
        for (ShaderNode* node : nodes)
            minX = (std::min)(minX, node->GetPosX());
        if (!std::isfinite(minX)) return false;
        std::vector<std::pair<float, float>> targets;
        targets.reserve(nodes.size());
        for (ShaderNode* node : nodes)
            targets.emplace_back(minX, node->GetPosY());
        return ShaderGraphLayoutDetail::ApplyTargets(graph, nodes, targets,
                                                     outMovedCount);
    }

    /// Distributes selected nodes horizontally by node centers; the leftmost
    /// and rightmost centers stay fixed. Requires >= 3 nodes and a non-zero
    /// span; fails closed otherwise or when already evenly distributed.
    inline bool DistributeShaderGraphNodesHorizontally(
        ShaderGraph& graph, const std::vector<uint32>& nodeIds,
        uint32* outMovedCount = nullptr) {
        std::vector<ShaderNode*> nodes;
        if (!ShaderGraphLayoutDetail::ResolveNodes(graph, nodeIds, nodes) ||
            nodes.size() < 3)
            return false;
        std::vector<std::pair<float, ShaderNode*>> ordered;
        ordered.reserve(nodes.size());
        for (ShaderNode* node : nodes)
            ordered.emplace_back(node->GetPosX() + node->GetSizeX() * 0.5f,
                                 node);
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto& a, const auto& b) {
                      if (a.first != b.first) return a.first < b.first;
                      return a.second->GetId() < b.second->GetId();
                  });
        const float firstCenter = ordered.front().first;
        const float lastCenter = ordered.back().first;
        const float span = lastCenter - firstCenter;
        if (!std::isfinite(span) || span <= 1e-4f) return false;
        const float step =
            span / static_cast<float>(ordered.size() - 1);
        if (!std::isfinite(step)) return false;
        std::vector<std::pair<float, float>> targets(nodes.size());
        std::vector<std::pair<uint32, std::pair<float, float>>> planned;
        planned.reserve(nodes.size());
        for (size_t i = 0; i < ordered.size(); ++i) {
            ShaderNode* node = ordered[i].second;
            const float center = firstCenter + step * static_cast<float>(i);
            planned.emplace_back(
                node->GetId(),
                std::make_pair(center - node->GetSizeX() * 0.5f,
                               node->GetPosY()));
        }
        auto targetFor = [&](ShaderNode* node) {
            for (const auto& entry : planned) {
                if (entry.first == node->GetId()) return entry.second;
            }
            return std::make_pair(node->GetPosX(), node->GetPosY());
        };
        targets.clear();
        for (ShaderNode* node : nodes) targets.push_back(targetFor(node));
        return ShaderGraphLayoutDetail::ApplyTargets(graph, nodes, targets,
                                                     outMovedCount);
    }

    /// Distributes selected nodes vertically by node centers.
    inline bool DistributeShaderGraphNodesVertically(
        ShaderGraph& graph, const std::vector<uint32>& nodeIds,
        uint32* outMovedCount = nullptr) {
        std::vector<ShaderNode*> nodes;
        if (!ShaderGraphLayoutDetail::ResolveNodes(graph, nodeIds, nodes) ||
            nodes.size() < 3)
            return false;
        std::vector<std::pair<float, ShaderNode*>> ordered;
        ordered.reserve(nodes.size());
        for (ShaderNode* node : nodes)
            ordered.emplace_back(node->GetPosY() + node->GetSizeY() * 0.5f,
                                 node);
        std::sort(ordered.begin(), ordered.end(),
                  [](const auto& a, const auto& b) {
                      if (a.first != b.first) return a.first < b.first;
                      return a.second->GetId() < b.second->GetId();
                  });
        const float firstCenter = ordered.front().first;
        const float lastCenter = ordered.back().first;
        const float span = lastCenter - firstCenter;
        if (!std::isfinite(span) || span <= 1e-4f) return false;
        const float step =
            span / static_cast<float>(ordered.size() - 1);
        if (!std::isfinite(step)) return false;
        std::vector<std::pair<uint32, std::pair<float, float>>> planned;
        planned.reserve(nodes.size());
        for (size_t i = 0; i < ordered.size(); ++i) {
            ShaderNode* node = ordered[i].second;
            const float center = firstCenter + step * static_cast<float>(i);
            planned.emplace_back(
                node->GetId(),
                std::make_pair(node->GetPosX(),
                               center - node->GetSizeY() * 0.5f));
        }
        std::vector<std::pair<float, float>> targets;
        targets.reserve(nodes.size());
        for (ShaderNode* node : nodes) {
            std::pair<float, float> target(node->GetPosX(),
                                           node->GetPosY());
            for (const auto& entry : planned) {
                if (entry.first == node->GetId()) {
                    target = entry.second;
                    break;
                }
            }
            targets.push_back(target);
        }
        return ShaderGraphLayoutDetail::ApplyTargets(graph, nodes, targets,
                                                     outMovedCount);
    }

    namespace ShaderGraphSearchDetail {

        inline int FuzzyScore(const std::string& haystackLower,
                              const std::string& needle) {
            if (needle.empty()) return 0;
            if (haystackLower.empty()) return -1;
            if (haystackLower == needle) return 1000;
            if (haystackLower.rfind(needle, 0) == 0)
                return 800 - (std::min)(
                                 100, static_cast<int>(haystackLower.size() -
                                                       needle.size()));
            const size_t pos = haystackLower.find(needle);
            if (pos != std::string::npos) {
                return 500 -
                       (std::min)(
                           200, static_cast<int>(pos) * 4 +
                                    static_cast<int>(haystackLower.size() -
                                                     needle.size()));
            }
            size_t cursor = 0;
            int gaps = 0;
            int last = -1;
            for (char ch : needle) {
                const size_t found = haystackLower.find(ch, cursor);
                if (found == std::string::npos) return -1;
                if (last >= 0)
                    gaps += static_cast<int>(found) - last - 1;
                last = static_cast<int>(found);
                cursor = found + 1;
            }
            return 200 - (std::min)(150, gaps * 2);
        }

        inline std::vector<std::string> ExpandQuery(const std::string& query) {
            std::string base =
                ShaderGraphLayoutDetail::Lower(
                    ShaderGraphLayoutDetail::Trim(query));
            std::vector<std::string> variants;
            if (base.empty()) return variants;
            variants.push_back(base);
            if (base.size() == 4 && base.rfind("vec", 0) == 0 &&
                (base[3] == '2' || base[3] == '3' || base[3] == '4')) {
                variants.push_back(std::string("vector ") + base[3]);
            }
            if (base == "tex") variants.push_back("texture");
            return variants;
        }

        inline int ScoreEntry(const NodeFactoryEntry& entry,
                              const std::string& query) {
            const auto variants = ExpandQuery(query);
            if (variants.empty()) return 0;
            const std::string name =
                ShaderGraphLayoutDetail::Lower(entry.name);
            const std::string category = ShaderGraphLayoutDetail::Lower(
                NodeCategoryName(entry.category));
            int best = -1;
            for (const std::string& variant : variants) {
                const int nameScore = FuzzyScore(name, variant);
                if (nameScore > best) best = nameScore;
                const int categoryScore = FuzzyScore(category, variant);
                if (categoryScore >= 0) {
                    const int weighted =
                        categoryScore >= 800 ? 300
                        : categoryScore >= 500 ? 250
                                               : 120;
                    if (weighted > best) best = weighted;
                }
            }
            return best;
        }

    } // namespace ShaderGraphSearchDetail

    /// Scores a catalog entry against a query (fuzzy subsequence, prefix,
    /// substring, category match and vec2/3/4/tex aliases). Negative means no
    /// match.
    inline int ScoreShaderNodeSearch(const NodeFactoryEntry& entry,
                                     const std::string& query) {
        return ShaderGraphSearchDetail::ScoreEntry(entry, query);
    }

    /// Returns indices into @p catalog ordered by descending match score,
    /// preserving catalog order on ties. Empty/whitespace query returns all.
    inline std::vector<size_t> FilterShaderGraphNodeCatalog(
        const std::vector<NodeFactoryEntry>& catalog,
        const std::string& query) {
        struct Ranked {
            size_t index;
            int score;
        };
        std::vector<Ranked> ranked;
        const bool emptyQuery =
            ShaderGraphLayoutDetail::Trim(query).empty();
        for (size_t i = 0; i < catalog.size(); ++i) {
            const int score =
                emptyQuery ? 0
                           : ShaderGraphSearchDetail::ScoreEntry(catalog[i],
                                                                 query);
            if (score < 0) continue;
            ranked.push_back({i, score});
        }
        std::stable_sort(ranked.begin(), ranked.end(),
                         [](const Ranked& a, const Ranked& b) {
                             if (a.score != b.score) return a.score > b.score;
                             return a.index < b.index;
                         });
        std::vector<size_t> result;
        result.reserve(ranked.size());
        for (const Ranked& entry : ranked) result.push_back(entry.index);
        return result;
    }

} // namespace ShaderGraph
} // namespace Engine
