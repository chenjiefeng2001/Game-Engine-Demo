#pragma once

/**
 * @file VFXGraphTools.h
 * @brief Pure VFX block catalog search and context assignment helpers
 *        (9.570).
 */

#include "Engine/Editor/VFXGraph/VFXNodeFactory.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace Engine {
namespace VFX {

    namespace VFXGraphToolsDetail {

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
                Lower(Trim(query));
            std::vector<std::string> variants;
            if (base.empty()) return variants;
            variants.push_back(base);
            if (base == "tex") variants.push_back("texture");
            if (base == "texture") variants.push_back("tex");
            return variants;
        }

        inline int ScoreEntry(const VFXBlockFactoryEntry& entry,
                              const std::string& query) {
            const auto variants = ExpandQuery(query);
            if (variants.empty()) return 0;
            const std::string name = Lower(entry.name ? entry.name : "");
            const std::string group = Lower(entry.group ? entry.group : "");
            const std::string category = Lower(
                BlockCategoryGroupName(entry.category));
            int best = -1;
            for (size_t variantIndex = 0; variantIndex < variants.size();
                 ++variantIndex) {
                const std::string& variant = variants[variantIndex];
                const int aliasPenalty = variantIndex > 0 ? 60 : 0;
                const int nameScore = FuzzyScore(name, variant);
                if (nameScore > 0)
                    best = (std::max)(best, nameScore - aliasPenalty);
                const int groupScore = FuzzyScore(group, variant);
                if (groupScore >= 0) {
                    const int weighted = (groupScore >= 800 ? 300
                                          : groupScore >= 500 ? 250
                                                              : 120) -
                                         aliasPenalty;
                    if (weighted > best) best = weighted;
                }
                const int categoryScore = FuzzyScore(category, variant);
                if (categoryScore >= 0) {
                    const int weighted = (categoryScore >= 800 ? 180
                                          : categoryScore >= 500 ? 150
                                                                 : 80) -
                                         aliasPenalty;
                    if (weighted > best) best = weighted;
                }
            }
            return best;
        }

    } // namespace VFXGraphToolsDetail

    /// Scores a VFX block factory entry against a query (fuzzy subsequence,
    /// prefix, substring, group/category match and tex/texture alias).
    inline int ScoreVFXBlockSearch(const VFXBlockFactoryEntry& entry,
                                   const std::string& query) {
        return VFXGraphToolsDetail::ScoreEntry(entry, query);
    }

    /// Returns indices into @p catalog ordered by descending match score,
    /// preserving catalog order on ties. Empty query returns all entries.
    inline std::vector<int> FilterVFXBlockCatalog(
        const std::vector<VFXBlockFactoryEntry>& catalog,
        const std::string& query) {
        struct Ranked {
            int index;
            int score;
        };
        std::vector<Ranked> ranked;
        const bool emptyQuery =
            VFXGraphToolsDetail::Trim(query).empty();
        for (int i = 0; i < static_cast<int>(catalog.size()); ++i) {
            const int score =
                emptyQuery ? 0 : VFXGraphToolsDetail::ScoreEntry(catalog[i],
                                                                 query);
            if (score < 0) continue;
            ranked.push_back({i, score});
        }
        std::stable_sort(ranked.begin(), ranked.end(),
                         [](const Ranked& a, const Ranked& b) {
                             if (a.score != b.score) return a.score > b.score;
                             return a.index < b.index;
                         });
        std::vector<int> result;
        result.reserve(ranked.size());
        for (const Ranked& entry : ranked) result.push_back(entry.index);
        return result;
    }

    /// Finds the topmost visible context containing @p worldX/@p worldY.
    /// Non-finite coordinates or degenerate context rectangles fail closed.
    inline bool FindVFXContextAtPoint(const VFXGraph& graph, float worldX,
                                      float worldY, ContextType& outType) {
        if (!std::isfinite(worldX) || !std::isfinite(worldY)) return false;
        const auto& contexts = graph.GetContexts();
        for (auto it = contexts.rbegin(); it != contexts.rend(); ++it) {
            const VFXContext& ctx = *it;
            if (!ctx.visible) continue;
            if (!std::isfinite(ctx.posX) || !std::isfinite(ctx.posY) ||
                !std::isfinite(ctx.sizeX) || !std::isfinite(ctx.sizeY) ||
                ctx.sizeX <= 0.0f || ctx.sizeY <= 0.0f)
                continue;
            if (worldX >= ctx.posX && worldX <= ctx.posX + ctx.sizeX &&
                worldY >= ctx.posY && worldY <= ctx.posY + ctx.sizeY) {
                outType = ctx.type;
                return true;
            }
        }
        return false;
    }

    /// Moves @p blockId into exactly one context: the visible context under the
    /// drop point when @p usePoint is set and one is hit, otherwise
    /// @p fallbackContext. Creates the target context when needed, marks the
    /// graph dirty and fails closed for unknown blocks or non-finite points.
    inline bool AssignVFXBlockToContext(VFXGraph& graph, uint32 blockId,
                                        ContextType fallbackContext,
                                        bool usePoint, float worldX,
                                        float worldY,
                                        ContextType* outContext = nullptr) {
        if (!graph.GetBlock(blockId)) return false;
        if (usePoint && (!std::isfinite(worldX) || !std::isfinite(worldY)))
            return false;
        ContextType target = fallbackContext;
        ContextType pointed = fallbackContext;
        if (usePoint &&
            FindVFXContextAtPoint(graph, worldX, worldY, pointed)) {
            target = pointed;
        }
        graph.RemoveBlockFromAllContexts(blockId);
        VFXContext& context = graph.GetOrCreateContext(target);
        context.blockIds.push_back(blockId);
        graph.MarkDirty();
        if (outContext) *outContext = target;
        return true;
    }

} // namespace VFX
} // namespace Engine
