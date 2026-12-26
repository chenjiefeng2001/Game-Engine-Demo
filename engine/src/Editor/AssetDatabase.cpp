#include "Engine/Editor/AssetDatabase.h"
#include "Engine/Core/Log.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <fstream>
#include <thread>
#include <algorithm>
#include <sstream>
#include <unordered_set>

namespace Engine {

    namespace {
        int64_t FileWriteTimeSeconds(const std::filesystem::path& filePath) {
            std::error_code ec;
            const auto writeTime = std::filesystem::last_write_time(filePath, ec);
            if (ec) return 0;
            const auto fileNow =
                std::filesystem::file_time_type::clock::now().time_since_epoch();
            const auto systemNow =
                std::chrono::system_clock::now().time_since_epoch();
            const auto converted =
                systemNow - (fileNow - writeTime.time_since_epoch());
            return std::chrono::duration_cast<std::chrono::seconds>(converted)
                .count();
        }

        int64_t CurrentUnixSeconds() {
            return std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                .count();
        }
    } // namespace

    EditorAssetDatabase& EditorAssetDatabase::Get() {
        static EditorAssetDatabase instance;
        return instance;
    }

    void EditorAssetDatabase::Initialize(const std::string& assetRoot, const std::string& libraryPath) {
        m_AssetRoot = assetRoot;
        m_LibraryPath = libraryPath;
        m_Initialized = true;

        std::filesystem::create_directories(m_LibraryPath);
        LoadCache();

        Log::Info("[AssetDB] Initialized. Root: {}, Library: {}", assetRoot, libraryPath);
    }

    void EditorAssetDatabase::ScanSync() {
        if (!m_Initialized) return;

        m_Scanning = true;
        Log::Info("[AssetDB] Starting full scan...");

        if (m_Callbacks.onScanStarted) m_Callbacks.onScanStarted();

        m_GuidToMeta.clear();
        m_PathToGuid.clear();
        m_VirtualPathToGuid.clear();

        ScanDirectory(m_AssetRoot, true);
        SaveCache();

        m_Scanning = false;
        if (m_Callbacks.onScanCompleted) m_Callbacks.onScanCompleted();

        Log::Info("[AssetDB] Scan complete. {} assets found.", m_GuidToMeta.size());
    }

    void EditorAssetDatabase::ScanAsync() {
        if (!m_Initialized || m_Scanning) return;

        m_Scanning = true;
        if (m_Callbacks.onScanStarted) m_Callbacks.onScanStarted();

        std::thread([this]() {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_GuidToMeta.clear();
            m_PathToGuid.clear();
            m_VirtualPathToGuid.clear();
            ScanDirectory(m_AssetRoot, true);
            SaveCache();
            m_Scanning = false;
            if (m_Callbacks.onScanCompleted) m_Callbacks.onScanCompleted();
        }).detach();
    }

    void EditorAssetDatabase::ScanIncremental() {
        if (!m_Initialized || m_Scanning) return;

        m_Scanning = true;
        std::thread([this]() {
            std::lock_guard<std::mutex> lock(m_Mutex);
            for (auto& [guid, meta] : m_GuidToMeta) {
                std::error_code ec;
                auto ftime = std::filesystem::last_write_time(meta.originalPath, ec);
                if (ec) continue;

                auto ftimeDur = ftime.time_since_epoch();
                auto nowFileDur = std::filesystem::file_time_type::clock::now().time_since_epoch();
                auto nowSysDur = std::chrono::system_clock::now().time_since_epoch();
                auto sysFileDur = nowSysDur - (nowFileDur - ftimeDur);
                auto newTime = std::chrono::duration_cast<std::chrono::seconds>(sysFileDur).count();

                if (newTime != meta.sourceFileTime) {
                    Log::Info("[AssetDB] File modified: {}", meta.originalPath);
                    meta.sourceFileTime = newTime;
                    if (m_Callbacks.onAssetImported)
                        m_Callbacks.onAssetImported(guid, meta.originalPath);
                }
            }
            m_Scanning = false;
        }).detach();
    }

    void EditorAssetDatabase::ScanDirectory(const std::filesystem::path& dir, bool recursive) {
        try {
            std::error_code ec;
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (ec) continue;
                const auto& path = entry.path();
                if (path.filename().string().starts_with('.')) continue;

                if (entry.is_directory(ec)) {
                    if (recursive) ScanDirectory(path, true);
                } else if (entry.is_regular_file(ec)) {
                    if (path.extension() == ".meta") continue;
                    ProcessFile(path);
                }
            }
        } catch (const std::exception& e) {
            Log::Error("[AssetDB] Scan error: {}", e.what());
        }
    }

    void EditorAssetDatabase::ProcessFile(const std::filesystem::path& filePath) {
        const std::string pathStr = filePath.string();
        const std::string ext = filePath.extension().string();
        const std::string metaPath = GetMetaPath(pathStr);
        AssetMeta meta;

        if (std::filesystem::exists(metaPath)) {
            if (!LoadMetaFile(std::filesystem::path(metaPath))) {
                Log::Info("[AssetDB] Failed to load meta: {}", metaPath);
                return;
            }
            const auto pathIt = m_PathToGuid.find(pathStr);
            if (pathIt == m_PathToGuid.end()) return;
            const auto metaIt = m_GuidToMeta.find(pathIt->second);
            if (metaIt == m_GuidToMeta.end()) return;
            meta = metaIt->second;
        } else {
            meta.guid = GUID::Generate();
            meta.type = AssetTypeFromExtension(ext);
            meta.originalPath = pathStr;
            meta.virtualPath = ToVirtualPath(pathStr);
            meta.lastModifiedTime = FileWriteTimeSeconds(filePath);
            meta.importedTime = CurrentUnixSeconds();
            meta.sourceFileTime = meta.lastModifiedTime;
            std::error_code sizeError;
            const auto size = std::filesystem::file_size(filePath, sizeError);
            meta.fileSize = sizeError ? 0 : static_cast<int64_t>(size);
            meta.isDirectory = false;
            if (!WriteMetaFile(metaPath, meta)) return;
            m_GuidToMeta[meta.guid] = meta;
            m_PathToGuid[pathStr] = meta.guid;
            m_VirtualPathToGuid[meta.virtualPath] = meta.guid;
        }

        if (m_Callbacks.onAssetImported)
            m_Callbacks.onAssetImported(meta.guid, pathStr);
    }

    bool EditorAssetDatabase::LoadMetaFile(
        const std::filesystem::path& metaPath) {
        AssetMeta meta;
        if (!ReadMetaFile(metaPath.string(), meta)) return false;
        std::string actualPath = metaPath.string();
        constexpr const char* kMetaSuffix = ".meta";
        const size_t suffixLength = 5;
        if (actualPath.size() > suffixLength &&
            actualPath.compare(actualPath.size() - suffixLength,
                               suffixLength, kMetaSuffix) == 0) {
            actualPath.resize(actualPath.size() - suffixLength);
        }
        if (actualPath.empty()) return false;
        if (!meta.guid.IsValid()) meta.guid = GUID::Generate();
        if (meta.type == AssetType::Unknown) {
            meta.type = AssetTypeFromExtension(
                std::filesystem::path(actualPath).extension().string());
        }
        const std::string previousPath = meta.originalPath;
        const std::string previousVirtual = meta.virtualPath;
        meta.originalPath = actualPath;
        meta.virtualPath = ToVirtualPath(actualPath);
        meta.isDirectory = false;

        const auto existing = m_GuidToMeta.find(meta.guid);
        if (existing != m_GuidToMeta.end()) {
            if (existing->second.originalPath != meta.originalPath)
                m_PathToGuid.erase(existing->second.originalPath);
            if (existing->second.virtualPath != meta.virtualPath)
                m_VirtualPathToGuid.erase(existing->second.virtualPath);
        }
        if (!previousPath.empty() && previousPath != meta.originalPath) {
            const auto oldPathIt = m_PathToGuid.find(previousPath);
            if (oldPathIt != m_PathToGuid.end() &&
                oldPathIt->second == meta.guid)
                m_PathToGuid.erase(oldPathIt);
        }
        if (!previousVirtual.empty() && previousVirtual != meta.virtualPath) {
            const auto oldVirtualIt = m_VirtualPathToGuid.find(previousVirtual);
            if (oldVirtualIt != m_VirtualPathToGuid.end() &&
                oldVirtualIt->second == meta.guid)
                m_VirtualPathToGuid.erase(oldVirtualIt);
        }
        const auto pathIt = m_PathToGuid.find(meta.originalPath);
        if (pathIt != m_PathToGuid.end() && pathIt->second != meta.guid) {
            const auto oldMeta = m_GuidToMeta.find(pathIt->second);
            if (oldMeta != m_GuidToMeta.end()) {
                m_VirtualPathToGuid.erase(oldMeta->second.virtualPath);
                m_GuidToMeta.erase(oldMeta);
            }
        }
        const auto virtualIt = m_VirtualPathToGuid.find(meta.virtualPath);
        if (virtualIt != m_VirtualPathToGuid.end() &&
            virtualIt->second != meta.guid)
            m_VirtualPathToGuid.erase(virtualIt);

        m_GuidToMeta[meta.guid] = meta;
        m_PathToGuid[meta.originalPath] = meta.guid;
        m_VirtualPathToGuid[meta.virtualPath] = meta.guid;
        if (previousPath != meta.originalPath ||
            previousVirtual != meta.virtualPath ||
            !std::filesystem::exists(metaPath))
            WriteMetaFile(metaPath.string(), meta);
        return true;
    }

    bool EditorAssetDatabase::SaveAllMetaFiles() {
        std::vector<AssetMeta> metas;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            metas.reserve(m_GuidToMeta.size());
            for (const auto& entry : m_GuidToMeta)
                metas.push_back(entry.second);
        }
        bool allOk = true;
        for (const AssetMeta& meta : metas) {
            if (meta.originalPath.empty()) continue;
            if (!WriteMetaFile(GetMetaPath(meta.originalPath), meta))
                allOk = false;
        }
        return allOk;
    }

    void EditorAssetDatabase::Update() {
        if (!m_Initialized || !m_FileWatching) return;
        std::error_code ec;
        if (m_AssetRoot.empty() ||
            !std::filesystem::is_directory(m_AssetRoot, ec) || ec)
            return;

        struct AssetChange {
            GUID guid;
            std::string oldPath;
            std::string newPath;
        };
        std::vector<AssetChange> imported;
        std::vector<AssetChange> moved;
        std::vector<AssetChange> deleted;
        AssetDatabaseCallbacks callbacks;
        bool changed = false;

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            std::vector<std::filesystem::path> discovered;
            std::error_code scanError;
            for (std::filesystem::recursive_directory_iterator it(
                     m_AssetRoot, scanError),
                 end;
                 !scanError && it != end; it.increment(scanError)) {
                std::error_code entryError;
                if (!it->is_regular_file(entryError) || entryError) continue;
                const std::filesystem::path& path = it->path();
                const std::string filename = path.filename().string();
                if (filename.empty() || filename[0] == '.') continue;
                if (path.extension() == ".meta") continue;
                discovered.push_back(path);
            }
            std::unordered_set<std::string> seenPaths;
            seenPaths.reserve(discovered.size());
            for (const auto& path : discovered)
                seenPaths.insert(path.string());

            // 1. Moves: a new path whose .meta carries an existing GUID whose
            // old path disappeared keeps its GUID and updates path mappings.
            for (const auto& path : discovered) {
                const std::string pathStr = path.string();
                if (m_PathToGuid.find(pathStr) != m_PathToGuid.end()) continue;
                const std::string metaPath = GetMetaPath(pathStr);
                std::error_code metaError;
                if (!std::filesystem::exists(metaPath, metaError) || metaError)
                    continue;
                AssetMeta diskMeta;
                if (!ReadMetaFile(metaPath, diskMeta) ||
                    !diskMeta.guid.IsValid())
                    continue;
                const auto metaIt = m_GuidToMeta.find(diskMeta.guid);
                if (metaIt == m_GuidToMeta.end()) continue;
                const std::string oldPath = metaIt->second.originalPath;
                if (oldPath == pathStr) continue;
                std::error_code oldError;
                if (oldPath.empty() ||
                    std::filesystem::exists(oldPath, oldError))
                    continue;
                m_PathToGuid.erase(oldPath);
                m_VirtualPathToGuid.erase(metaIt->second.virtualPath);
                AssetMeta updated = metaIt->second;
                updated.originalPath = pathStr;
                updated.virtualPath = ToVirtualPath(pathStr);
                std::error_code sizeError;
                const auto size = std::filesystem::file_size(path, sizeError);
                if (!sizeError)
                    updated.fileSize = static_cast<int64_t>(size);
                updated.lastModifiedTime = FileWriteTimeSeconds(path);
                updated.sourceFileTime = updated.lastModifiedTime;
                updated.importedTime = CurrentUnixSeconds();
                metaIt->second = updated;
                m_PathToGuid[pathStr] = updated.guid;
                m_VirtualPathToGuid[updated.virtualPath] = updated.guid;
                WriteMetaFile(metaPath, updated);
                moved.push_back({updated.guid, oldPath, pathStr});
                changed = true;
            }

            // 2. Deletions: tracked assets whose file disappeared.
            for (auto it = m_GuidToMeta.begin(); it != m_GuidToMeta.end();) {
                const std::string& path = it->second.originalPath;
                if (path.empty() ||
                    seenPaths.find(path) == seenPaths.end()) {
                    deleted.push_back({it->first, path, ""});
                    m_PathToGuid.erase(path);
                    m_VirtualPathToGuid.erase(it->second.virtualPath);
                    m_Dependencies.erase(it->first);
                    it = m_GuidToMeta.erase(it);
                    changed = true;
                } else {
                    ++it;
                }
            }

            // 3. Modified existing assets (size or write time changed).
            for (const auto& path : discovered) {
                const std::string pathStr = path.string();
                const auto pathIt = m_PathToGuid.find(pathStr);
                if (pathIt == m_PathToGuid.end()) continue;
                const auto metaIt = m_GuidToMeta.find(pathIt->second);
                if (metaIt == m_GuidToMeta.end()) continue;
                AssetMeta& meta = metaIt->second;
                std::error_code sizeError;
                const auto size = std::filesystem::file_size(path, sizeError);
                const int64_t fileSize =
                    sizeError ? meta.fileSize : static_cast<int64_t>(size);
                const int64_t fileTime = FileWriteTimeSeconds(path);
                if (fileTime != meta.sourceFileTime ||
                    fileSize != meta.fileSize) {
                    meta.fileSize = fileSize;
                    meta.lastModifiedTime = fileTime;
                    meta.sourceFileTime = fileTime;
                    meta.importedTime = CurrentUnixSeconds();
                    WriteMetaFile(GetMetaPath(pathStr), meta);
                    imported.push_back({meta.guid, "", pathStr});
                    changed = true;
                } else {
                    std::error_code metaError;
                    if (!std::filesystem::exists(GetMetaPath(pathStr),
                                                 metaError) ||
                        metaError)
                        WriteMetaFile(GetMetaPath(pathStr), meta);
                }
            }

            // 4. New files become fresh assets (or adopt an orphaned .meta
            // GUID when it does not collide with a tracked asset).
            for (const auto& path : discovered) {
                const std::string pathStr = path.string();
                if (m_PathToGuid.find(pathStr) != m_PathToGuid.end()) continue;
                const std::string metaPath = GetMetaPath(pathStr);
                AssetMeta meta;
                bool hasMeta = false;
                std::error_code metaError;
                if (std::filesystem::exists(metaPath, metaError) &&
                    !metaError)
                    hasMeta = ReadMetaFile(metaPath, meta);
                if (hasMeta && meta.guid.IsValid() &&
                    m_GuidToMeta.find(meta.guid) != m_GuidToMeta.end()) {
                    meta.guid = GUID::Generate();
                }
                if (!hasMeta || !meta.guid.IsValid()) {
                    meta.guid = GUID::Generate();
                    meta.type =
                        AssetTypeFromExtension(path.extension().string());
                } else if (meta.type == AssetType::Unknown) {
                    meta.type =
                        AssetTypeFromExtension(path.extension().string());
                }
                meta.originalPath = pathStr;
                meta.virtualPath = ToVirtualPath(pathStr);
                meta.isDirectory = false;
                std::error_code sizeError;
                const auto size = std::filesystem::file_size(path, sizeError);
                meta.fileSize =
                    sizeError ? 0 : static_cast<int64_t>(size);
                meta.lastModifiedTime = FileWriteTimeSeconds(path);
                meta.sourceFileTime = meta.lastModifiedTime;
                meta.importedTime = CurrentUnixSeconds();
                if (!WriteMetaFile(metaPath, meta)) continue;
                m_GuidToMeta[meta.guid] = meta;
                m_PathToGuid[pathStr] = meta.guid;
                m_VirtualPathToGuid[meta.virtualPath] = meta.guid;
                imported.push_back({meta.guid, "", pathStr});
                changed = true;
            }
            callbacks = m_Callbacks;
        }

        if (changed) SaveCache();
        for (const AssetChange& change : moved) {
            if (callbacks.onAssetMoved)
                callbacks.onAssetMoved(change.guid, change.oldPath,
                                       change.newPath);
        }
        for (const AssetChange& change : deleted) {
            if (callbacks.onAssetDeleted)
                callbacks.onAssetDeleted(change.guid, change.oldPath);
        }
        for (const AssetChange& change : imported) {
            if (callbacks.onAssetImported)
                callbacks.onAssetImported(change.guid, change.newPath);
        }
    }

    GUID EditorAssetDatabase::GetGUID(const std::string& physicalPath) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_PathToGuid.find(physicalPath);
        if (it != m_PathToGuid.end()) return it->second;
        return GUID{};
    }

    GUID EditorAssetDatabase::GetGUIDByVirtual(const std::string& virtualPath) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_VirtualPathToGuid.find(virtualPath);
        if (it != m_VirtualPathToGuid.end()) return it->second;
        return GUID{};
    }

    std::string EditorAssetDatabase::GetPhysicalPath(const GUID& guid) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_GuidToMeta.find(guid);
        if (it != m_GuidToMeta.end()) return it->second.originalPath;
        return "";
    }

    std::string EditorAssetDatabase::GetVirtualPath(const GUID& guid) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_GuidToMeta.find(guid);
        if (it != m_GuidToMeta.end()) return it->second.virtualPath;
        return "";
    }

    bool EditorAssetDatabase::HasGUID(const GUID& guid) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_GuidToMeta.find(guid) != m_GuidToMeta.end();
    }

    bool EditorAssetDatabase::HasPath(const std::string& physicalPath) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_PathToGuid.find(physicalPath) != m_PathToGuid.end();
    }

    const AssetMeta* EditorAssetDatabase::GetMeta(const GUID& guid) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_GuidToMeta.find(guid);
        if (it != m_GuidToMeta.end()) return &it->second;
        return nullptr;
    }

    AssetMeta* EditorAssetDatabase::GetMetaMutable(const GUID& guid) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_GuidToMeta.find(guid);
        if (it != m_GuidToMeta.end()) return &it->second;
        return nullptr;
    }

    AssetType EditorAssetDatabase::GetAssetType(const GUID& guid) const {
        auto* meta = GetMeta(guid);
        return meta ? meta->type : AssetType::Unknown;
    }

    AssetType EditorAssetDatabase::GetAssetType(const std::string& path) const {
        return AssetTypeFromExtension(std::filesystem::path(path).extension().string());
    }

    std::vector<GUID> EditorAssetDatabase::GetAllAssets(AssetType typeFilter) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        std::vector<GUID> result;
        for (const auto& [guid, meta] : m_GuidToMeta) {
            if (typeFilter == AssetType::Unknown || meta.type == typeFilter)
                result.push_back(guid);
        }
        return result;
    }

    std::vector<GUID> EditorAssetDatabase::GetAssetsInDirectory(const std::string& virtualDir) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        std::vector<GUID> result;
        std::string dir = virtualDir;
        if (!dir.empty() && dir.back() != '/') dir += '/';

        for (const auto& [guid, meta] : m_GuidToMeta) {
            if (meta.virtualPath.starts_with(dir))
                result.push_back(guid);
        }
        return result;
    }

    std::vector<std::string> EditorAssetDatabase::GetAllDirectories() const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        std::set<std::string> dirs;
        for (const auto& [guid, meta] : m_GuidToMeta) {
            auto pos = meta.virtualPath.find_last_of('/');
            if (pos != std::string::npos)
                dirs.insert(meta.virtualPath.substr(0, pos));
        }
        return {dirs.begin(), dirs.end()};
    }

    std::vector<GUID> EditorAssetDatabase::GetUnusedAssets() const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        std::vector<GUID> result;
        for (const auto& [guid, meta] : m_GuidToMeta) {
            auto depIt = m_Dependencies.find(guid);
            if (depIt == m_Dependencies.end() || depIt->second.usedBy.empty())
                result.push_back(guid);
        }
        return result;
    }

    std::string EditorAssetDatabase::GetMetaPath(const std::string& physicalPath) {
        return physicalPath + ".meta";
    }

    bool EditorAssetDatabase::CreateMetaFile(const std::string& physicalPath) {
        if (HasPath(physicalPath)) return true;
        AssetMeta meta;
        meta.guid = GUID::Generate();
        meta.type = AssetTypeFromExtension(std::filesystem::path(physicalPath).extension().string());
        meta.originalPath = physicalPath;
        meta.virtualPath = ToVirtualPath(physicalPath);
        return WriteMetaFile(GetMetaPath(physicalPath), meta);
    }

    bool EditorAssetDatabase::ReadMetaFile(const std::string& metaPath, AssetMeta& outMeta) const {
        try {
            std::ifstream file(metaPath);
            if (!file.is_open()) return false;

            nlohmann::json j;
            file >> j;
            if (!j.is_object()) return false;

            outMeta.guid = GUID::FromString(j.value("guid", std::string("")));
            outMeta.type = static_cast<AssetType>(j.value("type", 0));
            outMeta.originalPath = j.value("originalPath", std::string(""));
            outMeta.virtualPath = j.value("virtualPath", std::string(""));
            outMeta.fileSize = j.value("fileSize", 0LL);
            outMeta.lastModifiedTime = j.value("lastModified", 0LL);
            outMeta.importedTime = j.value("importedTime", 0LL);
            outMeta.sourceFileTime = j.value("sourceFileTime", 0LL);
            outMeta.isDirectory = j.value("isDirectory", false);
            outMeta.md5Hash = j.value("md5Hash", std::string(""));
            outMeta.importError = j.value("importError", false);
            outMeta.errorMessage = j.value("errorMessage", std::string(""));

            if (j.contains("textureSettings") &&
                j["textureSettings"].is_object()) {
                const auto& ts = j["textureSettings"];
                outMeta.textureSettings.format =
                    static_cast<TextureImportSettings::Format>(
                        ts.value("format", 0));
                outMeta.textureSettings.wrapU =
                    static_cast<TextureImportSettings::WrapMode>(
                        ts.value("wrapU", 0));
                outMeta.textureSettings.wrapV =
                    static_cast<TextureImportSettings::WrapMode>(
                        ts.value("wrapV", 0));
                outMeta.textureSettings.filter =
                    static_cast<TextureImportSettings::FilterMode>(
                        ts.value("filter", 1));
                outMeta.textureSettings.mipGen =
                    static_cast<TextureImportSettings::MipGen>(
                        ts.value("mipGen", 3));
                outMeta.textureSettings.sRGB = ts.value("sRGB", true);
                outMeta.textureSettings.generateMipMaps =
                    ts.value("generateMipMaps", true);
                outMeta.textureSettings.maxResolution =
                    ts.value("maxResolution", 4096);
                outMeta.textureSettings.compressionQuality =
                    ts.value("compressionQuality", 0.8f);
                outMeta.textureSettings.isNormalMap =
                    ts.value("isNormalMap", false);
                outMeta.textureSettings.isSprite =
                    ts.value("isSprite", false);
                outMeta.textureSettings.spritePixelsPerUnit =
                    ts.value("spritePixelsPerUnit", 100.0f);
            }
            if (j.contains("modelSettings") &&
                j["modelSettings"].is_object()) {
                const auto& ms = j["modelSettings"];
                outMeta.modelSettings.scaleFactor =
                    ms.value("scaleFactor", 1.0f);
                outMeta.modelSettings.importMaterials =
                    ms.value("importMaterials", true);
                outMeta.modelSettings.importAnimations =
                    ms.value("importAnimations", true);
                outMeta.modelSettings.optimizeMeshes =
                    ms.value("optimizeMeshes", true);
                outMeta.modelSettings.generateColliders =
                    ms.value("generateColliders", false);
                outMeta.modelSettings.meshCompression =
                    ms.value("meshCompression", 0.0f);
                outMeta.modelSettings.maxBonesPerVertex =
                    ms.value("maxBonesPerVertex", 4);
            }
            if (j.contains("audioSettings") &&
                j["audioSettings"].is_object()) {
                const auto& as = j["audioSettings"];
                outMeta.audioSettings.compression =
                    static_cast<AudioImportSettings::Compression>(
                        as.value("compression", 2));
                outMeta.audioSettings.quality = as.value("quality", 0.8f);
                outMeta.audioSettings.streamFromDisk =
                    as.value("streamFromDisk", false);
                outMeta.audioSettings.normalize =
                    as.value("normalize", true);
                outMeta.audioSettings.loopable =
                    as.value("loopable", false);
            }
            return true;
        } catch (const std::exception& e) {
            Log::Info("[AssetDB] Failed to read meta: {}", e.what());
            return false;
        }
    }

    bool EditorAssetDatabase::WriteMetaFile(const std::string& metaPath, const AssetMeta& meta) const {
        try {
            nlohmann::json j;
            j["guid"] = meta.guid.ToString();
            j["type"] = static_cast<int>(meta.type);
            j["originalPath"] = meta.originalPath;
            j["virtualPath"] = meta.virtualPath;
            j["fileSize"] = meta.fileSize;
            j["lastModified"] = meta.lastModifiedTime;
            j["importedTime"] = meta.importedTime;
            j["sourceFileTime"] = meta.sourceFileTime;
            j["isDirectory"] = meta.isDirectory;
            j["md5Hash"] = meta.md5Hash;
            j["importError"] = meta.importError;
            j["errorMessage"] = meta.errorMessage;

            nlohmann::json ts;
            ts["format"] = static_cast<int>(meta.textureSettings.format);
            ts["wrapU"] = static_cast<int>(meta.textureSettings.wrapU);
            ts["wrapV"] = static_cast<int>(meta.textureSettings.wrapV);
            ts["filter"] = static_cast<int>(meta.textureSettings.filter);
            ts["mipGen"] = static_cast<int>(meta.textureSettings.mipGen);
            ts["sRGB"] = meta.textureSettings.sRGB;
            ts["generateMipMaps"] = meta.textureSettings.generateMipMaps;
            ts["maxResolution"] = meta.textureSettings.maxResolution;
            ts["compressionQuality"] =
                meta.textureSettings.compressionQuality;
            ts["isNormalMap"] = meta.textureSettings.isNormalMap;
            ts["isSprite"] = meta.textureSettings.isSprite;
            ts["spritePixelsPerUnit"] =
                meta.textureSettings.spritePixelsPerUnit;
            j["textureSettings"] = ts;

            nlohmann::json ms;
            ms["scaleFactor"] = meta.modelSettings.scaleFactor;
            ms["importMaterials"] = meta.modelSettings.importMaterials;
            ms["importAnimations"] = meta.modelSettings.importAnimations;
            ms["optimizeMeshes"] = meta.modelSettings.optimizeMeshes;
            ms["generateColliders"] = meta.modelSettings.generateColliders;
            ms["meshCompression"] = meta.modelSettings.meshCompression;
            ms["maxBonesPerVertex"] = meta.modelSettings.maxBonesPerVertex;
            j["modelSettings"] = ms;

            nlohmann::json as;
            as["compression"] = static_cast<int>(meta.audioSettings.compression);
            as["quality"] = meta.audioSettings.quality;
            as["streamFromDisk"] = meta.audioSettings.streamFromDisk;
            as["normalize"] = meta.audioSettings.normalize;
            as["loopable"] = meta.audioSettings.loopable;
            j["audioSettings"] = as;

            std::ofstream file(metaPath);
            if (!file.is_open()) return false;
            file << j.dump(4);
            return true;
        } catch (const std::exception& e) {
            Log::Info("[AssetDB] Failed to write meta: {}", e.what());
            return false;
        }
    }

    void EditorAssetDatabase::LoadCache() {
        std::string cachePath = GetCachePath();
        if (!std::filesystem::exists(cachePath)) return;

        try {
            std::ifstream file(cachePath);
            if (!file.is_open()) return;

            nlohmann::json j;
            file >> j;

            m_Collections.clear();
            if (j.contains("collections")) {
                for (const auto& cj : j["collections"]) {
                    AssetCollection col;
                    col.name = cj.value("name", std::string(""));
                    col.description = cj.value("description", std::string(""));
                    col.isBuiltin = cj.value("isBuiltin", false);
                    for (const auto& g : cj["assets"])
                        col.assetGUIDs.push_back(GUID::FromString(g));
                    m_Collections.push_back(col);
                }
            }
        } catch (const std::exception& e) {
            Log::Info("[AssetDB] Cache load: {}", e.what());
        }
    }

    void EditorAssetDatabase::SaveCache() {
        std::string cachePath = GetCachePath();
        try {
            nlohmann::json j;
            j["assetRoot"] = m_AssetRoot;
            j["scanTime"] = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();

            nlohmann::json cols = nlohmann::json::array();
            for (const auto& col : m_Collections) {
                nlohmann::json cj;
                cj["name"] = col.name;
                cj["description"] = col.description;
                cj["isBuiltin"] = col.isBuiltin;
                nlohmann::json assets = nlohmann::json::array();
                for (const auto& g : col.assetGUIDs)
                    assets.push_back(g.ToString());
                cj["assets"] = assets;
                cols.push_back(cj);
            }
            j["collections"] = cols;
            j["assetCount"] = m_GuidToMeta.size();

            std::ofstream file(cachePath);
            if (file.is_open()) file << j.dump(4);
        } catch (const std::exception& e) {
            Log::Info("[AssetDB] Cache save: {}", e.what());
        }
    }

    std::string EditorAssetDatabase::GetCachePath() const {
        return (std::filesystem::path(m_LibraryPath) / "AssetDatabaseCache.json").string();
    }

    std::string EditorAssetDatabase::ToVirtualPath(const std::string& physicalPath) const {
        auto pos = physicalPath.find(m_AssetRoot);
        if (pos == 0) {
            std::string relative = physicalPath.substr(m_AssetRoot.length());
            std::replace(relative.begin(), relative.end(), '\\', '/');
            if (relative.starts_with('/')) relative = relative.substr(1);
            return "Assets/" + relative;
        }
        return physicalPath;
    }

    std::string EditorAssetDatabase::ToPhysicalPath(const std::string& virtualPath) const {
        // 【核心修复】：准确处理根目录映射，防止路径拼接出错
        if (virtualPath == "Assets" || virtualPath.empty()) {
            return m_AssetRoot;
        }
        if (virtualPath.starts_with("Assets/")) {
            std::string relative = virtualPath.substr(7); // "Assets/".length() == 7
            std::filesystem::path result = std::filesystem::path(m_AssetRoot) / relative;
            return result.string();
        }
        return virtualPath;
    }

    bool EditorAssetDatabase::SetVirtualPath(const GUID& guid, const std::string& newVirtualPath) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_GuidToMeta.find(guid);
        if (it == m_GuidToMeta.end()) return false;

        m_VirtualPathToGuid.erase(it->second.virtualPath);
        it->second.virtualPath = newVirtualPath;
        m_VirtualPathToGuid[newVirtualPath] = guid;
        return WriteMetaFile(GetMetaPath(it->second.originalPath), it->second);
    }

    bool EditorAssetDatabase::Reimport(const GUID& guid) {
        auto* meta = GetMetaMutable(guid);
        if (!meta) return false;

        WriteMetaFile(GetMetaPath(meta->originalPath), *meta);
        if (m_Callbacks.onAssetImported)
            m_Callbacks.onAssetImported(guid, meta->originalPath);
        return true;
    }

    bool EditorAssetDatabase::DuplicateAsset(const GUID& sourceGuid,
                                             const std::string& newStem,
                                             GUID& outNewGuid) {
        if (!m_Initialized || !sourceGuid.IsValid() || newStem.empty() ||
            newStem == "." || newStem == "..")
            return false;
        for (unsigned char ch : newStem) {
            if (ch < 0x20 || ch == '/' || ch == '\\' || ch == ':' ||
                ch == '*' || ch == '?' || ch == '"' || ch == '<' ||
                ch == '>' || ch == '|')
                return false;
        }
        GUID newGuid;
        std::string newPathString;
        AssetDatabaseCallbacks callback;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            auto it = m_GuidToMeta.find(sourceGuid);
            if (it == m_GuidToMeta.end()) return false;
            const AssetMeta source = it->second;
            if (source.isDirectory || source.originalPath.empty()) return false;
            std::error_code ec;
            const std::filesystem::path oldPath(source.originalPath);
            if (!std::filesystem::exists(oldPath, ec) || ec ||
                !std::filesystem::is_regular_file(oldPath, ec) || ec)
                return false;
            const std::filesystem::path target =
                oldPath.parent_path() /
                (newStem + oldPath.extension().string());
            if (target == oldPath) return false;
            if (std::filesystem::exists(target, ec) || ec) return false;
            if (!std::filesystem::copy_file(oldPath, target,
                                            std::filesystem::copy_options::none,
                                            ec) ||
                ec)
                return false;
            AssetMeta meta = source;
            meta.guid = GUID::Generate();
            meta.originalPath = target.string();
            meta.virtualPath = ToVirtualPath(meta.originalPath);
            meta.isDirectory = false;
            const auto size =
                std::filesystem::file_size(target, ec);
            if (!ec) meta.fileSize = static_cast<int64_t>(size);
            const int64_t nowSeconds =
                std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::system_clock::now().time_since_epoch())
                    .count();
            meta.lastModifiedTime = nowSeconds;
            meta.importedTime = nowSeconds;
            meta.sourceFileTime = nowSeconds;
            if (!WriteMetaFile(GetMetaPath(meta.originalPath), meta)) {
                std::error_code removeError;
                std::filesystem::remove(target, removeError);
                return false;
            }
            newGuid = meta.guid;
            newPathString = meta.originalPath;
            m_GuidToMeta[newGuid] = meta;
            m_PathToGuid[newPathString] = newGuid;
            m_VirtualPathToGuid[meta.virtualPath] = newGuid;
            callback = m_Callbacks;
        }
        outNewGuid = newGuid;
        if (callback.onAssetImported)
            callback.onAssetImported(newGuid, newPathString);
        return true;
    }

    void EditorAssetDatabase::EnableFileWatching(bool enable) {
        m_FileWatching = enable;
        if (enable) Log::Info("[AssetDB] File watching enabled");
    }

} // namespace Engine