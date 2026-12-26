#pragma once

/**
 * @file EditorAssetBrowserTools.h
 * @brief Pure formatting, VFS path and mount directory helpers for the asset
 *        browser (9.568).
 */

#include "Engine/Types.h"
#include "Engine/Editor/AssetTypes.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <cwchar>
#endif

namespace Engine {

    namespace AssetBrowserToolsDetail {

        inline std::string SlashNormalize(std::string value) {
            std::replace(value.begin(), value.end(), '\\', '/');
            return value;
        }

        inline std::string LowerAscii(std::string value) {
            for (char& ch : value)
                ch = static_cast<char>(
                    std::tolower(static_cast<unsigned char>(ch)));
            return value;
        }

        inline bool IsSafePathSegment(const std::string& segment) {
            if (segment.empty() || segment == "." || segment == "..")
                return false;
            for (unsigned char ch : segment) {
                if (ch < 0x20 || ch == 0x7f || ch == ':' || ch == '*' ||
                    ch == '?' || ch == '"' || ch == '<' || ch == '>' ||
                    ch == '|')
                    return false;
            }
            return true;
        }

    } // namespace AssetBrowserToolsDetail

    /// Formats byte sizes with 1024-based units and one decimal for KB+.
    inline std::string FormatAssetBrowserSize(int64_t bytes) {
        if (bytes < 0) return "0 B";
        static const char* kUnits[] = {"B", "KB", "MB", "GB", "TB"};
        double value = static_cast<double>(bytes);
        int unit = 0;
        while (value >= 1024.0 && unit < 4) {
            value /= 1024.0;
            ++unit;
        }
        char buffer[48];
        if (unit == 0)
            std::snprintf(buffer, sizeof(buffer), "%lld B",
                          static_cast<long long>(bytes));
        else
            std::snprintf(buffer, sizeof(buffer), "%.1f %s", value,
                          kUnits[unit]);
        return buffer;
    }

    /// Formats a Unix timestamp as UTC "YYYY-MM-DD HH:MM"; <= 0 is "Never".
    inline std::string FormatAssetBrowserTime(int64_t timestamp) {
        if (timestamp <= 0) return "Never";
        const std::time_t time = static_cast<std::time_t>(timestamp);
        std::tm tm{};
#ifdef _WIN32
        if (gmtime_s(&tm, &time) != 0) return "Invalid";
#else
        if (!gmtime_r(&time, &tm)) return "Invalid";
#endif
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d %02d:%02d",
                      tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                      tm.tm_hour, tm.tm_min);
        return buffer;
    }

    /// Normalizes a relative mount subpath ("Sub/Dir"), rejecting absolute
    /// paths, drive letters/colons, empty segments, "." and "..".
    inline bool NormalizeAssetRelativeSubpath(const std::string& relative,
                                              std::string& outRelative) {
        outRelative.clear();
        std::string normalized =
            AssetBrowserToolsDetail::SlashNormalize(relative);
        while (!normalized.empty() && normalized.front() == '/')
            normalized.erase(normalized.begin());
        while (!normalized.empty() && normalized.back() == '/')
            normalized.pop_back();
        if (normalized.empty()) return true;
        size_t start = 0;
        while (start <= normalized.size()) {
            const size_t end = normalized.find('/', start);
            const size_t stop = end == std::string::npos ? normalized.size()
                                                         : end;
            const std::string segment =
                normalized.substr(start, stop - start);
            if (!AssetBrowserToolsDetail::IsSafePathSegment(segment))
                return false;
            if (!outRelative.empty()) outRelative.push_back('/');
            outRelative += segment;
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return true;
    }

    /// Parses "MountName:" / "MountName:Sub/Dir" into mount + normalized
    /// relative path. Rejects empty/unsafe mount names and escaping paths.
    inline bool ParseMountVfsPath(const std::string& vfsPath,
                                  std::string& outMountName,
                                  std::string& outRelativePath) {
        outMountName.clear();
        outRelativePath.clear();
        if (vfsPath.empty()) return false;
        const size_t colon = vfsPath.find(':');
        if (colon == std::string::npos || colon == 0) return false;
        const std::string mount = vfsPath.substr(0, colon);
        if (!AssetBrowserToolsDetail::IsSafePathSegment(mount)) return false;
        for (unsigned char ch : mount) {
            if (ch == '/' || ch == '\\') return false;
        }
        std::string relative;
        if (!NormalizeAssetRelativeSubpath(vfsPath.substr(colon + 1), relative))
            return false;
        outMountName = mount;
        outRelativePath = relative;
        return true;
    }

    /// Builds the canonical mount virtual path ("Name:" or "Name:Sub/Dir").
    inline std::string FormatMountVfsPath(const std::string& mountName,
                                          const std::string& relativePath) {
        std::string normalized;
        if (!NormalizeAssetRelativeSubpath(relativePath, normalized) ||
            normalized.empty()) {
            return mountName + ":";
        }
        return mountName + ":" + normalized;
    }

    /// Component-wise containment check on normalized absolute paths.
    inline bool IsPathWithinRoot(const std::string& root,
                                 const std::string& candidate) {
        if (root.empty() || candidate.empty()) return false;
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path rootPath = fs::absolute(fs::path(root), ec);
        if (ec) return false;
        ec.clear();
        fs::path candidatePath = fs::absolute(fs::path(candidate), ec);
        if (ec) return false;
        rootPath = rootPath.lexically_normal();
        candidatePath = candidatePath.lexically_normal();
        auto rootIt = rootPath.begin();
        auto candidateIt = candidatePath.begin();
        for (; rootIt != rootPath.end(); ++rootIt, ++candidateIt) {
            if (candidateIt == candidatePath.end()) return false;
#ifdef _WIN32
            if (_wcsicmp(rootIt->c_str(), candidateIt->c_str()) != 0)
                return false;
#else
            if (rootIt->string() != candidateIt->string()) return false;
#endif
        }
        return true;
    }

    /// Joins a mount physical root and safe relative path; escapes and invalid
    /// segments return an empty string (Fail-Closed).
    inline std::string BuildMountPhysicalPath(const std::string& mountRoot,
                                              const std::string& relativePath) {
        if (mountRoot.empty()) return "";
        std::string normalized;
        if (!NormalizeAssetRelativeSubpath(relativePath, normalized))
            return "";
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path root = fs::absolute(fs::path(mountRoot), ec);
        if (ec) return "";
        root = root.lexically_normal();
        fs::path result = root;
        size_t start = 0;
        while (!normalized.empty() && start <= normalized.size()) {
            const size_t end = normalized.find('/', start);
            const size_t stop =
                end == std::string::npos ? normalized.size() : end;
            result /= normalized.substr(start, stop - start);
            if (end == std::string::npos) break;
            start = end + 1;
        }
        result = result.lexically_normal();
        if (!IsPathWithinRoot(root.string(), result.string())) return "";
        return result.string();
    }

    /// Drag eligibility: regular non-directory assets with a non-blank
    /// physical path that are not under a read-only mount.
    inline bool CanDragAssetBrowserEntry(const AssetBrowserEntry& entry,
                                         bool readOnlyPath) {
        if (entry.isDirectory || readOnlyPath || entry.physicalPath.empty())
            return false;
        for (unsigned char ch : entry.physicalPath) {
            if (!std::isspace(ch)) return true;
        }
        return false;
    }

    /// Lists immediate children of a mount directory as deterministic asset
    /// browser entries (directories first, then case-sensitive name). Skips
    /// dot entries and ".meta" files. GUIDs are left zero for the database
    /// enrichment step.
    inline std::vector<AssetBrowserEntry> ScanMountDirectory(
        const std::string& mountName, const std::string& mountRoot,
        const std::string& relativePath) {
        std::vector<AssetBrowserEntry> entries;
        std::string normalized;
        if (!NormalizeAssetRelativeSubpath(relativePath, normalized))
            return entries;
        const std::string physical =
            BuildMountPhysicalPath(mountRoot, normalized);
        if (physical.empty()) return entries;
        std::error_code ec;
        if (!std::filesystem::is_directory(physical, ec) || ec)
            return entries;
        std::filesystem::directory_iterator it(physical, ec);
        const std::filesystem::directory_iterator end;
        for (; !ec && it != end; it.increment(ec)) {
            const std::filesystem::path& path = it->path();
            const std::string filename = path.filename().string();
            if (filename.empty() || filename[0] == '.') continue;
            if (path.extension() == ".meta") continue;
            AssetBrowserEntry entry;
            entry.displayName = filename;
            entry.physicalPath = path.string();
            std::error_code dirEc;
            entry.isDirectory = it->is_directory(dirEc);
            if (dirEc) continue;
            const std::string childRelative =
                normalized.empty() ? filename : normalized + "/" + filename;
            entry.virtualPath = FormatMountVfsPath(mountName, childRelative);
            if (!entry.isDirectory) {
                entry.type =
                    AssetTypeFromExtension(path.extension().string());
                std::error_code sizeEc;
                const auto size = std::filesystem::file_size(path, sizeEc);
                if (!sizeEc)
                    entry.fileSize = static_cast<int64_t>(size);
            }
            entries.push_back(std::move(entry));
        }
        std::sort(entries.begin(), entries.end(),
                  [](const AssetBrowserEntry& a,
                     const AssetBrowserEntry& b) {
                      if (a.isDirectory != b.isDirectory)
                          return a.isDirectory;
                      return a.displayName < b.displayName;
                  });
        return entries;
    }

} // namespace Engine
