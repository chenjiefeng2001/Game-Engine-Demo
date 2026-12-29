#include "Engine/Scripting/PluginSystem.h"
#include "Engine/Core/Log.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace Engine { namespace Plugin {

    namespace {
        Logger s_Log("PluginSystem");

        void* OpenLibrary(const std::string& path) {
#if defined(_WIN32)
            return reinterpret_cast<void*>(LoadLibraryA(path.c_str()));
#else
            return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
        }

        void* FindSymbol(void* library, const char* name) {
            if (!library) return nullptr;
#if defined(_WIN32)
            return reinterpret_cast<void*>(
                GetProcAddress(static_cast<HMODULE>(library), name));
#else
            return dlsym(library, name);
#endif
        }

        std::string Trim(std::string value) {
            const auto first = value.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) return {};
            const auto last = value.find_last_not_of(" \t\r\n");
            return value.substr(first, last - first + 1);
        }

        bool ParseUint32Token(const std::string& token, uint32_t* out) {
            if (token.empty() || !out) return false;
            uint64_t value = 0;
            for (const char ch : token) {
                if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
                value = value * 10 + static_cast<uint64_t>(ch - '0');
                if (value > 0xFFFFFFFFull) return false;
            }
            *out = static_cast<uint32_t>(value);
            return true;
        }

        int ComparePrerelease(const std::string& a, const std::string& b) {
            if (a == b) return 0;
            if (a.empty()) return 1;
            if (b.empty()) return -1;
            std::vector<std::string> left;
            std::vector<std::string> right;
            {
                std::stringstream ss(a);
                std::string part;
                while (std::getline(ss, part, '.')) left.push_back(part);
            }
            {
                std::stringstream ss(b);
                std::string part;
                while (std::getline(ss, part, '.')) right.push_back(part);
            }
            const size_t count = (std::max)(left.size(), right.size());
            for (size_t i = 0; i < count; ++i) {
                if (i >= left.size()) return -1;
                if (i >= right.size()) return 1;
                const bool ln = !left[i].empty() &&
                    std::all_of(left[i].begin(), left[i].end(),
                                [](unsigned char c) { return std::isdigit(c); });
                const bool rn = !right[i].empty() &&
                    std::all_of(right[i].begin(), right[i].end(),
                                [](unsigned char c) { return std::isdigit(c); });
                if (ln && rn) {
                    uint64_t lv = 0, rv = 0;
                    for (const char c : left[i]) lv = lv * 10 + static_cast<uint64_t>(c - '0');
                    for (const char c : right[i]) rv = rv * 10 + static_cast<uint64_t>(c - '0');
                    if (lv != rv) return lv < rv ? -1 : 1;
                } else if (ln != rn) {
                    return ln ? -1 : 1;
                } else if (left[i] != right[i]) {
                    return left[i] < right[i] ? -1 : 1;
                }
            }
            return 0;
        }

        bool ParseConstraintComparator(const std::string& token,
                                       const PluginSemVer& version,
                                       bool* satisfied,
                                       std::string* error) {
            std::string op = "==";
            std::string value = token;
            if (token.rfind(">=", 0) == 0 || token.rfind("<=", 0) == 0 ||
                token.rfind("==", 0) == 0 || token.rfind("!=", 0) == 0) {
                op = token.substr(0, 2);
                value = token.substr(2);
            } else if (!token.empty() &&
                       (token[0] == '>' || token[0] == '<' || token[0] == '=')) {
                op = token.substr(0, 1);
                value = token.substr(1);
            }
            PluginSemVer target;
            if (!PluginSemVer::Parse(Trim(value), &target)) {
                if (error) *error = "invalid version in constraint: " + token;
                return false;
            }
            const int cmp = version.Compare(target);
            if (op == ">=") *satisfied = cmp >= 0;
            else if (op == "<=") *satisfied = cmp <= 0;
            else if (op == ">") *satisfied = cmp > 0;
            else if (op == "<") *satisfied = cmp < 0;
            else if (op == "!=") *satisfied = cmp != 0;
            else *satisfied = cmp == 0;
            return true;
        }

        bool ParseConstraintTokens(const std::string& constraint,
                                   const PluginSemVer& version,
                                   uint32_t* outMajor,
                                   uint32_t* outMinor,
                                   uint32_t* outPatch,
                                   std::string* error) {
            const std::string trimmed = Trim(constraint);
            if (trimmed.empty() || trimmed == "*" ||
                trimmed == "x" || trimmed == "X") {
                return true;
            }
            if (trimmed[0] == '^' || trimmed[0] == '~') {
                const bool caret = trimmed[0] == '^';
                PluginSemVer base;
                if (!PluginSemVer::Parse(Trim(trimmed.substr(1)), &base)) {
                    if (error) *error = "invalid caret/tilde version: " + trimmed;
                    return false;
                }
                if (version.Compare(base) < 0) return false;
                PluginSemVer upper = base;
                if (caret) {
                    if (base.major > 0) {
                        upper = {base.major + 1, 0, 0, {}};
                    } else if (base.minor > 0) {
                        upper = {0, base.minor + 1, 0, {}};
                    } else {
                        upper = {0, 0, base.patch + 1, {}};
                    }
                } else {
                    upper = {base.major, base.minor + 1, 0, {}};
                }
                return version.Compare(upper) < 0;
            }
            std::string normalized = trimmed;
            std::replace(normalized.begin(), normalized.end(), ',', ' ');
            std::istringstream stream(normalized);
            std::string token;
            while (stream >> token) {
                bool satisfied = true;
                if (!ParseConstraintComparator(token, version, &satisfied,
                                               error)) {
                    return false;
                }
                if (!satisfied) return false;
            }
            (void)outMajor;
            (void)outMinor;
            (void)outPatch;
            return true;
        }
    }

    bool PluginSemVer::Parse(const std::string& text, PluginSemVer* out) {
        if (!out) return false;
        std::string value = Trim(text);
        if (value.empty()) return false;
        if (!value.empty() && (value[0] == 'v' || value[0] == 'V')) {
            value.erase(0, 1);
        }
        const auto plus = value.find('+');
        if (plus != std::string::npos) value = value.substr(0, plus);
        std::string prerelease;
        const auto dash = value.find('-');
        if (dash != std::string::npos) {
            prerelease = value.substr(dash + 1);
            value = value.substr(0, dash);
            if (prerelease.empty()) return false;
        }
        std::vector<std::string> parts;
        {
            std::stringstream ss(value);
            std::string part;
            while (std::getline(ss, part, '.')) parts.push_back(part);
        }
        if (parts.size() != 3) return false;
        PluginSemVer parsed;
        if (!ParseUint32Token(parts[0], &parsed.major) ||
            !ParseUint32Token(parts[1], &parsed.minor) ||
            !ParseUint32Token(parts[2], &parsed.patch)) {
            return false;
        }
        parsed.prerelease = prerelease;
        *out = parsed;
        return true;
    }

    std::string PluginSemVer::ToString() const {
        std::string text = std::to_string(major) + "." +
                           std::to_string(minor) + "." +
                           std::to_string(patch);
        if (!prerelease.empty()) text += "-" + prerelease;
        return text;
    }

    int PluginSemVer::Compare(const PluginSemVer& other) const {
        if (major != other.major) return major < other.major ? -1 : 1;
        if (minor != other.minor) return minor < other.minor ? -1 : 1;
        if (patch != other.patch) return patch < other.patch ? -1 : 1;
        return ComparePrerelease(prerelease, other.prerelease);
    }

    std::string PluginKindName(PluginManifestKind kind) {
        switch (kind) {
            case PluginManifestKind::Script: return "script";
            case PluginManifestKind::Wasm: return "wasm";
            case PluginManifestKind::Native: return "native";
        }
        return "native";
    }

    bool IsKnownPluginPermission(const std::string& permission) {
        static const std::unordered_set<std::string> kKnown = {
            "editor.ui", "scene.read", "scene.write", "asset.read",
            "asset.write", "render.pass", "importer", "native.load"};
        return kKnown.count(permission) != 0;
    }

    bool ParsePluginManifestJson(const std::string& json,
                                 PluginManifest* out,
                                 std::string* error) {
        if (error) error->clear();
        if (!out) return false;
        const auto parsed = nlohmann::json::parse(json, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object()) {
            if (error) *error = "manifest is not valid JSON object";
            return false;
        }
        auto reject = [&](const std::string& message) {
            if (error) *error = message;
            return false;
        };
        try {
            PluginManifest manifest;
            if (!parsed.contains("format") ||
                (!parsed["format"].is_number_integer() &&
                 !parsed["format"].is_number_unsigned())) {
                return reject("unsupported manifest format");
            }
            if (parsed["format"].is_number_unsigned()) {
                manifest.formatVersion =
                    parsed["format"].get<uint64_t>() > UINT32_MAX
                        ? 0u
                        : static_cast<uint32_t>(
                              parsed["format"].get<uint64_t>());
            } else {
                const int64_t raw = parsed["format"].get<int64_t>();
                manifest.formatVersion =
                    raw == 1 ? 1u : 0u;
            }
            if (manifest.formatVersion != 1u) {
                return reject("unsupported manifest format");
            }
            if (parsed.contains("kind")) {
                if (!parsed["kind"].is_string()) {
                    return reject("manifest kind must be a string");
                }
                const std::string kind = parsed["kind"].get<std::string>();
                if (kind == "native") manifest.kind = PluginManifestKind::Native;
                else if (kind == "script") manifest.kind = PluginManifestKind::Script;
                else if (kind == "wasm") manifest.kind = PluginManifestKind::Wasm;
                else return reject("unknown manifest kind: " + kind);
            }
            if (!parsed.contains("id") || !parsed["id"].is_string()) {
                return reject("manifest requires string id");
            }
            manifest.id = parsed["id"].get<std::string>();
            if (manifest.id.empty() || manifest.id.size() > 128) {
                return reject("manifest id must be 1..128 chars");
            }
            for (const char ch : manifest.id) {
                const unsigned char c = static_cast<unsigned char>(ch);
                if (!(std::isalnum(c) || ch == '.' || ch == '_' || ch == '-')) {
                    return reject("manifest id has invalid characters");
                }
            }
            if (parsed.contains("name")) {
                if (!parsed["name"].is_string()) {
                    return reject("manifest name must be a string");
                }
                manifest.name = parsed["name"].get<std::string>();
            } else {
                manifest.name = manifest.id;
            }
            if (manifest.name.empty() || manifest.name.size() > 128) {
                return reject("manifest name must be 1..128 chars");
            }
            PluginSemVer parsedVersion;
            if (!parsed.contains("version") || !parsed["version"].is_string() ||
                !PluginSemVer::Parse(parsed["version"].get<std::string>(),
                                     &parsedVersion)) {
                return reject("manifest requires semver version");
            }
            manifest.version = parsed["version"].get<std::string>();
            auto optionalText = [&](const char* key, std::string& target) {
                if (!parsed.contains(key)) return true;
                if (!parsed[key].is_string()) return false;
                target = parsed[key].get<std::string>();
                return true;
            };
            if (!optionalText("description", manifest.description) ||
                !optionalText("author", manifest.author) ||
                !optionalText("website", manifest.website)) {
                return reject("manifest text fields must be strings");
            }
            if (manifest.description.size() > 1024 ||
                manifest.author.size() > 128 || manifest.website.size() > 256) {
                return reject("manifest text field too long");
            }
            if (!parsed.contains("entry") || !parsed["entry"].is_string()) {
                return reject("manifest requires entry library path");
            }
            manifest.entry = parsed["entry"].get<std::string>();
            if (manifest.entry.empty() || manifest.entry.size() > 256) {
                return reject("manifest entry path invalid");
            }
            const std::filesystem::path entryPath(manifest.entry);
            if (entryPath.is_absolute() || entryPath.has_root_name() ||
                entryPath.has_root_directory()) {
                return reject("manifest entry must be plugin-relative");
            }
            for (const auto& part : entryPath) {
                if (part == "..") {
                    return reject("manifest entry may not escape plugin directory");
                }
            }
            if (manifest.kind == PluginManifestKind::Script ||
                manifest.kind == PluginManifestKind::Wasm) {
                std::string extension = entryPath.extension().string();
                std::transform(extension.begin(), extension.end(), extension.begin(),
                               [](unsigned char c) {
                                   return static_cast<char>(std::tolower(c));
                               });
                if (manifest.kind == PluginManifestKind::Script &&
                    extension != ".lua") {
                    return reject("script plugin entry must be a .lua file");
                }
                if (manifest.kind == PluginManifestKind::Wasm &&
                    extension != ".wasm") {
                    return reject("wasm plugin entry must be a .wasm file");
                }
            }
            if (parsed.contains("permissions")) {
                if (!parsed["permissions"].is_array() ||
                    parsed["permissions"].size() > 32) {
                    return reject("permissions must be an array of <=32 entries");
                }
                for (const auto& item : parsed["permissions"]) {
                    if (!item.is_string()) {
                        return reject("permission entries must be strings");
                    }
                    const std::string permission = item.get<std::string>();
                    if (!IsKnownPluginPermission(permission)) {
                        return reject("unknown permission: " + permission);
                    }
                    if (std::find(manifest.permissions.begin(),
                                  manifest.permissions.end(), permission) ==
                        manifest.permissions.end()) {
                        manifest.permissions.push_back(permission);
                    }
                }
            }
            if (parsed.contains("dependencies")) {
                if (!parsed["dependencies"].is_array() ||
                    parsed["dependencies"].size() > 64) {
                    return reject("dependencies must be an array of <=64 entries");
                }
                for (const auto& item : parsed["dependencies"]) {
                    PluginDependency dependency;
                    if (item.is_string()) {
                        dependency.name = item.get<std::string>();
                    } else if (item.is_object()) {
                        if (!item.contains("name") ||
                            !item["name"].is_string()) {
                            return reject("dependency object requires name");
                        }
                        dependency.name = item["name"].get<std::string>();
                        if (item.contains("version")) {
                            if (!item["version"].is_string()) {
                                return reject(
                                    "dependency version must be a string");
                            }
                            dependency.versionConstraint =
                                item["version"].get<std::string>();
                        }
                        if (item.contains("optional")) {
                            if (!item["optional"].is_boolean()) {
                                return reject(
                                    "dependency optional must be a boolean");
                            }
                            dependency.optional = item["optional"].get<bool>();
                        }
                    } else {
                        return reject("dependency entries must be strings or objects");
                    }
                    if (dependency.name.empty() ||
                        dependency.name == manifest.id) {
                        return reject("invalid dependency name");
                    }
                    if (!dependency.versionConstraint.empty()) {
                        std::string constraintError;
                        if (!VersionSatisfies(PluginSemVer{0, 0, 0, {}},
                                              dependency.versionConstraint,
                                              &constraintError) &&
                            !constraintError.empty()) {
                            return reject(constraintError);
                        }
                    }
                    manifest.dependencies.push_back(std::move(dependency));
                }
            }
            *out = std::move(manifest);
            return true;
        } catch (const std::exception& ex) {
            return reject(std::string("manifest field type error: ") +
                          ex.what());
        }
    }

    bool ResolvePluginEntryPath(const std::string& directory,
                                const std::string& relativeEntry,
                                std::string* resolvedPath,
                                std::string* error) {
        if (resolvedPath) resolvedPath->clear();
        if (error) error->clear();
        namespace fs = std::filesystem;
        auto reject = [&](const std::string& message) {
            if (error) *error = message;
            return false;
        };
        if (directory.empty() || relativeEntry.empty()) {
            return reject("plugin entry path is empty");
        }
        std::error_code ec;
        const fs::path dirPath(directory);
        const fs::path candidate = (dirPath / relativeEntry).lexically_normal();
        if (!fs::is_regular_file(candidate, ec) || ec) {
            return reject("plugin entry missing");
        }
        const fs::path canonicalDir = fs::canonical(dirPath, ec);
        if (ec) return reject("plugin directory not canonical");
        const fs::path canonicalEntry = fs::canonical(candidate, ec);
        if (ec) return reject("plugin entry not canonical");
        const fs::path relative = fs::relative(canonicalEntry, canonicalDir, ec);
        if (ec || relative.empty() || relative.is_absolute()) {
            return reject("plugin entry escapes plugin directory");
        }
        const auto first = relative.begin();
        if (first != relative.end() && *first == "..") {
            return reject("plugin entry escapes plugin directory");
        }
        if (resolvedPath) *resolvedPath = canonicalEntry.string();
        return true;
    }

    bool VersionSatisfies(const PluginSemVer& version,
                          const std::string& constraint,
                          std::string* error) {
        if (error) error->clear();
        return ParseConstraintTokens(constraint, version, nullptr, nullptr,
                                     nullptr, error);
    }

    const char* PluginRecord::StateName() const {
        switch (state) {
            case PluginLoadState::Discovered: return "discovered";
            case PluginLoadState::Loaded: return "loaded";
            case PluginLoadState::RejectedManifest: return "rejected_manifest";
            case PluginLoadState::RejectedEntry: return "rejected_entry";
            case PluginLoadState::RejectedMissingDependency:
                return "rejected_missing_dependency";
            case PluginLoadState::RejectedCycle: return "rejected_cycle";
            case PluginLoadState::RejectedAbi: return "rejected_abi";
            case PluginLoadState::RejectedMetadata: return "rejected_metadata";
            case PluginLoadState::LoadFailed: return "load_failed";
        }
        return "unknown";
    }

    PluginManager& PluginManager::Get() {
        static PluginManager instance;
        return instance;
    }

    void PluginManager::DestroyWithDefaultDeleter(Plugin* plugin) {
        delete plugin;
    }

    bool PluginManager::Init() {
        s_Log.Info("Plugin system initialized");
        TriggerHook(EditorHook::OnInit);
        return true;
    }

    void PluginManager::Shutdown() {
        TriggerHook(EditorHook::OnShutdown);

        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        for (auto it = m_Plugins.rbegin(); it != m_Plugins.rend(); ++it) {
            try {
                (*it)->OnUnload();
                s_Log.Info("Plugin unloaded: {}", (*it)->GetMeta().name);
            } catch (const std::exception& ex) {
                s_Log.Error("Plugin OnUnload threw: {}", ex.what());
            } catch (...) {
                s_Log.Error("Plugin OnUnload threw an unknown exception");
            }
        }
        m_Plugins.clear();
        m_MenuItems.clear();
        m_PropertyDrawers.clear();
        m_Hooks.clear();
        m_LoadedLibraries.clear();
        m_Records.clear();
        m_LoadingPluginName.clear();
        s_Log.Info("Plugin system shut down");
    }

    void PluginManager::LoadPluginsFromDirectory(
        const std::string& dir, bool requireNativePermission,
        const std::set<std::string>& reservedPluginIds) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
            s_Log.Warn("No plugin libraries found in '{}'", dir);
            return;
        }
        std::vector<fs::path> manifestDirs;
        std::vector<fs::path> looseLibraries;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            if (entry.is_directory(ec) && !ec) {
                if (fs::exists(entry.path() / "plugin.json", ec) && !ec) {
                    manifestDirs.push_back(entry.path());
                }
            } else if (!requireNativePermission &&
                       entry.is_regular_file(ec) && !ec) {
                const std::string ext = entry.path().extension().string();
                if (ext == ".dll" || ext == ".so" || ext == ".dylib") {
                    looseLibraries.push_back(entry.path());
                }
            }
        }
        std::sort(manifestDirs.begin(), manifestDirs.end());
        std::sort(looseLibraries.begin(), looseLibraries.end());
        {
            std::lock_guard<std::recursive_mutex> lock(m_Mutex);
            m_Records.clear();
        }

        struct Candidate {
            PluginRecord record;
            PluginSemVer version;
            bool pending = false;
        };
        std::vector<Candidate> candidates;
        auto pushRecord = [&](PluginRecord record) {
            std::lock_guard<std::recursive_mutex> lock(m_Mutex);
            m_Records.push_back(std::move(record));
        };

        // ── Manifest plugins (declarative plugin.json) ──
        for (const auto& pluginDir : manifestDirs) {
            Candidate candidate;
            candidate.record.directory = pluginDir.string();
            const fs::path manifestPath = pluginDir / "plugin.json";
            candidate.record.manifestPath = manifestPath.string();
            std::ifstream stream(manifestPath, std::ios::binary);
            if (!stream) {
                candidate.record.state = PluginLoadState::RejectedManifest;
                candidate.record.diagnostic = "manifest unreadable";
                candidates.push_back(std::move(candidate));
                continue;
            }
            std::ostringstream buffer;
            buffer << stream.rdbuf();
            // Best-effort identity extraction so rejected manifests still
            // appear with their declared id/version in management reports.
            const auto displayJson =
                nlohmann::json::parse(buffer.str(), nullptr, false);
            if (displayJson.is_object() &&
                displayJson.contains("kind") &&
                displayJson["kind"].is_string() &&
                (displayJson["kind"].get<std::string>() == "script" ||
                 displayJson["kind"].get<std::string>() == "wasm")) {
                // Script/WASM plugins are loaded by their dedicated hosts; the
                // native library manager must leave them untouched.
                continue;
            }
            if (displayJson.is_object()) {
                if (displayJson.contains("id") &&
                    displayJson["id"].is_string()) {
                    candidate.record.manifest.id =
                        displayJson["id"].get<std::string>();
                }
                if (displayJson.contains("name") &&
                    displayJson["name"].is_string()) {
                    candidate.record.manifest.name =
                        displayJson["name"].get<std::string>();
                }
                if (displayJson.contains("version") &&
                    displayJson["version"].is_string()) {
                    candidate.record.manifest.version =
                        displayJson["version"].get<std::string>();
                }
            }
            if (candidate.record.manifest.name.empty()) {
                candidate.record.manifest.name =
                    candidate.record.manifest.id;
            }
            std::string parseError;
            PluginManifest parsedManifest;
            if (!ParsePluginManifestJson(buffer.str(), &parsedManifest,
                                         &parseError)) {
                candidate.record.state = PluginLoadState::RejectedManifest;
                candidate.record.diagnostic = parseError;
                candidates.push_back(std::move(candidate));
                continue;
            }
            candidate.record.manifest = std::move(parsedManifest);
            PluginSemVer::Parse(candidate.record.manifest.version,
                                &candidate.version);
            if (!candidate.record.manifest.id.empty() &&
                reservedPluginIds.count(candidate.record.manifest.id) != 0) {
                candidate.record.state = PluginLoadState::RejectedManifest;
                candidate.record.diagnostic =
                    "duplicate plugin id: " + candidate.record.manifest.id;
                candidates.push_back(std::move(candidate));
                continue;
            }
            if (requireNativePermission) {
                if (candidate.record.manifest.kind !=
                        PluginManifestKind::Native ||
                    std::find(candidate.record.manifest.permissions.begin(),
                              candidate.record.manifest.permissions.end(),
                              "native.load") ==
                        candidate.record.manifest.permissions.end()) {
                    candidate.record.state =
                        PluginLoadState::RejectedManifest;
                    candidate.record.diagnostic =
                        "native plugin requires permission: native.load";
                    candidates.push_back(std::move(candidate));
                    continue;
                }
            }
            std::string resolvedEntry;
            std::string entryError;
            if (!ResolvePluginEntryPath(pluginDir.string(),
                                        candidate.record.manifest.entry,
                                        &resolvedEntry, &entryError)) {
                candidate.record.state = PluginLoadState::RejectedEntry;
                candidate.record.diagnostic =
                    "entry library missing or escapes plugin directory";
                candidate.record.entryPath =
                    (pluginDir / candidate.record.manifest.entry)
                        .lexically_normal().string();
                candidates.push_back(std::move(candidate));
                continue;
            }
            candidate.record.entryPath = resolvedEntry;
            candidate.pending = true;
            // Duplicate ids are rejected deterministically (first dir wins).
            for (const auto& existing : candidates) {
                if (existing.record.manifest.id ==
                    candidate.record.manifest.id) {
                    candidate.pending = false;
                    candidate.record.state =
                        PluginLoadState::RejectedManifest;
                    candidate.record.diagnostic =
                        "duplicate plugin id: " + candidate.record.manifest.id;
                    break;
                }
            }
            candidates.push_back(std::move(candidate));
        }

        std::unordered_map<std::string, size_t> byId;
        for (size_t index = 0; index < candidates.size(); ++index) {
            if (!candidates[index].record.manifest.id.empty()) {
                byId.emplace(candidates[index].record.manifest.id, index);
            }
        }
        std::vector<std::pair<std::string, PluginSemVer>> preloaded;
        {
            std::lock_guard<std::recursive_mutex> lock(m_Mutex);
            for (const auto& plugin : m_Plugins) {
                try {
                    const auto meta = plugin->GetMeta();
                    PluginSemVer version;
                    if (PluginSemVer::Parse(meta.version, &version)) {
                        preloaded.emplace_back(meta.name, version);
                    }
                } catch (...) {
                }
            }
        }

        // Validate dependencies and reject dependents of rejected plugins.
        bool changed = true;
        while (changed) {
            changed = false;
            for (size_t index = 0; index < candidates.size(); ++index) {
                auto& candidate = candidates[index];
                if (!candidate.pending) continue;
                for (const auto& dependency :
                     candidate.record.manifest.dependencies) {
                    const auto found = byId.find(dependency.name);
                    bool satisfied = false;
                    std::string diagnostic =
                        "missing dependency: " + dependency.name;
                    if (found != byId.end()) {
                        const auto& target = candidates[found->second];
                        if (!target.pending) {
                            if (target.record.state ==
                                PluginLoadState::Loaded) {
                                satisfied = true;
                            } else {
                                diagnostic = "dependency unavailable: " +
                                             dependency.name;
                            }
                        } else if (VersionSatisfies(
                                       target.version,
                                       dependency.versionConstraint)) {
                            satisfied = true;
                        } else {
                            diagnostic = "dependency version mismatch: " +
                                         dependency.name;
                        }
                    } else {
                        for (const auto& loaded : preloaded) {
                            if (loaded.first == dependency.name &&
                                VersionSatisfies(loaded.second,
                                                 dependency.versionConstraint)) {
                                satisfied = true;
                                break;
                            }
                        }
                    }
                    if (!satisfied && !dependency.optional) {
                        candidate.record.state =
                            PluginLoadState::RejectedMissingDependency;
                        candidate.record.diagnostic = std::move(diagnostic);
                        candidate.pending = false;
                        changed = true;
                        break;
                    }
                }
            }
        }

        // Kahn topological order over pending manifest candidates.
        std::vector<size_t> order;
        {
            std::vector<size_t> pendingIndices;
            for (size_t i = 0; i < candidates.size(); ++i) {
                if (candidates[i].pending) pendingIndices.push_back(i);
            }
            std::unordered_map<size_t, size_t> indegree;
            std::unordered_map<size_t, std::vector<size_t>> dependents;
            for (const size_t index : pendingIndices) indegree[index] = 0;
            for (const size_t index : pendingIndices) {
                for (const auto& dependency :
                     candidates[index].record.manifest.dependencies) {
                    const auto found = byId.find(dependency.name);
                    if (found == byId.end()) continue;
                    const size_t target = found->second;
                    if (!indegree.count(target)) continue;
                    ++indegree[index];
                    dependents[target].push_back(index);
                }
            }
            std::vector<size_t> ready;
            for (const auto& [index, count] : indegree) {
                if (count == 0) ready.push_back(index);
            }
            std::sort(ready.begin(), ready.end());
            while (!ready.empty()) {
                const size_t current = ready.front();
                ready.erase(ready.begin());
                order.push_back(current);
                for (const size_t dependent : dependents[current]) {
                    if (--indegree[dependent] == 0) {
                        ready.push_back(dependent);
                        std::sort(ready.begin(), ready.end());
                    }
                }
            }
            if (order.size() != pendingIndices.size()) {
                std::unordered_set<size_t> ordered(order.begin(), order.end());
                for (const size_t index : pendingIndices) {
                    if (ordered.count(index)) continue;
                    candidates[index].pending = false;
                    candidates[index].record.state =
                        PluginLoadState::RejectedCycle;
                    candidates[index].record.diagnostic =
                        "plugin dependency cycle detected";
                }
            }
        }

        int loadOrder = 0;
        for (const size_t index : order) {
            auto& candidate = candidates[index];
            if (!candidate.pending) continue;
            const auto started = std::chrono::steady_clock::now();
            auto elapsedMicros = [&]() {
                return static_cast<int64_t>(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - started).count());
            };
            auto reject = [&](PluginLoadState state, std::string diagnostic) {
                candidate.record.state = state;
                candidate.record.diagnostic = std::move(diagnostic);
                candidate.record.loadMicros = elapsedMicros();
                candidate.pending = false;
            };

            bool dependencyUnavailable = false;
            for (const auto& dependency :
                 candidate.record.manifest.dependencies) {
                const auto found = byId.find(dependency.name);
                if (found == byId.end()) continue; // preloaded or validated
                if (candidates[found->second].record.state ==
                    PluginLoadState::Loaded) {
                    continue;
                }
                if (dependency.optional) continue;
                reject(PluginLoadState::RejectedMissingDependency,
                       "dependency unavailable: " + dependency.name);
                dependencyUnavailable = true;
                break;
            }
            if (dependencyUnavailable) continue;

            void* library = OpenLibrary(candidate.record.entryPath);
            if (!library) {
                reject(PluginLoadState::LoadFailed, "library not loadable");
                continue;
            }
            {
                std::lock_guard<std::recursive_mutex> lock(m_Mutex);
                m_LoadedLibraries.push_back(library);
            }
            auto* createSym = FindSymbol(library, kPluginCreateSymbol);
            auto* destroySym = FindSymbol(library, kPluginDestroySymbol);
            auto* versionSym = FindSymbol(library, kPluginAbiVersionSymbol);
            if (!createSym || !destroySym || !versionSym) {
                reject(PluginLoadState::RejectedAbi,
                       "missing EnginePlugin C ABI symbols");
                continue;
            }
            using VersionFn = uint32 (*)();
            uint32 abiVersion = 0;
            try {
                abiVersion = reinterpret_cast<VersionFn>(versionSym)();
            } catch (...) {
                reject(PluginLoadState::RejectedAbi, "ABI probe threw");
                continue;
            }
            if (abiVersion != kPluginAbiVersion) {
                reject(PluginLoadState::RejectedAbi,
                       "ABI version mismatch: " +
                           std::to_string(abiVersion));
                continue;
            }
            using CreateFn = Plugin* (*)();
            using DestroyLocal = void (*)(Plugin*);
            Plugin* raw = nullptr;
            try {
                raw = reinterpret_cast<CreateFn>(createSym)();
            } catch (...) {
                reject(PluginLoadState::LoadFailed, "plugin factory threw");
                continue;
            }
            if (!raw) {
                reject(PluginLoadState::LoadFailed,
                       "plugin factory returned null");
                continue;
            }
            std::unique_ptr<Plugin, DestroyLocal> plugin(
                raw, reinterpret_cast<DestroyLocal>(destroySym));
            PluginMeta meta;
            try {
                meta = plugin->GetMeta();
            } catch (...) {
                reject(PluginLoadState::RejectedMetadata,
                       "plugin GetMeta threw");
                continue;
            }
            if (meta.name != candidate.record.manifest.id) {
                reject(PluginLoadState::RejectedMetadata,
                       "plugin metadata name does not match manifest id");
                continue;
            }
            PluginSemVer metaVersion;
            if (!PluginSemVer::Parse(meta.version, &metaVersion) ||
                metaVersion.Compare(candidate.version) != 0) {
                reject(PluginLoadState::RejectedMetadata,
                       "plugin metadata version does not match manifest");
                continue;
            }
            const DestroyLocal destroy = plugin.get_deleter();
            Plugin* released = plugin.release();
            if (!LoadPluginWithDeleter(released, destroy)) {
                reject(PluginLoadState::LoadFailed,
                       "plugin OnLoad failed or rejected by host");
                continue;
            }
            candidate.record.state = PluginLoadState::Loaded;
            candidate.record.loadOrder = loadOrder++;
            candidate.record.loadMicros = elapsedMicros();
            candidate.record.loadedVersion = meta.version;
            candidate.pending = false;
        }
        for (auto& candidate : candidates) {
            if (candidate.pending &&
                candidate.record.state == PluginLoadState::Discovered) {
                candidate.record.state =
                    PluginLoadState::RejectedCycle;
                candidate.record.diagnostic =
                    "plugin was not ordered/loaded";
            }
            pushRecord(candidate.record);
        }

        // ── Legacy loose plugin libraries (no manifest; kept compatible) ──
        if (!looseLibraries.empty()) {
            using DestroyFn = PluginManager::DestroyFn;
            std::vector<std::pair<std::unique_ptr<Plugin, DestroyFn>,
                                  PluginRecord>> pendingLegacy;
            {
                std::lock_guard<std::recursive_mutex> lock(m_Mutex);
                for (const fs::path& path : looseLibraries) {
                    void* library = OpenLibrary(path.string());
                    if (!library) {
                        s_Log.Warn("Plugin library not loadable: {}",
                                   path.string());
                        continue;
                    }
                    m_LoadedLibraries.push_back(library);
                    auto* createSym = FindSymbol(library, kPluginCreateSymbol);
                    auto* destroySym = FindSymbol(library, kPluginDestroySymbol);
                    if (!createSym || !destroySym) {
                        s_Log.Info("Skipping non-plugin library: {} (kept loaded)",
                                   path.string());
                        continue;
                    }
                    auto* versionSym = FindSymbol(library, kPluginAbiVersionSymbol);
                    if (!versionSym) {
                        s_Log.Error("Plugin rejected: '{}' exports no {}",
                                    path.string(), kPluginAbiVersionSymbol);
                        continue;
                    }
                    using VersionFn = uint32 (*)();
                    using CreateFn = Plugin* (*)();
                    using DestroyFnLocal = void (*)(Plugin*);
                    uint32 abiVersion = 0;
                    try {
                        abiVersion = reinterpret_cast<VersionFn>(versionSym)();
                    } catch (...) {
                        continue;
                    }
                    if (abiVersion != kPluginAbiVersion) {
                        PluginRecord record;
                        record.entryPath = path.string();
                        record.manifest.id = path.stem().string();
                        record.state = PluginLoadState::RejectedAbi;
                        record.diagnostic = "ABI version mismatch: " +
                                            std::to_string(abiVersion);
                        m_Records.push_back(std::move(record));
                        continue;
                    }
                    Plugin* raw = nullptr;
                    try {
                        raw = reinterpret_cast<CreateFn>(createSym)();
                    } catch (...) {
                        continue;
                    }
                    if (!raw) continue;
                    auto destroy = reinterpret_cast<DestroyFnLocal>(destroySym);
                    std::unique_ptr<Plugin, DestroyFn> plugin(raw, destroy);
                    PluginRecord record;
                    record.entryPath = path.string();
                    try {
                        const auto meta = plugin->GetMeta();
                        record.manifest.id = meta.name;
                        record.manifest.name = meta.name;
                        record.manifest.version = meta.version;
                        record.manifest.description = meta.description;
                    } catch (...) {
                        m_Records.push_back(std::move(record));
                        continue;
                    }
                    pendingLegacy.emplace_back(std::move(plugin), std::move(record));
                }
            }

            bool progress = true;
            while (progress && !pendingLegacy.empty()) {
                progress = false;
                for (auto it = pendingLegacy.begin(); it != pendingLegacy.end();) {
                    PluginMeta meta;
                    try {
                        meta = it->first->GetMeta();
                    } catch (...) {
                        it = pendingLegacy.erase(it);
                        continue;
                    }
                    const auto missing = GetMissingDependencies(meta.dependencies);
                    if (!missing.empty()) {
                        ++it;
                        continue;
                    }
                    const auto started = std::chrono::steady_clock::now();
                    const DestroyFn destroy = it->first.get_deleter();
                    Plugin* raw = it->first.release();
                    PluginRecord record = std::move(it->second);
                    it = pendingLegacy.erase(it);
                    if (LoadPluginWithDeleter(raw, destroy)) {
                        record.state = PluginLoadState::Loaded;
                        record.loadOrder = loadOrder++;
                        record.loadedVersion = meta.version;
                        record.loadMicros = static_cast<int64_t>(
                            std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - started).count());
                        progress = true;
                    } else {
                        record.state = PluginLoadState::LoadFailed;
                        record.diagnostic = "legacy plugin OnLoad failed";
                    }
                    pushRecord(std::move(record));
                }
            }
            for (auto& leftover : pendingLegacy) {
                PluginRecord record = std::move(leftover.second);
                record.state = PluginLoadState::RejectedMissingDependency;
                record.diagnostic = "missing dependencies";
                pushRecord(std::move(record));
            }
        }
    }

    bool PluginManager::LoadPlugin(std::unique_ptr<Plugin> plugin) {
        if (!plugin) {
            s_Log.Error("Cannot load null plugin");
            return false;
        }
        return LoadPluginWithDeleter(plugin.release(), &DestroyWithDefaultDeleter);
    }

    bool PluginManager::LoadPluginWithDeleter(Plugin* raw, DestroyFn destroy) {
        if (!raw || !destroy) {
            s_Log.Error("Cannot load null plugin/deleter");
            if (raw && destroy) destroy(raw);
            return false;
        }
        std::unique_ptr<Plugin, DestroyFn> plugin(raw, destroy);
        std::string ownedName;
        auto removeOwnedHooks = [this, &ownedName]() {
            if (ownedName.empty()) return;
            std::lock_guard<std::recursive_mutex> lock(m_Mutex);
            for (auto hit = m_Hooks.begin(); hit != m_Hooks.end();) {
                auto& listeners = hit->second.listeners;
                listeners.erase(
                    std::remove_if(listeners.begin(), listeners.end(),
                        [&](const HookListener& listener) {
                            return listener.owner == ownedName;
                        }),
                    listeners.end());
                if (listeners.empty())
                    hit = m_Hooks.erase(hit);
                else
                    ++hit;
            }
            m_MenuItems.erase(
                std::remove_if(m_MenuItems.begin(), m_MenuItems.end(),
                    [&](const MenuItem& item) {
                        return item.pluginName == ownedName;
                    }),
                m_MenuItems.end());
            for (auto dit = m_PropertyDrawers.begin();
                 dit != m_PropertyDrawers.end();) {
                if (dit->second.pluginName == ownedName)
                    dit = m_PropertyDrawers.erase(dit);
                else
                    ++dit;
            }
        };
        try {
            const auto meta = plugin->GetMeta();
            ownedName = meta.name;
            if (meta.name.empty()) {
                s_Log.Error("Plugin rejected: empty name");
                return false;
            }
            {
                std::lock_guard<std::recursive_mutex> lock(m_Mutex);
                for (const auto& existing : m_Plugins) {
                    if (existing->GetMeta().name == meta.name) {
                        s_Log.Error("Plugin rejected: duplicate name '{}'", meta.name);
                        return false;
                    }
                }
            }
            const auto missing = GetMissingDependencies(meta.dependencies);
            if (!missing.empty()) {
                s_Log.Error("Plugin '{}' missing dependencies:", meta.name);
                for (const auto& dep : missing) s_Log.Error("  - {}", dep);
                return false;
            }
            {
                std::lock_guard<std::recursive_mutex> lock(m_Mutex);
                m_LoadingPluginName = meta.name;
            }
            bool loaded = false;
            try {
                loaded = plugin->OnLoad();
            } catch (const std::exception& ex) {
                s_Log.Error("Plugin OnLoad threw for '{}': {}", meta.name, ex.what());
            } catch (...) {
                s_Log.Error("Plugin OnLoad threw unknown exception for '{}'", meta.name);
            }
            {
                std::lock_guard<std::recursive_mutex> lock(m_Mutex);
                m_LoadingPluginName.clear();
            }
            if (!loaded) {
                s_Log.Error("Failed to load plugin: {}", meta.name);
                removeOwnedHooks();
                return false;
            }
            for (const auto& item : plugin->GetMenuItems())
                RegisterMenuItem(item);
            for (const auto& drawer : plugin->GetPropertyDrawers())
                RegisterPropertyDrawer(drawer);
            std::lock_guard<std::recursive_mutex> lock(m_Mutex);
            m_Plugins.push_back(std::move(plugin));
            s_Log.Info("Plugin loaded: {} v{}", meta.name, meta.version);
            return true;
        } catch (const std::exception& ex) {
            s_Log.Error("Plugin load failed: {}", ex.what());
            removeOwnedHooks();
            return false;
        } catch (...) {
            s_Log.Error("Plugin load failed with unknown exception");
            removeOwnedHooks();
            return false;
        }
    }


    bool PluginManager::UnloadPlugin(const std::string& name) {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        for (auto it = m_Plugins.begin(); it != m_Plugins.end(); ++it) {
            PluginMeta meta;
            try {
                meta = (*it)->GetMeta();
            } catch (const std::exception& ex) {
                s_Log.Error("Plugin GetMeta threw during unload: {}", ex.what());
                continue;
            } catch (...) {
                s_Log.Error("Plugin GetMeta threw unknown exception during unload");
                continue;
            }
            if (meta.name != name) continue;
            try {
                (*it)->OnUnload();
            } catch (const std::exception& ex) {
                s_Log.Error("Plugin OnUnload threw for '{}': {}", name, ex.what());
            } catch (...) {
                s_Log.Error("Plugin OnUnload threw unknown exception for '{}'", name);
            }
            m_MenuItems.erase(
                std::remove_if(m_MenuItems.begin(), m_MenuItems.end(),
                    [&](const MenuItem& item) { return item.pluginName == name; }),
                m_MenuItems.end());
            for (auto dit = m_PropertyDrawers.begin(); dit != m_PropertyDrawers.end();) {
                if (dit->second.pluginName == name)
                    dit = m_PropertyDrawers.erase(dit);
                else
                    ++dit;
            }
            for (auto hit = m_Hooks.begin(); hit != m_Hooks.end();) {
                auto& listeners = hit->second.listeners;
                listeners.erase(
                    std::remove_if(listeners.begin(), listeners.end(),
                        [&](const HookListener& listener) {
                            return listener.owner == name;
                        }),
                    listeners.end());
                if (listeners.empty())
                    hit = m_Hooks.erase(hit);
                else
                    ++hit;
            }
            m_Plugins.erase(it);
            s_Log.Info("Plugin unloaded: {}", name);
            return true;
        }
        s_Log.Warn("Plugin not found: {}", name);
        return false;
    }

    void PluginManager::Update(float dt) {
        if (!std::isfinite(dt) || dt < 0.0f) return;
        std::vector<Plugin*> plugins;
        {
            std::lock_guard<std::recursive_mutex> lock(m_Mutex);
            plugins.reserve(m_Plugins.size());
            for (const auto& plugin : m_Plugins)
                plugins.push_back(plugin.get());
        }
        for (Plugin* plugin : plugins) {
            if (!plugin) continue;
            std::string name;
            try {
                name = plugin->GetMeta().name;
            } catch (...) {
            }
            try {
                plugin->OnUpdate(dt);
            } catch (const std::exception& ex) {
                s_Log.Error("Plugin OnUpdate threw: {}", ex.what());
            } catch (...) {
                s_Log.Error("Plugin OnUpdate threw unknown exception");
            }
            if (!name.empty()) {
                std::lock_guard<std::recursive_mutex> lock(m_Mutex);
                for (auto& record : m_Records) {
                    if (record.IsLoaded() &&
                        record.manifest.id == name) {
                        ++record.updateCalls;
                        break;
                    }
                }
            }
        }
    }

    std::vector<PluginMeta> PluginManager::GetLoadedPlugins() const {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        std::vector<PluginMeta> result;
        for (const auto& p : m_Plugins) {
            try {
                result.push_back(p->GetMeta());
            } catch (const std::exception& ex) {
                s_Log.Error("Plugin GetMeta threw: {}", ex.what());
            } catch (...) {
                s_Log.Error("Plugin GetMeta threw unknown exception");
            }
        }
        return result;
    }

    std::vector<PluginRecord> PluginManager::GetPluginRecords() const {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        return m_Records;
    }

    std::string PluginManager::SerializeReportJson() const {
        nlohmann::json root;
        root["format"] = 1;
        root["plugins"] = nlohmann::json::array();
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        for (const auto& record : m_Records) {
            nlohmann::json entry;
            entry["id"] = record.manifest.id;
            entry["name"] = record.manifest.name.empty()
                                ? record.manifest.id
                                : record.manifest.name;
            entry["kind"] = PluginKindName(record.manifest.kind);
            entry["version"] = record.manifest.version;
            entry["state"] = record.StateName();
            entry["loaded"] = record.IsLoaded();
            entry["enabled"] = record.IsLoaded();
            entry["running"] = record.IsLoaded();
            entry["updateCalls"] = record.updateCalls;
            entry["reloadCount"] = record.reloadCount;
            entry["loadOrder"] = record.loadOrder;
            entry["loadMicros"] = record.loadMicros;
            entry["permissions"] = record.manifest.permissions;
            entry["dependencies"] = nlohmann::json::array();
            for (const auto& dep : record.manifest.dependencies) {
                nlohmann::json dependency;
                dependency["name"] = dep.name;
                dependency["version"] = dep.versionConstraint;
                dependency["optional"] = dep.optional;
                entry["dependencies"].push_back(std::move(dependency));
            }
            entry["entry"] = record.entryPath;
            entry["diagnostic"] = record.diagnostic;
            root["plugins"].push_back(std::move(entry));
        }
        return root.dump(2) + "\n";
    }

    bool PluginManager::WriteReportJson(const std::string& path,
                                        std::string* error) const {
        if (error) error->clear();
        try {
            const std::string text = SerializeReportJson();
            const std::filesystem::path target(path);
            std::error_code ec;
            if (target.has_parent_path()) {
                std::filesystem::create_directories(target.parent_path(), ec);
                if (ec) {
                    if (error) *error = ec.message();
                    return false;
                }
            }
            std::ofstream out(target, std::ios::binary | std::ios::trunc);
            if (!out) {
                if (error) *error = "failed to open report file";
                return false;
            }
            out.write(text.data(), static_cast<std::streamsize>(text.size()));
            if (!out.good()) {
                if (error) *error = "failed to write report file";
                return false;
            }
            return true;
        } catch (const std::exception& ex) {
            if (error) *error = ex.what();
            return false;
        }
    }

    void PluginManager::RegisterMenuItem(const MenuItem& item) {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        for (auto& existing : m_MenuItems) {
            if (existing.path == item.path) {
                existing = item;
                std::sort(m_MenuItems.begin(), m_MenuItems.end(),
                          [](const MenuItem& a, const MenuItem& b) {
                              return a.priority < b.priority;
                          });
                return;
            }
        }
        m_MenuItems.push_back(item);
        std::sort(m_MenuItems.begin(), m_MenuItems.end(),
                  [](const MenuItem& a, const MenuItem& b) {
                      return a.priority < b.priority;
                  });
    }

    std::vector<MenuItem> PluginManager::GetMenuItemsByPath(
        const std::string& pathPrefix) const {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        std::vector<MenuItem> result;
        for (const auto& item : m_MenuItems) {
            if (item.path.starts_with(pathPrefix)) result.push_back(item);
        }
        return result;
    }

    void PluginManager::RegisterPropertyDrawer(const PropertyDrawerInfo& drawer) {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        m_PropertyDrawers[drawer.typeName] = drawer;
    }

    const PropertyDrawerInfo* PluginManager::FindPropertyDrawer(
        const std::string& typeName) const {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        auto it = m_PropertyDrawers.find(typeName);
        return it != m_PropertyDrawers.end() ? &it->second : nullptr;
    }

    void PluginManager::AddHook(EditorHook hook, std::function<void()> callback) {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        m_Hooks[static_cast<int>(hook)].listeners.push_back(
            HookListener{std::move(callback), m_LoadingPluginName});
    }

    void PluginManager::TriggerHook(EditorHook hook) {
        std::vector<HookListener> listeners;
        {
            std::lock_guard<std::recursive_mutex> lock(m_Mutex);
            auto it = m_Hooks.find(static_cast<int>(hook));
            if (it != m_Hooks.end()) listeners = it->second.listeners;
        }
        for (const auto& listener : listeners) {
            if (!listener.callback) continue;
            try {
                listener.callback();
            } catch (const std::exception& ex) {
                s_Log.Error("Plugin hook {} threw: {}",
                            EditorHookName(hook), ex.what());
            } catch (...) {
                s_Log.Error("Plugin hook {} threw unknown exception",
                            EditorHookName(hook));
            }
        }
    }

    bool PluginManager::CheckDependencies(const std::vector<std::string>& deps) const {
        return GetMissingDependencies(deps).empty();
    }

    std::vector<std::string> PluginManager::GetMissingDependencies(
        const std::vector<std::string>& deps) const {
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        std::vector<std::string> missing;
        std::set<std::string> loaded;
        for (const auto& p : m_Plugins) {
            try { loaded.insert(p->GetMeta().name); } catch (...) {}
        }
        for (const auto& dep : deps) {
            if (loaded.find(dep) == loaded.end()) missing.push_back(dep);
        }
        return missing;
    }

}}
