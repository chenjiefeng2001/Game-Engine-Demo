// U4.3 Agent Eval Suite: blank project -> generated scene with light + rigid
// body -> attached Lua script -> Play 120 fixed frames -> displacement /
// zero runtime errors / zero floor penetration -> Stop restores the edit scene.
// This is a headless end-to-end EditorSession test using the same Lua,
// gameplay, component and physics runtime paths as the editor Play mode.

#include <gtest/gtest.h>

#include "EditorSession.h"

#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/GameObject/RigidBodyComponent.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Platform/PlatformUtils.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

class BlankEvalProject {
public:
    BlankEvalProject() {
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root = fs::temp_directory_path() /
               ("nova_agent_eval_" + std::to_string(stamp));
        fs::create_directories(root / "assets" / "project");
        Write(root / "assets" / "project" / "manifest.json",
              R"({"version":1,"assets":[]})");
        Write(root / "assets" / "project" / "Main.scene",
              R"({"format":"engine.scene","version":2,"entities":[]})");
        Write(root / "assets" / "project" / "agent_eval.lua",
              R"(_PERSIST = _PERSIST or { ticks = 0 }
function OnCreate()
    _PERSIST.ticks = 0
    Engine.log.info("agent_eval:create")
end
function OnUpdate(dt)
    local marker = Engine.entity.find("Marker")
    if marker == nil then
        error("Marker entity is missing")
    end
    local x, y, z = Engine.transform.get_position(marker)
    Engine.transform.set_position(marker, x + 2.0 * dt, y, z)
    _PERSIST.ticks = (_PERSIST.ticks or 0) + 1
end
)");
    }

    ~BlankEvalProject() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    static void Write(const fs::path& path, const std::string& text) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
    }

    fs::path root;
};

struct EvalSnapshot {
    float markerX = 0.0f;
    float bodyY = 0.0f;
    float bodyX = 0.0f;
    int ticks = 0;
    std::string runtimeError;
};

void AppendLeb(std::vector<uint8_t>& out, uint32_t value) {
    do {
        uint8_t byte = static_cast<uint8_t>(value & 0x7Fu);
        value >>= 7;
        if (value != 0) byte |= 0x80u;
        out.push_back(byte);
    } while (value != 0);
}

void AppendName(std::vector<uint8_t>& out, const std::string& name) {
    AppendLeb(out, static_cast<uint32_t>(name.size()));
    out.insert(out.end(), name.begin(), name.end());
}

void AppendSection(std::vector<uint8_t>& out, uint8_t id,
                   const std::vector<uint8_t>& payload) {
    out.push_back(id);
    AppendLeb(out, static_cast<uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
}

// Tiny hand-assembled WASM gameplay module for the WASM scene-script eval.
// It imports only the explicit `nova` allowlist, finds "Marker", and moves it
// +1/30 along X in OnUpdate (120 frames => +4.0).
std::vector<uint8_t> BuildWasmGameplayModule() {
    constexpr uint8_t kI32 = 0x7Fu;
    std::vector<uint8_t> out = {0x00, 0x61, 0x73, 0x6D,
                                0x01, 0x00, 0x00, 0x00};
    {
        std::vector<uint8_t> p = {
            3, // types
            0x60, 1, kI32, 1, kI32,       // 0: (i32)->i32
            0x60, 3, kI32, kI32, kI32, 1, kI32, // 1: (i32,i32,i32)->i32
            0x60, 0, 1, kI32,             // 2: ()->i32
        };
        AppendSection(out, 1, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 3); // imports
        auto import = [&p](const char* field, uint32_t typeIndex) {
            AppendName(p, "nova");
            AppendName(p, field);
            p.push_back(0x00);
            AppendLeb(p, typeIndex);
        };
        import("entity_find", 0);
        import("transform_get_position", 1);
        import("transform_translate", 1);
        AppendSection(out, 2, p);
    }
    {
        std::vector<uint8_t> p = {2, 2, 0}; // OnCreate:type2, OnUpdate:type0
        AppendSection(out, 3, p);
    }
    {
        std::vector<uint8_t> p = {1, 1, 1, 1}; // one memory, min=1 max=1
        AppendSection(out, 5, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 2);
        AppendName(p, "OnCreate");
        p.push_back(0x00);
        AppendLeb(p, 3);
        AppendName(p, "OnUpdate");
        p.push_back(0x00);
        AppendLeb(p, 4);
        AppendSection(out, 7, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 2);
        // OnCreate: marker=find(0); get_position(marker,16,12); return 0
        std::vector<uint8_t> onCreate = {
            1, 1, kI32, // one i32 local
            0x41, 0x00, 0x10, 0x00, 0x21, 0x00,
            0x20, 0x00, 0x41, 0x10, 0x41, 0x0C, 0x10, 0x01, 0x1A,
            0x41, 0x00, 0x0B,
        };
        AppendLeb(p, static_cast<uint32_t>(onCreate.size()));
        p.insert(p.end(), onCreate.begin(), onCreate.end());
        // OnUpdate(dt): marker=find(0); translate(marker,32,12); return 0
        std::vector<uint8_t> onUpdate = {
            1, 1, kI32, // local 1 = marker (param 0 = dt_micros)
            0x41, 0x00, 0x10, 0x00, 0x21, 0x01,
            0x20, 0x01, 0x41, 0x20, 0x41, 0x0C, 0x10, 0x02, 0x1A,
            0x41, 0x00, 0x0B,
        };
        AppendLeb(p, static_cast<uint32_t>(onUpdate.size()));
        p.insert(p.end(), onUpdate.begin(), onUpdate.end());
        AppendSection(out, 10, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 2);
        auto data = [&p](uint8_t offset, const std::vector<uint8_t>& bytes) {
            AppendLeb(p, 0);
            p.push_back(0x41);
            p.push_back(offset);
            p.push_back(0x0B);
            AppendLeb(p, static_cast<uint32_t>(bytes.size()));
            p.insert(p.end(), bytes.begin(), bytes.end());
        };
        std::vector<uint8_t> markerName = {'M', 'a', 'r', 'k', 'e', 'r', 0};
        data(0, markerName);
        const float delta = 1.0f / 30.0f;
        std::vector<uint8_t> deltaBytes(12, 0);
        std::memcpy(deltaBytes.data(), &delta, sizeof(delta));
        data(32, deltaBytes);
        AppendSection(out, 11, p);
    }
    return out;
}

// Tiny hand-assembled WASM module for fixed-step dispatch: no OnUpdate,
// OnFixedUpdate translates "Marker" by a constant +0.25 along X per call.
std::vector<uint8_t> BuildWasmFixedStepModule() {
    constexpr uint8_t kI32 = 0x7Fu;
    std::vector<uint8_t> out = {0x00, 0x61, 0x73, 0x6D,
                                0x01, 0x00, 0x00, 0x00};
    {
        std::vector<uint8_t> p = {
            3, // types
            0x60, 1, kI32, 1, kI32,              // 0: (i32)->i32
            0x60, 3, kI32, kI32, kI32, 1, kI32,  // 1: (i32,i32,i32)->i32
            0x60, 0, 1, kI32,                    // 2: ()->i32
        };
        AppendSection(out, 1, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 2); // imports
        auto import = [&p](const char* field, uint32_t typeIndex) {
            AppendName(p, "nova");
            AppendName(p, field);
            p.push_back(0x00);
            AppendLeb(p, typeIndex);
        };
        import("entity_find", 0);
        import("transform_translate", 1);
        AppendSection(out, 2, p);
    }
    {
        std::vector<uint8_t> p = {2, 2, 0}; // OnCreate:type2, OnFixedUpdate:type0
        AppendSection(out, 3, p);
    }
    {
        std::vector<uint8_t> p = {1, 1, 1, 1}; // one memory, min=1 max=1
        AppendSection(out, 5, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 2);
        AppendName(p, "OnCreate");
        p.push_back(0x00);
        AppendLeb(p, 2);
        AppendName(p, "OnFixedUpdate");
        p.push_back(0x00);
        AppendLeb(p, 3);
        AppendSection(out, 7, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 2);
        // OnCreate: return 0
        std::vector<uint8_t> onCreate = {0x00, 0x41, 0x00, 0x0B};
        AppendLeb(p, static_cast<uint32_t>(onCreate.size()));
        p.insert(p.end(), onCreate.begin(), onCreate.end());
        // OnFixedUpdate(dt): marker=find(0); translate(marker,32,12); return 0
        std::vector<uint8_t> onFixed = {
            1, 1, kI32, // local 1 = marker (param 0 = dt_micros)
            0x41, 0x00, 0x10, 0x00, 0x21, 0x01,
            0x20, 0x01, 0x41, 0x20, 0x41, 0x0C, 0x10, 0x01, 0x1A,
            0x41, 0x00, 0x0B,
        };
        AppendLeb(p, static_cast<uint32_t>(onFixed.size()));
        p.insert(p.end(), onFixed.begin(), onFixed.end());
        AppendSection(out, 10, p);
    }
    {
        std::vector<uint8_t> p;
        AppendLeb(p, 2);
        auto data = [&p](uint8_t offset, const std::vector<uint8_t>& bytes) {
            AppendLeb(p, 0);
            p.push_back(0x41);
            p.push_back(offset);
            p.push_back(0x0B);
            AppendLeb(p, static_cast<uint32_t>(bytes.size()));
            p.insert(p.end(), bytes.begin(), bytes.end());
        };
        std::vector<uint8_t> markerName = {'M', 'a', 'r', 'k', 'e', 'r', 0};
        data(0, markerName);
        const float step = 0.25f;
        std::vector<uint8_t> stepBytes(12, 0);
        std::memcpy(stepBytes.data(), &step, sizeof(step));
        data(32, stepBytes);
        AppendSection(out, 11, p);
    }
    return out;
}

void RunEvalScenario(EvalSnapshot& snapshot) {
    BlankEvalProject project;
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const auto setPosition = [&session](int32_t index, float x, float y,
                                        float z) {
        const float pos[3] = {x, y, z};
        return session.SetEntityPosition(index, pos);
    };

    const int32_t light = session.CreateEntity("Key Light");
    ASSERT_GE(light, 0);
    ASSERT_TRUE(setPosition(light, 3.0f, 6.0f, 2.0f))
        << session.GetLastError();
    ASSERT_TRUE(session.AddComponent(light, "Light"))
        << session.GetLastError();

    const int32_t floor = session.CreateEntity("Floor");
    ASSERT_GE(floor, 0);
    ASSERT_TRUE(session.AddComponent(floor, "Collider"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(floor, "Collider", "shape",
                                             "Box3D"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(floor, "Collider", "halfX", "5"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(floor, "Collider", "halfY",
                                             "0.25"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(floor, "Collider", "halfZ", "5"))
        << session.GetLastError();

    const int32_t body = session.CreateEntity("Body");
    ASSERT_GE(body, 0);
    ASSERT_TRUE(setPosition(body, 0.0f, 3.0f, 0.0f))
        << session.GetLastError();
    ASSERT_TRUE(session.AddComponent(body, "Collider"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "shape",
                                             "Box3D"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "halfX",
                                             "0.5"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "halfY",
                                             "0.5"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "halfZ",
                                             "0.5"))
        << session.GetLastError();
    ASSERT_TRUE(session.AddComponent(body, "RigidBody"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "RigidBody", "motionType",
                                             "Dynamic"))
        << session.GetLastError();

    const int32_t marker = session.CreateEntity("Marker");
    ASSERT_GE(marker, 0);
    ASSERT_TRUE(setPosition(marker, 0.0f, 0.0f, 0.0f))
        << session.GetLastError();
    const int32_t scriptIndex =
        session.ImportAsset("assets/project/agent_eval.lua", 1);
    ASSERT_GE(scriptIndex, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(scriptIndex, marker))
        << session.GetLastError();
    std::string boundScript;
    ASSERT_TRUE(session.GetEntityScript(marker, &boundScript));
    EXPECT_EQ("assets/project/agent_eval.lua", boundScript);
    ASSERT_TRUE(session.SaveProject()) << session.GetLastError();

    ASSERT_TRUE(session.Play(-1))
        << "play failed: " << session.GetLastError()
        << " runtime=" << session.GetRuntimeError();
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_TRUE(stats.scriptValid);
    EXPECT_TRUE(stats.gameplayScenePresent);
    EXPECT_TRUE(session.GetRuntimeError().empty())
        << session.GetRuntimeError();

    auto* runtime = session.GetRuntimeScene();
    ASSERT_NE(runtime, nullptr);
    auto* runtimeLight =
        runtime->FindObject("Key Light");
    ASSERT_NE(runtimeLight, nullptr);
    auto* lightComponent = runtimeLight->GetComponent<Engine::LightComponent>();
    ASSERT_NE(lightComponent, nullptr);
    EXPECT_GT(lightComponent->Intensity, 0.0f);

    const float dt = 1.0f / 60.0f;
    for (int frame = 0; frame < 120; ++frame) {
        ASSERT_TRUE(session.RuntimeTick(dt))
            << "frame " << frame << ": " << session.GetRuntimeError();
        ASSERT_TRUE(session.GetRuntimeError().empty())
            << "frame " << frame << ": " << session.GetRuntimeError();
        ASSERT_TRUE(session.IsPlaying());
    }

    snapshot.runtimeError = session.GetRuntimeError();
    snapshot.ticks = session.RuntimePersistInt("ticks", -1);
    auto* runtimeMarker = runtime->FindObject("Marker");
    auto* runtimeBody = runtime->FindObject("Body");
    ASSERT_NE(runtimeMarker, nullptr);
    ASSERT_NE(runtimeBody, nullptr);
    const auto markerPos = runtimeMarker->GetTransform().GetPosition();
    snapshot.markerX = markerPos.x;
    EXPECT_NEAR(markerPos.y, 0.0f, 1e-4f);
    EXPECT_NEAR(markerPos.z, 0.0f, 1e-4f);
    const auto bodyPos = runtimeBody->GetTransform().GetPosition();
    snapshot.bodyX = bodyPos.x;
    snapshot.bodyY = bodyPos.y;

    session.Stop();
    EXPECT_FALSE(session.IsPlaying());
    EXPECT_EQ(session.GetRuntimeScene(), nullptr);
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_FALSE(stats.playing);
    EXPECT_GE(stats.stopCount, 1u);

    // Stopping restores the authored edit scene exactly: physics and Lua ran
    // only on the cloned runtime scene.
    float editMarker[3] = {};
    float editBody[3] = {};
    float editLight[3] = {};
    EXPECT_TRUE(session.GetEntityPosition(marker, editMarker));
    EXPECT_TRUE(session.GetEntityPosition(body, editBody));
    EXPECT_TRUE(session.GetEntityPosition(light, editLight));
    EXPECT_FLOAT_EQ(editMarker[0], 0.0f);
    EXPECT_FLOAT_EQ(editMarker[1], 0.0f);
    EXPECT_FLOAT_EQ(editBody[0], 0.0f);
    EXPECT_FLOAT_EQ(editBody[1], 3.0f);
    EXPECT_FLOAT_EQ(editLight[1], 6.0f);
    EXPECT_TRUE(session.HasComponent(light, "Light"));
    EXPECT_TRUE(session.HasComponent(body, "RigidBody"));
    EXPECT_TRUE(session.HasComponent(body, "Collider"));
    EXPECT_TRUE(session.HasComponent(floor, "Collider"));
}

TEST(AgentEvalSuite, BlankProjectScenePlay120FramesAndStopRestores) {
    EvalSnapshot snapshot;
    RunEvalScenario(snapshot);
    EXPECT_TRUE(snapshot.runtimeError.empty()) << snapshot.runtimeError;
    EXPECT_EQ(120, snapshot.ticks);
    EXPECT_NEAR(snapshot.markerX, 4.0f, 0.05f);
    EXPECT_NEAR(snapshot.bodyX, 0.0f, 0.05f);
    EXPECT_LT(snapshot.bodyY, 2.5f) << "rigid body did not fall";
    // Floor top = 0.25, Body half height = 0.5 => resting center >= 0.75.
    constexpr float kPenetrationTolerance = 0.01f;
    EXPECT_GE(snapshot.bodyY, 0.75f - kPenetrationTolerance)
        << "rigid body penetrated the floor";
    EXPECT_LE(snapshot.bodyY, 0.85f) << "rigid body did not settle on floor";
}

TEST(AgentEvalSuite, WasmSceneScriptUsesGameplayHostAndStopsCleanly) {
    BlankEvalProject project;
    const auto wasm = BuildWasmGameplayModule();
    {
        std::ofstream out(project.root / "assets" / "project" / "agent_eval.wasm",
                          std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(wasm.data()),
                  static_cast<std::streamsize>(wasm.size()));
    }

    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t marker = session.CreateEntity("Marker");
    ASSERT_GE(marker, 0);
    const float origin[3] = {0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(session.SetEntityPosition(marker, origin))
        << session.GetLastError();
    const int32_t scriptIndex =
        session.ImportAsset("assets/project/agent_eval.wasm", 1);
    ASSERT_GE(scriptIndex, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(scriptIndex, marker))
        << session.GetLastError();
    // Text script read/save operations are Lua-only; WASM binaries must not
    // enter the Lua script editor path.
    std::string scriptText;
    EXPECT_FALSE(session.ScriptRead(scriptIndex, &scriptText));
    EXPECT_NE(session.GetLastError().find("Lua-only"), std::string::npos)
        << session.GetLastError();
    EXPECT_FALSE(session.ScriptSave(scriptIndex, "function OnUpdate() end"));
    EXPECT_NE(session.GetLastError().find("Lua-only"), std::string::npos)
        << session.GetLastError();
    ASSERT_TRUE(session.SaveProject()) << session.GetLastError();

    ASSERT_TRUE(session.Play(-1))
        << "play failed: " << session.GetLastError()
        << " runtime=" << session.GetRuntimeError();
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_TRUE(stats.scriptValid);
    EXPECT_TRUE(session.GetRuntimeError().empty())
        << session.GetRuntimeError();

    for (int frame = 0; frame < 120; ++frame) {
        ASSERT_TRUE(session.RuntimeTick(1.0f / 60.0f))
            << "frame " << frame << ": " << session.GetRuntimeError();
        ASSERT_TRUE(session.GetRuntimeError().empty())
            << "frame " << frame << ": " << session.GetRuntimeError();
        ASSERT_TRUE(session.IsPlaying());
    }
    auto* runtime = session.GetRuntimeScene();
    ASSERT_NE(runtime, nullptr);
    auto* runtimeMarker = runtime->FindObject("Marker");
    ASSERT_NE(runtimeMarker, nullptr);
    const auto runtimePos = runtimeMarker->GetTransform().GetPosition();
    EXPECT_NEAR(runtimePos.x, 4.0f, 0.05f);
    EXPECT_NEAR(runtimePos.y, 0.0f, 1e-4f);
    EXPECT_EQ(0, session.RuntimePersistInt("ticks", 0))
        << "WASM must not borrow Lua _PERSIST state";

    // A failed reload fails closed: the broken instance is dropped while the
    // session stays alive; restoring the module lets Reload recover.
    {
        std::ofstream bad(project.root / "assets" / "project" /
                              "agent_eval.wasm",
                          std::ios::binary | std::ios::trunc);
        bad << "not wasm";
    }
    EXPECT_FALSE(session.Reload());
    EXPECT_TRUE(session.IsPlaying());
    EXPECT_FALSE(session.GetRuntimeError().empty());
    {
        std::ofstream out(project.root / "assets" / "project" /
                              "agent_eval.wasm",
                          std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(wasm.data()),
                  static_cast<std::streamsize>(wasm.size()));
    }
    // Reload after failure starts a fresh WASM instance.
    ASSERT_TRUE(session.Reload()) << session.GetRuntimeError();
    ASSERT_TRUE(session.RuntimeTick(1.0f / 60.0f))
        << session.GetRuntimeError();

    session.Stop();
    EXPECT_FALSE(session.IsPlaying());
    EXPECT_EQ(session.GetRuntimeScene(), nullptr);
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_FALSE(stats.scriptValid);
    EXPECT_EQ(stats.stopCount, 1u);
    EXPECT_EQ(stats.onCreateCount, 1u);
    // The eval module does not export OnDestroy; only existing callbacks count.
    EXPECT_EQ(stats.onDestroyCount, 0u);
    float editPos[3] = {};
    ASSERT_TRUE(session.GetEntityPosition(marker, editPos));
    EXPECT_FLOAT_EQ(editPos[0], 0.0f);
    std::string bound;
    ASSERT_TRUE(session.GetEntityScript(marker, &bound));
    EXPECT_EQ("assets/project/agent_eval.wasm", bound);

    // Reopening the saved project must resolve the WASM asset GUID back to
    // the Script component and execute the same director again.
    editor_bridge::EditorSession reopened;
    ASSERT_TRUE(reopened.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << reopened.GetLastError();
    int32_t reopenedMarker = -1;
    for (int32_t i = 0; i < reopened.GetEntityCount(); ++i) {
        std::string name;
        if (reopened.GetEntityName(i, &name) && name == "Marker") {
            reopenedMarker = i;
            break;
        }
    }
    ASSERT_GE(reopenedMarker, 0);
    std::string reopenedBound;
    ASSERT_TRUE(reopened.GetEntityScript(reopenedMarker, &reopenedBound));
    EXPECT_EQ("assets/project/agent_eval.wasm", reopenedBound);
    ASSERT_TRUE(reopened.Play(-1))
        << reopened.GetLastError() << " runtime="
        << reopened.GetRuntimeError();
    ASSERT_TRUE(reopened.RuntimeTick(1.0f / 60.0f))
        << reopened.GetRuntimeError();
    auto* reopenedRuntime = reopened.GetRuntimeScene();
    ASSERT_NE(reopenedRuntime, nullptr);
    auto* reopenedMarkerObject = reopenedRuntime->FindObject("Marker");
    ASSERT_NE(reopenedMarkerObject, nullptr);
    EXPECT_NEAR(reopenedMarkerObject->GetTransform().GetPosition().x,
                1.0f / 30.0f, 0.01f);
    reopened.Stop();
    EXPECT_FALSE(reopened.IsPlaying());
}

TEST(AgentEvalSuite, ProjectScriptPluginsRunDuringPlayAndPublishReport) {
    BlankEvalProject project;
    // Keep the director passive so plugin contributions are isolated.
    BlankEvalProject::Write(project.root / "assets" / "project" /
                                "agent_eval.lua",
                            "function OnUpdate(dt) end\n");
    const auto plugins = project.root / "plugins";
    fs::create_directories(plugins / "a-lua");
    BlankEvalProject::Write(
        plugins / "a-lua" / "plugin.json",
        R"({"format":1,"kind":"script","id":"LuaMover","version":"1.0.0","entry":"plugin.lua"})");
    BlankEvalProject::Write(
        plugins / "a-lua" / "plugin.lua",
        "function OnUpdate(dt)\n"
        "  local marker = Engine.entity.find('Marker')\n"
        "  if marker ~= nil then\n"
        "    local x, y, z = Engine.transform.get_position(marker)\n"
        "    Engine.transform.set_position(marker, x + 2.0 * dt, y, z)\n"
        "  end\n"
        "end\n");
    fs::create_directories(plugins / "b-wasm");
    BlankEvalProject::Write(
        plugins / "b-wasm" / "plugin.json",
        R"({"format":1,"kind":"wasm","id":"WasmMover","version":"1.0.0","entry":"plugin.wasm"})");
    const auto wasmPlugin = BuildWasmGameplayModule();
    BlankEvalProject::Write(
        plugins / "b-wasm" / "plugin.wasm",
        std::string(wasmPlugin.begin(), wasmPlugin.end()));
    // A pre-existing native runtime report entry must survive script-plugin
    // report synchronization and cleanup.
    BlankEvalProject::Write(
        plugins / "runtime-report.json",
        R"({"format":1,"plugins":[{"id":"NativeKeep","name":"NativeKeep","kind":"native","version":"1.0.0","state":"loaded","loaded":true,"enabled":true,"running":true,"loadOrder":0,"loadMicros":12,"diagnostic":""}]})");

    auto readReport = [&]() {
        std::ifstream in(plugins / "runtime-report.json",
                         std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    };

    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t marker = session.CreateEntity("Marker");
    ASSERT_GE(marker, 0);
    const float origin[3] = {0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(session.SetEntityPosition(marker, origin))
        << session.GetLastError();
    const int32_t scriptIndex =
        session.ImportAsset("assets/project/agent_eval.lua", 1);
    ASSERT_GE(scriptIndex, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(scriptIndex, marker))
        << session.GetLastError();

    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    const std::string duringPlay = readReport();
    EXPECT_NE(duringPlay.find("\"NativeKeep\""), std::string::npos)
        << duringPlay;
    EXPECT_NE(duringPlay.find("\"LuaMover\""), std::string::npos)
        << duringPlay;
    EXPECT_NE(duringPlay.find("\"WasmMover\""), std::string::npos)
        << duringPlay;
    EXPECT_NE(duringPlay.find("\"kind\": \"script\""), std::string::npos);
    EXPECT_NE(duringPlay.find("\"kind\": \"wasm\""), std::string::npos);

    for (int frame = 0; frame < 120; ++frame) {
        ASSERT_TRUE(session.RuntimeTick(1.0f / 60.0f))
            << "frame " << frame << ": " << session.GetRuntimeError();
        ASSERT_TRUE(session.GetRuntimeError().empty())
            << "frame " << frame << ": " << session.GetRuntimeError();
    }
    auto* runtime = session.GetRuntimeScene();
    ASSERT_NE(runtime, nullptr);
    auto* runtimeMarker = runtime->FindObject("Marker");
    ASSERT_NE(runtimeMarker, nullptr);
    // Lua plugin +2*dt and WASM plugin +1/30 per tick: both add 4.0 total.
    EXPECT_NEAR(runtimeMarker->GetTransform().GetPosition().x, 8.0f, 0.05f);
    const std::string liveReport = readReport();
    EXPECT_NE(liveReport.find("\"LuaMover\""), std::string::npos)
        << liveReport;
    EXPECT_NE(liveReport.find("\"WasmMover\""), std::string::npos)
        << liveReport;
    EXPECT_EQ(liveReport.find("\"updateCalls\": 0"), std::string::npos)
        << "runtime report updateCalls must refresh while playing: "
        << liveReport;

    session.Stop();
    EXPECT_FALSE(session.IsPlaying());
    const std::string afterStop = readReport();
    EXPECT_NE(afterStop.find("\"NativeKeep\""), std::string::npos)
        << afterStop;
    EXPECT_EQ(afterStop.find("\"LuaMover\""), std::string::npos)
        << afterStop;
    EXPECT_EQ(afterStop.find("\"WasmMover\""), std::string::npos)
        << afterStop;
    float editPos[3] = {};
    ASSERT_TRUE(session.GetEntityPosition(marker, editPos));
    EXPECT_FLOAT_EQ(editPos[0], 0.0f);
}

TEST(AgentEvalSuite, NativePluginsRequireExplicitPermissionAndReportLifecycle) {
    BlankEvalProject project;
    BlankEvalProject::Write(project.root / "assets" / "project" /
                                "agent_eval.lua",
                            "function OnUpdate(dt) end\n");
    const auto plugins = project.root / "plugins";
    const fs::path allowed = plugins / "a-native-allowed";
    fs::create_directories(allowed);
    fs::copy_file(TEST_PLUGIN_FILE, allowed / "TestPlugin.dll",
                  fs::copy_options::overwrite_existing);
    BlankEvalProject::Write(
        allowed / "plugin.json",
        R"({"format":1,"kind":"native","id":"TestPlugin","name":"TestPlugin","version":"1.0.0","entry":"TestPlugin.dll","permissions":["native.load"]})");

    const fs::path denied = plugins / "b-native-denied";
    fs::create_directories(denied);
    fs::copy_file(TEST_PLUGIN_FILE, denied / "DeniedNative.dll",
                  fs::copy_options::overwrite_existing);
    BlankEvalProject::Write(
        denied / "plugin.json",
        R"({"format":1,"kind":"native","id":"DeniedNative","version":"1.0.0","entry":"DeniedNative.dll"})");

    BlankEvalProject::Write(
        plugins / "runtime-report.json",
        R"({"format":1,"plugins":[{"id":"NativeKeep","name":"NativeKeep","kind":"native","version":"1.0.0","state":"loaded","loaded":true,"enabled":true,"running":true,"loadOrder":0,"loadMicros":12,"diagnostic":""}]})");

    auto readReport = [&]() {
        std::ifstream in(plugins / "runtime-report.json",
                         std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        return buffer.str();
    };

    {
        editor_bridge::EditorSession session;
        ASSERT_TRUE(session.OpenProjectRooted(
            project.root.string(), "assets/project/manifest.json",
            "assets/project/Main.scene"))
            << session.GetLastError();
        const std::string afterOpen = readReport();
        EXPECT_NE(afterOpen.find("\"TestPlugin\""), std::string::npos)
            << afterOpen;
        EXPECT_NE(afterOpen.find("\"DeniedNative\""), std::string::npos)
            << afterOpen;
        EXPECT_NE(afterOpen.find("\"kind\": \"native\""),
                  std::string::npos)
            << afterOpen;
        EXPECT_NE(afterOpen.find("native plugin requires permission: native.load"),
                  std::string::npos)
            << afterOpen;
        EXPECT_NE(afterOpen.find("\"NativeKeep\""), std::string::npos)
            << afterOpen;

        const int32_t marker = session.CreateEntity("Marker");
        ASSERT_GE(marker, 0);
        const int32_t scriptIndex =
            session.ImportAsset("assets/project/agent_eval.lua", 1);
        ASSERT_GE(scriptIndex, 0) << session.GetLastError();
        ASSERT_TRUE(session.AssignScript(scriptIndex, marker))
            << session.GetLastError();

        for (int cycle = 0; cycle < 2; ++cycle) {
            ASSERT_TRUE(session.Play(-1))
                << session.GetLastError() << " runtime="
                << session.GetRuntimeError();
            const std::string duringPlay = readReport();
            EXPECT_NE(duringPlay.find("\"TestPlugin\""), std::string::npos)
                << duringPlay;
            EXPECT_NE(duringPlay.find("\"DeniedNative\""), std::string::npos)
                << duringPlay;
            EXPECT_NE(duringPlay.find("\"NativeKeep\""), std::string::npos)
                << duringPlay;
            ASSERT_TRUE(session.RuntimeTick(1.0f))
                << "cycle " << cycle << ": " << session.GetRuntimeError();
            const std::string afterTick = readReport();
            EXPECT_NE(afterTick.find("\"updateCalls\": " +
                                     std::to_string(cycle + 1)),
                      std::string::npos)
                << "native updateCalls must refresh during Play: "
                << afterTick;
            session.Stop();
            EXPECT_FALSE(session.IsPlaying());
            const std::string afterStop = readReport();
            EXPECT_NE(afterStop.find("\"TestPlugin\""), std::string::npos)
                << "native plugins stay resident across Stop: " << afterStop;
            EXPECT_NE(afterStop.find("\"DeniedNative\""),
                      std::string::npos)
                << afterStop;
            EXPECT_NE(afterStop.find("\"NativeKeep\""), std::string::npos)
                << afterStop;
        }
    }
    const std::string afterClose = readReport();
    EXPECT_EQ(afterClose.find("\"TestPlugin\""), std::string::npos)
        << afterClose;
    EXPECT_EQ(afterClose.find("\"DeniedNative\""), std::string::npos)
        << afterClose;
    EXPECT_NE(afterClose.find("\"NativeKeep\""), std::string::npos)
        << afterClose;
}

TEST(AgentEvalSuite, CrossKindDuplicatePluginIdsFollowDirectoryOrder) {
    auto runCase = [](bool luaFirst) {
        BlankEvalProject project;
        BlankEvalProject::Write(project.root / "assets" / "project" /
                                    "agent_eval.lua",
                                "function OnUpdate(dt) end\n");
        const auto plugins = project.root / "plugins";
        const std::string luaDir = luaFirst ? "a-lua" : "b-lua";
        const std::string nativeDir = luaFirst ? "b-native" : "a-native";
        fs::create_directories(plugins / luaDir);
        BlankEvalProject::Write(
            plugins / luaDir / "plugin.json",
            R"({"format":1,"kind":"script","id":"TestPlugin","version":"1.0.0","entry":"plugin.lua"})");
        BlankEvalProject::Write(
            plugins / luaDir / "plugin.lua",
            "function OnCreate() end\nfunction OnUpdate(dt) end\n");
        const fs::path nativePath = plugins / nativeDir;
        fs::create_directories(nativePath);
        fs::copy_file(TEST_PLUGIN_FILE, nativePath / "TestPlugin.dll",
                      fs::copy_options::overwrite_existing);
        BlankEvalProject::Write(
            nativePath / "plugin.json",
            R"({"format":1,"kind":"native","id":"TestPlugin","name":"TestPlugin","version":"1.0.0","entry":"TestPlugin.dll","permissions":["native.load"]})");

        editor_bridge::EditorSession session;
        ASSERT_TRUE(session.OpenProjectRooted(
            project.root.string(), "assets/project/manifest.json",
            "assets/project/Main.scene"))
            << session.GetLastError();
        const int32_t marker = session.CreateEntity("Marker");
        ASSERT_GE(marker, 0);
        const int32_t scriptIndex =
            session.ImportAsset("assets/project/agent_eval.lua", 1);
        ASSERT_GE(scriptIndex, 0) << session.GetLastError();
        ASSERT_TRUE(session.AssignScript(scriptIndex, marker))
            << session.GetLastError();
        ASSERT_TRUE(session.Play(-1))
            << session.GetLastError() << " runtime="
            << session.GetRuntimeError();

        std::string report;
        {
            std::ifstream in(plugins / "runtime-report.json",
                             std::ios::binary);
            ASSERT_TRUE(in.good()) << "runtime-report.json missing";
            std::ostringstream buffer;
            buffer << in.rdbuf();
            report = buffer.str();
        }
        EXPECT_NE(report.find("\"diagnostic\": \"duplicate plugin id: TestPlugin\""),
                  std::string::npos)
            << (luaFirst ? "lua-first: " : "native-first: ") << report;
        EXPECT_NE(report.find("\"kind\": \"script\""), std::string::npos)
            << report;
        EXPECT_NE(report.find("\"kind\": \"native\""), std::string::npos)
            << report;
        EXPECT_NE(report.find("\"state\": \"loaded\""), std::string::npos)
            << report;
        EXPECT_NE(report.find("\"state\": \"rejected_manifest\""),
                  std::string::npos)
            << report;
        session.Stop();
    };
    runCase(true);
    runCase(false);
}

TEST(AgentEvalSuite, MultipleSceneScriptBindingsRunTogether) {
    BlankEvalProject project;
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "director.lua",
        "function OnUpdate(dt)\n"
        "  local marker = Engine.entity.find('Marker')\n"
        "  if marker ~= nil then\n"
        "    local x, y, z = Engine.transform.get_position(marker)\n"
        "    Engine.transform.set_position(marker, x + 2.0 * dt, y, z)\n"
        "  end\n"
        "end\n");
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "aux.lua",
        "function OnUpdate(dt)\n"
        "  local marker = Engine.entity.find('Marker')\n"
        "  if marker ~= nil then\n"
        "    local x, y, z = Engine.transform.get_position(marker)\n"
        "    Engine.transform.set_position(marker, x + 1.0 * dt, y, z)\n"
        "  end\n"
        "end\n");
    const auto wasmPlugin = BuildWasmGameplayModule();
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "aux.wasm",
        std::string(wasmPlugin.begin(), wasmPlugin.end()));

    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t directorEntity = session.CreateEntity("DirectorEntity");
    const int32_t luaEntity = session.CreateEntity("LuaAuxEntity");
    const int32_t wasmEntity = session.CreateEntity("WasmAuxEntity");
    const int32_t marker = session.CreateEntity("Marker");
    ASSERT_GE(directorEntity, 0);
    ASSERT_GE(luaEntity, 0);
    ASSERT_GE(wasmEntity, 0);
    ASSERT_GE(marker, 0);
    const int32_t directorScript =
        session.ImportAsset("assets/project/director.lua", 1);
    const int32_t luaScript =
        session.ImportAsset("assets/project/aux.lua", 1);
    const int32_t wasmScript =
        session.ImportAsset("assets/project/aux.wasm", 1);
    ASSERT_GE(directorScript, 0) << session.GetLastError();
    ASSERT_GE(luaScript, 0) << session.GetLastError();
    ASSERT_GE(wasmScript, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(directorScript, directorEntity))
        << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(luaScript, luaEntity))
        << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(wasmScript, wasmEntity))
        << session.GetLastError();

    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    for (int frame = 0; frame < 120; ++frame) {
        ASSERT_TRUE(session.RuntimeTick(1.0f / 60.0f))
            << "frame " << frame << ": " << session.GetRuntimeError();
    }
    auto* runtime = session.GetRuntimeScene();
    ASSERT_NE(runtime, nullptr);
    auto* runtimeMarker = runtime->FindObject("Marker");
    ASSERT_NE(runtimeMarker, nullptr);
    // Director +4.0, Lua aux +2.0, WASM aux +4.0.
    EXPECT_NEAR(runtimeMarker->GetTransform().GetPosition().x, 10.0f, 0.05f);

    session.Stop();
    EXPECT_FALSE(session.IsPlaying());
    float editPos[3] = {};
    ASSERT_TRUE(session.GetEntityPosition(marker, editPos));
    EXPECT_FLOAT_EQ(editPos[0], 0.0f);
}

TEST(AgentEvalSuite, SceneScriptsReceiveFixedStepUpdates) {
    BlankEvalProject project;
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "director.lua",
        "function OnUpdate(dt) end\n"
        "function OnFixedUpdate(fixedDt)\n"
        "  local marker = Engine.entity.find('Marker')\n"
        "  if marker ~= nil then\n"
        "    local x, y, z = Engine.transform.get_position(marker)\n"
        "    Engine.transform.set_position(marker, x + 1.0, y, z)\n"
        "  end\n"
        "end\n");
    const auto wasmFixed = BuildWasmFixedStepModule();
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "fixed.wasm",
        std::string(wasmFixed.begin(), wasmFixed.end()));

    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t directorEntity = session.CreateEntity("DirectorEntity");
    const int32_t wasmEntity = session.CreateEntity("WasmFixedEntity");
    const int32_t marker = session.CreateEntity("Marker");
    ASSERT_GE(directorEntity, 0);
    ASSERT_GE(wasmEntity, 0);
    ASSERT_GE(marker, 0);
    const int32_t directorScript =
        session.ImportAsset("assets/project/director.lua", 1);
    const int32_t wasmScript =
        session.ImportAsset("assets/project/fixed.wasm", 1);
    ASSERT_GE(directorScript, 0) << session.GetLastError();
    ASSERT_GE(wasmScript, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(directorScript, directorEntity))
        << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(wasmScript, wasmEntity))
        << session.GetLastError();

    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    for (int frame = 0; frame < 120; ++frame) {
        ASSERT_TRUE(session.RuntimeTick(1.0f / 60.0f))
            << "frame " << frame << ": " << session.GetRuntimeError();
    }
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    // 120 ticks of exactly one fixed step each (float accumulation may park
    // one tick on either side of the boundary).
    EXPECT_GE(stats.fixedStepCount, 119u);
    EXPECT_LE(stats.fixedStepCount, 122u);
    EXPECT_EQ(0u, stats.fixedStepDropped);
    EXPECT_FLOAT_EQ(stats.fixedStepSeconds, 1.0f / 60.0f);
    auto* runtime = session.GetRuntimeScene();
    ASSERT_NE(runtime, nullptr);
    auto* runtimeMarker = runtime->FindObject("Marker");
    ASSERT_NE(runtimeMarker, nullptr);
    // Lua director +1.0 and WASM auxiliary +0.25 per fixed step.
    const float expected =
        1.25f * static_cast<float>(stats.fixedStepCount);
    EXPECT_NEAR(runtimeMarker->GetTransform().GetPosition().x, expected,
                0.05f);

    session.Stop();
    float editPos[3] = {};
    ASSERT_TRUE(session.GetEntityPosition(marker, editPos));
    EXPECT_FLOAT_EQ(editPos[0], 0.0f);
}

TEST(AgentEvalSuite, FixedStepBurstIsCappedAndCounted) {
    BlankEvalProject project;
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "burst.lua",
        "_PERSIST = _PERSIST or { steps = 0 }\n"
        "function OnCreate() _PERSIST.steps = 0 end\n"
        "function OnUpdate(dt) end\n"
        "function OnFixedUpdate(fixedDt)\n"
        "  _PERSIST.steps = (_PERSIST.steps or 0) + 1\n"
        "end\n");
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t entity = session.CreateEntity("BurstEntity");
    ASSERT_GE(entity, 0);
    const int32_t script = session.ImportAsset("assets/project/burst.lua", 1);
    ASSERT_GE(script, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(script, entity)) << session.GetLastError();
    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    // A 0.5 s stall would be 30 fixed steps; only the 4-step catch-up cap runs.
    ASSERT_TRUE(session.RuntimeTick(0.5f)) << session.GetRuntimeError();
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_EQ(4u, stats.fixedStepCount);
    EXPECT_GE(stats.fixedStepDropped, 25u);
    EXPECT_EQ(4u, stats.fixedStepCap);
    EXPECT_EQ(4, session.RuntimePersistInt("steps", -1));
    session.Stop();
}

TEST(AgentEvalSuite, FixedStepTimestepIsProjectConfigurable) {
    BlankEvalProject project;
    fs::create_directories(project.root / "assets" / "config");
    BlankEvalProject::Write(
        project.root / "assets" / "config" / "engine_settings.json",
        R"({"Physics":{"fixedTimestep":0.0333333333333333}})");
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "timestep.lua",
        "_PERSIST = _PERSIST or { steps = 0 }\n"
        "function OnCreate() _PERSIST.steps = 0 end\n"
        "function OnUpdate(dt) end\n"
        "function OnFixedUpdate(fixedDt)\n"
        "  _PERSIST.steps = (_PERSIST.steps or 0) + 1\n"
        "end\n");
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t entity = session.CreateEntity("TimestepEntity");
    ASSERT_GE(entity, 0);
    const int32_t script =
        session.ImportAsset("assets/project/timestep.lua", 1);
    ASSERT_GE(script, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(script, entity)) << session.GetLastError();
    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    for (int frame = 0; frame < 60; ++frame) {
        ASSERT_TRUE(session.RuntimeTick(1.0f / 60.0f))
            << "frame " << frame << ": " << session.GetRuntimeError();
    }
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    // Project settings file replaces the 1/60 default with 1/30: one real
    // second of 60 Hz frames is ~30 fixed steps, not 60.
    EXPECT_NEAR(stats.fixedStepSeconds, 1.0f / 30.0f, 1e-6f);
    EXPECT_EQ(2u, stats.fixedStepCap);
    EXPECT_GE(stats.fixedStepCount, 29u);
    EXPECT_LE(stats.fixedStepCount, 31u);
    EXPECT_EQ(static_cast<int32_t>(stats.fixedStepCount),
              session.RuntimePersistInt("steps", -1));
    session.Stop();
}

TEST(AgentEvalSuite, FixedStepBurstCapScalesWithTimestep) {
    BlankEvalProject project;
    fs::create_directories(project.root / "assets" / "config");
    BlankEvalProject::Write(
        project.root / "assets" / "config" / "engine_settings.json",
        R"({"Physics":{"fixedTimestep":0.0333333333333333}})");
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "burst.lua",
        "_PERSIST = _PERSIST or { steps = 0 }\n"
        "function OnCreate() _PERSIST.steps = 0 end\n"
        "function OnUpdate(dt) end\n"
        "function OnFixedUpdate(fixedDt)\n"
        "  _PERSIST.steps = (_PERSIST.steps or 0) + 1\n"
        "end\n");
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t entity = session.CreateEntity("BurstEntity");
    ASSERT_GE(entity, 0);
    const int32_t script = session.ImportAsset("assets/project/burst.lua", 1);
    ASSERT_GE(script, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(script, entity)) << session.GetLastError();
    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    // 1/30 s steps keep the same 4/60 s catch-up window: 2 steps per stalled
    // frame instead of the default 4.
    ASSERT_TRUE(session.RuntimeTick(0.5f)) << session.GetRuntimeError();
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_EQ(2u, stats.fixedStepCount);
    EXPECT_EQ(2u, stats.fixedStepCap);
    EXPECT_GE(stats.fixedStepDropped, 12u);
    EXPECT_LE(stats.fixedStepDropped, 14u);
    EXPECT_EQ(2, session.RuntimePersistInt("steps", -1));
    session.Stop();
}

TEST(AgentEvalSuite, FixedStepCatchUpCapIsProjectConfigurable) {
    BlankEvalProject project;
    fs::create_directories(project.root / "assets" / "config");
    BlankEvalProject::Write(
        project.root / "assets" / "config" / "engine_settings.json",
        R"({"Physics":{"fixedTimestep":0.0333333333333333,
            "maxCatchUpSteps":10}})");
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "capped.lua",
        "_PERSIST = _PERSIST or { steps = 0 }\n"
        "function OnCreate() _PERSIST.steps = 0 end\n"
        "function OnUpdate(dt) end\n"
        "function OnFixedUpdate(fixedDt)\n"
        "  _PERSIST.steps = (_PERSIST.steps or 0) + 1\n"
        "end\n");
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t entity = session.CreateEntity("CappedEntity");
    ASSERT_GE(entity, 0);
    const int32_t script = session.ImportAsset("assets/project/capped.lua", 1);
    ASSERT_GE(script, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(script, entity)) << session.GetLastError();
    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    // An explicit maxCatchUpSteps=10 overrides the 2-step derived cap for the
    // same 1/30 s fixed step and exceeds the old physics batch limit of 8,
    // because each fixed tick advances physics by exactly one substep.
    ASSERT_TRUE(session.RuntimeTick(0.5f)) << session.GetRuntimeError();
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_EQ(10u, stats.fixedStepCount);
    EXPECT_EQ(10u, stats.fixedStepCap);
    EXPECT_GE(stats.fixedStepDropped, 4u);
    EXPECT_LE(stats.fixedStepDropped, 6u);
    EXPECT_EQ(10, session.RuntimePersistInt("steps", -1));
    session.Stop();
}

TEST(AgentEvalSuite, FixedStepInterleavesPhysicsWithScriptCallbacks) {
    BlankEvalProject project;
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "interleave.lua",
        "_PERSIST = _PERSIST or {}\n"
        "function OnCreate()\n"
        "  _PERSIST.steps = 0\n"
        "  _PERSIST.moved = 0\n"
        "  _PERSIST.update_moved = 0\n"
        "end\n"
        "function OnUpdate(dt)\n"
        "  local b = Engine.entity.find('Body')\n"
        "  if b ~= nil then\n"
        "    local _, y, _ = Engine.transform.get_position(b)\n"
        "    if y < 2.999 then _PERSIST.update_moved = 1 end\n"
        "  end\n"
        "end\n"
        "function OnFixedUpdate(fixedDt)\n"
        "  _PERSIST.steps = (_PERSIST.steps or 0) + 1\n"
        "  local b = Engine.entity.find('Body')\n"
        "  if b ~= nil then\n"
        "    local _, y, _ = Engine.transform.get_position(b)\n"
        "    if y < 2.999 then _PERSIST.moved = (_PERSIST.moved or 0) + 1 end\n"
        "  end\n"
        "end\n");
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t body = session.CreateEntity("Body");
    ASSERT_GE(body, 0);
    const float pos[3] = {0.0f, 3.0f, 0.0f};
    ASSERT_TRUE(session.SetEntityPosition(body, pos))
        << session.GetLastError();
    ASSERT_TRUE(session.AddComponent(body, "Collider"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "shape", "Box3D"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "halfX", "0.5"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "halfY", "0.5"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "Collider", "halfZ", "0.5"))
        << session.GetLastError();
    ASSERT_TRUE(session.AddComponent(body, "RigidBody"))
        << session.GetLastError();
    ASSERT_TRUE(session.SetComponentProperty(body, "RigidBody", "motionType",
                                             "Dynamic"))
        << session.GetLastError();
    const int32_t scriptEntity = session.CreateEntity("InterleaveEntity");
    ASSERT_GE(scriptEntity, 0);
    const int32_t script =
        session.ImportAsset("assets/project/interleave.lua", 1);
    ASSERT_GE(script, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(script, scriptEntity))
        << session.GetLastError();
    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();
    // One frame of 1/30 s at the default 1/60 s step dispatches two fixed
    // ticks; each tick runs OnFixedUpdate and then exactly one physics
    // substep. With the old batched order both callbacks saw y=3.0.
    ASSERT_TRUE(session.RuntimeTick(1.0f / 30.0f))
        << session.GetRuntimeError();
    editor_bridge::EditorSession::RuntimeStats stats;
    ASSERT_TRUE(session.GetRuntimeStats(&stats));
    EXPECT_EQ(2u, stats.fixedStepCount);
    EXPECT_EQ(0u, stats.fixedStepDropped);
    EXPECT_EQ(2, session.RuntimePersistInt("steps", -1));
    // Tick 1 runs before substep 1 and sees the authored y=3.0; tick 2 sees
    // the body already moved by substep 1.
    EXPECT_EQ(1, session.RuntimePersistInt("moved", -1));
    // Variable OnUpdate runs after the fixed loop and observes the final
    // post-physics state.
    EXPECT_EQ(1, session.RuntimePersistInt("update_moved", -1));
    session.Stop();
}

TEST(AgentEvalSuite, ConsolePlayStopDriveEditorSessionTransport) {
    BlankEvalProject project;
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "transport.lua",
        "_PERSIST = _PERSIST or { steps = 0 }\n"
        "function OnCreate() _PERSIST.steps = 0 end\n"
        "function OnUpdate(dt) end\n"
        "function OnFixedUpdate(fixedDt)\n"
        "  _PERSIST.steps = (_PERSIST.steps or 0) + 1\n"
        "end\n");
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t entity = session.CreateEntity("TransportEntity");
    ASSERT_GE(entity, 0);
    const int32_t script = session.ImportAsset("assets/project/transport.lua", 1);
    ASSERT_GE(script, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(script, entity)) << session.GetLastError();

    auto& registry = Engine::ConsoleCommandRegistry::Instance();
    std::string out;
    ASSERT_TRUE(registry.Execute("play", out));
    EXPECT_NE(out.find("Play mode activated"), std::string::npos) << out;
    EXPECT_TRUE(session.IsPlaying());
    ASSERT_TRUE(session.RuntimeTick(1.0f / 30.0f))
        << session.GetRuntimeError();
    EXPECT_EQ(2, session.RuntimePersistInt("steps", -1));

    ASSERT_TRUE(registry.Execute("play", out));
    EXPECT_NE(out.find("Already playing"), std::string::npos) << out;
    EXPECT_TRUE(session.IsPlaying());

    ASSERT_TRUE(registry.Execute("stop", out));
    EXPECT_NE(out.find("Play mode stopped"), std::string::npos) << out;
    EXPECT_FALSE(session.IsPlaying());
    ASSERT_TRUE(registry.Execute("stop", out));
    EXPECT_NE(out.find("Not playing"), std::string::npos) << out;
}

TEST(AgentEvalSuite, ConsolePhysicsSpeedScalesEditorRuntimeDelta) {
    BlankEvalProject project;
    BlankEvalProject::Write(
        project.root / "assets" / "project" / "speed.lua",
        "function OnCreate() end\n"
        "function OnUpdate(dt)\n"
        "  local marker = Engine.entity.find('Marker')\n"
        "  local x, y, z = Engine.transform.get_position(marker)\n"
        "  Engine.transform.set_position(marker, x + dt, y, z)\n"
        "end\n");
    struct TimeScaleGuard {
        ~TimeScaleGuard() { Engine::Time::SetTimeScale(1.0f); }
    } timeScaleGuard;
    Engine::Time::SetTimeScale(1.0f);

    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t entity = session.CreateEntity("SpeedEntity");
    const int32_t marker = session.CreateEntity("Marker");
    ASSERT_GE(entity, 0);
    ASSERT_GE(marker, 0);
    const int32_t script = session.ImportAsset("assets/project/speed.lua", 1);
    ASSERT_GE(script, 0) << session.GetLastError();
    ASSERT_TRUE(session.AssignScript(script, entity)) << session.GetLastError();
    ASSERT_TRUE(session.Play(-1))
        << session.GetLastError() << " runtime="
        << session.GetRuntimeError();

    auto* runtime = session.GetRuntimeScene();
    ASSERT_NE(runtime, nullptr);
    auto* runtimeMarker = runtime->FindObject("Marker");
    ASSERT_NE(runtimeMarker, nullptr);
    ASSERT_TRUE(session.RuntimeTick(0.1f)) << session.GetRuntimeError();
    EXPECT_NEAR(runtimeMarker->GetTransform().GetPosition().x, 0.1f, 1e-4f);

    auto& registry = Engine::ConsoleCommandRegistry::Instance();
    std::string out;
    ASSERT_TRUE(registry.Execute("phys_speed 2.0", out));
    EXPECT_NE(out.find("2.000000"), std::string::npos) << out;
    ASSERT_TRUE(session.RuntimeTick(0.1f)) << session.GetRuntimeError();
    EXPECT_NEAR(runtimeMarker->GetTransform().GetPosition().x, 0.3f, 1e-4f);

    Engine::Time::SetTimeScale(0.0f);
    ASSERT_TRUE(session.RuntimeTick(0.1f)) << session.GetRuntimeError();
    EXPECT_NEAR(runtimeMarker->GetTransform().GetPosition().x, 0.3f, 1e-4f)
        << "zero timescale must freeze the runtime delta";
    session.Stop();
}

TEST(AgentEvalSuite, InvalidWasmSceneScriptFailsClosedWithoutEnteringPlay) {
    BlankEvalProject project;
    BlankEvalProject::Write(project.root / "assets" / "project" / "bad.wasm",
                            "not a wasm module");
    editor_bridge::EditorSession session;
    ASSERT_TRUE(session.OpenProjectRooted(
        project.root.string(), "assets/project/manifest.json",
        "assets/project/Main.scene"))
        << session.GetLastError();
    const int32_t scriptIndex =
        session.ImportAsset("assets/project/bad.wasm", 1);
    ASSERT_GE(scriptIndex, 0) << session.GetLastError();
    EXPECT_FALSE(session.Play(scriptIndex));
    EXPECT_FALSE(session.IsPlaying());
    EXPECT_FALSE(session.GetRuntimeError().empty());
}

TEST(AgentEvalSuite, EvalScenarioIsDeterministicAcrossRuns) {
    EvalSnapshot first;
    EvalSnapshot second;
    RunEvalScenario(first);
    RunEvalScenario(second);
    EXPECT_EQ(first.ticks, second.ticks);
    EXPECT_FLOAT_EQ(first.markerX, second.markerX);
    EXPECT_FLOAT_EQ(first.bodyY, second.bodyY);
    EXPECT_EQ(first.runtimeError, second.runtimeError);
}

} // namespace
