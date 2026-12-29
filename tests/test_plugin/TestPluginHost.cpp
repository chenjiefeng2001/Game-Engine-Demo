// Dynamic plugin loading (9.286): PluginManager::LoadPluginsFromDirectory
// opens every shared library in a directory, loads the ones exporting the
// plugin C ABI (EnginePlugin_Create/Destroy) and skips ordinary libraries.
// TEST_PLUGIN_DIR points at the MODULE target's output directory.

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "Engine/Scripting/PluginSystem.h"
#include "Engine/Scripting/LuaScriptPluginHost.h"
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Scripting/ScriptInstance.h"
#include "Engine/Scripting/WasmScriptPluginHost.h"

using namespace Engine::Plugin;
using Engine::Scripting::LuaScriptPluginHost;

namespace {

namespace fs = std::filesystem;

bool HasLoadedPlugin(const std::vector<PluginMeta>& metas, const std::string& name) {
    for (const PluginMeta& meta : metas) {
        if (meta.name == name) return true;
    }
    return false;
}

void WriteText(const fs::path& path, const std::string& content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

const PluginRecord* FindRecord(const std::vector<PluginRecord>& records,
                               const std::string& id) {
    for (const auto& record : records) {
        if (record.manifest.id == id) return &record;
    }
    return nullptr;
}

std::string ReadText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

void AppendWasmU32(std::vector<uint8_t>& out, uint32_t value) {
    do {
        uint8_t byte = static_cast<uint8_t>(value & 0x7Fu);
        value >>= 7;
        if (value != 0) byte |= 0x80u;
        out.push_back(byte);
    } while (value != 0);
}

// Minimal WASM plugin: exports OnCreate()->i32 and OnUpdate(i32)->i32.
// bodyMode 0 = success, 1 = infinite loop, >1 = return that error code.
// onCreateMode > 0 makes OnCreate return that non-zero error code.
std::vector<uint8_t> MakeWasmPluginBytes(int bodyMode, int onCreateMode = 0) {
    std::vector<uint8_t> out = {0x00, 0x61, 0x73, 0x6D,
                                0x01, 0x00, 0x00, 0x00};
    auto section = [&out](uint8_t id, const std::vector<uint8_t>& p) {
        out.push_back(id);
        AppendWasmU32(out, static_cast<uint32_t>(p.size()));
        out.insert(out.end(), p.begin(), p.end());
    };
    section(1, {2,
                0x60, 0, 1, 0x7F,
                0x60, 1, 0x7F, 1, 0x7F});
    section(3, {2, 0, 1});
    {
        std::vector<uint8_t> p;
        AppendWasmU32(p, 2);
        auto name = [&p](const char* s) {
            const uint32_t n = static_cast<uint32_t>(std::strlen(s));
            AppendWasmU32(p, n);
            p.insert(p.end(), s, s + n);
        };
        name("OnCreate");
        p.push_back(0x00);
        AppendWasmU32(p, 0);
        name("OnUpdate");
        p.push_back(0x00);
        AppendWasmU32(p, 1);
        section(7, p);
    }
    // Two function bodies are emitted in the code section.
    {
        std::vector<uint8_t> p;
        AppendWasmU32(p, 2);
        auto appendBody = [&p](const std::vector<uint8_t>& code) {
            AppendWasmU32(p, static_cast<uint32_t>(code.size()));
            p.insert(p.end(), code.begin(), code.end());
        };
        std::vector<uint8_t> create = {0};
        if (onCreateMode > 0) {
            create.push_back(0x41);
            AppendWasmU32(create, static_cast<uint32_t>(onCreateMode));
            create.push_back(0x0B);
        } else {
            create.insert(create.end(), {0x41, 0x00, 0x0B});
        }
        appendBody(create);
        std::vector<uint8_t> update = {0};
        if (bodyMode == 1) {
            update.insert(update.end(),
                          {0x03, 0x40, 0x0C, 0x00, 0x0B, 0x41, 0x00, 0x0B});
        } else if (bodyMode > 1) {
            update.push_back(0x41);
            AppendWasmU32(update, static_cast<uint32_t>(bodyMode));
            update.push_back(0x0B);
        } else {
            update.insert(update.end(), {0x41, 0x00, 0x0B});
        }
        appendBody(update);
        section(10, p);
    }
    return out;
}

bool TryCreateDirectoryLink(const fs::path& linkPath,
                            const fs::path& targetPath) {
#if defined(_WIN32)
    const std::string command = "cmd.exe /c mklink /J \"" +
                                linkPath.string() + "\" \"" +
                                targetPath.string() + "\"";
    if (std::system(command.c_str()) != 0) return false;
    return fs::exists(linkPath);
#else
    std::error_code ec;
    fs::create_directory_symlink(targetPath, linkPath, ec);
    return !ec && fs::exists(linkPath);
#endif
}

struct TempPluginDir {
    fs::path root;
    TempPluginDir() {
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::temp_directory_path() /
               ("nova_plugin_manifest_" + std::to_string(stamp));
        fs::create_directories(root);
    }
    ~TempPluginDir() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

} // namespace

TEST(PluginSystemDynamic, LoadsExportedPluginFromDirectory) {
    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory(TEST_PLUGIN_DIR);

    const auto loaded = manager.GetLoadedPlugins();
    EXPECT_TRUE(HasLoadedPlugin(loaded, "TestPlugin"))
        << "TestPlugin not loaded from " << TEST_PLUGIN_DIR;
    // ABI negotiation (9.312): the stale-ABI DLL sits in the same folder
    // but must be rejected, so exactly one plugin is loaded.
    EXPECT_FALSE(HasLoadedPlugin(loaded, "StaleAbiPlugin"))
        << "an incompatible ABI version must never load";
    EXPECT_EQ(loaded.size(), 1u);

    bool menuFound = false;
    for (const MenuItem& item : manager.GetAllMenuItems()) {
        if (item.path == "Tools/TestPlugin") menuFound = true;
    }
    EXPECT_TRUE(menuFound) << "plugin menu item must be registered by OnLoad";

    manager.Shutdown();
    EXPECT_TRUE(manager.GetLoadedPlugins().empty());
    EXPECT_TRUE(manager.GetAllMenuItems().empty());
}

TEST(PluginSystemDynamic, MissingDirectoryIsSafe) {
    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory("this/dir/does/not/exist");
    EXPECT_TRUE(manager.GetLoadedPlugins().empty());
    manager.Shutdown();
}

TEST(PluginManifest, SemverConstraintsAndManifestValidation) {
    PluginSemVer version;
    ASSERT_TRUE(PluginSemVer::Parse("1.2.3", &version));
    EXPECT_EQ(version.ToString(), "1.2.3");
    EXPECT_TRUE(VersionSatisfies(version, ">=1.0.0 <2.0.0"));
    EXPECT_TRUE(VersionSatisfies(version, "^1.2.0"));
    EXPECT_TRUE(VersionSatisfies(version, "~1.2.3"));
    EXPECT_TRUE(VersionSatisfies(version, "1.2.3"));
    EXPECT_TRUE(VersionSatisfies(version, "*"));
    EXPECT_FALSE(VersionSatisfies(version, "^2.0.0"));
    EXPECT_FALSE(VersionSatisfies(version, "~1.2.4"));
    EXPECT_FALSE(VersionSatisfies(version, "<1.2.3"));
    std::string error;
    EXPECT_FALSE(VersionSatisfies(version, ">=nope", &error));
    EXPECT_FALSE(error.empty());

    PluginSemVer stable, prerelease;
    ASSERT_TRUE(PluginSemVer::Parse("1.0.0", &stable));
    ASSERT_TRUE(PluginSemVer::Parse("1.0.0-rc.1", &prerelease));
    EXPECT_GT(stable.Compare(prerelease), 0);
    EXPECT_LT(prerelease.Compare(stable), 0);

    PluginManifest manifest;
    ASSERT_TRUE(ParsePluginManifestJson(
        R"({"format":1,"id":"Acme.Tools","name":"Acme Tools","version":"1.4.0",
            "entry":"AcmeTools.dll","permissions":["editor.ui","scene.read"],
            "dependencies":[{"name":"Core","version":">=1.0.0 <2.0.0"}]})",
        &manifest, &error)) << error;
    EXPECT_EQ(manifest.id, "Acme.Tools");
    EXPECT_EQ(manifest.name, "Acme Tools");
    EXPECT_EQ(manifest.permissions.size(), 2u);
    ASSERT_EQ(manifest.dependencies.size(), 1u);
    EXPECT_EQ(manifest.dependencies[0].name, "Core");

    EXPECT_FALSE(ParsePluginManifestJson(
        R"({"format":1,"id":"Bad","version":"1.0","entry":"x.dll"})",
        &manifest, &error));
    EXPECT_FALSE(ParsePluginManifestJson(
        R"({"format":1,"id":"Bad","version":"1.0.0","entry":"x.dll",
            "permissions":["root.everything"]})",
        &manifest, &error));
    EXPECT_FALSE(ParsePluginManifestJson(
        R"({"format":1,"id":"Bad","version":"1.0.0","entry":"../escape.dll"})",
        &manifest, &error));

    // Wrong JSON field types must fail closed with diagnostics instead of
    // throwing type_error out of the manifest parser.
    for (const char* malformed : {
             R"({"format":"1","id":"Bad","version":"1.0.0","entry":"x.dll"})",
             R"({"format":1,"id":"Bad","name":123,"version":"1.0.0","entry":"x.dll"})",
             R"({"format":1,"id":"Bad","version":"1.0.0","entry":"x.dll","description":[]})",
             R"({"format":1,"id":"Bad","version":"1.0.0","entry":"x.dll","dependencies":[{"name":"Dep","version":5}]})",
             R"({"format":1,"id":"Bad","version":"1.0.0","entry":"x.dll","dependencies":[{"name":"Dep","optional":"yes"}]})",
         }) {
        error.clear();
        EXPECT_FALSE(ParsePluginManifestJson(malformed, &manifest, &error))
            << malformed;
        EXPECT_FALSE(error.empty()) << malformed;
    }
}

TEST(PluginManifest, DependenciesLoadInTopologicalOrderAndReportJson) {
    TempPluginDir temp;
    const fs::path baseDir = temp.root / "zz-base";
    fs::create_directories(baseDir);
    fs::copy_file(TEST_PLUGIN_FILE, baseDir / "TestPlugin.dll",
                  fs::copy_options::overwrite_existing);
    WriteText(baseDir / "plugin.json",
        R"({"format":1,"id":"TestPlugin","version":"1.0.0",
            "entry":"TestPlugin.dll","permissions":["editor.ui"]})");

    const fs::path appDir = temp.root / "00-app";
    fs::create_directories(appDir);
    fs::copy_file(TEST_DEPENDENT_PLUGIN_FILE,
                  appDir / "TestDependentPlugin.dll",
                  fs::copy_options::overwrite_existing);
    WriteText(appDir / "plugin.json",
        R"({"format":1,"id":"TestDependentPlugin","version":"1.2.0",
            "entry":"TestDependentPlugin.dll",
            "permissions":["editor.ui","scene.read"],
            "dependencies":[{"name":"TestPlugin","version":">=1.0.0 <2.0.0"}]})");

    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory(temp.root.string());
    const auto loaded = manager.GetLoadedPlugins();
    ASSERT_EQ(loaded.size(), 2u);
    ASSERT_EQ(loaded[0].name, "TestPlugin");
    ASSERT_EQ(loaded[1].name, "TestDependentPlugin");

    const auto records = manager.GetPluginRecords();
    const PluginRecord* base = FindRecord(records, "TestPlugin");
    const PluginRecord* app = FindRecord(records, "TestDependentPlugin");
    ASSERT_NE(base, nullptr);
    ASSERT_NE(app, nullptr);
    EXPECT_TRUE(base->IsLoaded());
    EXPECT_TRUE(app->IsLoaded());
    EXPECT_EQ(base->state, PluginLoadState::Loaded);
    EXPECT_EQ(app->state, PluginLoadState::Loaded);
    EXPECT_LT(base->loadOrder, app->loadOrder);
    EXPECT_GE(base->loadMicros, 0);
    EXPECT_EQ(app->manifest.permissions.size(), 2u);

    manager.Update(0.016f);
    const auto updatedRecords = manager.GetPluginRecords();
    const PluginRecord* updatedBase = FindRecord(updatedRecords, "TestPlugin");
    const PluginRecord* updatedApp =
        FindRecord(updatedRecords, "TestDependentPlugin");
    ASSERT_NE(updatedBase, nullptr);
    ASSERT_NE(updatedApp, nullptr);
    EXPECT_EQ(updatedBase->updateCalls, 1u);
    EXPECT_EQ(updatedApp->updateCalls, 1u);

    const fs::path reportPath = temp.root / "runtime-report.json";
    std::string error;
    ASSERT_TRUE(manager.WriteReportJson(reportPath.string(), &error)) << error;
    const std::string report = ReadText(reportPath);
    EXPECT_NE(report.find("\"TestDependentPlugin\""), std::string::npos);
    EXPECT_NE(report.find("\"state\": \"loaded\""), std::string::npos);
    EXPECT_NE(report.find("\"editor.ui\""), std::string::npos);
    EXPECT_NE(report.find("\"updateCalls\": 1"), std::string::npos);
    EXPECT_NE(report.find("\"enabled\": true"), std::string::npos);
    EXPECT_NE(report.find("\"running\": true"), std::string::npos);

    manager.Shutdown();
    EXPECT_TRUE(manager.GetPluginRecords().empty());
}

TEST(PluginManifest, FaultsAreRecordedWithStatesAndDiagnostics) {
    TempPluginDir temp;
    const std::string baseManifest = R"({"format":1,"id":"%ID%","version":"%VERSION%","entry":"%ENTRY%"%EXTRA%})";
    auto manifest = [&](const std::string& id, const std::string& entry,
                        const std::string& extra,
                        const std::string& version = "1.0.0") {
        std::string text = baseManifest;
        auto replace = [&](const std::string& token, const std::string& value) {
            const auto pos = text.find(token);
            if (pos != std::string::npos) text.replace(pos, token.size(), value);
        };
        replace("%ID%", id);
        replace("%ENTRY%", entry);
        replace("%EXTRA%", extra);
        replace("%VERSION%", version);
        return text;
    };

    // Invalid semver -> rejected manifest.
    WriteText(temp.root / "a-bad" / "plugin.json", manifest(
        "BadVersion", "TestPlugin.dll", "", "1.0"));
    // Missing entry library -> rejected entry.
    WriteText(temp.root / "b-missing-entry" / "plugin.json", manifest(
        "MissingEntry", "missing.dll", ""));
    // Unknown permission -> rejected manifest.
    WriteText(temp.root / "c-permission" / "plugin.json", manifest(
        "BadPermission", "TestPlugin.dll",
        R"(,"permissions":["root.everything"])"));
    // Missing dependency -> rejected missing dependency.
    {
        const auto dir = temp.root / "d-missing-dep";
        fs::create_directories(dir);
        fs::copy_file(TEST_PLUGIN_FILE, dir / "TestPlugin.dll",
                      fs::copy_options::overwrite_existing);
        WriteText(dir / "plugin.json", manifest(
            "MissingDep", "TestPlugin.dll",
            R"json(,"dependencies":[{"name":"DoesNotExist","version":">=1.0.0"}])json"));
    }
    // Mutual cycle -> both rejected cycle.
    for (const auto& [dirName, id, other] :
         std::vector<std::tuple<std::string, std::string, std::string>>{
             {"e-cycle-a", "CycleA", "CycleB"},
             {"f-cycle-b", "CycleB", "CycleA"}}) {
        const auto dir = temp.root / dirName;
        fs::create_directories(dir);
        fs::copy_file(TEST_PLUGIN_FILE, dir / "TestPlugin.dll",
                      fs::copy_options::overwrite_existing);
        WriteText(dir / "plugin.json", manifest(
            id, "TestPlugin.dll",
            R"json(,"dependencies":[")json" + other + R"json("])json"));
    }
    // Metadata name mismatch -> rejected metadata during load.
    {
        const auto dir = temp.root / "g-mismatch";
        fs::create_directories(dir);
        fs::copy_file(TEST_PLUGIN_FILE, dir / "TestPlugin.dll",
                      fs::copy_options::overwrite_existing);
        WriteText(dir / "plugin.json", manifest(
            "WrongName", "TestPlugin.dll", ""));
    }
    // A dependent of a plugin that fails during load must be rejected too.
    {
        const auto dir = temp.root / "h-dep-mismatch";
        fs::create_directories(dir);
        fs::copy_file(TEST_PLUGIN_FILE, dir / "TestPlugin.dll",
                      fs::copy_options::overwrite_existing);
        WriteText(dir / "plugin.json", manifest(
            "DependsOnMismatch", "TestPlugin.dll",
            R"json(,"dependencies":["WrongName"])json"));
    }

    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory(temp.root.string());
    EXPECT_TRUE(manager.GetLoadedPlugins().empty());
    const auto records = manager.GetPluginRecords();
    ASSERT_EQ(records.size(), 8u);
    for (const auto& record : records) {
        EXPECT_NE(record.state, PluginLoadState::Loaded)
            << record.manifest.id;
    }
    auto stateOf = [&](const std::string& id) {
        const auto* record = FindRecord(records, id);
        return record ? record->state : PluginLoadState::Discovered;
    };
    EXPECT_EQ(stateOf("BadVersion"), PluginLoadState::RejectedManifest);
    EXPECT_EQ(stateOf("MissingEntry"), PluginLoadState::RejectedEntry);
    EXPECT_EQ(stateOf("BadPermission"), PluginLoadState::RejectedManifest);
    EXPECT_EQ(stateOf("MissingDep"),
              PluginLoadState::RejectedMissingDependency);
    EXPECT_EQ(stateOf("CycleA"), PluginLoadState::RejectedCycle);
    EXPECT_EQ(stateOf("CycleB"), PluginLoadState::RejectedCycle);
    EXPECT_EQ(stateOf("WrongName"), PluginLoadState::RejectedMetadata);
    EXPECT_EQ(stateOf("DependsOnMismatch"),
              PluginLoadState::RejectedMissingDependency);
    manager.Shutdown();
}

TEST(PluginManifest, OptionalDependenciesDoNotBlockMismatchedOrMissingTargets) {
    TempPluginDir temp;
    const fs::path targetDir = temp.root / "a-target";
    fs::create_directories(targetDir);
    fs::copy_file(TEST_PLUGIN_FILE, targetDir / "TestPlugin.dll",
                  fs::copy_options::overwrite_existing);
    WriteText(targetDir / "plugin.json",
        R"({"format":1,"id":"TestPlugin","version":"1.0.0",
            "entry":"TestPlugin.dll"})");

    const fs::path dependentDir = temp.root / "b-dependent";
    fs::create_directories(dependentDir);
    fs::copy_file(TEST_DEPENDENT_PLUGIN_FILE,
                  dependentDir / "TestDependentPlugin.dll",
                  fs::copy_options::overwrite_existing);
    WriteText(dependentDir / "plugin.json",
        R"({"format":1,"id":"TestDependentPlugin","version":"1.2.0",
            "entry":"TestDependentPlugin.dll",
            "dependencies":[
              {"name":"TestPlugin","version":">=2.0.0","optional":true},
              {"name":"NoSuchPlugin","optional":true}
            ]})");

    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory(temp.root.string());
    const auto records = manager.GetPluginRecords();
    const PluginRecord* target = FindRecord(records, "TestPlugin");
    const PluginRecord* dependent = FindRecord(records, "TestDependentPlugin");
    ASSERT_NE(target, nullptr);
    ASSERT_NE(dependent, nullptr);
    EXPECT_EQ(target->state, PluginLoadState::Loaded);
    EXPECT_EQ(dependent->state, PluginLoadState::Loaded);
    EXPECT_TRUE(HasLoadedPlugin(manager.GetLoadedPlugins(),
                                "TestDependentPlugin"));
    manager.Shutdown();
}

TEST(ScriptPluginHostTest, OptionalDependenciesIgnoreMismatchAndMissingTargets) {
    TempPluginDir temp;
    auto writeScript = [&](const std::string& dirName,
                           const std::string& id,
                           const std::string& version,
                           const std::string& extra = "") {
        const fs::path dir = temp.root / dirName;
        WriteText(dir / (id + ".lua"), "return 1\n");
        WriteText(dir / "plugin.json",
            "{\"format\":1,\"kind\":\"script\",\"id\":\"" + id +
                "\",\"version\":\"" + version + "\",\"entry\":\"" + id +
                ".lua\"" + extra + "}");
    };
    writeScript("a-script-base", "ScriptBase", "1.0.0");
    writeScript("b-script-optional", "ScriptOptional", "1.0.0",
        ",\"dependencies\":["
        "{\"name\":\"ScriptBase\",\"version\":\">=2.0.0\",\"optional\":true},"
        "{\"name\":\"NoSuchScript\",\"optional\":true}]");

    auto writeWasm = [&](const std::string& dirName,
                         const std::string& id,
                         const std::string& version,
                         const std::string& extra = "") {
        const fs::path dir = temp.root / dirName;
        const auto bytes = MakeWasmPluginBytes(0);
        WriteText(dir / (id + ".wasm"),
                  std::string(bytes.begin(), bytes.end()));
        WriteText(dir / "plugin.json",
            "{\"format\":1,\"kind\":\"wasm\",\"id\":\"" + id +
                "\",\"version\":\"" + version + "\",\"entry\":\"" + id +
                ".wasm\"" + extra + "}");
    };
    writeWasm("c-wasm-base", "WasmBase", "1.0.0");
    writeWasm("d-wasm-optional", "WasmOptional", "1.0.0",
        ",\"dependencies\":["
        "{\"name\":\"WasmBase\",\"version\":\">=2.0.0\",\"optional\":true},"
        "{\"name\":\"NoSuchWasm\",\"optional\":true}]");

    LuaScriptPluginHost luaHost;
    luaHost.LoadFromDirectory(temp.root.string());
    auto* luaOptional = luaHost.FindRecord("ScriptOptional");
    ASSERT_NE(luaOptional, nullptr);
    EXPECT_EQ(luaOptional->record.state, PluginLoadState::Loaded);
    EXPECT_TRUE(luaOptional->enabled);
    EXPECT_TRUE(luaOptional->running);
    luaHost.Shutdown();

    Engine::Scripting::WasmScriptPluginHost wasmHost;
    wasmHost.LoadFromDirectory(temp.root.string());
    auto* wasmOptional = wasmHost.FindRecord("WasmOptional");
    ASSERT_NE(wasmOptional, nullptr);
    EXPECT_EQ(wasmOptional->record.state, PluginLoadState::Loaded);
    EXPECT_TRUE(wasmOptional->enabled);
    EXPECT_TRUE(wasmOptional->running);
    wasmHost.Shutdown();
}

TEST(PluginManifest, EditorManagedLoadRequiresExplicitNativePermissionAndSkipsLooseLibraries) {
    PluginManager& manager = PluginManager::Get();
    {
        TempPluginDir loose;
        fs::copy_file(TEST_PLUGIN_FILE, loose.root / "LooseTestPlugin.dll",
                      fs::copy_options::overwrite_existing);
        ASSERT_TRUE(manager.Init());
        manager.LoadPluginsFromDirectory(loose.root.string(), true);
        EXPECT_TRUE(manager.GetLoadedPlugins().empty());
        EXPECT_TRUE(manager.GetPluginRecords().empty());
        manager.Shutdown();
    }

    TempPluginDir temp;
    const fs::path allowedDir = temp.root / "a-allowed";
    fs::create_directories(allowedDir);
    fs::copy_file(TEST_PLUGIN_FILE, allowedDir / "TestPlugin.dll",
                  fs::copy_options::overwrite_existing);
    WriteText(allowedDir / "plugin.json",
        R"({"format":1,"kind":"native","id":"TestPlugin","version":"1.0.0",
            "entry":"TestPlugin.dll","permissions":["native.load"]})");

    const fs::path deniedDir = temp.root / "b-denied";
    fs::create_directories(deniedDir);
    fs::copy_file(TEST_PLUGIN_FILE, deniedDir / "DeniedNative.dll",
                  fs::copy_options::overwrite_existing);
    WriteText(deniedDir / "plugin.json",
        R"({"format":1,"kind":"native","id":"DeniedNative","version":"1.0.0",
            "entry":"DeniedNative.dll"})");
    fs::copy_file(TEST_PLUGIN_FILE, temp.root / "LooseRoot.dll",
                  fs::copy_options::overwrite_existing);

    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory(temp.root.string(), true);
    const auto records = manager.GetPluginRecords();
    ASSERT_EQ(records.size(), 2u);
    const PluginRecord* allowed = FindRecord(records, "TestPlugin");
    const PluginRecord* denied = FindRecord(records, "DeniedNative");
    ASSERT_NE(allowed, nullptr);
    ASSERT_NE(denied, nullptr);
    EXPECT_EQ(allowed->state, PluginLoadState::Loaded);
    EXPECT_EQ(denied->state, PluginLoadState::RejectedManifest);
    EXPECT_NE(denied->diagnostic.find("native.load"),
              std::string::npos);
    EXPECT_TRUE(HasLoadedPlugin(manager.GetLoadedPlugins(), "TestPlugin"));
    EXPECT_EQ(manager.GetLoadedPlugins().size(), 1u);
    manager.Shutdown();
}

TEST(LuaScriptPluginHostTest, LoadsDependencyDagHotReloadsAndTogglesEnabled) {
    TempPluginDir temp;
    auto writeScriptPlugin = [&](const std::string& dirName,
                                 const std::string& id,
                                 const std::string& version,
                                 const std::string& entry,
                                 const std::string& script,
                                 const std::string& extra = "") {
        const fs::path dir = temp.root / dirName;
        WriteText(dir / entry, script);
        WriteText(dir / "plugin.json",
            "{\"format\":1,\"kind\":\"script\",\"id\":\"" + id +
                "\",\"version\":\"" + version + "\",\"entry\":\"" + entry +
                "\"" + extra + "}");
    };
    writeScriptPlugin("zz-base", "Base", "1.0.0", "base.lua",
        "function OnCreate() base_created = true end\n"
        "function OnUpdate(dt) base_runs = (base_runs or 0) + 1 end\n");
    writeScriptPlugin("aa-app", "App", "1.0.0", "app.lua",
        "function OnUpdate(dt) app_runs = (app_runs or 0) + 1 end\n",
        ",\"dependencies\":[{\"name\":\"Base\",\"version\":\"^1.0.0\"}],"
        "\"permissions\":[\"editor.ui\"]");
    writeScriptPlugin("hot", "Hot", "1.0.0", "plugin.lua",
        "_PERSIST = _PERSIST or { runs = 0 }\n"
        "function OnCreate() created = (created or 0) + 1 end\n"
        "function OnUpdate(dt)\n"
        "  _PERSIST.runs = (_PERSIST.runs or 0) + 1\n"
        "end\n");
    // Native and WASM manifests in the same directory must be ignored by the
    // Lua script host.
    WriteText(temp.root / "native" / "plugin.json",
        R"({"format":1,"id":"NativeOnly","version":"1.0.0","entry":"x.dll"})");
    WriteText(temp.root / "wasm" / "plugin.json",
        R"({"format":1,"kind":"wasm","id":"WasmOnly","version":"1.0.0","entry":"x.wasm"})");

    LuaScriptPluginHost host;
    host.LoadFromDirectory(temp.root.string());
    const auto records = host.GetRecords();
    ASSERT_EQ(records.size(), 3u);
    const auto find = [&](const std::string& id)
        -> const LuaScriptPluginHost::ScriptPluginRecord* {
        for (const auto& record : records)
            if (record.record.manifest.id == id) return &record;
        return nullptr;
    };
    const auto* base = find("Base");
    const auto* app = find("App");
    const auto* hot = find("Hot");
    ASSERT_NE(base, nullptr);
    ASSERT_NE(app, nullptr);
    ASSERT_NE(hot, nullptr);
    EXPECT_EQ(base->record.state, PluginLoadState::Loaded);
    EXPECT_EQ(app->record.state, PluginLoadState::Loaded);
    EXPECT_EQ(hot->record.state, PluginLoadState::Loaded);
    EXPECT_LT(base->record.loadOrder, app->record.loadOrder);
    EXPECT_EQ(app->record.manifest.kind, PluginManifestKind::Script);
    EXPECT_EQ(app->record.manifest.permissions.size(), 1u);
    EXPECT_TRUE(base->enabled);
    EXPECT_TRUE(base->running);

    host.Update(0.016f);
    auto* hotInstance = host.GetInstance("Hot");
    ASSERT_NE(hotInstance, nullptr);
    ASSERT_TRUE(hotInstance->Execute("assert(_PERSIST.runs == 1, 'r=' .. tostring(_PERSIST.runs))"));
    EXPECT_EQ(hotInstance->GetEngine()->GetGlobalInt("created"), 1);
    EXPECT_EQ(host.FindRecord("Base")->updateCalls, 1u);

    // Hot reload: new body, persisted table retained.
    WriteText(temp.root / "hot" / "plugin.lua",
        "_PERSIST = _PERSIST or { runs = 0 }\n"
        "function OnCreate() created = (created or 0) + 1 end\n"
        "function OnUpdate(dt)\n"
        "  _PERSIST.runs = (_PERSIST.runs or 0) + 10\n"
        "end\n");
    std::string error;
    ASSERT_TRUE(host.ReloadPlugin("Hot", &error)) << error;
    host.Update(0.016f);
    EXPECT_EQ(host.FindRecord("Hot")->reloadCount, 1u);
    hotInstance = host.GetInstance("Hot");
    ASSERT_NE(hotInstance, nullptr);
    ASSERT_TRUE(hotInstance->Execute("assert(_PERSIST.runs == 11, 'r=' .. tostring(_PERSIST.runs))"));

    // Disable stops lifecycle calls but keeps the record; enable restarts the VM.
    ASSERT_TRUE(host.SetEnabled("Hot", false, &error)) << error;
    EXPECT_EQ(host.GetInstance("Hot"), nullptr);
    host.Update(0.016f);
    ASSERT_TRUE(host.SetEnabled("Hot", true, &error)) << error;
    hotInstance = host.GetInstance("Hot");
    ASSERT_NE(hotInstance, nullptr);
    host.Update(0.016f);
    // Disabling tears the isolated VM down; enabling starts a fresh VM whose
    // persisted table begins at zero (a reload keeps _PERSIST in-VM).
    ASSERT_TRUE(hotInstance->Execute("assert(_PERSIST.runs == 10)"));

    // A failed reload must tear the instance down and disable the record so
    // SetEnabled(true) can recover from the restored file.
    WriteText(temp.root / "hot" / "plugin.lua",
        "function broken( end end\n");
    EXPECT_FALSE(host.ReloadPlugin("Hot", &error));
    auto* hotRecord = host.FindRecord("Hot");
    ASSERT_NE(hotRecord, nullptr);
    EXPECT_EQ(hotRecord->record.state, PluginLoadState::LoadFailed);
    EXPECT_FALSE(hotRecord->enabled);
    EXPECT_FALSE(hotRecord->running);
    EXPECT_EQ(host.GetInstance("Hot"), nullptr);
    WriteText(temp.root / "hot" / "plugin.lua",
        "_PERSIST = _PERSIST or { runs = 0 }\n"
        "function OnCreate() created = (created or 0) + 1 end\n"
        "function OnUpdate(dt)\n"
        "  _PERSIST.runs = (_PERSIST.runs or 0) + 10\n"
        "end\n");
    ASSERT_TRUE(host.SetEnabled("Hot", true, &error)) << error;
    EXPECT_TRUE(hotRecord->enabled);
    EXPECT_TRUE(hotRecord->running);
    EXPECT_EQ(hotRecord->record.state, PluginLoadState::Loaded);
    hotInstance = host.GetInstance("Hot");
    ASSERT_NE(hotInstance, nullptr);
    host.Update(0.016f);
    ASSERT_TRUE(hotInstance->Execute("assert(_PERSIST.runs == 10)"));

    const fs::path reportPath = temp.root / "runtime-report.json";
    ASSERT_TRUE(host.WriteReportJson(reportPath.string(), &error)) << error;
    const std::string report = ReadText(reportPath);
    EXPECT_NE(report.find("\"kind\": \"script\""), std::string::npos);
    EXPECT_NE(report.find("\"Hot\""), std::string::npos);
    EXPECT_NE(report.find("\"reloadCount\": 1"), std::string::npos);
    host.Shutdown();
    EXPECT_TRUE(host.GetRecords().empty());
}

TEST(LuaScriptPluginHostTest, FaultsAreRecordedAndBudgetIsolationKeepsOtherPluginsRunning) {
    TempPluginDir temp;
    auto writeScript = [&](const std::string& dirName, const std::string& id,
                           const std::string& entry, const std::string& body,
                           const std::string& extra = "") {
        const fs::path dir = temp.root / dirName;
        WriteText(dir / entry, body);
        WriteText(dir / "plugin.json",
            "{\"format\":1,\"kind\":\"script\",\"id\":\"" + id +
                "\",\"version\":\"1.0.0\",\"entry\":\"" + entry + "\"" +
                extra + "}");
    };
    writeScript("a-good", "Good", "good.lua",
        "function OnUpdate(dt) good_updates = (good_updates or 0) + 1 end\n");
    writeScript("b-broken", "Broken", "broken.lua",
        "function broken( end end\n");
    writeScript("c-loop", "Loop", "loop.lua",
        "function OnUpdate(dt) while true do end end\n");
    writeScript("d-entry", "MissingEntry", "missing.lua", "",
        "");
    // Remove the entry file to force RejectedEntry.
    fs::remove(temp.root / "d-entry" / "missing.lua");
    writeScript("e-dep", "MissingDep", "dep.lua", "return 1\n",
        ",\"dependencies\":[{\"name\":\"DoesNotExist\",\"version\":\">=1.0.0\"}]");
    writeScript("f-cycle-a", "CycleA", "a.lua", "return 1\n",
        ",\"dependencies\":[\"CycleB\"]");
    writeScript("g-cycle-b", "CycleB", "b.lua", "return 1\n",
        ",\"dependencies\":[\"CycleA\"]");
    writeScript("h-bad-entry", "BadEntryKind", "bad.txt", "return 1\n");
    writeScript("i-dep-broken", "DependsOnBroken", "depbroken.lua",
        "function OnUpdate(dt) end\n", ",\"dependencies\":[\"Broken\"]");
    writeScript("j-dep-rejected", "DependsOnRejected", "deprej.lua",
        "return 1\n", ",\"dependencies\":[\"MissingEntry\"]");

    LuaScriptPluginHost::Config config;
    config.instructionBudget = 30000;
    config.memoryLimitBytes = 4u * 1024u * 1024u;
    config.gcStepBudgetKb = 8;
    LuaScriptPluginHost host(config);
    host.LoadFromDirectory(temp.root.string());
    const auto records = host.GetRecords();
    auto stateOf = [&](const std::string& id) {
        for (const auto& record : records)
            if (record.record.manifest.id == id)
                return record.record.state;
        return PluginLoadState::Discovered;
    };
    EXPECT_EQ(stateOf("Good"), PluginLoadState::Loaded);
    EXPECT_EQ(stateOf("Broken"), PluginLoadState::LoadFailed);
    EXPECT_EQ(stateOf("Loop"), PluginLoadState::Loaded);
    EXPECT_EQ(stateOf("MissingEntry"), PluginLoadState::RejectedEntry);
    EXPECT_EQ(stateOf("MissingDep"),
              PluginLoadState::RejectedMissingDependency);
    EXPECT_EQ(stateOf("CycleA"), PluginLoadState::RejectedCycle);
    EXPECT_EQ(stateOf("CycleB"), PluginLoadState::RejectedCycle);
    EXPECT_EQ(stateOf("BadEntryKind"), PluginLoadState::RejectedManifest);
    EXPECT_EQ(stateOf("DependsOnBroken"),
              PluginLoadState::RejectedMissingDependency);
    EXPECT_EQ(stateOf("DependsOnRejected"),
              PluginLoadState::RejectedMissingDependency);
    EXPECT_EQ(host.GetInstance("DependsOnBroken"), nullptr);
    EXPECT_EQ(host.GetInstance("DependsOnRejected"), nullptr);

    const auto started = std::chrono::steady_clock::now();
    host.Update(0.016f);
    const double elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    EXPECT_LT(elapsedMs, 2000.0);
    const auto* loop = host.FindRecord("Loop");
    ASSERT_NE(loop, nullptr);
    EXPECT_NE(loop->record.diagnostic.find("budget"),
              std::string::npos);
    auto* good = host.GetInstance("Good");
    ASSERT_NE(good, nullptr);
    EXPECT_EQ(good->GetEngine()->GetGlobalInt("good_updates"), 1);
    EXPECT_TRUE(good->IsValid());
    host.Shutdown();
}

TEST(WasmScriptPluginHostTest, LoadsDagReloadsTogglesAndWritesReport) {
    TempPluginDir temp;
    auto writeWasmPlugin = [&](const std::string& dirName,
                               const std::string& id,
                               const std::string& version,
                               const std::string& entry,
                               const std::vector<uint8_t>& bytes,
                               const std::string& extra = "") {
        const fs::path dir = temp.root / dirName;
        WriteText(dir / entry, std::string(bytes.begin(), bytes.end()));
        WriteText(dir / "plugin.json",
            "{\"format\":1,\"kind\":\"wasm\",\"id\":\"" + id +
                "\",\"version\":\"" + version + "\",\"entry\":\"" + entry +
                "\"" + extra + "}");
    };
    writeWasmPlugin("zz-base", "Base", "1.0.0", "base.wasm",
                    MakeWasmPluginBytes(0));
    writeWasmPlugin("aa-app", "App", "1.0.0", "app.wasm",
                    MakeWasmPluginBytes(0),
                    ",\"dependencies\":[{\"name\":\"Base\",\"version\":\"^1.0.0\"}],"
                    "\"permissions\":[\"render.pass\"]");
    writeWasmPlugin("hot", "Hot", "1.0.0", "plugin.wasm",
                    MakeWasmPluginBytes(0));
    // Native and Lua manifests are ignored by the WASM host.
    WriteText(temp.root / "native" / "plugin.json",
        R"({"format":1,"id":"NativeOnly","version":"1.0.0","entry":"x.dll"})");
    WriteText(temp.root / "lua" / "plugin.json",
        R"({"format":1,"kind":"script","id":"LuaOnly","version":"1.0.0","entry":"x.lua"})");

    Engine::Scripting::WasmScriptPluginHost host;
    host.LoadFromDirectory(temp.root.string());
    const auto records = host.GetRecords();
    ASSERT_EQ(records.size(), 3u);
    auto find = [&](const std::string& id) {
        for (const auto& record : records)
            if (record.record.manifest.id == id) return record;
        return Engine::Scripting::WasmScriptPluginHost::ScriptPluginRecord{};
    };
    const auto base = find("Base");
    const auto app = find("App");
    EXPECT_EQ(base.record.state, PluginLoadState::Loaded);
    EXPECT_EQ(app.record.state, PluginLoadState::Loaded);
    EXPECT_LT(base.record.loadOrder, app.record.loadOrder);
    EXPECT_EQ(app.record.manifest.kind, PluginManifestKind::Wasm);
    EXPECT_EQ(app.record.manifest.permissions.size(), 1u);

    host.Update(0.016f);
    EXPECT_EQ(host.FindRecord("Base")->updateCalls, 1u);
    EXPECT_EQ(host.FindRecord("App")->updateCalls, 1u);

    const auto hotBytes = MakeWasmPluginBytes(0);
    WriteText(temp.root / "hot" / "plugin.wasm",
              std::string(hotBytes.begin(), hotBytes.end()));
    std::string error;
    ASSERT_TRUE(host.ReloadPlugin("Hot", &error)) << error;
    EXPECT_EQ(host.FindRecord("Hot")->reloadCount, 1u);
    host.Update(0.016f);
    EXPECT_EQ(host.FindRecord("Hot")->updateCalls, 2u);

    ASSERT_TRUE(host.SetEnabled("Hot", false, &error)) << error;
    EXPECT_EQ(host.GetInstance("Hot"), nullptr);
    host.Update(0.016f);
    EXPECT_EQ(host.FindRecord("Hot")->updateCalls, 2u);
    ASSERT_TRUE(host.SetEnabled("Hot", true, &error)) << error;
    ASSERT_NE(host.GetInstance("Hot"), nullptr);

    // A reload whose OnCreate fails must tear the half-started instance down
    // and mark the plugin disabled so SetEnabled(true) can recover it.
    const auto failingBytes = MakeWasmPluginBytes(0, 9);
    WriteText(temp.root / "hot" / "plugin.wasm",
              std::string(failingBytes.begin(), failingBytes.end()));
    EXPECT_FALSE(host.ReloadPlugin("Hot", &error));
    EXPECT_NE(error.find("OnCreate"), std::string::npos) << error;
    auto* hotRecord = host.FindRecord("Hot");
    ASSERT_NE(hotRecord, nullptr);
    EXPECT_EQ(hotRecord->record.state, PluginLoadState::LoadFailed);
    EXPECT_FALSE(hotRecord->enabled);
    EXPECT_FALSE(hotRecord->running);
    EXPECT_EQ(host.GetInstance("Hot"), nullptr);
    WriteText(temp.root / "hot" / "plugin.wasm",
              std::string(hotBytes.begin(), hotBytes.end()));
    ASSERT_TRUE(host.SetEnabled("Hot", true, &error)) << error;
    EXPECT_TRUE(hotRecord->enabled);
    EXPECT_TRUE(hotRecord->running);
    EXPECT_EQ(hotRecord->record.state, PluginLoadState::Loaded);
    ASSERT_NE(host.GetInstance("Hot"), nullptr);
    host.Update(0.016f);
    EXPECT_EQ(hotRecord->updateCalls, 3u);

    const fs::path reportPath = temp.root / "runtime-report.json";
    ASSERT_TRUE(host.WriteReportJson(reportPath.string(), &error)) << error;
    const std::string report = ReadText(reportPath);
    EXPECT_NE(report.find("\"kind\": \"wasm\""), std::string::npos);
    EXPECT_NE(report.find("\"reloadCount\": 1"), std::string::npos);
    EXPECT_NE(report.find("\"App\""), std::string::npos);
    host.Shutdown();
    EXPECT_TRUE(host.GetRecords().empty());
}

TEST(WasmScriptPluginHostTest, FaultsAreRecordedAndBudgetIsolated) {
    TempPluginDir temp;
    auto write = [&](const std::string& dirName, const std::string& id,
                     const std::string& entry,
                     const std::vector<uint8_t>& bytes,
                     const std::string& extra = "") {
        const fs::path dir = temp.root / dirName;
        WriteText(dir / entry, std::string(bytes.begin(), bytes.end()));
        WriteText(dir / "plugin.json",
            "{\"format\":1,\"kind\":\"wasm\",\"id\":\"" + id +
                "\",\"version\":\"1.0.0\",\"entry\":\"" + entry + "\"" +
                extra + "}");
    };
    write("a-good", "Good", "good.wasm", MakeWasmPluginBytes(0));
    {
        const fs::path dir = temp.root / "b-broken";
        WriteText(dir / "broken.wasm", "not wasm");
        WriteText(dir / "plugin.json",
            R"({"format":1,"kind":"wasm","id":"Broken","version":"1.0.0","entry":"broken.wasm"})");
    }
    write("c-loop", "Loop", "loop.wasm", MakeWasmPluginBytes(1));
    {
        const fs::path dir = temp.root / "d-entry";
        WriteText(dir / "plugin.json",
            R"({"format":1,"kind":"wasm","id":"MissingEntry","version":"1.0.0","entry":"missing.wasm"})");
    }
    write("e-dep", "MissingDep", "dep.wasm", MakeWasmPluginBytes(0),
          ",\"dependencies\":[{\"name\":\"DoesNotExist\",\"version\":\">=1.0.0\"}]");
    write("f-cycle-a", "CycleA", "a.wasm", MakeWasmPluginBytes(0),
          ",\"dependencies\":[\"CycleB\"]");
    write("g-cycle-b", "CycleB", "b.wasm", MakeWasmPluginBytes(0),
          ",\"dependencies\":[\"CycleA\"]");
    write("h-bad-entry", "BadEntryKind", "bad.txt", MakeWasmPluginBytes(0));
    write("i-dep-broken", "DependsOnBroken", "depbroken.wasm",
          MakeWasmPluginBytes(0), ",\"dependencies\":[\"Broken\"]");
    write("j-dep-rejected", "DependsOnRejected", "deprej.wasm",
          MakeWasmPluginBytes(0), ",\"dependencies\":[\"MissingEntry\"]");
    write("k-bad-types", "BadTypes", "badtypes.wasm", MakeWasmPluginBytes(0));
    WriteText(temp.root / "k-bad-types" / "plugin.json",
        R"({"format":1,"kind":"wasm","id":"BadTypes","name":123,"version":"1.0.0","entry":"badtypes.wasm"})");

    Engine::Scripting::WasmScriptPluginHost::Config config;
    config.instructionFuel = 30000;
    Engine::Scripting::WasmScriptPluginHost host(config);
    host.LoadFromDirectory(temp.root.string());
    const auto records = host.GetRecords();
    auto stateOf = [&](const std::string& id) {
        for (const auto& record : records)
            if (record.record.manifest.id == id)
                return record.record.state;
        return PluginLoadState::Discovered;
    };
    EXPECT_EQ(stateOf("Good"), PluginLoadState::Loaded);
    EXPECT_EQ(stateOf("Broken"), PluginLoadState::LoadFailed);
    EXPECT_EQ(stateOf("Loop"), PluginLoadState::Loaded);
    EXPECT_EQ(stateOf("MissingEntry"), PluginLoadState::RejectedEntry);
    EXPECT_EQ(stateOf("MissingDep"),
              PluginLoadState::RejectedMissingDependency);
    EXPECT_EQ(stateOf("CycleA"), PluginLoadState::RejectedCycle);
    EXPECT_EQ(stateOf("CycleB"), PluginLoadState::RejectedCycle);
    EXPECT_EQ(stateOf("BadEntryKind"), PluginLoadState::RejectedManifest);
    EXPECT_EQ(stateOf("DependsOnBroken"),
              PluginLoadState::RejectedMissingDependency);
    EXPECT_EQ(stateOf("DependsOnRejected"),
              PluginLoadState::RejectedMissingDependency);
    EXPECT_EQ(stateOf("BadTypes"), PluginLoadState::RejectedManifest);
    EXPECT_EQ(host.GetInstance("DependsOnBroken"), nullptr);
    EXPECT_EQ(host.GetInstance("DependsOnRejected"), nullptr);

    const auto started = std::chrono::steady_clock::now();
    host.Update(0.016f);
    const double elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    EXPECT_LT(elapsedMs, 2000.0);
    const auto* loop = host.FindRecord("Loop");
    ASSERT_NE(loop, nullptr);
    EXPECT_TRUE(loop->record.diagnostic.find("FuelExceeded") !=
                    std::string::npos ||
                loop->record.diagnostic.find("instruction") !=
                    std::string::npos)
        << loop->record.diagnostic;
    EXPECT_EQ(host.FindRecord("Good")->updateCalls, 1u);
    EXPECT_TRUE(host.GetInstance("Good") != nullptr);
    EXPECT_TRUE(host.GetInstance("Good")->IsValid());
    host.Shutdown();
}

TEST(WasmScriptPluginHostTest, ConfigForwardsSeedAndWasiPolicy) {
    TempPluginDir temp;
    const fs::path dir = temp.root / "configured";
    const auto bytes = MakeWasmPluginBytes(0);
    WriteText(dir / "configured.wasm",
              std::string(bytes.begin(), bytes.end()));
    WriteText(dir / "plugin.json",
        R"({"format":1,"kind":"wasm","id":"Configured","version":"1.0.0","entry":"configured.wasm"})");

    Engine::Scripting::WasmScriptPluginHost::Config config;
    config.memoryLimitBytes = 8u * 1024u * 1024u;
    config.instructionFuel = 123456;
    config.stackBytes = 32u * 1024u;
    config.maxModuleBytes = 1024u * 1024u;
    config.randomSeed = 0x123456789ABCDEF0ull;
    config.enableWasi = true;
    config.wasiPreopenDir = temp.root.string();
    config.enableWasiNetwork = true;
    config.wasiAddrPool = {"127.0.0.1/32"};
    config.wasiNsLookup = {"localhost"};

    Engine::Scripting::WasmScriptPluginHost host(config);
    host.LoadFromDirectory(temp.root.string());
    auto* instance = host.GetInstance("Configured");
    ASSERT_NE(instance, nullptr);
    const auto& forwarded = instance->GetConfig();
    EXPECT_EQ(forwarded.memoryLimitBytes, config.memoryLimitBytes);
    EXPECT_EQ(forwarded.instructionFuel, config.instructionFuel);
    EXPECT_EQ(forwarded.stackBytes, config.stackBytes);
    EXPECT_EQ(forwarded.maxModuleBytes, config.maxModuleBytes);
    EXPECT_EQ(forwarded.randomSeed, config.randomSeed);
    EXPECT_TRUE(forwarded.enableWasi);
    EXPECT_EQ(forwarded.wasiPreopenDir, config.wasiPreopenDir);
    EXPECT_TRUE(forwarded.enableWasiNetwork);
    EXPECT_EQ(forwarded.wasiAddrPool, config.wasiAddrPool);
    EXPECT_EQ(forwarded.wasiNsLookup, config.wasiNsLookup);
    EXPECT_EQ(forwarded.pluginId, "Configured");
    EXPECT_EQ(forwarded.pluginVersion, "1.0.0");
    auto* runtime = instance->GetRuntime();
    ASSERT_NE(runtime, nullptr);
    EXPECT_EQ(runtime->Config().randomSeed, config.randomSeed);
    EXPECT_TRUE(runtime->Config().enableWasiNetwork);
    EXPECT_EQ(runtime->Config().wasiAddrPool, config.wasiAddrPool);
    EXPECT_EQ(runtime->Config().wasiNsLookup, config.wasiNsLookup);
    host.Shutdown();
}

TEST(LuaScriptPluginHostTest, ConfigForwardsSeedAndCoroutineLimits) {
    TempPluginDir temp;
    const fs::path dir = temp.root / "configured";
    const std::string script =
        "seed_sample = Engine.random(1, 1000000)\n"
        "resumed = 0\n"
        "function OnCreate()\n"
        "  Engine.coroutine.start(function() resumed = resumed + 1 end)\n"
        "  Engine.coroutine.start(function() resumed = resumed + 1 end)\n"
        "end\n"
        "function OnUpdate(dt) end\n";
    WriteText(dir / "configured.lua", script);
    WriteText(dir / "plugin.json",
        R"({"format":1,"kind":"script","id":"Configured","version":"1.0.0","entry":"configured.lua"})");

    LuaScriptPluginHost::Config config;
    config.randomSeed = 42ull;
    config.maxCoroutineResumesPerTick = 1;
    config.coroutineResumeBudget = 50000;
    LuaScriptPluginHost host(config);
    host.LoadFromDirectory(temp.root.string());
    auto* instance = host.GetInstance("Configured");
    ASSERT_NE(instance, nullptr);
    ASSERT_NE(instance->GetEngine(), nullptr);

    Engine::Scripting::ScriptInstance reference;
    Engine::Scripting::ScriptInstance::Config referenceConfig;
    referenceConfig.randomSeed = config.randomSeed;
    ASSERT_TRUE(reference.Initialize(
        (dir / "configured.lua").string(), referenceConfig))
        << reference.GetLastError();
    const double expectedSeed = reference.GetEngine()->GetGlobalDouble(
        "seed_sample", -1.0);
    EXPECT_NEAR(instance->GetEngine()->GetGlobalDouble("seed_sample", -2.0),
                expectedSeed, 1e-9)
        << "plugin host must forward randomSeed";
    EXPECT_EQ(instance->GetEngine()->GetGlobalInt("resumed", -1), 0);

    // One coroutine per tick with maxCoroutineResumesPerTick=1; a host that
    // ignored the config would resume both in the first tick.
    host.Update(0.016f);
    EXPECT_EQ(instance->GetEngine()->GetGlobalInt("resumed", -1), 1);
    host.Update(0.016f);
    EXPECT_EQ(instance->GetEngine()->GetGlobalInt("resumed", -1), 2);
    host.Shutdown();
}

TEST(LuaScriptPluginHostTest, MetadataGlobalsAvailableDuringTopLevelLoadAndReload) {
    TempPluginDir temp;
    const fs::path dir = temp.root / "metadata";
    WriteText(dir / "metadata.lua",
        "top_id = plugin_id\n"
        "top_version = plugin_version\n"
        "function OnCreate() end\n");
    WriteText(dir / "plugin.json",
        R"({"format":1,"kind":"script","id":"MetaPlugin","version":"3.2.1","entry":"metadata.lua"})");

    LuaScriptPluginHost host;
    host.LoadFromDirectory(temp.root.string());
    auto* instance = host.GetInstance("MetaPlugin");
    ASSERT_NE(instance, nullptr);
    ASSERT_NE(instance->GetEngine(), nullptr);
    EXPECT_EQ(instance->GetEngine()->GetGlobalString("top_id"), "MetaPlugin");
    EXPECT_EQ(instance->GetEngine()->GetGlobalString("top_version"), "3.2.1");

    WriteText(dir / "metadata.lua",
        "reloaded_id = plugin_id\n"
        "reloaded_version = plugin_version\n"
        "function OnCreate() end\n");
    std::string error;
    ASSERT_TRUE(host.ReloadPlugin("MetaPlugin", &error)) << error;
    instance = host.GetInstance("MetaPlugin");
    ASSERT_NE(instance, nullptr);
    ASSERT_NE(instance->GetEngine(), nullptr);
    EXPECT_EQ(instance->GetEngine()->GetGlobalString("reloaded_id"), "MetaPlugin");
    EXPECT_EQ(instance->GetEngine()->GetGlobalString("reloaded_version"), "3.2.1");
    host.Shutdown();
}

TEST(PluginManifest, ReservedIdsRejectNativeLuaAndWasmPlugins) {
    TempPluginDir temp;
    const fs::path nativeDir = temp.root / "native";
    fs::create_directories(nativeDir);
    fs::copy_file(TEST_PLUGIN_FILE, nativeDir / "TestPlugin.dll",
                  fs::copy_options::overwrite_existing);
    WriteText(nativeDir / "plugin.json",
        R"({"format":1,"kind":"native","id":"Shared","name":"Shared","version":"1.0.0","entry":"TestPlugin.dll","permissions":["native.load"]})");
    const fs::path luaDir = temp.root / "lua";
    WriteText(luaDir / "plugin.lua", "function OnCreate() end\n");
    WriteText(luaDir / "plugin.json",
        R"({"format":1,"kind":"script","id":"Shared","version":"1.0.0","entry":"plugin.lua"})");
    const fs::path wasmDir = temp.root / "wasm";
    WriteText(wasmDir / "plugin.json",
        R"({"format":1,"kind":"wasm","id":"Shared","version":"1.0.0","entry":"plugin.wasm"})");
    const auto wasm = MakeWasmPluginBytes(0);
    WriteText(wasmDir / "plugin.wasm", std::string(wasm.begin(), wasm.end()));

    PluginManager& manager = PluginManager::Get();
    ASSERT_TRUE(manager.Init());
    manager.LoadPluginsFromDirectory(temp.root.string(), true, {"Shared"});
    const auto nativeRecords = manager.GetPluginRecords();
    const PluginRecord* nativeRecord = FindRecord(nativeRecords, "Shared");
    ASSERT_NE(nativeRecord, nullptr);
    EXPECT_EQ(nativeRecord->state, PluginLoadState::RejectedManifest);
    EXPECT_NE(nativeRecord->diagnostic.find("duplicate plugin id"),
              std::string::npos);
    EXPECT_TRUE(manager.GetLoadedPlugins().empty());
    manager.Shutdown();

    LuaScriptPluginHost lua;
    lua.LoadFromDirectory(temp.root.string(), {"Shared"});
    const auto luaRecords = lua.GetRecords();
    ASSERT_EQ(luaRecords.size(), 1u);
    EXPECT_EQ(luaRecords[0].record.state, PluginLoadState::RejectedManifest);
    EXPECT_NE(luaRecords[0].record.diagnostic.find("duplicate plugin id"),
              std::string::npos);
    EXPECT_EQ(lua.GetInstance("Shared"), nullptr);
    lua.Shutdown();

    Engine::Scripting::WasmScriptPluginHost wasmHost;
    wasmHost.LoadFromDirectory(temp.root.string(), {"Shared"});
    const auto wasmRecords = wasmHost.GetRecords();
    ASSERT_EQ(wasmRecords.size(), 1u);
    EXPECT_EQ(wasmRecords[0].record.state, PluginLoadState::RejectedManifest);
    EXPECT_NE(wasmRecords[0].record.diagnostic.find("duplicate plugin id"),
              std::string::npos);
    EXPECT_EQ(wasmHost.GetInstance("Shared"), nullptr);
    wasmHost.Shutdown();
}

TEST(PluginManifest, EntryPathRejectsJunctionOrSymlinkEscape) {
    TempPluginDir temp;
    const fs::path pluginDir = temp.root / "p";
    const fs::path outside = temp.root / "outside";
    fs::create_directories(pluginDir);
    fs::create_directories(outside);
    WriteText(outside / "entry.lua", "return 1\n");
    const fs::path link = pluginDir / "link";
    if (!TryCreateDirectoryLink(link, outside)) {
        GTEST_SKIP() << "directory link creation unavailable";
    }
    std::string resolved;
    std::string error;
    EXPECT_FALSE(ResolvePluginEntryPath(pluginDir.string(), "link/entry.lua",
                                        &resolved, &error));
    EXPECT_FALSE(error.empty());

    const fs::path escapeDir = temp.root / "a-escape";
    fs::create_directories(escapeDir);
    const fs::path escapeLink = escapeDir / "link";
    if (TryCreateDirectoryLink(escapeLink, outside)) {
        WriteText(escapeDir / "plugin.json",
                  R"({"format":1,"kind":"script","id":"Escape","version":"1.0.0","entry":"link/entry.lua"})");
        LuaScriptPluginHost host;
        host.LoadFromDirectory(temp.root.string());
        auto* record = host.FindRecord("Escape");
        ASSERT_NE(record, nullptr);
        EXPECT_EQ(record->record.state, PluginLoadState::RejectedEntry);
        host.Shutdown();
        std::error_code ec;
        fs::remove(escapeLink, ec);
    }

    WriteText(pluginDir / "ok.lua", "return 1\n");
    EXPECT_TRUE(ResolvePluginEntryPath(pluginDir.string(), "ok.lua",
                                       &resolved, &error))
        << error;
    EXPECT_FALSE(resolved.empty());

    std::error_code ec;
    fs::remove(link, ec);
}

TEST(PluginManifest, WasmKindRequiresWasmEntryAndIsSkippedByNativeManager) {
    PluginManifest manifest;
    std::string error;
    EXPECT_TRUE(ParsePluginManifestJson(
        R"({"format":1,"kind":"wasm","id":"W","version":"1.0.0","entry":"w.wasm"})",
        &manifest, &error)) << error;
    EXPECT_EQ(manifest.kind, PluginManifestKind::Wasm);
    EXPECT_FALSE(ParsePluginManifestJson(
        R"({"format":1,"kind":"wasm","id":"W","version":"1.0.0","entry":"w.lua"})",
        &manifest, &error));
    EXPECT_NE(error.find(".wasm"), std::string::npos);
}
