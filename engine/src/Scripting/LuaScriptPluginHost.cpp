#include "Engine/Scripting/LuaScriptPluginHost.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Core/Log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace Engine { namespace Scripting {

using Engine::Plugin::ParsePluginManifestJson;
using Engine::Plugin::PluginKindName;
using Engine::Plugin::PluginLoadState;
using Engine::Plugin::PluginSemVer;
using Engine::Plugin::VersionSatisfies;

namespace {
    Logger s_Log("LuaScriptPluginHost");

    int64_t ElapsedMicros(std::chrono::steady_clock::time_point start) {
        return static_cast<int64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start).count());
    }

    void WriteText(const std::filesystem::path& path,
                   const std::string& content) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(content.data(),
                  static_cast<std::streamsize>(content.size()));
    }
}

LuaScriptPluginHost::LuaScriptPluginHost()
    : LuaScriptPluginHost(Config{}) {}

LuaScriptPluginHost::LuaScriptPluginHost(const Config& config)
    : m_Config(config) {}

LuaScriptPluginHost::~LuaScriptPluginHost() { Shutdown(); }

LuaScriptPluginHost::Entry* LuaScriptPluginHost::FindEntryLocked(
    const std::string& id) {
    const auto found = m_ById.find(id);
    if (found == m_ById.end() || found->second >= m_Entries.size())
        return nullptr;
    return m_Entries[found->second].get();
}

void LuaScriptPluginHost::LoadFromDirectory(
    const std::string& directory,
    const std::set<std::string>& reservedPluginIds) {
    namespace fs = std::filesystem;
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    for (auto& entry : m_Entries) StopEntry(*entry);
    m_Entries.clear();
    m_ById.clear();
    m_LoadOrder = 0;

    std::error_code ec;
    if (!fs::exists(directory, ec) || !fs::is_directory(directory, ec)) {
        s_Log.Warn("No script plugin directory found: {}", directory);
        return;
    }
    std::vector<fs::path> pluginDirs;
    for (const auto& item : fs::directory_iterator(directory, ec)) {
        if (ec) break;
        if (item.is_directory(ec) && !ec &&
            fs::exists(item.path() / "plugin.json", ec) && !ec) {
            pluginDirs.push_back(item.path());
        }
    }
    std::sort(pluginDirs.begin(), pluginDirs.end());

    struct Candidate {
        std::unique_ptr<Entry> entry;
        PluginSemVer version;
        bool pending = false;
    };
    std::vector<Candidate> candidates;
    for (const auto& pluginDir : pluginDirs) {
        const fs::path manifestPath = pluginDir / "plugin.json";
        std::ifstream in(manifestPath, std::ios::binary);
        if (!in) continue;
        std::ostringstream buffer;
        buffer << in.rdbuf();
        const std::string jsonText = buffer.str();
        const auto raw = nlohmann::json::parse(jsonText, nullptr, false);
        const bool declaresScript =
            raw.is_object() && raw.contains("kind") &&
            raw["kind"].is_string() &&
            raw["kind"].get<std::string>() == "script";
        if (!declaresScript) {
            // Native manifest or unrecognized kind: owned by PluginManager.
            continue;
        }
        auto entry = std::make_unique<Entry>();
        auto& record = entry->record.record;
        record.directory = pluginDir.string();
        record.manifestPath = manifestPath.string();
        if (raw.is_object()) {
            if (raw.contains("id") && raw["id"].is_string())
                record.manifest.id = raw["id"].get<std::string>();
            if (raw.contains("name") && raw["name"].is_string())
                record.manifest.name = raw["name"].get<std::string>();
            if (raw.contains("version") && raw["version"].is_string())
                record.manifest.version = raw["version"].get<std::string>();
        }
        if (record.manifest.name.empty())
            record.manifest.name = record.manifest.id;
        std::string parseError;
        if (!ParsePluginManifestJson(jsonText, &record.manifest,
                                     &parseError)) {
            record.state = PluginLoadState::RejectedManifest;
            record.diagnostic = parseError;
            candidates.push_back({std::move(entry), {}, false});
            continue;
        }
        PluginSemVer version;
        PluginSemVer::Parse(record.manifest.version, &version);
        if (!record.manifest.id.empty() &&
            reservedPluginIds.count(record.manifest.id) != 0) {
            record.state = PluginLoadState::RejectedManifest;
            record.diagnostic = "duplicate plugin id: " + record.manifest.id;
            candidates.push_back({std::move(entry), version, false});
            continue;
        }
        std::string resolvedEntry;
        std::string entryError;
        if (!Engine::Plugin::ResolvePluginEntryPath(
                pluginDir.string(), record.manifest.entry, &resolvedEntry,
                &entryError)) {
            record.state = PluginLoadState::RejectedEntry;
            record.diagnostic = "script entry missing or escapes plugin directory";
            record.entryPath =
                (pluginDir / record.manifest.entry).lexically_normal().string();
            candidates.push_back({std::move(entry), version, false});
            continue;
        }
        record.entryPath = resolvedEntry;
        bool duplicate = false;
        for (const auto& existing : candidates) {
            if (existing.entry->record.record.manifest.id ==
                record.manifest.id) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            record.state = PluginLoadState::RejectedManifest;
            record.diagnostic = "duplicate plugin id: " + record.manifest.id;
            candidates.push_back({std::move(entry), version, false});
            continue;
        }
        candidates.push_back({std::move(entry), version, true});
    }

    std::unordered_map<std::string, size_t> byId;
    for (size_t index = 0; index < candidates.size(); ++index) {
        const auto& id = candidates[index].entry->record.record.manifest.id;
        if (!id.empty()) byId.emplace(id, index);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto& candidate : candidates) {
            if (!candidate.pending) continue;
            const auto& manifest = candidate.entry->record.record.manifest;
            for (const auto& dependency : manifest.dependencies) {
                const auto found = byId.find(dependency.name);
                bool satisfied = false;
                std::string diagnostic =
                    "missing dependency: " + dependency.name;
                if (found != byId.end()) {
                    const auto& target = candidates[found->second];
                    if (!target.pending) {
                        if (target.entry->record.record.state ==
                            PluginLoadState::Loaded) {
                            satisfied = true;
                        } else {
                            diagnostic = "dependency unavailable: " +
                                         dependency.name;
                        }
                    } else if (VersionSatisfies(target.version,
                                                dependency.versionConstraint)) {
                        satisfied = true;
                    } else {
                        diagnostic = "dependency version mismatch: " +
                                     dependency.name;
                    }
                }
                if (!satisfied && !dependency.optional) {
                    candidate.entry->record.record.state =
                        PluginLoadState::RejectedMissingDependency;
                    candidate.entry->record.record.diagnostic = diagnostic;
                    candidate.pending = false;
                    changed = true;
                    break;
                }
            }
        }
    }

    // Kahn topological ordering.
    std::vector<size_t> pendingIndices;
    for (size_t i = 0; i < candidates.size(); ++i)
        if (candidates[i].pending) pendingIndices.push_back(i);
    std::unordered_map<size_t, size_t> indegree;
    std::unordered_map<size_t, std::vector<size_t>> dependents;
    for (const size_t index : pendingIndices) indegree[index] = 0;
    for (const size_t index : pendingIndices) {
        for (const auto& dep :
             candidates[index].entry->record.record.manifest.dependencies) {
            const auto found = byId.find(dep.name);
            if (found == byId.end()) continue;
            const size_t target = found->second;
            if (!indegree.count(target)) continue;
            ++indegree[index];
            dependents[target].push_back(index);
        }
    }
    std::vector<size_t> ready;
    for (const auto& [index, count] : indegree)
        if (count == 0) ready.push_back(index);
    std::sort(ready.begin(), ready.end());
    std::vector<size_t> order;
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
            auto& record = candidates[index].entry->record.record;
            record.state = PluginLoadState::RejectedCycle;
            record.diagnostic = "script plugin dependency cycle detected";
            candidates[index].pending = false;
        }
    }
    for (const size_t index : order) {
        auto& candidate = candidates[index];
        if (!candidate.pending) continue;
        bool dependencyUnavailable = false;
        for (const auto& dependency :
             candidate.entry->record.record.manifest.dependencies) {
            const auto found = byId.find(dependency.name);
            if (found == byId.end()) continue;
            const auto& target = candidates[found->second];
            if (target.entry->record.record.state == PluginLoadState::Loaded)
                continue;
            if (dependency.optional) continue;
            candidate.entry->record.record.state =
                PluginLoadState::RejectedMissingDependency;
            candidate.entry->record.record.diagnostic =
                "dependency unavailable: " + dependency.name;
            candidate.pending = false;
            dependencyUnavailable = true;
            break;
        }
        if (dependencyUnavailable) continue;
        auto& entry = *candidate.entry;
        const auto started = std::chrono::steady_clock::now();
        std::string error;
        if (StartEntry(entry, &error)) {
            entry.record.record.state = PluginLoadState::Loaded;
            entry.record.record.loadOrder = m_LoadOrder++;
            entry.record.record.loadMicros = ElapsedMicros(started);
            entry.record.record.loadedVersion =
                entry.record.record.manifest.version;
            entry.record.enabled = true;
            entry.record.running = true;
            s_Log.Info("Script plugin loaded: {} v{}",
                       entry.record.record.manifest.id,
                       entry.record.record.manifest.version);
        } else {
            entry.record.record.state = PluginLoadState::LoadFailed;
            entry.record.record.diagnostic = error;
            entry.record.record.loadMicros = ElapsedMicros(started);
            entry.record.enabled = false;
            entry.record.running = false;
        }
        candidate.pending = false;
    }

    for (auto& candidate : candidates) {
        auto& entry = candidate.entry;
        if (entry->record.record.state == PluginLoadState::Discovered ||
            (candidate.pending &&
             entry->record.record.state == PluginLoadState::Loaded)) {
            entry->record.record.state = PluginLoadState::RejectedCycle;
            entry->record.record.diagnostic =
                "script plugin was not ordered/loaded";
        }
        auto& record = entry->record.record;
        // Keep records deterministic by directory order. The unique_ptr move
        // also keeps loaded Lua instances alive.
        m_ById.emplace(record.manifest.id, m_Entries.size());
        m_Entries.push_back(std::move(entry));
    }
}

bool LuaScriptPluginHost::StartEntry(Entry& entry, std::string* error) {
    const auto& manifest = entry.record.record.manifest;
    ScriptInstance::Config config;
    config.sandbox = m_Config.sandbox;
    config.memoryLimitBytes = m_Config.memoryLimitBytes;
    config.instructionBudget = m_Config.instructionBudget;
    config.gcStepBudgetKb = m_Config.gcStepBudgetKb;
    config.maxCoroutines = m_Config.maxCoroutines;
    config.randomSeed = m_Config.randomSeed;
    config.maxCoroutineResumesPerTick =
        m_Config.maxCoroutineResumesPerTick;
    config.coroutineResumeBudget = m_Config.coroutineResumeBudget;
    config.pluginId = manifest.id;
    config.pluginVersion = manifest.version;
    if (!entry.instance.Initialize(entry.record.record.entryPath, config)) {
        if (error) *error = entry.instance.GetLastError();
        return false;
    }
    if (!entry.instance.OnCreate()) {
        if (error) *error = entry.instance.GetLastError();
        entry.instance.Shutdown();
        return false;
    }
    entry.record.running = true;
    return true;
}

void LuaScriptPluginHost::StopEntry(Entry& entry) {
    if (!entry.record.running) return;
    entry.instance.Shutdown();
    entry.record.running = false;
}

bool LuaScriptPluginHost::ReloadPlugin(const std::string& id,
                                       std::string* error) {
    if (error) error->clear();
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    auto* entry = FindEntryLocked(id);
    if (!entry) {
        if (error) *error = "unknown plugin id: " + id;
        return false;
    }
    if (!entry->record.enabled || !entry->record.running) {
        if (error) *error = "plugin is disabled: " + id;
        return false;
    }
    const auto started = std::chrono::steady_clock::now();
    entry->instance.OnDestroy();
    if (!entry->instance.Reload()) {
        const std::string message = entry->instance.GetLastError();
        if (error) *error = message;
        entry->instance.Shutdown();
        entry->record.enabled = false;
        entry->record.running = false;
        entry->record.record.state = PluginLoadState::LoadFailed;
        entry->record.record.diagnostic = message;
        return false;
    }
    if (!entry->instance.OnCreate()) {
        const std::string message = entry->instance.GetLastError();
        if (error) *error = message;
        entry->instance.Shutdown();
        entry->record.enabled = false;
        entry->record.running = false;
        entry->record.record.state = PluginLoadState::LoadFailed;
        entry->record.record.diagnostic = message;
        return false;
    }
    entry->record.reloadCount++;
    entry->record.record.state = PluginLoadState::Loaded;
    entry->record.record.diagnostic.clear();
    entry->record.record.loadMicros = ElapsedMicros(started);
    entry->record.running = true;
    return true;
}

bool LuaScriptPluginHost::SetEnabled(const std::string& id, bool enabled,
                                     std::string* error) {
    if (error) error->clear();
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    auto* entry = FindEntryLocked(id);
    if (!entry) {
        if (error) *error = "unknown plugin id: " + id;
        return false;
    }
    if (entry->record.record.state != PluginLoadState::Loaded &&
        entry->record.record.state != PluginLoadState::LoadFailed) {
        if (error) *error = "plugin is not loadable: " + id;
        return false;
    }
    if (enabled == entry->record.enabled) return true;
    if (!enabled) {
        StopEntry(*entry);
        entry->record.enabled = false;
        entry->record.record.diagnostic.clear();
        return true;
    }
    std::string startError;
    if (!StartEntry(*entry, &startError)) {
        if (error) *error = startError;
        entry->record.enabled = false;
        entry->record.running = false;
        entry->record.record.state = PluginLoadState::LoadFailed;
        entry->record.record.diagnostic = startError;
        return false;
    }
    entry->record.enabled = true;
    entry->record.record.state = PluginLoadState::Loaded;
    entry->record.record.diagnostic.clear();
    return true;
}

void LuaScriptPluginHost::Update(float dt) {
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    for (auto& entryPtr : m_Entries) {
        auto& entry = *entryPtr;
        if (!entry.record.enabled || !entry.record.running) continue;
        entry.record.updateCalls++;
        if (entry.instance.OnUpdate(dt)) {
            if (entry.record.record.state == PluginLoadState::Loaded)
                entry.record.record.diagnostic.clear();
        } else {
            entry.record.record.diagnostic = entry.instance.GetLastError();
            s_Log.Warn("Script plugin '{}' OnUpdate failed: {}",
                       entry.record.record.manifest.id,
                       entry.record.record.diagnostic);
        }
    }
}

void LuaScriptPluginHost::UpdateFixed(float fixedDt) {
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    for (auto& entryPtr : m_Entries) {
        auto& entry = *entryPtr;
        if (!entry.record.enabled || !entry.record.running) continue;
        if (!entry.instance.OnFixedUpdate(fixedDt)) {
            entry.record.record.diagnostic = entry.instance.GetLastError();
        }
    }
}

void LuaScriptPluginHost::Shutdown() {
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    for (auto& entry : m_Entries) StopEntry(*entry);
    m_Entries.clear();
    m_ById.clear();
    m_LoadOrder = 0;
}

std::vector<LuaScriptPluginHost::ScriptPluginRecord>
LuaScriptPluginHost::GetRecords() const {
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    std::vector<ScriptPluginRecord> result;
    result.reserve(m_Entries.size());
    for (const auto& entry : m_Entries) result.push_back(entry->record);
    return result;
}

LuaScriptPluginHost::ScriptPluginRecord* LuaScriptPluginHost::FindRecord(
    const std::string& id) {
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    auto* entry = FindEntryLocked(id);
    return entry ? &entry->record : nullptr;
}

ScriptInstance* LuaScriptPluginHost::GetInstance(const std::string& id) {
    std::lock_guard<std::recursive_mutex> lock(m_Mutex);
    auto* entry = FindEntryLocked(id);
    return entry && entry->record.running ? &entry->instance : nullptr;
}

bool LuaScriptPluginHost::WriteReportJson(const std::string& path,
                                          std::string* error) const {
    if (error) error->clear();
    try {
        nlohmann::json root;
        root["format"] = 1;
        root["plugins"] = nlohmann::json::array();
        std::lock_guard<std::recursive_mutex> lock(m_Mutex);
        for (const auto& entryPtr : m_Entries) {
            const auto& entry = *entryPtr;
            const auto& record = entry.record.record;
            nlohmann::json item;
            item["id"] = record.manifest.id;
            item["name"] = record.manifest.name.empty()
                               ? record.manifest.id
                               : record.manifest.name;
            item["kind"] = PluginKindName(record.manifest.kind);
            item["version"] = record.manifest.version;
            item["state"] = record.StateName();
            item["loaded"] = record.IsLoaded();
            item["enabled"] = entry.record.enabled;
            item["running"] = entry.record.running;
            item["loadOrder"] = record.loadOrder;
            item["loadMicros"] = record.loadMicros;
            item["updateCalls"] = entry.record.updateCalls;
            item["reloadCount"] = entry.record.reloadCount;
            item["permissions"] = record.manifest.permissions;
            item["dependencies"] = nlohmann::json::array();
            for (const auto& dep : record.manifest.dependencies) {
                nlohmann::json dependency;
                dependency["name"] = dep.name;
                dependency["version"] = dep.versionConstraint;
                dependency["optional"] = dep.optional;
                item["dependencies"].push_back(std::move(dependency));
            }
            item["entry"] = record.entryPath;
            item["diagnostic"] = record.diagnostic;
            root["plugins"].push_back(std::move(item));
        }
        WriteText(path, root.dump(2) + "\n");
        return true;
    } catch (const std::exception& ex) {
        if (error) *error = ex.what();
        return false;
    }
}

}} // namespace Engine::Scripting
