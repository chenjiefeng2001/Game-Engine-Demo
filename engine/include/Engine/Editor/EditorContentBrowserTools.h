#pragma once

/**
 * @file EditorContentBrowserTools.h
 * @brief Pure resource classification, directory scanning and filtering
 *        helpers for the engine Content Browser panel (9.580).
 */

#include "Engine/Types.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

namespace Engine {

    enum class EditorResourceCategory : uint8 {
        Unknown = 0,
        Texture,
        Shader,
        Audio,
        Model,
        Material
    };

    inline const char* EditorResourceCategoryName(EditorResourceCategory category) {
        switch (category) {
            case EditorResourceCategory::Texture: return "Texture";
            case EditorResourceCategory::Shader: return "Shader";
            case EditorResourceCategory::Audio: return "Audio";
            case EditorResourceCategory::Model: return "Model";
            case EditorResourceCategory::Material: return "Material";
            default: return "Unknown";
        }
    }

    inline const char* EditorResourceCategoryDirectory(EditorResourceCategory category) {
        switch (category) {
            case EditorResourceCategory::Texture: return "assets/textures";
            case EditorResourceCategory::Shader: return "assets/shaders";
            case EditorResourceCategory::Audio: return "assets/audio";
            case EditorResourceCategory::Model: return "assets/models";
            case EditorResourceCategory::Material: return "assets/materials";
            default: return "";
        }
    }

    namespace ContentBrowserToolsDetail {
        inline std::string LowerAscii(std::string value) {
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
    } // namespace ContentBrowserToolsDetail

    inline EditorResourceCategory ClassifyEditorResourcePath(
        const std::string& path) {
        const std::string ext = ContentBrowserToolsDetail::LowerAscii(
            std::filesystem::path(path).extension().string());
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
            ext == ".bmp" || ext == ".tga" || ext == ".dds" ||
            ext == ".hdr" || ext == ".psd")
            return EditorResourceCategory::Texture;
        if (ext == ".glsl" || ext == ".vert" || ext == ".frag" ||
            ext == ".geom" || ext == ".comp" || ext == ".tesc" ||
            ext == ".tese")
            return EditorResourceCategory::Shader;
        if (ext == ".wav" || ext == ".mp3" || ext == ".ogg" ||
            ext == ".flac" || ext == ".aiff")
            return EditorResourceCategory::Audio;
        if (ext == ".obj" || ext == ".fbx" || ext == ".gltf" ||
            ext == ".glb" || ext == ".ply")
            return EditorResourceCategory::Model;
        if (ext == ".mat") return EditorResourceCategory::Material;
        return EditorResourceCategory::Unknown;
    }

    inline bool IsEditorResourceExtension(const std::string& path) {
        return ClassifyEditorResourcePath(path) !=
               EditorResourceCategory::Unknown;
    }

    /// Lists regular, non-hidden files in @p directory whose extension
    /// classifies as @p category. Deterministic order: filename, then full
    /// path. Missing/unreadable directories yield an empty list.
    inline std::vector<std::string> ScanEditorResourceDirectory(
        const std::string& directory, EditorResourceCategory category) {
        std::vector<std::string> result;
        if (directory.empty() ||
            category == EditorResourceCategory::Unknown)
            return result;
        std::error_code ec;
        std::filesystem::directory_iterator it(directory, ec);
        const std::filesystem::directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            std::error_code entryError;
            if (!it->is_regular_file(entryError) || entryError) continue;
            const std::filesystem::path& path = it->path();
            const std::string name = path.filename().string();
            if (name.empty() || name[0] == '.') continue;
            if (ClassifyEditorResourcePath(path.string()) != category)
                continue;
            result.push_back(path.string());
        }
        std::sort(result.begin(), result.end(),
                  [](const std::string& a, const std::string& b) {
                      const std::string nameA =
                          std::filesystem::path(a).filename().string();
                      const std::string nameB =
                          std::filesystem::path(b).filename().string();
                      if (nameA != nameB) return nameA < nameB;
                      return a < b;
                  });
        return result;
    }

    /// Case-insensitive substring filter over filename/full path; empty or
    /// whitespace-only query returns all paths in original order.
    inline std::vector<std::string> FilterEditorResourcePaths(
        const std::vector<std::string>& paths, const std::string& query) {
        const std::string trimmed =
            ContentBrowserToolsDetail::Trim(query);
        if (trimmed.empty()) return paths;
        const std::string needle =
            ContentBrowserToolsDetail::LowerAscii(trimmed);
        std::vector<std::string> result;
        for (const std::string& path : paths) {
            const std::string haystack =
                ContentBrowserToolsDetail::LowerAscii(path);
            if (haystack.find(needle) != std::string::npos)
                result.push_back(path);
        }
        return result;
    }

} // namespace Engine
