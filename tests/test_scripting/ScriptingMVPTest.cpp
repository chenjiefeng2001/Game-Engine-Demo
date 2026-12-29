/**
 * @file ScriptingMVPTest.cpp
 * @brief Scripting MVP 验收测试（S1-S5，见 docs/GPU-Physics-v3.0 · Scripting 主线）
 *
 *   S1 Runtime        : Lua 5.4 VM 启动 / 执行 / 返回值
 *   S2 API Boundary   : Engine.* 稳定边界（log / time_now / random / api_version）
 *   S3 Lifecycle      : OnCreate -> OnUpdate* -> OnFixedUpdate -> OnDestroy
 *   S4 Reload State   : _PERSIST 表跨 Reload 保留；瞬态全局重建
 *   S5 Isolation      : 语法错误 / 运行时错误 / 死循环预算 / 沙箱剥离
 */

#include <gtest/gtest.h>
#include "Engine/Scripting/LuaEngine.h"
#include "Engine/Scripting/ScriptInstance.h"
#include "Engine/Scripting/ScriptAPI.h"
#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Scripting/LuaTypeStubs.h"
#include "Engine/Scripting/LuaCoroutineScheduler.h"
#include "Engine/Scripting/LuaDebugSession.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <set>
#include <sstream>
#include <thread>
#include <fstream>
#include <filesystem>
#include <chrono>
#include <cstdio>

extern "C" {
#include <lua.h>
}

using namespace Engine::Scripting;

namespace {
    const std::string kScratchDir = "script_mvp_scratch";

    void WriteScript(const std::string& name, const std::string& content) {
        std::error_code ec;
        std::filesystem::create_directories(kScratchDir, ec);
        const std::string path = kScratchDir + "/" + name;
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << content;
    }

    std::string ScriptPath(const std::string& name) { return kScratchDir + "/" + name; }

    class DapTestClient {
    public:
        explicit DapTestClient(LuaDebugSession& session) : m_Session(session) {}

        nlohmann::json Send(const std::string& command,
                            nlohmann::json arguments = nlohmann::json::object()) {
            const int64_t requestSeq = m_NextSeq++;
            nlohmann::json request;
            request["seq"] = requestSeq;
            request["type"] = "request";
            request["command"] = command;
            request["arguments"] = std::move(arguments);
            m_Session.Feed(LuaDebugSession::FrameJson(request.dump()));
            const auto deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(5);
            for (;;) {
                for (auto it = m_Pending.begin(); it != m_Pending.end(); ++it) {
                    if (it->value("type", "") == "response" &&
                        it->value("request_seq", int64_t{0}) == requestSeq) {
                        auto response = std::move(*it);
                        m_Pending.erase(it);
                        return response;
                    }
                }
                auto drained = Drain();
                m_Pending.insert(m_Pending.end(),
                                 std::make_move_iterator(drained.begin()),
                                 std::make_move_iterator(drained.end()));
                if (std::chrono::steady_clock::now() >= deadline) {
                    return nlohmann::json();
                }
                m_Session.WaitForMessage(std::chrono::milliseconds(20));
            }
        }

        nlohmann::json WaitEvent(const std::string& event, int timeoutMs = 5000) {
            const auto deadline = std::chrono::steady_clock::now() +
                                  std::chrono::milliseconds(timeoutMs);
            for (;;) {
                for (auto it = m_Pending.begin(); it != m_Pending.end(); ++it) {
                    if (it->value("type", "") == "event" &&
                        it->value("event", "") == event) {
                        auto result = std::move(*it);
                        m_Pending.erase(it);
                        return result;
                    }
                }
                auto drained = Drain();
                m_Pending.insert(m_Pending.end(),
                                 std::make_move_iterator(drained.begin()),
                                 std::make_move_iterator(drained.end()));
                if (std::chrono::steady_clock::now() >= deadline) {
                    return nlohmann::json();
                }
                m_Session.WaitForMessage(std::chrono::milliseconds(20));
            }
        }

        std::vector<nlohmann::json> TakePending() {
            std::vector<nlohmann::json> result;
            result.swap(m_Pending);
            return result;
        }

    private:
        std::vector<nlohmann::json> Drain() {
            std::vector<nlohmann::json> parsed;
            for (const auto& body : m_Session.DrainMessages()) {
                auto value = nlohmann::json::parse(body, nullptr, false);
                if (!value.is_discarded()) parsed.push_back(std::move(value));
            }
            return parsed;
        }

        LuaDebugSession& m_Session;
        int64_t m_NextSeq = 1;
        std::vector<nlohmann::json> m_Pending;
    };

    const nlohmann::json* FindDapVariable(const nlohmann::json& variables,
                                          const std::string& name) {
        if (!variables.is_array()) return nullptr;
        for (const auto& variable : variables) {
            if (variable.value("name", "") == name) return &variable;
        }
        return nullptr;
    }
}

// ── 探针：ResetGlobalState 孤立验证 ─────────────────────────
TEST(ScriptingMVPTest, S4b_ResetGlobalState_CleanWipe) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    ASSERT_TRUE(eng.RunString("x = 1"));
    std::printf("    [PROBE-R] calling reset...\n"); fflush(stdout);
    eng.ResetGlobalState();
    std::printf("    [PROBE-R] survived\n"); fflush(stdout);
    EXPECT_TRUE(eng.RunString("assert(x == nil)"));
}
TEST(ScriptingMVPTest, S1_Runtime_Basics) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    EXPECT_TRUE(eng.RunString("function add(a) return a + 2 end"));
    EXPECT_EQ(eng.CallFunctionInt("add", 40), 42);
    eng.Shutdown();
}

// ── S2: API Boundary ────────────────────────────────────────
TEST(ScriptingMVPTest, S2_EngineAPIBoundary) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    ScriptAPI::RegisterAll(eng);

    EXPECT_TRUE(eng.RunString(
        "assert(type(Engine) == 'table')\n"
        "assert(type(Engine.log.info) == 'function')\n"
        "assert(type(Engine.time.now) == 'function')\n"
        "assert(Engine.api_version >= 2.0)\n"));

    EXPECT_TRUE(eng.RunString(
        "local t = Engine.time.now()\n"
        "assert(type(t) == 'number' and t >= 0, 't=' .. tostring(t))\n"
        "local r = Engine.random(1.0, 2.0)\n"
        "assert(r >= 1.0 and r <= 2.0, 'r=' .. tostring(r))\n"))
        << eng.GetLastError().message;
    eng.Shutdown();
}

// ── S3: Lifecycle ───────────────────────────────────────────
TEST(ScriptingMVPTest, S3_Lifecycle_CallbackOrderAndCounts) {
    WriteScript("lifecycle.lua",
        "_PERSIST = _PERSIST or {}\n"
        "created  = 0\n"
        "updated  = 0\n"
        "fixed    = 0\n"
        "function OnCreate()          created = created + 1; _PERSIST.created_total = (_PERSIST.created_total or 0) + 1 end\n"
        "function OnUpdate(dt)        updated = updated + dt end\n"
        "function OnFixedUpdate(fdt)  fixed   = fixed + 1 end\n"
        "function OnDestroy()         destroyed = (destroyed or 0) + 1 end\n");

    ScriptInstance inst;
    ScriptInstance::Config cfg;
    cfg.instructionBudget = 5000000;
    ASSERT_TRUE(inst.Initialize(ScriptPath("lifecycle.lua"), cfg));

    inst.OnCreate();
    inst.OnUpdate(1.0f);
    inst.OnUpdate(2.0f);
    inst.OnFixedUpdate(0.016f);

    auto* eng = inst.GetEngine();
    EXPECT_EQ(eng->GetGlobalInt("created"), 1);
    // dt 累加（浮点求和容差）
    EXPECT_NEAR(eng->GetGlobalDouble("updated"), 3.0, 1e-5);
    EXPECT_EQ(eng->GetGlobalInt("fixed"), 1);

    inst.OnDestroy();
    EXPECT_EQ(inst.GetOnCreateCount(), 1u);
    EXPECT_EQ(inst.GetOnDestroyCount(), 1u);
    inst.Shutdown();
    EXPECT_EQ(inst.GetOnDestroyCount(), 1u);
    inst.Shutdown();
    EXPECT_EQ(inst.GetOnDestroyCount(), 1u);
}

// ── S4: Reload 持久状态 ─────────────────────────────────────
TEST(ScriptingMVPTest, S4_Reload_PreservesPersistState) {
    WriteScript("persist.lua",
        "_PERSIST = _PERSIST or {}\n"
        "_PERSIST.counter = (_PERSIST.counter or 0) + 1\n"
        "transient_runs = (transient_runs or 0) + 1\n");

    ScriptInstance inst;
    ASSERT_TRUE(inst.Initialize(ScriptPath("persist.lua")));

    auto* eng = inst.GetEngine();
    EXPECT_EQ(eng->GetGlobalInt("transient_runs"), 1);
    // 嵌套表字段断言须在 Lua 内完成（GetGlobal* 只读顶层全局）
    EXPECT_TRUE(eng->RunString("assert(_PERSIST.counter == 1, 'c=' .. tostring(_PERSIST.counter))"))
        << eng->GetLastError().message;

    ASSERT_TRUE(inst.Reload());
    // 持久状态：counter 继续累加（= 2）；瞬态全局：随新代码重建归位
    EXPECT_TRUE(eng->RunString(
        "assert(_PERSIST.counter == 2, 'c=' .. tostring(_PERSIST and _PERSIST.counter))\n"
        "assert(transient_runs == 1)\n"))
        << eng->GetLastError().message;
}

// ── S5a: 语法错误隔离 ───────────────────────────────────────
TEST(ScriptingMVPTest, S5a_SyntaxError_GracefulFailure) {
    WriteScript("broken_syntax.lua", "function broken( end end end");
    ScriptInstance inst;
    EXPECT_FALSE(inst.Initialize(ScriptPath("broken_syntax.lua")));
    EXPECT_FALSE(inst.IsValid());
}

// ── S5b: 运行时错误隔离 ─────────────────────────────────────
TEST(ScriptingMVPTest, S5b_RuntimeError_InstanceSurvives) {
    WriteScript("runtime_err.lua",
        "function OnUpdate(dt) error('boom from OnUpdate') end\n"
        "function ping() return 7 end\n");

    ScriptInstance inst;
    ScriptInstance::Config cfg;
    cfg.instructionBudget = 2000000;
    ASSERT_TRUE(inst.Initialize(ScriptPath("runtime_err.lua"), cfg));

    inst.OnUpdate(0.016f);                       // 错误被 pcall 捕获并记录
    EXPECT_NE(inst.GetEngine()->GetLastError().message.find("boom"),
              std::string::npos);

    // 引擎仍可用：后续调用正常
    EXPECT_TRUE(inst.GetEngine()->RunString("assert(true)"));
    EXPECT_EQ(inst.GetEngine()->CallFunctionInt("ping"), 7);
    EXPECT_TRUE(inst.IsValid());
}

// ── S5c: 死循环防护（指令预算）─────────────────────────────
TEST(ScriptingMVPTest, S5c_InfiniteLoop_AbortedByBudget) {
    WriteScript("infinite.lua",
        "budget_hits = 0\n"
        "function OnUpdate(dt) while true do budget_hits = budget_hits + 1 end end\n");

    ScriptInstance inst;
    ScriptInstance::Config cfg;
    cfg.instructionBudget = 200000;            // 极小预算 → 快速中止
    ASSERT_TRUE(inst.Initialize(ScriptPath("infinite.lua"), cfg));

    const auto t0 = std::chrono::steady_clock::now();
    inst.OnUpdate(0.016f);
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0).count();

    std::printf("    [S5c] abort took %.2f ms\n", ms);
    EXPECT_LT(ms, 2000.0) << "instruction budget failed to abort infinite loop";
    EXPECT_NE(inst.GetEngine()->GetLastError().message.find("budget"),
              std::string::npos);
    // 引擎存活
    EXPECT_TRUE(inst.GetEngine()->RunString("assert(true)"));
}

// ── S5d: 沙箱剥离危险全局 ───────────────────────────────────
TEST(ScriptingMVPTest, S5d_Sandbox_StripsDangerousGlobals) {
    LuaEngine eng;
    eng.EnableSandbox(true);
    ASSERT_TRUE(eng.Init());

    EXPECT_TRUE(eng.RunString(
        "assert(os ~= nil and os.execute == nil and os.exit == nil)\n"
        "assert(io == nil)\n"
        "assert(require == nil and loadfile == nil and dofile == nil)\n"
        "assert(type(os.time) == 'function')\n"));  // 安全子集保留
    eng.Shutdown();
}


// ── S6: hardening regressions from the C#/Lua audit ──────────
TEST(ScriptingMVPTest, S6_ErrorAndPrintSafety) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());

    // Non-string print/log_error arguments must not dereference null.
    EXPECT_TRUE(eng.RunString(
        "print(nil); print({}); print(function() end); "
        "log_error(nil); log_error({});"));

    // Non-string error objects must be reported safely with traceback data.
    EXPECT_FALSE(eng.RunString("error({ code = 7 })"));
    EXPECT_FALSE(eng.GetLastError().message.empty());
    EXPECT_FALSE(eng.GetLastError().traceback.empty());

    EXPECT_FALSE(eng.RunString("error('boom')"));
    EXPECT_NE(eng.GetLastError().message.find("boom"), std::string::npos);
    EXPECT_NE(eng.GetLastError().traceback.find("stack traceback"),
              std::string::npos);
    eng.Shutdown();
}

TEST(ScriptingMVPTest, S6_NullStateGuards) {
    LuaEngine eng;
    EXPECT_FALSE(eng.RunString("return 1"));
    EXPECT_FALSE(eng.CallFunctionVoid("missing"));
    EXPECT_FALSE(eng.CallFunctionVoidWithArg("missing", 1.0));
    EXPECT_EQ(eng.CallFunctionInt("missing"), 0);
    EXPECT_DOUBLE_EQ(eng.CallFunctionDouble("missing"), 0.0);
    EXPECT_TRUE(eng.CallFunctionString("missing").empty());
    EXPECT_EQ(eng.GetGlobalInt("missing", 7), 7);
    EXPECT_DOUBLE_EQ(eng.GetGlobalDouble("missing", 2.5), 2.5);
    EXPECT_EQ(eng.GetGlobalString("missing", "fallback"), "fallback");
    EXPECT_TRUE(eng.GetGlobalBool("missing", true));
    eng.SetGlobal("g", 1);
    ASSERT_TRUE(eng.Init());
    eng.SetGlobal("g", 3);
    eng.Shutdown();
    EXPECT_EQ(eng.GetGlobalInt("g", 9), 9);
    EXPECT_FALSE(eng.RunFile("does/not/exist.lua"));
}

TEST(ScriptingMVPTest, S6_StackPurityAcrossRuns) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    const int base = lua_gettop(eng.GetState());
    for (int i = 0; i < 200; ++i) {
        ASSERT_TRUE(eng.RunString("return 1, 2, 3, 4, 5"));
        ASSERT_TRUE(eng.RunString("local value = 1"));
    }
    EXPECT_EQ(lua_gettop(eng.GetState()), base);
    EXPECT_TRUE(eng.RunString("assert(true)"));
    eng.Shutdown();
}

TEST(ScriptingMVPTest, S6_RunFileBudgetAndPcallBypass) {
    WriteScript("top_infinite.lua", "while true do end\n");
    ScriptInstance::Config cfg;
    cfg.instructionBudget = 50000;
    ScriptInstance inst;
    auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(inst.Initialize(ScriptPath("top_infinite.lua"), cfg));
    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    EXPECT_LT(ms, 2000.0);
    EXPECT_NE(inst.GetLastError().find("budget"), std::string::npos);
    EXPECT_FALSE(inst.IsValid());

    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    eng.SetInstructionBudget(50000);
    start = std::chrono::steady_clock::now();
    EXPECT_FALSE(eng.RunString(
        "while true do pcall(function() while true do end end) end"));
    const double bypassMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    EXPECT_LT(bypassMs, 2000.0);
    EXPECT_NE(eng.GetLastError().message.find("budget"), std::string::npos);
    EXPECT_TRUE(eng.RunString("assert(true)"));
    eng.Shutdown();
}

TEST(ScriptingMVPTest, S6_HardenedSandboxGlobals) {
    LuaEngine eng;
    eng.EnableSandbox(true);
    ASSERT_TRUE(eng.Init());
    EXPECT_TRUE(eng.RunString(
        "assert(debug == nil)\n"
        "assert(io == nil and package == nil)\n"
        "assert(load == nil and loadfile == nil and dofile == nil and require == nil)\n"
        "assert(string.dump == nil)\n"
        "assert(os ~= nil and os.execute == nil and os.remove == nil and os.exit == nil)\n"
        "assert(type(os.time) == 'function' and type(os.clock) == 'function')\n"))
        << eng.GetLastError().message;
    eng.Shutdown();
}

TEST(ScriptingMVPTest, S6_RegisterFunctionReplacementKeepsOldClosureAlive) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    eng.RegisterFunction("probe", [](lua_State* L) {
        lua_pushinteger(L, 1);
        return 1;
    });
    ASSERT_TRUE(eng.RunString("saved_probe = probe; assert(saved_probe() == 1)"));
    eng.RegisterFunction("probe", [](lua_State* L) {
        lua_pushinteger(L, 2);
        return 1;
    });
    ASSERT_TRUE(eng.RunString(
        "assert(saved_probe() == 1); assert(probe() == 2)"));
    eng.Shutdown();
}

TEST(ScriptingMVPTest, S6_ExecuteErrorsAndCallbackCache) {
    WriteScript("dynamic_cb.lua", "value = 0\n");
    ScriptInstance inst;
    ASSERT_TRUE(inst.Initialize(ScriptPath("dynamic_cb.lua")));
    ASSERT_TRUE(inst.Execute(
        "function OnUpdate(dt) value = value + 1 end"));
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_EQ(inst.GetEngine()->GetGlobalInt("value"), 1);
    EXPECT_FALSE(inst.Execute("error('console boom')"));
    EXPECT_NE(inst.GetLastError().find("console boom"), std::string::npos);

}

TEST(ScriptingMVPTest, S6_FailedReloadInvalidatesInstance) {
    WriteScript("reload_then_broken.lua",
        "function OnUpdate(dt) end\n");
    ScriptInstance inst;
    ASSERT_TRUE(inst.Initialize(ScriptPath("reload_then_broken.lua")));
    WriteScript("reload_then_broken.lua", "function broken( end end\n");
    EXPECT_FALSE(inst.Reload());
    EXPECT_FALSE(inst.IsValid());
    EXPECT_FALSE(inst.OnUpdate(0.1f));
    EXPECT_FALSE(inst.GetLastError().empty());
}

TEST(ScriptingMVPTest, S6_RandomDeterministicAndClockReset) {
    LuaEngine a;
    LuaEngine b;
    ASSERT_TRUE(a.Init());
    ASSERT_TRUE(b.Init());
    ScriptAPI::RegisterAll(a);
    ScriptAPI::RegisterAll(b);
    ASSERT_TRUE(a.RunString(
        "r1 = Engine.random(); r2 = Engine.random(10, 20); r3 = Engine.random(5)"));
    ASSERT_TRUE(b.RunString(
        "r1 = Engine.random(); r2 = Engine.random(10, 20); r3 = Engine.random(5)"));
    EXPECT_DOUBLE_EQ(a.GetGlobalDouble("r1"), b.GetGlobalDouble("r1"));
    EXPECT_DOUBLE_EQ(a.GetGlobalDouble("r2"), b.GetGlobalDouble("r2"));
    EXPECT_DOUBLE_EQ(a.GetGlobalDouble("r3"), b.GetGlobalDouble("r3"));
    EXPECT_GE(a.GetGlobalDouble("r2"), 10.0);
    EXPECT_LE(a.GetGlobalDouble("r2"), 20.0);
    EXPECT_GE(a.GetGlobalDouble("r3"), 0.0);
    EXPECT_LE(a.GetGlobalDouble("r3"), 5.0);

    ASSERT_TRUE(a.RunString("time_before_reset = Engine.time.now()"));
    ScriptAPI::ResetClockOrigin();
    ASSERT_TRUE(a.RunString("time_after_reset = Engine.time.now()"));
    EXPECT_GE(a.GetGlobalDouble("time_after_reset"), 0.0);
    EXPECT_LE(a.GetGlobalDouble("time_after_reset"), 0.5);
    a.Shutdown();
    b.Shutdown();
}

// ── U2.1: 内存配额 ──────────────────────────────────────────
TEST(ScriptingMVPTest, U21_MemoryQuota_BlocksRunawayAllocation) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    eng.SetMemoryLimitBytes(512u * 1024u);
    const size_t usedAfterInit = eng.GetMemoryUsedBytes();
    EXPECT_GT(usedAfterInit, 0u);
    EXPECT_LE(usedAfterInit, eng.GetMemoryLimitBytes());

    EXPECT_FALSE(eng.RunString(
        "blob = {}\n"
        "for i = 1, 100000 do blob[i] = string.rep('x', 1024) end\n"));
    EXPECT_NE(eng.GetLastError().message.find("memory budget"),
              std::string::npos);
    EXPECT_LE(eng.GetMemoryUsedBytes(), eng.GetMemoryLimitBytes());
    EXPECT_GT(eng.GetPeakMemoryBytes(), 0u);
    EXPECT_TRUE(eng.IsMemoryQuotaExceeded());

    // The VM remains usable after the quota failure is contained.
    eng.SetMemoryLimitBytes(0);
    EXPECT_TRUE(eng.RunString("blob = nil; assert(true)"));
    EXPECT_FALSE(eng.IsMemoryQuotaExceeded());
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U21_MemoryQuota_CaughtErrorStillFailsCall) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    eng.SetMemoryLimitBytes(512u * 1024u);
    const std::string body =
        "local ok = pcall(function()\n"
        "  local t = {}\n"
        "  for i = 1, 100000 do t[i] = string.rep('y', 1024) end\n"
        "end)\n"
        "caught = not ok\n";
    EXPECT_FALSE(eng.RunString(body));
    EXPECT_NE(eng.GetLastError().message.find("memory budget"),
              std::string::npos);
    // Script may have observed pcall failure, but the top-level call fails closed.
    EXPECT_TRUE(eng.GetGlobalBool("caught", false));
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U21_MemoryQuota_ScriptInstanceConfig) {
    WriteScript("memory_quota.lua",
        "blob = {}\n"
        "for i = 1, 100000 do blob[i] = string.rep('z', 1024) end\n");
    ScriptInstance::Config cfg;
    cfg.memoryLimitBytes = 512u * 1024u;
    ScriptInstance inst;
    EXPECT_FALSE(inst.Initialize(ScriptPath("memory_quota.lua"), cfg));
    EXPECT_FALSE(inst.IsValid());
    EXPECT_NE(inst.GetLastError().find("memory budget"), std::string::npos);
}

// ── U2.2: 类型存根 ──────────────────────────────────────────
TEST(ScriptingMVPTest, U22_GeneratedStubsMatchManifest) {
    const std::string content = LuaTypeStubs::Build();
    EXPECT_NE(content.find("---@meta"), std::string::npos);
    EXPECT_NE(content.find("---@field info fun(msg: string)"),
              std::string::npos);
    EXPECT_NE(content.find("Engine.component"), std::string::npos);
    EXPECT_NE(content.find("function OnUpdate(dt) end"),
              std::string::npos);
    EXPECT_NE(content.find("function clamp(v, mn, mx) end"),
              std::string::npos);
    EXPECT_NE(content.find("random number"), std::string::npos);

    std::error_code ec;
    std::filesystem::create_directories(kScratchDir, ec);
    const std::string generated = ScriptPath("engine_api_stubs_test.lua");
    std::string error;
    ASSERT_TRUE(LuaTypeStubs::WriteFile(generated, &error)) << error;
    std::ifstream in(generated, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    EXPECT_EQ(buffer.str(), content);

    if (const char* overridePath = std::getenv("NOVA_LUA_STUB_OUTPUT")) {
        if (*overridePath) {
            ASSERT_TRUE(LuaTypeStubs::WriteFile(overridePath, &error)) << error;
        }
    }
    EXPECT_FALSE(LuaTypeStubs::WriteFile("", &error));
    EXPECT_FALSE(error.empty());
}

TEST(ScriptingMVPTest, U22_ManifestCoversLiveEngineApi) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    ScriptAPI::RegisterAll(eng);
    GameplayAPI::RegisterDomains(eng);
    LuaCoroutineScheduler scheduler(eng);
    ASSERT_TRUE(scheduler.Install());

    ASSERT_TRUE(eng.RunString(
        "local names = {}\n"
        "local function walk(prefix, tbl)\n"
        "  for k, v in pairs(tbl) do\n"
        "    if type(v) == 'function' then\n"
        "      names[#names + 1] = prefix .. k\n"
        "    elseif type(v) == 'table' then\n"
        "      walk(prefix .. k .. '.', v)\n"
        "    end\n"
        "  end\n"
        "end\n"
        "walk('Engine.', Engine)\n"
        "table.sort(names)\n"
        "api_function_names = table.concat(names, '\\n')\n"
        "assert(math.abs(Engine.api_version - 2.1) < 1e-9)\n"))
        << eng.GetLastError().message;

    std::set<std::string> live;
    std::istringstream lines(eng.GetGlobalString("api_function_names"));
    for (std::string line; std::getline(lines, line);) {
        if (!line.empty()) live.insert(line);
    }

    std::set<std::string> documented;
    for (const auto& entry : LuaTypeStubs::GetManifest()) {
        if (entry.kind == LuaApiStubKind::EngineMember) {
            documented.insert(entry.domain == "Engine"
                                  ? "Engine." + entry.name
                                  : entry.domain + "." + entry.name);
        } else if (entry.kind == LuaApiStubKind::GlobalFunction) {
            EXPECT_TRUE(eng.HasFunction(entry.name))
                << "documented global missing: " << entry.name;
        } else if (entry.kind == LuaApiStubKind::EngineConstant) {
            EXPECT_EQ(entry.name, "api_version");
        }
    }

    for (const auto& name : live) {
        EXPECT_TRUE(documented.count(name) == 1)
            << "live API function missing from stubs: " << name;
    }
    for (const auto& name : documented) {
        EXPECT_TRUE(live.count(name) == 1)
            << "stub documents a missing API function: " << name;
    }
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U22_CommittedStubFileIsCurrent) {
#ifdef NOVA_SOURCE_DIR
    const std::filesystem::path repoPath =
        std::filesystem::path(NOVA_SOURCE_DIR) / "assets" / "scripts" /
        "engine_api.d.lua";
#else
    const std::filesystem::path repoPath =
        std::filesystem::path("assets") / "scripts" / "engine_api.d.lua";
#endif
    ASSERT_TRUE(std::filesystem::exists(repoPath))
        << "missing committed stub file: " << repoPath.string();
    std::ifstream in(repoPath, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    EXPECT_EQ(buffer.str(), LuaTypeStubs::Build())
        << "assets/scripts/engine_api.d.lua is stale; regenerate it with "
           "LuaTypeStubs::WriteFile";
}

TEST(ScriptingMVPTest, U22_ProjectTypesExportWritesNovaTypesStub) {
    const std::filesystem::path projectRoot =
        std::filesystem::path(kScratchDir) / "types_project";
    std::string error;
    ASSERT_TRUE(LuaTypeStubs::WriteProjectTypes(projectRoot.string(), &error))
        << error;
    const auto target = projectRoot / ".nova" / "types" / "engine_api.d.lua";
    ASSERT_TRUE(std::filesystem::exists(target));
    std::ifstream in(target, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    EXPECT_EQ(buffer.str(), LuaTypeStubs::Build());
    EXPECT_FALSE(LuaTypeStubs::WriteProjectTypes("", &error));
}

// ── U2.3: 协程调度 ──────────────────────────────────────────
TEST(ScriptingMVPTest, U23_SchedulerRoundRobinAndDeterministicOrder) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaCoroutineScheduler scheduler(eng);
    ASSERT_TRUE(scheduler.Install());
    ASSERT_TRUE(eng.RunString(
        "log_text = ''\n"
        "local function worker(tag, count)\n"
        "  for i = 1, count do\n"
        "    log_text = log_text .. tag .. i .. ';'\n"
        "    Engine.coroutine.yield()\n"
        "  end\n"
        "  log_text = log_text .. tag .. 'done;'\n"
        "end\n"
        "idA = Engine.coroutine.start(worker, 'A', 2)\n"
        "idB = Engine.coroutine.start(worker, 'B', 1)\n"
        "assert(type(idA) == 'number' and type(idB) == 'number')\n"
        "assert(idA ~= idB and Engine.coroutine.count() == 2)\n"))
        << eng.GetLastError().message;

    auto stats = scheduler.GetStats();
    EXPECT_EQ(stats.started, 2u);
    EXPECT_EQ(stats.active, 2u);
    EXPECT_EQ(stats.pending, 2u);
    EXPECT_EQ(stats.resumed, 0u);

    EXPECT_EQ(scheduler.Tick(0.016f), 2u);
    EXPECT_EQ(eng.GetGlobalString("log_text"), "A1;B1;");
    stats = scheduler.GetStats();
    EXPECT_EQ(stats.resumed, 2u);
    EXPECT_EQ(stats.yielded, 2u);
    EXPECT_EQ(stats.active, 2u);
    EXPECT_EQ(stats.pending, 2u);

    EXPECT_EQ(scheduler.Tick(0.016f), 2u);
    EXPECT_EQ(eng.GetGlobalString("log_text"), "A1;B1;A2;Bdone;");
    stats = scheduler.GetStats();
    EXPECT_EQ(stats.completed, 1u);
    EXPECT_EQ(stats.active, 1u);
    EXPECT_EQ(stats.pending, 1u);

    EXPECT_EQ(scheduler.Tick(0.016f), 1u);
    EXPECT_EQ(eng.GetGlobalString("log_text"), "A1;B1;A2;Bdone;Adone;");
    stats = scheduler.GetStats();
    EXPECT_EQ(stats.completed, 2u);
    EXPECT_EQ(stats.active, 0u);
    EXPECT_EQ(stats.pending, 0u);
    EXPECT_EQ(eng.GetGlobalInt("idA", -1), 1);
    EXPECT_EQ(eng.GetGlobalInt("idB", -1), 2);
    EXPECT_EQ(scheduler.Tick(0.016f), 0u);
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U23_MaxResumesPerTickIsRespected) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaCoroutineScheduler scheduler(eng);
    LuaCoroutineScheduler::Config config;
    config.maxResumesPerTick = 2;
    ASSERT_TRUE(scheduler.Install(config));
    ASSERT_TRUE(eng.RunString(
        "progress_text = ''\n"
        "for index = 1, 3 do\n"
        "  local captured = index\n"
        "  Engine.coroutine.start(function()\n"
        "    progress_text = progress_text .. captured .. ';'\n"
        "    Engine.coroutine.yield()\n"
        "    progress_text = progress_text .. (captured + 10) .. ';'\n"
        "  end)\n"
        "end\n"
        "assert(Engine.coroutine.count() == 3)\n"))
        << eng.GetLastError().message;

    EXPECT_EQ(scheduler.Tick(0.016f), 2u);
    EXPECT_EQ(eng.GetGlobalString("progress_text"), "1;2;");
    EXPECT_EQ(scheduler.GetStats().pending, 3u);

    EXPECT_EQ(scheduler.Tick(0.016f), 2u);
    // One old yielding coroutine remains queued ahead of the third starter.
    EXPECT_EQ(eng.GetGlobalString("progress_text"), "1;2;3;11;");
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U23_QuotaAndCancelReleaseCoroutines) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaCoroutineScheduler scheduler(eng);
    LuaCoroutineScheduler::Config config;
    config.maxCoroutines = 2;
    ASSERT_TRUE(scheduler.Install(config));
    ASSERT_TRUE(eng.RunString(
        "ran = 0\n"
        "function job() ran = ran + 1; Engine.coroutine.yield() end\n"
        "id1 = Engine.coroutine.start(job)\n"
        "id2 = Engine.coroutine.start(job)\n"
        "id3, err = Engine.coroutine.start(job)\n"
        "assert(id1 and id2 and id3 == nil)\n"
        "assert(type(err) == 'string' and err:find('quota') ~= nil)\n"
        "assert(Engine.coroutine.count() == 2)\n"
        "assert(Engine.coroutine.cancel(id1) == true)\n"
        "assert(Engine.coroutine.cancel(id1) == false)\n"
        "assert(Engine.coroutine.count() == 1)\n"))
        << eng.GetLastError().message;

    EXPECT_EQ(scheduler.GetStats().cancelled, 1u);
    EXPECT_EQ(scheduler.ActiveCount(), 1u);
    EXPECT_EQ(scheduler.Tick(0.016f), 1u);
    EXPECT_EQ(eng.GetGlobalInt("ran"), 1);
    // After cancellation frees a slot a new coroutine can start.
    ASSERT_TRUE(eng.RunString(
        "id4 = Engine.coroutine.start(job)\n"
        "assert(id4 and Engine.coroutine.count() == 2)\n"))
        << eng.GetLastError().message;
    EXPECT_EQ(scheduler.Tick(0.016f), 2u);
    EXPECT_EQ(eng.GetGlobalInt("ran"), 2);
    EXPECT_EQ(scheduler.GetStats().completed, 1u);
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U23_ErrorAndInstructionBudgetStayIsolated) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    eng.SetInstructionBudget(50000);
    LuaCoroutineScheduler scheduler(eng);
    LuaCoroutineScheduler::Config config;
    config.resumeInstructionBudget = 30000;
    ASSERT_TRUE(scheduler.Install(config));
    uint64_t failedId = 0;
    std::string failedMessage;
    scheduler.SetErrorCallback([&](uint64_t id, const std::string& message) {
        failedId = id;
        failedMessage = message;
    });

    ASSERT_TRUE(eng.RunString(
        "ok_runs = 0\n"
        "bad_id = Engine.coroutine.start(function() error('boom-coro') end)\n"
        "good_id = Engine.coroutine.start(function()\n"
        "  ok_runs = ok_runs + 1\n"
        "  Engine.coroutine.yield()\n"
        "  ok_runs = ok_runs + 1\n"
        "end)\n"))
        << eng.GetLastError().message;
    EXPECT_EQ(scheduler.Tick(0.016f), 2u);
    EXPECT_EQ(failedId, 1u);
    EXPECT_NE(failedMessage.find("boom-coro"), std::string::npos);
    EXPECT_NE(scheduler.GetLastError().find("boom-coro"), std::string::npos);
    EXPECT_EQ(eng.GetGlobalInt("ok_runs", 0), 1);
    EXPECT_EQ(scheduler.GetStats().failed, 1u);
    EXPECT_EQ(scheduler.Tick(0.016f), 1u);
    EXPECT_EQ(eng.GetGlobalInt("ok_runs", 0), 2);
    EXPECT_EQ(scheduler.GetStats().completed, 1u);

    ASSERT_TRUE(eng.RunString(
        "spin_id = Engine.coroutine.start(function()\n"
        "  while true do end\n"
        "end)\n"))
        << eng.GetLastError().message;
    const auto started = std::chrono::steady_clock::now();
    EXPECT_EQ(scheduler.Tick(0.016f), 1u);
    const double elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    EXPECT_LT(elapsedMs, 2000.0);
    EXPECT_NE(scheduler.GetLastError().find("budget"), std::string::npos);
    EXPECT_EQ(scheduler.GetStats().failed, 2u);
    EXPECT_TRUE(eng.RunString("assert(true)"));
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U23_ScriptInstanceTicksCoroutinesAndReloadClears) {
    WriteScript("coroutine.lua",
        "_PERSIST = _PERSIST or {}\n"
        "function OnCreate()\n"
        "  _PERSIST.creates = (_PERSIST.creates or 0) + 1\n"
        "  Engine.coroutine.start(function()\n"
        "    coroutine_runs = 1\n"
        "    Engine.coroutine.yield()\n"
        "    coroutine_runs = 2\n"
        "  end)\n"
        "end\n"
        "function OnUpdate(dt) end\n");
    ScriptInstance inst;
    ASSERT_TRUE(inst.Initialize(ScriptPath("coroutine.lua")));
    ASSERT_NE(inst.GetCoroutineScheduler(), nullptr);
    inst.OnCreate();
    EXPECT_EQ(inst.GetCoroutineScheduler()->ActiveCount(), 1u);
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_EQ(inst.GetEngine()->GetGlobalInt("coroutine_runs"), 1);
    EXPECT_EQ(inst.GetCoroutineScheduler()->PendingCount(), 1u);
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_EQ(inst.GetEngine()->GetGlobalInt("coroutine_runs"), 2);
    EXPECT_EQ(inst.GetCoroutineScheduler()->ActiveCount(), 0u);

    // A suspended coroutine must not survive reload or touch new globals.
    ASSERT_TRUE(inst.Execute(
        "Engine.coroutine.start(function()\n"
        "  reload_survivor = (reload_survivor or 0) + 1\n"
        "  Engine.coroutine.yield()\n"
        "  reload_survivor = 99\n"
        "end)\n"));
    EXPECT_EQ(inst.GetCoroutineScheduler()->ActiveCount(), 1u);
    ASSERT_TRUE(inst.Reload());
    EXPECT_EQ(inst.GetCoroutineScheduler()->ActiveCount(), 0u);
    EXPECT_EQ(inst.GetCoroutineScheduler()->PendingCount(), 0u);
    EXPECT_EQ(inst.GetEngine()->GetGlobalInt("reload_survivor", 0), 0);
    inst.OnCreate();
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_EQ(inst.GetEngine()->GetGlobalInt("reload_survivor", 0), 0);
    EXPECT_TRUE(inst.Execute("assert(_PERSIST.creates == 2)"));
    inst.Shutdown();
    EXPECT_EQ(inst.GetCoroutineScheduler(), nullptr);
}

// ── U2.4: Lua Profiler ──────────────────────────────────────
TEST(ScriptingMVPTest, U24_ProfilerCapturesCallGraphAndInstructions) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    eng.SetInstructionBudget(5000000);
    ASSERT_TRUE(eng.RunString(
        "function inner_work(n)\n"
        "  local s = 0\n"
        "  for i = 1, n do s = s + (i % 7) end\n"
        "  return s\n"
        "end\n"
        "function outer_work(n)\n"
        "  local total = 0\n"
        "  for k = 1, 5 do total = total + inner_work(n) end\n"
        "  return total\n"
        "end\n"))
        << eng.GetLastError().message;

    eng.StartProfiling();
    EXPECT_TRUE(eng.IsProfiling());
    ASSERT_TRUE(eng.RunString("profiled_result = outer_work(300)"))
        << eng.GetLastError().message;
    eng.StopProfiling();
    EXPECT_FALSE(eng.IsProfiling());
    EXPECT_EQ(eng.GetGlobalInt("profiled_result"), 5 * ([] {
        int total = 0;
        for (int i = 1; i <= 300; ++i) total += i % 7;
        return total;
    })());

    const LuaProfileSnapshot snapshot = eng.GetProfileSnapshot();
    EXPECT_GT(snapshot.totalInstructions, 0u);
    EXPECT_GT(snapshot.totalCalls, 0u);
    EXPECT_EQ(snapshot.sampleInterval, 1000u);
    EXPECT_GE(snapshot.elapsedNanos, 0u);
    EXPECT_FALSE(snapshot.entries.empty());

    auto findEntry = [&](const std::string& name) -> const LuaProfileEntry* {
        for (const auto& entry : snapshot.entries) {
            if (entry.function == name) return &entry;
        }
        return nullptr;
    };
    const LuaProfileEntry* inner = findEntry("inner_work");
    const LuaProfileEntry* outer = findEntry("outer_work");
    ASSERT_NE(inner, nullptr);
    ASSERT_NE(outer, nullptr);
    EXPECT_EQ(inner->calls, 5u);
    EXPECT_EQ(outer->calls, 1u);
    EXPECT_GT(inner->totalInstructions, 0u);
    EXPECT_GE(outer->totalInstructions, inner->totalInstructions);
    EXPECT_LE(inner->selfInstructions, inner->totalInstructions);
    EXPECT_LE(outer->selfInstructions, outer->totalInstructions);
    EXPECT_GE(outer->totalNanos, outer->selfNanos);
    EXPECT_NE(inner->source.find("(string)"), std::string::npos);

    for (size_t i = 1; i < snapshot.entries.size(); ++i) {
        EXPECT_GE(snapshot.entries[i - 1].totalInstructions,
                  snapshot.entries[i].totalInstructions);
    }

    eng.ResetProfiling();
    const LuaProfileSnapshot cleared = eng.GetProfileSnapshot();
    EXPECT_EQ(cleared.totalInstructions, 0u);
    EXPECT_EQ(cleared.totalCalls, 0u);
    EXPECT_TRUE(cleared.entries.empty());
    EXPECT_TRUE(eng.RunString("assert(true)"));
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U24_ProfilerKeepsInstructionBudgetEnforcement) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    eng.SetInstructionBudget(50000);
    eng.StartProfiling();
    const auto started = std::chrono::steady_clock::now();
    EXPECT_FALSE(eng.RunString("while true do end"));
    const double elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    EXPECT_LT(elapsedMs, 2000.0);
    EXPECT_NE(eng.GetLastError().message.find("budget"), std::string::npos);
    eng.StopProfiling();
    const LuaProfileSnapshot snapshot = eng.GetProfileSnapshot();
    EXPECT_GT(snapshot.totalInstructions, 0u);
    EXPECT_TRUE(eng.RunString("assert(true)"));
    eng.Shutdown();
}

// ── U2.4: DAP 调试会话 ──────────────────────────────────────
TEST(ScriptingMVPTest, U24_DapSessionBreakpointInspectStepContinue) {
    WriteScript("dap_break.lua",
        "probe_global = 77\n"                    // 1
        "function target(n)\n"                   // 2
        "  local local_probe = n * 2\n"          // 3
        "  local sum = 0\n"                      // 4
        "  for i = 1, n do\n"                    // 5
        "    sum = sum + i\n"                    // 6
        "  end\n"                                // 7
        "  return sum\n"                         // 8
        "end\n"                                  // 9
        "probe_result = target(5)\n");           // 10

    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaDebugSession session(eng);
    DapTestClient client(session);

    auto init = client.Send("initialize", {
        {"adapterID", "nova-lua"},
        {"linesStartAt1", true},
        {"columnsStartAt1", true},
        {"pathFormat", "path"}});
    ASSERT_TRUE(init.is_object());
    EXPECT_TRUE(init.value("success", false));
    EXPECT_TRUE(init["body"]["capabilities"]
                    .value("supportsConfigurationDoneRequest", false));
    auto initialized = client.WaitEvent("initialized");
    ASSERT_TRUE(initialized.is_object());

    auto launch = client.Send("launch",
        {{"program", "script_mvp_scratch/dap_break.lua"},
         {"stopOnEntry", false}});
    EXPECT_TRUE(launch.value("success", false));

    nlohmann::json breakpoints;
    breakpoints["source"] = {{"path", "script_mvp_scratch/dap_break.lua"}};
    breakpoints["breakpoints"] = nlohmann::json::array({{{"line", 5}}});
    auto setBp = client.Send("setBreakpoints", breakpoints);
    ASSERT_TRUE(setBp.value("success", false));
    ASSERT_EQ(setBp["body"]["breakpoints"].size(), 1u);
    EXPECT_TRUE(setBp["body"]["breakpoints"][0].value("verified", false));

    auto configured = client.Send("configurationDone");
    EXPECT_TRUE(configured.value("success", false));

    bool runResult = false;
    std::thread worker([&] {
        runResult = eng.RunFile(ScriptPath("dap_break.lua"));
    });

    auto stopped = client.WaitEvent("stopped");
    ASSERT_TRUE(stopped.is_object())
        << "worker did not hit breakpoint; err="
        << eng.GetLastError().message;
    EXPECT_EQ(stopped["body"].value("reason", ""), "breakpoint");
    EXPECT_TRUE(session.IsPaused());
    const LuaDebugStopInfo stop = session.GetStopInfo();
    EXPECT_EQ(stop.reason, "breakpoint");
    EXPECT_EQ(stop.line, 5);
    EXPECT_NE(stop.source.find("dap_break.lua"), std::string::npos);
    ASSERT_FALSE(stop.frames.empty());
    EXPECT_FALSE(stop.frames[0].name.empty());

    auto stack = client.Send("stackTrace", {{"threadId", 1}});
    ASSERT_TRUE(stack.value("success", false));
    ASSERT_GE(stack["body"]["stackFrames"].size(), 1u);
    EXPECT_EQ(stack["body"]["stackFrames"][0].value("line", 0), 5);
    EXPECT_EQ(stack["body"]["stackFrames"][0]["source"].value("path", ""),
              stop.source);
    const int frameId =
        stack["body"]["stackFrames"][0].value("id", 0);

    auto scopes = client.Send("scopes", {{"frameId", frameId}});
    ASSERT_TRUE(scopes.value("success", false));
    EXPECT_GE(scopes["body"]["scopes"].size(), 2u);
    int localsRef = 0;
    int globalsRef = 0;
    for (const auto& scope : scopes["body"]["scopes"]) {
        if (scope.value("name", "") == "Locals") {
            localsRef = scope.value("variablesReference", 0);
        } else if (scope.value("name", "") == "Globals") {
            globalsRef = scope.value("variablesReference", 0);
        }
    }
    ASSERT_GT(localsRef, 0);
    ASSERT_GT(globalsRef, 0);

    auto locals = client.Send("variables",
        {{"variablesReference", localsRef}});
    ASSERT_TRUE(locals.value("success", false));
    const auto& localVars = locals["body"]["variables"];
    const auto* nVar = FindDapVariable(localVars, "n");
    const auto* probeVar = FindDapVariable(localVars, "local_probe");
    const auto* sumVar = FindDapVariable(localVars, "sum");
    ASSERT_NE(nVar, nullptr);
    ASSERT_NE(probeVar, nullptr);
    ASSERT_NE(sumVar, nullptr);
    EXPECT_EQ((*nVar).value("value", ""), "5");
    EXPECT_EQ((*probeVar).value("value", ""), "10");
    EXPECT_EQ((*sumVar).value("value", ""), "0");

    auto globals = client.Send("variables",
        {{"variablesReference", globalsRef}});
    ASSERT_TRUE(globals.value("success", false));
    const auto* globalProbe =
        FindDapVariable(globals["body"]["variables"], "probe_global");
    ASSERT_NE(globalProbe, nullptr);
    EXPECT_EQ((*globalProbe).value("value", ""), "77");

    auto next = client.Send("next", {{"threadId", 1}});
    EXPECT_TRUE(next.value("success", false));
    auto stepStopped = client.WaitEvent("stopped");
    ASSERT_TRUE(stepStopped.is_object());
    EXPECT_EQ(stepStopped["body"].value("reason", ""), "step");
    const LuaDebugStopInfo afterStep = session.GetStopInfo();
    EXPECT_EQ(afterStep.reason, "step");
    EXPECT_EQ(afterStep.line, 6);
    EXPECT_TRUE(session.IsPaused());

    // Clear the loop-line breakpoint before continuing so the loop finishes.
    nlohmann::json clearBreakpoints;
    clearBreakpoints["source"] = {
        {"path", "script_mvp_scratch/dap_break.lua"}};
    clearBreakpoints["breakpoints"] = nlohmann::json::array();
    auto cleared = client.Send("setBreakpoints", clearBreakpoints);
    ASSERT_TRUE(cleared.value("success", false));
    EXPECT_TRUE(cleared["body"]["breakpoints"].empty());

    auto cont = client.Send("continue", {{"threadId", 1}});
    EXPECT_TRUE(cont.value("success", false));
    EXPECT_TRUE(cont["body"].value("allThreadsContinued", false));
    worker.join();
    EXPECT_TRUE(runResult) << eng.GetLastError().message;
    EXPECT_EQ(eng.GetGlobalInt("probe_result"), 15);
    EXPECT_FALSE(session.IsPaused());
    session.NotifyExecutionFinished();
    auto terminated = client.WaitEvent("terminated");
    EXPECT_TRUE(terminated.is_object());
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U24_DapSessionStopOnEntryDisconnectAndFraming) {
    WriteScript("dap_disconnect.lua",
        "local local_value = 3\n"                // 1
        "probe_after = local_value + 1\n"        // 2
        "probe_done = true\n");                  // 3

    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaDebugSession session(eng);
    DapTestClient client(session);

    ASSERT_TRUE(client.Send("initialize").value("success", false));
    ASSERT_TRUE(client.WaitEvent("initialized").is_object());
    ASSERT_TRUE(client.Send("launch",
        {{"program", "script_mvp_scratch/dap_disconnect.lua"},
         {"stopOnEntry", true}}).value("success", false));
    ASSERT_TRUE(client.Send("configurationDone").value("success", false));

    bool runResult = false;
    std::thread worker([&] {
        runResult = eng.RunFile(ScriptPath("dap_disconnect.lua"));
    });
    auto stopped = client.WaitEvent("stopped");
    ASSERT_TRUE(stopped.is_object());
    EXPECT_EQ(stopped["body"].value("reason", ""), "entry");
    EXPECT_TRUE(session.IsPaused());
    EXPECT_GE(session.GetStopInfo().line, 1);

    // Raw framing sanity: DrainRawOutput returns Content-Length frames.
    nlohmann::json pauseReq;
    pauseReq["seq"] = 777;
    pauseReq["type"] = "request";
    pauseReq["command"] = "pause";
    const std::string frame = LuaDebugSession::FrameJson(pauseReq.dump());
    session.Feed(frame.substr(0, 10));
    session.Feed(frame.substr(10));
    const std::string raw = session.DrainRawOutput();
    EXPECT_NE(raw.find("Content-Length: "), std::string::npos);

    auto disconnect = client.Send("disconnect", {{"terminateDebuggee", false}});
    EXPECT_TRUE(disconnect.value("success", false));
    worker.join();
    EXPECT_TRUE(runResult) << eng.GetLastError().message;
    EXPECT_EQ(eng.GetGlobalInt("probe_after"), 4);
    EXPECT_TRUE(eng.GetGlobalBool("probe_done", false));
    EXPECT_FALSE(session.IsPaused());
    EXPECT_TRUE(session.IsDetached());
    session.NotifyExecutionFinished();
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U24_DapSessionConditionalBreakpointAndEvaluate) {
    WriteScript("dap_conditional.lua",
        "total = 0\n"                          // 1
        "for i = 1, 6 do\n"                    // 2
        "  total = total + i\n"                // 3
        "end\n"                                // 4
        "done_total = total\n");               // 5

    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaDebugSession session(eng);
    DapTestClient client(session);
    auto init = client.Send("initialize");
    ASSERT_TRUE(init.value("success", false));
    EXPECT_TRUE(init["body"]["capabilities"]
                    .value("supportsConditionalBreakpoints", false));
    ASSERT_TRUE(client.WaitEvent("initialized").is_object());
    ASSERT_TRUE(client.Send("launch",
        {{"program", "script_mvp_scratch/dap_conditional.lua"}})
        .value("success", false));

    nlohmann::json breakpoints;
    breakpoints["source"] = {
        {"path", "script_mvp_scratch/dap_conditional.lua"}};
    breakpoints["breakpoints"] = nlohmann::json::array(
        {{{"line", 3}, {"condition", "i == 4"}}});
    auto setBp = client.Send("setBreakpoints", breakpoints);
    ASSERT_TRUE(setBp.value("success", false));
    EXPECT_TRUE(setBp["body"]["breakpoints"][0].value("verified", false));
    ASSERT_TRUE(client.Send("configurationDone").value("success", false));

    bool runResult = false;
    std::thread worker([&] {
        runResult = eng.RunFile(ScriptPath("dap_conditional.lua"));
    });
    auto stopped = client.WaitEvent("stopped");
    ASSERT_TRUE(stopped.is_object());
    EXPECT_EQ(stopped["body"].value("reason", ""), "breakpoint");
    const LuaDebugStopInfo info = session.GetStopInfo();
    EXPECT_EQ(info.line, 3);
    const auto* iVar = [&]() -> const LuaDebugVariable* {
        for (const auto& frame : info.frames) {
            for (const auto& local : frame.locals) {
                if (local.name == "i") return &local;
            }
        }
        return nullptr;
    }();
    ASSERT_NE(iVar, nullptr);
    EXPECT_EQ(iVar->value, "4");

    auto evalLocal = client.Send("evaluate",
        {{"expression", "i * 10"}, {"frameId", info.frames[0].id}});
    ASSERT_TRUE(evalLocal.value("success", false));
    EXPECT_EQ(evalLocal["body"].value("result", ""), "40");
    auto evalTotal = client.Send("evaluate", {{"expression", "total"}});
    ASSERT_TRUE(evalTotal.value("success", false));
    EXPECT_EQ(evalTotal["body"].value("result", ""), "6");
    auto evalBool = client.Send("evaluate", {{"expression", "i == 4"}});
    ASSERT_TRUE(evalBool.value("success", false));
    EXPECT_EQ(evalBool["body"].value("type", ""), "boolean");
    EXPECT_EQ(evalBool["body"].value("result", ""), "true");
    auto evalUnsafe = client.Send("evaluate",
        {{"expression", "while true do end"}});
    EXPECT_FALSE(evalUnsafe.value("success", false));

    ASSERT_TRUE(client.Send("continue", {{"threadId", 1}})
        .value("success", false));
    worker.join();
    EXPECT_TRUE(runResult) << eng.GetLastError().message;
    EXPECT_EQ(eng.GetGlobalInt("done_total"), 21);
    session.NotifyExecutionFinished();
    eng.Shutdown();
}

// ── U2.6: 增量 GC 控制 ──────────────────────────────────────
TEST(ScriptingMVPTest, U26_IncrementalGcStepsReclaimReleasedMemory) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    ASSERT_TRUE(eng.RunString("blob = string.rep('x', 512 * 1024)"));
    const size_t usedWithBlob = eng.GetMemoryUsedBytes();
    EXPECT_GT(usedWithBlob, 512u * 1024u);
    ASSERT_TRUE(eng.RunString("blob = nil"));

    bool reclaimed = false;
    for (int i = 0; i < 500; ++i) {
        const int finished = eng.StepGarbageCollection(64);
        EXPECT_GE(finished, 0);
        if (eng.GetMemoryUsedBytes() + 256u * 1024u < usedWithBlob) {
            reclaimed = true;
            break;
        }
    }
    EXPECT_TRUE(reclaimed);
    EXPECT_GT(eng.GetGcStepCount(), 0u);
    EXPECT_GT(eng.GetGcCycleCount(), 0u);
    eng.CollectGarbage();
    EXPECT_LT(eng.GetMemoryUsedBytes(), usedWithBlob);
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U26_ScriptInstanceStepsGcEachUpdate) {
    WriteScript("gc_instance.lua", "function OnUpdate(dt) end\n");
    ScriptInstance::Config cfg;
    cfg.gcStepBudgetKb = 16;
    ScriptInstance inst;
    ASSERT_TRUE(inst.Initialize(ScriptPath("gc_instance.lua"), cfg));
    auto* eng = inst.GetEngine();
    const uint64_t before = eng->GetGcStepCount();
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_EQ(eng->GetGcStepCount(), before + 2u);
    EXPECT_EQ(inst.GetGcStepBudgetKb(), 16);
    inst.SetGcStepBudgetKb(0);
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_EQ(eng->GetGcStepCount(), before + 2u);
    inst.Shutdown();
}

// ── U2.7: 协作式计时与确定性事件总线 ──────────────────────
TEST(ScriptingMVPTest, U27_WaitAndWaitFixedResumeDeterministically) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaCoroutineScheduler scheduler(eng);
    ASSERT_TRUE(scheduler.Install());
    ASSERT_TRUE(eng.RunString(
        "timeline = ''\n"
        "Engine.coroutine.start(function()\n"
        "  Engine.wait(0.5)\n"
        "  timeline = timeline .. 'wait;'\n"
        "end)\n"
        "Engine.coroutine.start(function()\n"
        "  Engine.waitFixed(2)\n"
        "  timeline = timeline .. 'fixed;'\n"
        "end)\n"))
        << eng.GetLastError().message;
    EXPECT_EQ(scheduler.GetStats().active, 2u);

    EXPECT_EQ(scheduler.Tick(0.25f), 2u);
    EXPECT_DOUBLE_EQ(scheduler.GetScheduledTimeSeconds(), 0.25);
    EXPECT_EQ(eng.GetGlobalString("timeline"), "");
    EXPECT_EQ(scheduler.GetStats().pending, 2u);

    EXPECT_EQ(scheduler.Tick(0.25f), 0u);
    EXPECT_EQ(eng.GetGlobalString("timeline"), "");
    EXPECT_EQ(scheduler.GetStats().pending, 2u);

    EXPECT_EQ(scheduler.Tick(0.25f), 1u);
    EXPECT_EQ(eng.GetGlobalString("timeline"), "wait;");
    EXPECT_EQ(scheduler.GetStats().active, 1u);

    scheduler.AdvanceFixedStep(1);
    EXPECT_EQ(scheduler.Tick(0.0f), 0u);
    EXPECT_EQ(eng.GetGlobalString("timeline"), "wait;");

    scheduler.AdvanceFixedStep(1);
    EXPECT_EQ(scheduler.Tick(0.0f), 1u);
    EXPECT_EQ(eng.GetGlobalString("timeline"), "wait;fixed;");
    EXPECT_EQ(scheduler.GetStats().active, 0u);
    EXPECT_EQ(scheduler.GetStats().completed, 2u);
    EXPECT_EQ(scheduler.GetFixedStepCount(), 2u);

    EXPECT_FALSE(eng.RunString("Engine.wait(1)"));
    EXPECT_NE(eng.GetLastError().message.find("managed coroutine"),
              std::string::npos);
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U27_EventBusIsOrderedAndHandlerErrorsAreIsolated) {
    LuaEngine eng;
    ASSERT_TRUE(eng.Init());
    LuaCoroutineScheduler scheduler(eng);
    ASSERT_TRUE(scheduler.Install());
    ASSERT_TRUE(eng.RunString(
        "emitted = ''\n"
        "id1 = Engine.on('tick', function(v) emitted = emitted .. 'A' .. v end)\n"
        "id2 = Engine.on('tick', function(v) emitted = emitted .. 'B' .. v end)\n"
        "id3 = Engine.on('tick', function(v) error('handler-boom') end)\n"
        "count1 = Engine.emit('tick', 7)\n"
        "assert(Engine.off('tick', id2) == true)\n"
        "assert(Engine.off('tick', id2) == false)\n"
        "count2 = Engine.emit('tick', 8)\n"
        "count0 = Engine.emit('missing-event', 1)\n"))
        << eng.GetLastError().message;

    EXPECT_EQ(eng.GetGlobalString("emitted"), "A7B7A8");
    EXPECT_EQ(eng.GetGlobalInt("count1"), 3);
    EXPECT_EQ(eng.GetGlobalInt("count2"), 2);
    EXPECT_EQ(eng.GetGlobalInt("count0"), 0);
    EXPECT_NE(scheduler.GetLastError().find("handler-boom"),
              std::string::npos);
    EXPECT_TRUE(eng.RunString("assert(Engine.emit('tick', 9) == 2)"));
    EXPECT_EQ(eng.GetGlobalString("emitted"), "A7B7A8A9");
    eng.Shutdown();
}

TEST(ScriptingMVPTest, U27_ScriptInstanceAdvancesWaitFixedWithoutOnFixedCallback) {
    WriteScript("wait_fixed_instance.lua",
        "function OnCreate()\n"
        "  Engine.coroutine.start(function()\n"
        "    Engine.waitFixed(2)\n"
        "    wait_fixed_done = true\n"
        "  end)\n"
        "end\n");
    ScriptInstance inst;
    ASSERT_TRUE(inst.Initialize(ScriptPath("wait_fixed_instance.lua")));
    ASSERT_TRUE(inst.OnCreate());
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_FALSE(inst.GetEngine()->GetGlobalBool("wait_fixed_done", false));
    ASSERT_TRUE(inst.OnFixedUpdate(0.016f));
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_FALSE(inst.GetEngine()->GetGlobalBool("wait_fixed_done", false));
    ASSERT_TRUE(inst.OnFixedUpdate(0.016f));
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    EXPECT_TRUE(inst.GetEngine()->GetGlobalBool("wait_fixed_done", false));
    EXPECT_EQ(inst.GetCoroutineScheduler()->ActiveCount(), 0u);
    inst.Shutdown();
}

TEST(ScriptingMVPTest, U210_SandboxEscapeAttemptsRemainBlocked) {
    LuaEngine eng;
    eng.EnableSandbox(true);
    ASSERT_TRUE(eng.Init());
    EXPECT_TRUE(eng.RunString(
        "assert(io == nil and package == nil and debug == nil)\n"
        "assert(require == nil and load == nil and loadfile == nil and dofile == nil)\n"
        "assert(string.dump == nil)\n"
        "assert(os.execute == nil and os.remove == nil and os.rename == nil)\n"
        "assert(os.exit == nil and os.tmpname == nil and os.getenv == nil)\n"
        "local ok = pcall(function() return os.execute('echo escaped') end)\n"
        "assert(ok == false)\n"
        "local ok2 = pcall(function() return require('os') end)\n"
        "assert(ok2 == false)\n"))
        << eng.GetLastError().message;
    eng.SetInstructionBudget(20000);
    EXPECT_FALSE(eng.RunString(
        "while true do pcall(function() while true do end end) end"));
    EXPECT_NE(eng.GetLastError().message.find("budget"), std::string::npos);
    EXPECT_TRUE(eng.RunString("assert(true)"));
    eng.Shutdown();
}

// ── U2.9: 生命周期 Profiler 指标 ────────────────────────────
TEST(ScriptingMVPTest, U29_ScriptInstanceProfileTracksLifecycleAndFrameMetrics) {
    WriteScript("profile_instance.lua",
        "function OnCreate()\n"
        "  local sum = 0\n"
        "  for i = 1, 1000 do sum = sum + i end\n"
        "  created_sum = sum\n"
        "end\n"
        "function OnUpdate(dt)\n"
        "  local scratch = {}\n"
        "  for i = 1, 5000 do scratch[i] = i * 2 end\n"
        "  last_update = scratch[5000]\n"
        "end\n"
        "function OnFixedUpdate(dt)\n"
        "  fixed_calls = (fixed_calls or 0) + 1\n"
        "end\n"
        "function OnDestroy()\n"
        "  destroyed = true\n"
        "end\n");
    ScriptInstance inst;
    ASSERT_TRUE(inst.Initialize(ScriptPath("profile_instance.lua")));
    inst.StartProfiling();
    EXPECT_TRUE(inst.IsProfiling());
    ASSERT_TRUE(inst.OnCreate());
    ASSERT_TRUE(inst.OnUpdate(0.016f));
    ASSERT_TRUE(inst.OnFixedUpdate(0.016f));
    const ScriptInstance::ProfileStats stats = inst.GetProfileStats();
    EXPECT_EQ(stats.createCalls, 1u);
    EXPECT_EQ(stats.updateCalls, 1u);
    EXPECT_EQ(stats.fixedUpdateCalls, 1u);
    EXPECT_GE(stats.createMicros, 0u);
    EXPECT_GE(stats.updateMicros, 0u);
    EXPECT_GE(stats.fixedUpdateMicros, 0u);
    EXPECT_GT(stats.lastFrameInstructions, 0u);
    EXPECT_GT(stats.totalAllocatedBytes, 0u);
    EXPECT_GT(stats.peakMemoryBytes, 0u);
    EXPECT_GT(stats.memoryUsedBytes, 0u);
    const auto snapshot = inst.GetEngine()->GetProfileSnapshot();
    EXPECT_GT(snapshot.totalInstructions, 0u);
    EXPECT_FALSE(snapshot.entries.empty());
    inst.StopProfiling();
    EXPECT_FALSE(inst.IsProfiling());
    inst.OnDestroy();
    const auto afterDestroy = inst.GetProfileStats();
    EXPECT_EQ(afterDestroy.destroyCalls, 1u);
    inst.Shutdown();
}
