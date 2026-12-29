#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Engine/Core/GameObject/CameraComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Scripting/ScriptAPI.h"
#include "Engine/Wasm/WasmRuntime.h"
#include "Engine/Wasm/WasmScriptInstance.h"

using Engine::Wasm::WasmConfig;
using Engine::Wasm::WasmRuntime;
using Engine::Wasm::WasmRuntimePool;
using Engine::Wasm::WasmScriptInstance;
using Engine::Wasm::WasmStatus;

namespace {

constexpr uint8_t kI32 = 0x7f;
constexpr uint8_t kI64 = 0x7e;
constexpr uint8_t kF32 = 0x7d;
constexpr uint8_t kF64 = 0x7c;
constexpr uint8_t kFuncref = 0x70;

void AppendU32(std::vector<uint8_t>& out, uint32_t value) {
    do {
        uint8_t byte = static_cast<uint8_t>(value & 0x7Fu);
        value >>= 7;
        if (value != 0) byte |= 0x80u;
        out.push_back(byte);
    } while (value != 0);
}

void AppendName(std::vector<uint8_t>& out, const std::string& name) {
    AppendU32(out, static_cast<uint32_t>(name.size()));
    out.insert(out.end(), name.begin(), name.end());
}

void AppendSection(std::vector<uint8_t>& out, uint8_t id,
                   const std::vector<uint8_t>& payload) {
    out.push_back(id);
    AppendU32(out, static_cast<uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
}

class WasmBuilder {
public:
    struct FuncType {
        std::vector<uint8_t> params;
        std::vector<uint8_t> results;
    };

    struct FuncDef {
        uint32_t typeIndex = 0;
        std::vector<std::pair<uint32_t, uint8_t>> locals;
        std::vector<uint8_t> body;
    };

    struct Export {
        std::string name;
        uint8_t kind = 0;
        uint32_t index = 0;
    };

    uint32_t AddType(std::initializer_list<uint8_t> params,
                     std::initializer_list<uint8_t> results) {
        types_.push_back(FuncType{std::vector<uint8_t>(params),
                                  std::vector<uint8_t>(results)});
        return static_cast<uint32_t>(types_.size() - 1);
    }

    uint32_t AddImportFunc(const std::string& module,
                           const std::string& field, uint32_t typeIndex) {
        imports_.push_back(Import{module, field, typeIndex});
        return static_cast<uint32_t>(imports_.size() - 1);
    }

    uint32_t AddFunc(uint32_t typeIndex, std::vector<uint8_t> body,
                     std::vector<std::pair<uint32_t, uint8_t>> locals = {}) {
        const uint32_t index =
            static_cast<uint32_t>(imports_.size() + funcs_.size());
        funcs_.push_back(FuncDef{typeIndex, std::move(locals),
                                 std::move(body)});
        return index;
    }

    void SetMemory(uint32_t minPages, std::optional<uint32_t> maxPages) {
        hasMemory_ = true;
        memoryMin_ = minPages;
        memoryMax_ = maxPages;
    }

    void SetTable(uint32_t minSize, std::optional<uint32_t> maxSize) {
        hasTable_ = true;
        tableMin_ = minSize;
        tableMax_ = maxSize;
    }

    void AddElement(uint32_t offset, std::vector<uint32_t> funcIndices) {
        elements_.push_back(Element{offset, std::move(funcIndices)});
    }

    void ExportFunc(const std::string& name, uint32_t funcIndex) {
        exports_.push_back(Export{name, 0, funcIndex});
    }

    void ExportTable(const std::string& name, uint32_t tableIndex = 0) {
        exports_.push_back(Export{name, 1, tableIndex});
    }

    void ExportMemory(const std::string& name, uint32_t memoryIndex = 0) {
        exports_.push_back(Export{name, 2, memoryIndex});
    }

    std::vector<uint8_t> Build() const {
        std::vector<uint8_t> out = {0x00, 0x61, 0x73, 0x6d,
                                    0x01, 0x00, 0x00, 0x00};
        if (!types_.empty()) {
            std::vector<uint8_t> payload;
            AppendU32(payload, static_cast<uint32_t>(types_.size()));
            for (const auto& type : types_) {
                payload.push_back(0x60);
                AppendU32(payload,
                          static_cast<uint32_t>(type.params.size()));
                payload.insert(payload.end(), type.params.begin(),
                               type.params.end());
                AppendU32(payload,
                          static_cast<uint32_t>(type.results.size()));
                payload.insert(payload.end(), type.results.begin(),
                               type.results.end());
            }
            AppendSection(out, 1, payload);
        }
        if (!imports_.empty()) {
            std::vector<uint8_t> payload;
            AppendU32(payload, static_cast<uint32_t>(imports_.size()));
            for (const auto& import : imports_) {
                AppendName(payload, import.module);
                AppendName(payload, import.field);
                payload.push_back(0x00); // function import
                AppendU32(payload, import.typeIndex);
            }
            AppendSection(out, 2, payload);
        }
        if (!funcs_.empty()) {
            std::vector<uint8_t> payload;
            AppendU32(payload, static_cast<uint32_t>(funcs_.size()));
            for (const auto& func : funcs_) AppendU32(payload, func.typeIndex);
            AppendSection(out, 3, payload);
        }
        if (hasTable_) {
            std::vector<uint8_t> payload;
            AppendU32(payload, 1);
            payload.push_back(kFuncref);
            payload.push_back(tableMax_.has_value() ? 1 : 0);
            AppendU32(payload, tableMin_);
            if (tableMax_) AppendU32(payload, *tableMax_);
            AppendSection(out, 4, payload);
        }
        if (hasMemory_) {
            std::vector<uint8_t> payload;
            AppendU32(payload, 1);
            payload.push_back(memoryMax_.has_value() ? 1 : 0);
            AppendU32(payload, memoryMin_);
            if (memoryMax_) AppendU32(payload, *memoryMax_);
            AppendSection(out, 5, payload);
        }
        if (!exports_.empty()) {
            std::vector<uint8_t> payload;
            AppendU32(payload, static_cast<uint32_t>(exports_.size()));
            for (const auto& exp : exports_) {
                AppendName(payload, exp.name);
                payload.push_back(exp.kind);
                AppendU32(payload, exp.index);
            }
            AppendSection(out, 7, payload);
        }
        if (!elements_.empty()) {
            std::vector<uint8_t> payload;
            AppendU32(payload, static_cast<uint32_t>(elements_.size()));
            for (const auto& element : elements_) {
                AppendU32(payload, 0); // active, table 0, funcidx vec
                payload.push_back(0x41); // i32.const
                AppendU32(payload, element.offset);
                payload.push_back(0x0b);
                AppendU32(payload,
                          static_cast<uint32_t>(element.funcs.size()));
                for (uint32_t funcIndex : element.funcs) {
                    AppendU32(payload, funcIndex);
                }
            }
            AppendSection(out, 9, payload);
        }
        if (!funcs_.empty()) {
            std::vector<uint8_t> payload;
            AppendU32(payload, static_cast<uint32_t>(funcs_.size()));
            for (const auto& func : funcs_) {
                std::vector<uint8_t> body;
                AppendU32(body, static_cast<uint32_t>(func.locals.size()));
                for (const auto& local : func.locals) {
                    AppendU32(body, local.first);
                    body.push_back(local.second);
                }
                body.insert(body.end(), func.body.begin(), func.body.end());
                body.push_back(0x0b);
                AppendU32(payload, static_cast<uint32_t>(body.size()));
                payload.insert(payload.end(), body.begin(), body.end());
            }
            AppendSection(out, 10, payload);
        }
        return out;
    }

private:
    struct Import {
        std::string module;
        std::string field;
        uint32_t typeIndex = 0;
    };

    struct Element {
        uint32_t offset = 0;
        std::vector<uint32_t> funcs;
    };

    std::vector<FuncType> types_;
    std::vector<Import> imports_;
    std::vector<FuncDef> funcs_;
    bool hasTable_ = false;
    uint32_t tableMin_ = 0;
    std::optional<uint32_t> tableMax_;
    bool hasMemory_ = false;
    uint32_t memoryMin_ = 0;
    std::optional<uint32_t> memoryMax_;
    std::vector<Export> exports_;
    std::vector<Element> elements_;
};

std::vector<uint8_t> BuildAddModule() {
    WasmBuilder builder;
    const uint32_t addType = builder.AddType({kI32, kI32}, {kI32});
    const uint32_t add = builder.AddFunc(
        addType, {0x20, 0x00, 0x20, 0x01, 0x6a}); // local.get 0/1, i32.add
    builder.SetMemory(1, 4);
    builder.ExportFunc("add", add);
    return builder.Build();
}

std::vector<uint8_t> BuildSpinAndPingModule() {
    WasmBuilder builder;
    const uint32_t voidType = builder.AddType({}, {});
    const uint32_t pingType = builder.AddType({}, {kI32});
    const uint32_t spin = builder.AddFunc(
        voidType,
        {0x03, 0x40, 0x0c, 0x00, 0x0b}); // loop; br 0; end
    const uint32_t ping =
        builder.AddFunc(pingType, {0x41, 0x07}); // i32.const 7
    builder.ExportFunc("spin", spin);
    builder.ExportFunc("ping", ping);
    return builder.Build();
}

std::vector<uint8_t> BuildSumLoopModule() {
    // (func (export "calc") (param i32) (result i32) (local i32)
    //   i32.const 0; local.set 1
    //   block
    //     loop
    //       local.get 0; i32.eqz; br_if 1
    //       local.get 1; local.get 0; i32.add; local.set 1
    //       local.get 0; i32.const 1; i32.sub; local.set 0
    //       br 0
    //     end
    //   end
    //   local.get 1)
    WasmBuilder builder;
    const uint32_t type = builder.AddType({kI32}, {kI32});
    const std::vector<uint8_t> body = {
        0x41, 0x00,             // i32.const 0
        0x21, 0x01,             // local.set 1
        0x02, 0x40,             // block
        0x03, 0x40,             // loop
        0x20, 0x00,             // local.get 0
        0x45,                   // i32.eqz
        0x0d, 0x01,             // br_if 1
        0x20, 0x01,             // local.get 1
        0x20, 0x00,             // local.get 0
        0x6a,                   // i32.add
        0x21, 0x01,             // local.set 1
        0x20, 0x00,             // local.get 0
        0x41, 0x01,             // i32.const 1
        0x6b,                   // i32.sub
        0x21, 0x00,             // local.set 0
        0x0c, 0x00,             // br 0
        0x0b,                   // end loop
        0x0b,                   // end block
        0x20, 0x01,             // local.get 1
    };
    const uint32_t calc = builder.AddFunc(type, body, {{1, kI32}});
    builder.ExportFunc("calc", calc);
    return builder.Build();
}

std::vector<uint8_t> BuildMemoryModule(uint32_t minPages,
                                       std::optional<uint32_t> maxPages) {
    WasmBuilder builder;
    const uint32_t sizeType = builder.AddType({}, {kI32});
    const uint32_t growType = builder.AddType({kI32}, {kI32});
    const uint32_t loadType = builder.AddType({kI32}, {kI32});
    const uint32_t storeType = builder.AddType({kI32, kI32}, {});
    builder.SetMemory(minPages, maxPages);
    const uint32_t size = builder.AddFunc(
        sizeType, {0x3f, 0x00}); // memory.size 0
    const uint32_t grow = builder.AddFunc(
        growType, {0x20, 0x00, 0x40, 0x00}); // local.get 0; memory.grow 0
    const uint32_t load = builder.AddFunc(
        loadType, {0x20, 0x00, 0x28, 0x02, 0x00}); // local.get 0; i32.load
    const uint32_t store = builder.AddFunc(
        storeType, {0x20, 0x00, 0x20, 0x01, 0x36, 0x02,
                    0x00}); // local.get 0/1; i32.store
    builder.ExportMemory("mem");
    builder.ExportFunc("size", size);
    builder.ExportFunc("grow", grow);
    builder.ExportFunc("load", load);
    builder.ExportFunc("store", store);
    return builder.Build();
}

std::vector<uint8_t> BuildHostImportModule(const std::string& module,
                                           const std::string& field,
                                           bool returnsI32) {
    WasmBuilder builder;
    if (returnsI32) {
        const uint32_t probeType = builder.AddType({kI32}, {kI32});
        builder.AddImportFunc(module, field, probeType);
        const uint32_t run = builder.AddFunc(
            probeType, {0x20, 0x00, 0x10, 0x00}); // local.get 0; call 0
        builder.ExportFunc("run", run);
    } else {
        const uint32_t voidType = builder.AddType({}, {});
        builder.AddImportFunc(module, field, voidType);
        const uint32_t run =
            builder.AddFunc(voidType, {0x10, 0x00}); // call 0
        builder.ExportFunc("run", run);
    }
    return builder.Build();
}

std::vector<uint8_t> BuildTryModule() {
    // Legacy exception-handling try/catch opcodes are rejected because WAMR is
    // built with WASM_ENABLE_EXCE_HANDLING=0.
    WasmBuilder builder;
    const uint32_t type = builder.AddType({}, {kI32});
    const uint32_t fn = builder.AddFunc(
        type, {0x06, 0x40, 0x41, 0x00, 0x0b, 0x41, 0x00});
    builder.ExportFunc("evil", fn);
    return builder.Build();
}

std::vector<uint8_t> BuildTableAndMemoryModule() {
    WasmBuilder builder;
    const uint32_t pingType = builder.AddType({}, {kI32});
    const uint32_t growType = builder.AddType({kI32}, {kI32});
    builder.SetMemory(1, 4);
    builder.SetTable(1, 2);
    const uint32_t ping =
        builder.AddFunc(pingType, {0x41, 0x07}); // i32.const 7
    const uint32_t grow = builder.AddFunc(
        growType, {0x20, 0x00, 0x40, 0x00}); // local.get 0; memory.grow 0
    builder.AddElement(0, {ping});
    builder.ExportFunc("ping", ping);
    builder.ExportFunc("grow", grow);
    builder.ExportTable("tbl");
    builder.ExportMemory("mem");
    return builder.Build();
}

} // namespace

TEST(WasmRuntimeTest, VendoredWamrLoadsModuleAndCallsI32Export) {
    EXPECT_NE(std::string(WasmRuntime::EngineVersion()).find("WAMR"),
              std::string::npos);
    WasmConfig config;
    config.memoryLimitBytes = 4 * 65536;
    config.instructionFuel = 100000;
    WasmRuntime runtime(config);

    std::string error;
    const auto status = runtime.Load(BuildAddModule(), &error);
    EXPECT_EQ(status, WasmStatus::Ok) << error;
    ASSERT_TRUE(runtime.IsLoaded());
    EXPECT_EQ(runtime.MemoryPages(), 1u);
    EXPECT_EQ(runtime.MemorySizeBytes(), 65536u);

    const auto result = runtime.CallI32("add", {2, 3});
    ASSERT_TRUE(result.Ok()) << result.error;
    EXPECT_EQ(result.returnValue, 5);
    EXPECT_GT(result.fuelConsumed, 0u);
    EXPECT_EQ(runtime.TotalFuelConsumed(), result.fuelConsumed);

    const auto missing = runtime.CallI32("missing");
    EXPECT_EQ(missing.status, WasmStatus::FunctionNotFound);
    const auto wrongArgs = runtime.CallI32("add", {1});
    EXPECT_EQ(wrongArgs.status, WasmStatus::InvalidArgument);

    runtime.Unload();
    EXPECT_FALSE(runtime.IsLoaded());
    EXPECT_EQ(runtime.CallI32("add", {1, 2}).status,
              WasmStatus::InvalidState);
}

TEST(WasmRuntimeTest, FuelAbortsInfiniteLoopAndHostStaysUsable) {
    WasmConfig config;
    config.instructionFuel = 50000;
    WasmRuntime runtime(config);
    std::string error;
    ASSERT_EQ(runtime.Load(BuildSpinAndPingModule(), &error), WasmStatus::Ok)
        << error;

    const auto started = std::chrono::steady_clock::now();
    const auto spin = runtime.CallI32("spin");
    const double elapsedMs = std::chrono::duration<double, std::milli>(
                                 std::chrono::steady_clock::now() - started)
                                 .count();
    EXPECT_EQ(spin.status, WasmStatus::FuelExceeded);
    EXPECT_NE(spin.error.find("instruction limit exceeded"),
              std::string::npos);
    EXPECT_GT(spin.fuelConsumed, 0u);
    EXPECT_LE(spin.fuelConsumed, config.instructionFuel);
    EXPECT_LT(elapsedMs, 2000.0);

    const auto ping = runtime.CallI32("ping");
    ASSERT_TRUE(ping.Ok()) << ping.error;
    EXPECT_EQ(ping.returnValue, 7);
    EXPECT_EQ(runtime.TotalFuelConsumed(),
              spin.fuelConsumed + ping.fuelConsumed);
}

TEST(WasmRuntimeTest, TryCatchModuleIsRejectedWhenExceptionHandlingDisabled) {
    WasmRuntime runtime;
    std::string error;
    const auto status = runtime.Load(BuildTryModule(), &error);
    EXPECT_EQ(status, WasmStatus::LoadFailed);
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(runtime.IsLoaded());
    EXPECT_EQ(runtime.CallI32("evil").status, WasmStatus::InvalidState);
}

TEST(WasmRuntimeTest, FuelCountAndResultAreDeterministicAcrossRuns) {
    WasmConfig config;
    config.instructionFuel = 500000;
    const auto module = BuildSumLoopModule();

    auto runOnce = [&]() {
        WasmRuntime runtime(config);
        std::string error;
        EXPECT_EQ(runtime.Load(module, &error), WasmStatus::Ok) << error;
        return runtime.CallI32("calc", {10});
    };
    const auto first = runOnce();
    const auto second = runOnce();
    ASSERT_TRUE(first.Ok()) << first.error;
    ASSERT_TRUE(second.Ok()) << second.error;
    EXPECT_EQ(first.returnValue, 55);
    EXPECT_EQ(second.returnValue, 55);
    EXPECT_GT(first.fuelConsumed, 100u);
    EXPECT_EQ(first.fuelConsumed, second.fuelConsumed);
}

TEST(WasmRuntimeTest, LinearMemoryQuotaRejectsInitialAndGrowthOverLimit) {
    WasmConfig config;
    config.memoryLimitBytes = 2 * 65536; // 2 pages
    config.instructionFuel = 100000;

    // Declared initial memory (3 pages) exceeds the host quota.
    {
        WasmRuntime runtime(config);
        std::string error;
        EXPECT_EQ(runtime.Load(BuildMemoryModule(3, 4), &error),
                  WasmStatus::MemoryLimitExceeded);
        EXPECT_NE(error.find("memory"), std::string::npos);
        EXPECT_FALSE(runtime.IsLoaded());
    }

    WasmRuntime runtime(config);
    std::string error;
    ASSERT_EQ(runtime.Load(BuildMemoryModule(1, 4), &error), WasmStatus::Ok)
        << error;
    EXPECT_EQ(runtime.MemoryPages(), 1u);

    uint32_t value = 0x12345678u;
    ASSERT_TRUE(runtime.WriteMemory(16, &value, sizeof(value), &error))
        << error;
    uint32_t readBack = 0;
    ASSERT_TRUE(runtime.ReadMemory(16, &readBack, sizeof(readBack), &error))
        << error;
    EXPECT_EQ(readBack, value);

    const auto stored = runtime.CallI32("store", {20, 99});
    ASSERT_TRUE(stored.Ok()) << stored.error;
    const auto loaded = runtime.CallI32("load", {20});
    ASSERT_TRUE(loaded.Ok()) << loaded.error;
    EXPECT_EQ(loaded.returnValue, 99);

    // Grow from 1 -> 2 pages is allowed; the next page exceeds the quota.
    const auto grow1 = runtime.CallI32("grow", {1});
    ASSERT_TRUE(grow1.Ok()) << grow1.error;
    EXPECT_EQ(grow1.returnValue, 1);
    EXPECT_EQ(runtime.MemoryPages(), 2u);
    EXPECT_EQ(runtime.MemorySizeBytes(), 2u * 65536u);
    const auto grow2 = runtime.CallI32("grow", {1});
    ASSERT_TRUE(grow2.Ok()) << grow2.error;
    EXPECT_EQ(grow2.returnValue, -1);
    EXPECT_EQ(runtime.MemoryPages(), 2u);
    const auto size = runtime.CallI32("size");
    ASSERT_TRUE(size.Ok()) << size.error;
    EXPECT_EQ(size.returnValue, 2);

    // Out-of-bounds access traps without corrupting the host or VM lifecycle.
    const auto oob = runtime.CallI32("load", {2 * 65536});
    EXPECT_EQ(oob.status, WasmStatus::Trap);
    EXPECT_FALSE(oob.error.empty());
    EXPECT_GT(oob.fuelConsumed, 0u);
    const auto stillAlive = runtime.CallI32("size");
    ASSERT_TRUE(stillAlive.Ok()) << stillAlive.error;
    EXPECT_EQ(stillAlive.returnValue, 2);

    EXPECT_FALSE(runtime.WriteMemory(2 * 65536, &value, 1, &error));
    EXPECT_FALSE(runtime.ReadMemory(2 * 65536 - 2, &value, 4, &error));
}

TEST(WasmRuntimeTest, HostImportAllowlistBlocksEverythingElse) {
    WasmRuntime runtime;
    std::string error;
    ASSERT_EQ(runtime.Load(BuildHostImportModule("nova", "probe", true),
                           &error),
              WasmStatus::Ok)
        << error;
    const auto first = runtime.CallI32("run", {20});
    ASSERT_TRUE(first.Ok()) << first.error;
    EXPECT_EQ(first.returnValue, 43);
    const auto second = runtime.CallI32("run", {-5});
    ASSERT_TRUE(second.Ok()) << second.error;
    EXPECT_EQ(second.returnValue, -7);
    EXPECT_EQ(runtime.HostCallCount(), 2u);

    const auto rejectedModules = {
        BuildHostImportModule("env", "abort", false),
        BuildHostImportModule("wasi_snapshot_preview1", "proc_exit", false),
        BuildHostImportModule("nova", "missing", false),
    };
    for (const auto& module : rejectedModules) {
        WasmRuntime denied;
        std::string denyError;
        EXPECT_EQ(denied.Load(module, &denyError), WasmStatus::LoadFailed);
        EXPECT_FALSE(denyError.empty());
        EXPECT_FALSE(denied.IsLoaded());
        EXPECT_EQ(denied.HostCallCount(), 0u);
    }
}

TEST(WasmRuntimeTest, InvalidConfigurationAndBytesFailClosed) {
    WasmConfig zeroFuel;
    zeroFuel.instructionFuel = 0;
    WasmRuntime invalidFuel(zeroFuel);
    std::string error;
    EXPECT_EQ(invalidFuel.Load(BuildAddModule(), &error),
              WasmStatus::InvalidArgument);

    WasmConfig smallMemory;
    smallMemory.memoryLimitBytes = 1024;
    WasmRuntime invalidMemory(smallMemory);
    EXPECT_EQ(invalidMemory.Load(BuildAddModule(), &error),
              WasmStatus::InvalidArgument);

    WasmRuntime runtime;
    const std::vector<uint8_t> garbage = {0x00, 0x61, 0x73, 0x6d, 0x02};
    EXPECT_EQ(runtime.Load(garbage, &error), WasmStatus::LoadFailed);
    EXPECT_FALSE(runtime.IsLoaded());

    // AOT modules are rejected with an explicit message instead of the
    // generic "invalid magic": this build is interpreter-only (no wamrc).
    const std::vector<uint8_t> aotHeader = {0x00, 0x61, 0x6f, 0x74,
                                            0x01, 0x00, 0x00, 0x00};
    error.clear();
    EXPECT_EQ(runtime.Load(aotHeader, &error), WasmStatus::LoadFailed);
    EXPECT_NE(error.find("AOT"), std::string::npos) << error;
    EXPECT_FALSE(runtime.IsLoaded());
}

TEST(WasmRuntimeTest, HotReloadUnloadFreesInstanceMemoryAndTable) {
    const auto module = BuildTableAndMemoryModule();
    WasmConfig config;
    config.memoryLimitBytes = 4 * 65536;
    config.instructionFuel = 100000;

    // Warm up the one-time WAMR runtime environment before taking a baseline.
    {
        WasmRuntime warmup(config);
        std::string error;
        ASSERT_EQ(warmup.Load(module, &error), WasmStatus::Ok) << error;
        ASSERT_EQ(warmup.CallI32("ping").status, WasmStatus::Ok);
    }
    ASSERT_EQ(WasmRuntime::LiveInstanceCount(), 0u);
    ASSERT_EQ(WasmRuntime::LiveModuleCount(), 0u);
    ASSERT_EQ(WasmRuntime::LiveLinearMemoryBytes(), 0u);
    const uint64_t baselineAllocations =
        WasmRuntime::RuntimeAllocationCount();
    const uint64_t baselineBytes = WasmRuntime::RuntimeAllocatedBytes();

    // Repeat load/call/unload cycles including linear-memory growth and table.
    {
        WasmRuntime runtime(config);
        for (int i = 0; i < 64; ++i) {
            std::string error;
            ASSERT_EQ(runtime.Load(module, &error), WasmStatus::Ok)
                << "cycle " << i << ": " << error;
            const auto ping = runtime.CallI32("ping");
            ASSERT_TRUE(ping.Ok()) << ping.error;
            EXPECT_EQ(ping.returnValue, 7);
            EXPECT_EQ(runtime.MemoryPages(), 1u);
            const auto grow = runtime.CallI32("grow", {1});
            ASSERT_TRUE(grow.Ok()) << grow.error;
            EXPECT_EQ(grow.returnValue, 1);
            EXPECT_EQ(runtime.MemoryPages(), 2u);
            EXPECT_EQ(WasmRuntime::LiveInstanceCount(), 1u);
            EXPECT_EQ(WasmRuntime::LiveModuleCount(), 1u);
            EXPECT_GT(WasmRuntime::LiveLinearMemoryBytes(), 0u);
            runtime.Unload();
            EXPECT_EQ(WasmRuntime::LiveInstanceCount(), 0u);
            EXPECT_EQ(WasmRuntime::LiveModuleCount(), 0u);
            EXPECT_EQ(WasmRuntime::LiveLinearMemoryBytes(), 0u);
            EXPECT_EQ(WasmRuntime::RuntimeAllocationCount(),
                      baselineAllocations);
            EXPECT_EQ(WasmRuntime::RuntimeAllocatedBytes(), baselineBytes);
        }
    }

    // Destroying the runtime must also release everything from the WAMR pool
    // of per-instance allocations.
    const uint64_t afterBaselineAllocations =
        WasmRuntime::RuntimeAllocationCount();
    const uint64_t afterBaselineBytes = WasmRuntime::RuntimeAllocatedBytes();
    EXPECT_EQ(afterBaselineAllocations, baselineAllocations);
    EXPECT_EQ(afterBaselineBytes, baselineBytes);
    EXPECT_EQ(WasmRuntime::LiveInstanceCount(), 0u);
    EXPECT_EQ(WasmRuntime::LiveModuleCount(), 0u);

    // A fresh runtime still works after all teardown cycles.
    WasmRuntime fresh(config);
    std::string error;
    ASSERT_EQ(fresh.Load(module, &error), WasmStatus::Ok) << error;
    ASSERT_TRUE(fresh.CallI32("ping").Ok());
    fresh.Unload();
}

namespace {

std::vector<uint8_t> BuildGameplayHostModule() {
    WasmBuilder builder;
    const uint32_t tStr = builder.AddType({kI32}, {kI32});
    const uint32_t tVoid = builder.AddType({}, {kI32});
    const uint32_t tI64 = builder.AddType({}, {kI64});
    const uint32_t t2 = builder.AddType({kI32, kI32}, {kI32});
    const uint32_t tBuf = builder.AddType({kI32, kI32, kI32}, {kI32});
    const uint32_t t4 = builder.AddType({kI32, kI32, kI32, kI32}, {kI32});
    const uint32_t findImp = builder.AddImportFunc("nova", "entity_find", tStr);
    const uint32_t spawnImp = builder.AddImportFunc("nova", "entity_spawn", tStr);
    const uint32_t destroyImp =
        builder.AddImportFunc("nova", "entity_destroy", tStr);
    const uint32_t getPosImp =
        builder.AddImportFunc("nova", "transform_get_position", tBuf);
    const uint32_t setPosImp =
        builder.AddImportFunc("nova", "transform_set_position", tBuf);
    const uint32_t translateImp =
        builder.AddImportFunc("nova", "transform_translate", tBuf);
    const uint32_t getRotImp =
        builder.AddImportFunc("nova", "transform_get_rotation", tBuf);
    const uint32_t setRotImp =
        builder.AddImportFunc("nova", "transform_set_rotation", tBuf);
    const uint32_t getScaleImp =
        builder.AddImportFunc("nova", "transform_get_scale", tBuf);
    const uint32_t setScaleImp =
        builder.AddImportFunc("nova", "transform_set_scale", tBuf);
    const uint32_t logImp = builder.AddImportFunc("nova", "log", tStr);
    const uint32_t logWarnImp =
        builder.AddImportFunc("nova", "log_warn", tStr);
    const uint32_t logErrorImp =
        builder.AddImportFunc("nova", "log_error", tStr);
    const uint32_t uiTextImp =
        builder.AddImportFunc("nova", "ui_text", tStr);
    const uint32_t timeNowImp =
        builder.AddImportFunc("nova", "time_now_micros", tI64);
    const uint32_t randomImp =
        builder.AddImportFunc("nova", "random_u32", tVoid);
    const uint32_t apiVersionImp =
        builder.AddImportFunc("nova", "api_version_tenths", tVoid);
    const uint32_t pluginInfoImp =
        builder.AddImportFunc("nova", "plugin_info", t2);
    const uint32_t inputImp =
        builder.AddImportFunc("nova", "input_is_down", tStr);
    const uint32_t compAddImp =
        builder.AddImportFunc("nova", "component_add", t2);
    const uint32_t compHasImp =
        builder.AddImportFunc("nova", "component_has", t2);
    const uint32_t compGetImp =
        builder.AddImportFunc("nova", "component_get", t2);
    const uint32_t compRemoveImp =
        builder.AddImportFunc("nova", "component_remove", t2);
    const uint32_t compKindImp =
        builder.AddImportFunc("nova", "component_property_kind", t2);
    const uint32_t compGetNumImp =
        builder.AddImportFunc("nova", "component_get_number", t4);
    const uint32_t compSetNumImp =
        builder.AddImportFunc("nova", "component_set_number", t4);
    const uint32_t compGetBoolImp =
        builder.AddImportFunc("nova", "component_get_bool", t4);
    const uint32_t compSetBoolImp =
        builder.AddImportFunc("nova", "component_set_bool", tBuf);
    const uint32_t compGetStrImp =
        builder.AddImportFunc("nova", "component_get_string", t4);
    const uint32_t compSetStrImp =
        builder.AddImportFunc("nova", "component_set_string", tBuf);
    auto export1 = [&](const char* name, uint32_t imp) {
        const uint32_t fn =
            builder.AddFunc(tStr, {0x20, 0x00, 0x10, static_cast<uint8_t>(imp)});
        builder.ExportFunc(name, fn);
    };
    auto export2 = [&](const char* name, uint32_t imp) {
        const uint32_t fn = builder.AddFunc(
            t2, {0x20, 0x00, 0x20, 0x01, 0x10, static_cast<uint8_t>(imp)});
        builder.ExportFunc(name, fn);
    };
    auto export3 = [&](const char* name, uint32_t imp) {
        const uint32_t fn = builder.AddFunc(
            tBuf,
            {0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x10,
             static_cast<uint8_t>(imp)});
        builder.ExportFunc(name, fn);
    };
    auto export4 = [&](const char* name, uint32_t imp) {
        const uint32_t fn = builder.AddFunc(
            t4,
            {0x20, 0x00, 0x20, 0x01, 0x20, 0x02, 0x20, 0x03, 0x10,
             static_cast<uint8_t>(imp)});
        builder.ExportFunc(name, fn);
    };
    export1("find", findImp);
    export1("spawn", spawnImp);
    export1("destroy", destroyImp);
    export3("get_pos", getPosImp);
    export3("set_pos", setPosImp);
    export3("translate", translateImp);
    export3("get_rot", getRotImp);
    export3("set_rot", setRotImp);
    export3("get_scale", getScaleImp);
    export3("set_scale", setScaleImp);
    export1("log", logImp);
    export1("warn", logWarnImp);
    export1("error", logErrorImp);
    export1("ui", uiTextImp);
    const uint32_t storeNow = builder.AddFunc(
        tVoid,
        {0x41, 0x00, 0x10, static_cast<uint8_t>(timeNowImp), 0x37, 0x03, 0x00,
         0x41, 0x00});
    builder.ExportFunc("store_now", storeNow);
    const uint32_t randomFn =
        builder.AddFunc(tVoid, {0x10, static_cast<uint8_t>(randomImp)});
    builder.ExportFunc("random", randomFn);
    const uint32_t apiVersionFn =
        builder.AddFunc(tVoid, {0x10, static_cast<uint8_t>(apiVersionImp)});
    builder.ExportFunc("api_version", apiVersionFn);
    export2("plugin_info", pluginInfoImp);
    export1("input", inputImp);
    export2("comp_add", compAddImp);
    export2("comp_has", compHasImp);
    export2("comp_get", compGetImp);
    export2("comp_remove", compRemoveImp);
    export2("comp_kind", compKindImp);
    export4("comp_get_num", compGetNumImp);
    export4("comp_set_num", compSetNumImp);
    export4("comp_get_bool", compGetBoolImp);
    export3("comp_set_bool", compSetBoolImp);
    export4("comp_get_str", compGetStrImp);
    export3("comp_set_str", compSetStrImp);
    builder.SetMemory(1, 1);
    return builder.Build();
}

#if defined(NOVA_WASM_HOST_FLOAT_ABI)
void AppendF64Const(std::vector<uint8_t>& body, double value) {
    body.push_back(0x44);
    uint8_t bytes[sizeof(double)];
    std::memcpy(bytes, &value, sizeof(bytes));
    body.insert(body.end(), bytes, bytes + sizeof(bytes));
}

void AppendF32Const(std::vector<uint8_t>& body, float value) {
    body.push_back(0x43);
    uint8_t bytes[sizeof(float)];
    std::memcpy(bytes, &value, sizeof(bytes));
    body.insert(body.end(), bytes, bytes + sizeof(bytes));
}

std::vector<uint8_t> BuildFloatHostModule() {
    WasmBuilder builder;
    const uint32_t tI32 = builder.AddType({}, {kI32});
    const uint32_t tStr = builder.AddType({kI32}, {kI32});
    const uint32_t tF32 = builder.AddType({}, {kF32});
    const uint32_t tF64 = builder.AddType({}, {kF64});
    const uint32_t tTranslate = builder.AddType(
        {kI32, kF64, kF64, kF64}, {kI32});
    const uint32_t tTranslateF32 = builder.AddType(
        {kI32, kF32, kF32, kF32}, {kI32});
    const uint32_t findImp =
        builder.AddImportFunc("nova", "entity_find", tStr);
    const uint32_t timeImp =
        builder.AddImportFunc("nova", "time_now_seconds_f64", tF64);
    const uint32_t randomF64Imp =
        builder.AddImportFunc("nova", "random_f64", tF64);
    const uint32_t randomF32Imp =
        builder.AddImportFunc("nova", "random_f32", tF32);
    const uint32_t translateImp =
        builder.AddImportFunc("nova", "transform_translate_f64", tTranslate);
    const uint32_t translateF32Imp = builder.AddImportFunc(
        "nova", "transform_translate_f32", tTranslateF32);
    const uint32_t randomU32Imp =
        builder.AddImportFunc("nova", "random_u32", tI32);
    const uint32_t storeTime = builder.AddFunc(
        tI32,
        {0x41, 0x20, 0x10, static_cast<uint8_t>(timeImp), 0x39, 0x03, 0x00,
         0x41, 0x00});
    builder.ExportFunc("store_time", storeTime);
    const uint32_t storeRandomF64 = builder.AddFunc(
        tI32,
        {0x41, 0x28, 0x10, static_cast<uint8_t>(randomF64Imp), 0x39, 0x03,
         0x00, 0x41, 0x00});
    builder.ExportFunc("store_random_f64", storeRandomF64);
    const uint32_t storeRandomF32 = builder.AddFunc(
        tI32,
        {0x41, 0x30, 0x10, static_cast<uint8_t>(randomF32Imp), 0x38, 0x02,
         0x00, 0x41, 0x00});
    builder.ExportFunc("store_random_f32", storeRandomF32);
    const uint32_t randomU32 = builder.AddFunc(
        tI32, {0x10, static_cast<uint8_t>(randomU32Imp)});
    builder.ExportFunc("random_u32", randomU32);
    std::vector<uint8_t> translateBody = {
        0x41, 0x00, 0x10, static_cast<uint8_t>(findImp),
    };
    AppendF64Const(translateBody, 1.5);
    AppendF64Const(translateBody, -2.25);
    AppendF64Const(translateBody, 3.75);
    translateBody.push_back(0x10);
    translateBody.push_back(static_cast<uint8_t>(translateImp));
    const uint32_t translate =
        builder.AddFunc(tI32, std::move(translateBody));
    builder.ExportFunc("translate_f64", translate);
    std::vector<uint8_t> translateF32Body = {
        0x41, 0x00, 0x10, static_cast<uint8_t>(findImp),
    };
    AppendF32Const(translateF32Body, 0.5f);
    AppendF32Const(translateF32Body, -0.25f);
    AppendF32Const(translateF32Body, 1.0f);
    translateF32Body.push_back(0x10);
    translateF32Body.push_back(static_cast<uint8_t>(translateF32Imp));
    const uint32_t translateF32 =
        builder.AddFunc(tI32, std::move(translateF32Body));
    builder.ExportFunc("translate_f32", translateF32);
    builder.SetMemory(1, 1);
    return builder.Build();
}
#endif

std::vector<uint8_t> BuildWasiFileModule() {
    WasmBuilder builder;
    const uint32_t tMain = builder.AddType({}, {kI32});
    const uint32_t tPathOpen = builder.AddType(
        {kI32, kI32, kI32, kI32, kI32, kI64, kI64, kI32, kI32},
        {kI32});
    const uint32_t tFdRead = builder.AddType(
        {kI32, kI32, kI32, kI32}, {kI32});
    const uint32_t tFdClose = builder.AddType({kI32}, {kI32});
    const uint32_t pathOpenImp = builder.AddImportFunc(
        "wasi_snapshot_preview1", "path_open", tPathOpen);
    const uint32_t fdReadImp = builder.AddImportFunc(
        "wasi_snapshot_preview1", "fd_read", tFdRead);
    const uint32_t fdCloseImp = builder.AddImportFunc(
        "wasi_snapshot_preview1", "fd_close", tFdClose);
    auto appendReturnErrnoOnError = [](std::vector<uint8_t>& body) {
        body.insert(body.end(), {
            0x21, 0x00,             // local.set 0 (errno)
            0x20, 0x00,             // local.get 0
            0x04, 0x40,             // if errno != 0
            0x20, 0x00, 0x0f,       // local.get 0; return
            0x0b,                   // end if
        });
    };
    std::vector<uint8_t> body = {
        // path_open(fd=3, dirflags=0, path=0, len=9, oflags=0,
        //           rights_base=FD_READ(2), rights_inheriting=0,
        //           fdflags=0, opened_fd_out=32)
        0x41, 0x03, 0x41, 0x00, 0x41, 0x00, 0x41, 0x09, 0x41, 0x00,
        0x42, 0x02, 0x42, 0x00, 0x41, 0x00, 0x41, 0x20,
        0x10, static_cast<uint8_t>(pathOpenImp),
    };
    appendReturnErrnoOnError(body);
    body.insert(body.end(), {
        // fd_read(opened_fd, iovs=16, iovs_len=1, nread_out=36)
        0x41, 0x20, 0x28, 0x02, 0x00,
        0x41, 0x10, 0x41, 0x01, 0x41, 0x24,
        0x10, static_cast<uint8_t>(fdReadImp),
    });
    appendReturnErrnoOnError(body);
    body.insert(body.end(), {
        // fd_close(opened_fd)
        0x41, 0x20, 0x28, 0x02, 0x00,
        0x10, static_cast<uint8_t>(fdCloseImp),
    });
    appendReturnErrnoOnError(body);
    body.insert(body.end(), {
        // return nread
        0x41, 0x24, 0x28, 0x02, 0x00,
    });
    const uint32_t readFile =
        builder.AddFunc(tMain, std::move(body), {{1, kI32}});
    builder.ExportFunc("read_file", readFile);
    builder.SetMemory(1, 1);
    builder.ExportMemory("memory");
    return builder.Build();
}

std::vector<uint8_t> BuildWasiSocketModule() {
    WasmBuilder builder;
    const uint32_t tMain = builder.AddType({}, {kI32});
    const uint32_t tSockOpen = builder.AddType(
        {kI32, kI32, kI32, kI32}, {kI32});
    const uint32_t tSockBind = builder.AddType(
        {kI32, kI32}, {kI32});
    const uint32_t sockOpenImp = builder.AddImportFunc(
        "wasi_snapshot_preview1", "sock_open", tSockOpen);
    const uint32_t sockBindImp = builder.AddImportFunc(
        "wasi_snapshot_preview1", "sock_bind", tSockBind);
    auto appendReturnErrnoOnError = [](std::vector<uint8_t>& body) {
        body.insert(body.end(), {
            0x21, 0x00,
            0x20, 0x00,
            0x04, 0x40,
            0x20, 0x00, 0x0f,
            0x0b,
        });
    };
    std::vector<uint8_t> body = {
        // sock_open(0, INET4=0, SOCKET_STREAM=1, fd_out=32)
        0x41, 0x00, 0x41, 0x00, 0x41, 0x01, 0x41, 0x20,
        0x10, static_cast<uint8_t>(sockOpenImp),
    };
    appendReturnErrnoOnError(body);
    body.insert(body.end(), {
        // sock_bind(opened_fd, addr=48); return bind errno
        0x41, 0x20, 0x28, 0x02, 0x00,
        0x41, 0x30,
        0x10, static_cast<uint8_t>(sockBindImp),
    });
    const uint32_t openBind =
        builder.AddFunc(tMain, std::move(body), {{1, kI32}});
    builder.ExportFunc("open_and_bind", openBind);
    builder.SetMemory(1, 1);
    builder.ExportMemory("memory");
    return builder.Build();
}

std::vector<uint8_t> BuildLifecycleModule() {
    WasmBuilder builder;
    const uint32_t tVoid = builder.AddType({}, {kI32});
    const uint32_t tTick = builder.AddType({kI32}, {kI32});
    const uint32_t onCreate = builder.AddFunc(
        tVoid, {0x41, 0x00, 0x41, 0x01, 0x36, 0x02, 0x00, 0x41, 0x00});
    const uint32_t onUpdate = builder.AddFunc(
        tTick,
        {0x41, 0x04, 0x20, 0x00, 0x36, 0x02, 0x00, 0x41, 0x00});
    const uint32_t onFixed = builder.AddFunc(
        tTick,
        {0x41, 0x08, 0x20, 0x00, 0x36, 0x02, 0x00, 0x41, 0x00});
    const uint32_t onDestroy = builder.AddFunc(
        tVoid, {0x41, 0x0C, 0x41, 0x01, 0x36, 0x02, 0x00, 0x41, 0x00});
    builder.SetMemory(1, 1);
    builder.ExportFunc("OnCreate", onCreate);
    builder.ExportFunc("OnUpdate", onUpdate);
    builder.ExportFunc("OnFixedUpdate", onFixed);
    builder.ExportFunc("OnDestroy", onDestroy);
    return builder.Build();
}

class HostMockInput final
    : public Engine::Scripting::GameplayAPI::IScriptInputProvider {
public:
    std::set<std::string> down;
    bool IsKeyDown(const char* keyName) override {
        return down.count(keyName ? keyName : "") > 0;
    }
};

} // namespace

TEST(WasmRuntimeTest, GameplayHostImportsBridgeSceneAndRejectBadInput) {
    Engine::Scene scene("wasm_host");
    auto marker = std::make_shared<Engine::GameObject>("Marker");
    scene.AddObject(marker);
    Engine::Scripting::GameplayAPI::Reset();
    struct GameplayReset {
        ~GameplayReset() { Engine::Scripting::GameplayAPI::Reset(); }
    } reset;
    Engine::Scripting::GameplayAPI::SetScene(&scene);
    const uint32_t markerHandle =
        Engine::Scripting::GameplayAPI::HandleAdopt(marker);
    ASSERT_NE(markerHandle, 0u);
    HostMockInput input;
    input.down.insert("W");
    Engine::Scripting::GameplayAPI::SetInputProvider(&input);

    WasmRuntime runtime;
    std::string error;
    ASSERT_EQ(runtime.Load(BuildGameplayHostModule(), &error), WasmStatus::Ok)
        << error;
    auto writeText = [&](uint32_t offset, const char* text) {
        ASSERT_TRUE(runtime.WriteMemory(offset, text,
                                        std::strlen(text) + 1));
    };
    auto writeVec = [&](uint32_t offset, float x, float y, float z) {
        const float values[3] = {x, y, z};
        ASSERT_TRUE(runtime.WriteMemory(offset, values, sizeof(values)));
    };
    auto readVec = [&](uint32_t offset, float out[3]) {
        ASSERT_TRUE(runtime.ReadMemory(offset, out, sizeof(float) * 3));
    };

    writeText(0, "Marker");
    const auto find = runtime.CallI32("find", {0});
    ASSERT_TRUE(find.Ok()) << find.error;
    EXPECT_EQ(static_cast<uint32_t>(find.returnValue), markerHandle);

    writeVec(16, -99.0f, -99.0f, -99.0f);
    auto call = runtime.CallI32("get_pos", {static_cast<int32_t>(markerHandle),
                                            16, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    float out[3] = {};
    readVec(16, out);
    EXPECT_FLOAT_EQ(out[0], 0.0f);
    EXPECT_FLOAT_EQ(out[1], 0.0f);
    EXPECT_FLOAT_EQ(out[2], 0.0f);

    writeVec(32, 1.5f, -2.0f, 3.25f);
    call = runtime.CallI32("set_pos",
                           {static_cast<int32_t>(markerHandle), 32, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().x, 1.5f);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().y, -2.0f);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().z, 3.25f);

    writeVec(32, 0.5f, 1.0f, -0.25f);
    call = runtime.CallI32("translate",
                           {static_cast<int32_t>(markerHandle), 32, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    writeVec(32, 0.0f, 0.0f, 0.0f);
    writeVec(48, 10.0f, 20.0f, 30.0f);
    call = runtime.CallI32("set_rot",
                           {static_cast<int32_t>(markerHandle), 48, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    call = runtime.CallI32("get_rot",
                           {static_cast<int32_t>(markerHandle), 16, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    readVec(16, out);
    EXPECT_NEAR(out[0], 10.0f, 0.01f);
    EXPECT_NEAR(out[1], 20.0f, 0.01f);
    EXPECT_NEAR(out[2], 30.0f, 0.01f);

    writeVec(48, 2.0f, 3.0f, 4.0f);
    call = runtime.CallI32("set_scale",
                           {static_cast<int32_t>(markerHandle), 48, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    call = runtime.CallI32("get_scale",
                           {static_cast<int32_t>(markerHandle), 16, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    readVec(16, out);
    EXPECT_FLOAT_EQ(out[0], 2.0f);
    EXPECT_FLOAT_EQ(out[1], 3.0f);
    EXPECT_FLOAT_EQ(out[2], 4.0f);

    writeText(64, "Spawned");
    call = runtime.CallI32("spawn", {64});
    ASSERT_TRUE(call.Ok()) << call.error;
    ASSERT_GT(call.returnValue, 0);
    const auto spawnedHandle = static_cast<uint32_t>(call.returnValue);
    EXPECT_NE(scene.FindObject("Spawned"), nullptr);
    call = runtime.CallI32("destroy",
                           {static_cast<int32_t>(spawnedHandle)});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    EXPECT_EQ(scene.FindObject("Spawned"), nullptr);
    call = runtime.CallI32("get_pos", {static_cast<int32_t>(spawnedHandle),
                                       16, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 0);

    writeText(128, "W");
    call = runtime.CallI32("input", {128});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);
    writeText(128, "S");
    call = runtime.CallI32("input", {128});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 0);

    writeText(160, "hello wasm");
    call = runtime.CallI32("log", {160});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 1);

    // Non-finite floats and short buffers are rejected without mutating the
    // entity; valid calls keep working afterwards.
    writeVec(48, std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f);
    call = runtime.CallI32("set_pos",
                           {static_cast<int32_t>(markerHandle), 48, 12});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 0);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().x, 2.0f);
    call = runtime.CallI32("set_pos",
                           {static_cast<int32_t>(markerHandle), 48, 8});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(call.returnValue, 0);

    // WAMR validates pointer/length and string addresses against linear memory
    // before invoking the host function; failures trap and stay isolated.
    const uint64_t callsBeforeOob = runtime.HostCallCount();
    const auto oobBuffer =
        runtime.CallI32("set_pos",
                        {static_cast<int32_t>(markerHandle), 65536, 12});
    EXPECT_EQ(oobBuffer.status, WasmStatus::Trap);
    const uint8_t unterminated = 0xFF;
    ASSERT_TRUE(runtime.WriteMemory(65535, &unterminated, 1));
    const auto oobString = runtime.CallI32("find", {65535});
    EXPECT_EQ(oobString.status, WasmStatus::Trap);
    EXPECT_EQ(runtime.HostCallCount(), callsBeforeOob);
    const uint8_t terminator = 0;
    ASSERT_TRUE(runtime.WriteMemory(65535, &terminator, 1));

    writeText(0, "Marker");
    call = runtime.CallI32("find", {0});
    ASSERT_TRUE(call.Ok()) << call.error;
    EXPECT_EQ(static_cast<uint32_t>(call.returnValue), markerHandle);
    EXPECT_GT(runtime.HostCallCount(), callsBeforeOob);
}

TEST(WasmRuntimeTest, GameplayComponentHostImportsMatchLuaContract) {
    Engine::Scene scene("wasm_component_host");
    auto marker = std::make_shared<Engine::GameObject>("Marker");
    scene.AddObject(marker);
    Engine::Scripting::GameplayAPI::Reset();
    struct GameplayReset {
        ~GameplayReset() { Engine::Scripting::GameplayAPI::Reset(); }
    } reset;
    Engine::Scripting::GameplayAPI::SetScene(&scene);
    const uint32_t markerHandle =
        Engine::Scripting::GameplayAPI::HandleAdopt(marker);
    ASSERT_NE(markerHandle, 0u);

    WasmRuntime runtime;
    std::string error;
    ASSERT_EQ(runtime.Load(BuildGameplayHostModule(), &error), WasmStatus::Ok)
        << error;
    auto writeText = [&](uint32_t offset, const char* text) {
        ASSERT_TRUE(runtime.WriteMemory(offset, text,
                                        std::strlen(text) + 1));
    };
    auto writeDouble = [&](uint32_t offset, double value) {
        ASSERT_TRUE(runtime.WriteMemory(offset, &value, sizeof(value)));
    };
    auto readDouble = [&](uint32_t offset) {
        double value = 0.0;
        EXPECT_TRUE(runtime.ReadMemory(offset, &value, sizeof(value)));
        return value;
    };
    auto readI32 = [&](uint32_t offset) {
        int32_t value = 0;
        EXPECT_TRUE(runtime.ReadMemory(offset, &value, sizeof(value)));
        return value;
    };
    auto callOk = [&](const char* name,
                      std::initializer_list<int32_t> args) {
        auto result = runtime.CallI32(name, args);
        EXPECT_TRUE(result.Ok()) << name << ": " << result.error;
        return result.returnValue;
    };

    writeText(0, "Marker");
    writeText(32, "Camera");
    writeText(64, "zoom");
    writeText(80, "enabled");
    writeText(96, "viewport");
    writeText(128, "Nope");
    writeText(160, "0 0 800 600");
    const int32_t markerI = static_cast<int32_t>(markerHandle);
    ASSERT_EQ(callOk("comp_add", {markerI, 32}), 1);
    EXPECT_EQ(callOk("comp_has", {markerI, 32}), 1);
    EXPECT_EQ(callOk("comp_add", {markerI, 128}), 0);
    const int32_t component = callOk("comp_get", {markerI, 32});
    ASSERT_GT(component, 0);
    EXPECT_EQ(callOk("comp_get", {markerI, 128}), 0);

    EXPECT_EQ(callOk("comp_kind", {component, 64}), 1);
    EXPECT_EQ(callOk("comp_kind", {component, 80}), 2);
    EXPECT_EQ(callOk("comp_kind", {component, 96}), 3);
    EXPECT_EQ(callOk("comp_kind", {component, 128}), 0);

    ASSERT_EQ(callOk("comp_get_num", {component, 64, 256, 8}), 1);
    EXPECT_DOUBLE_EQ(readDouble(256), 1.0);
    writeDouble(352, 2.5);
    ASSERT_EQ(callOk("comp_set_num", {component, 64, 352, 8}), 1);
    ASSERT_EQ(callOk("comp_get_num", {component, 64, 256, 8}), 1);
    EXPECT_DOUBLE_EQ(readDouble(256), 2.5);
    writeDouble(352, std::numeric_limits<double>::quiet_NaN());
    EXPECT_EQ(callOk("comp_set_num", {component, 64, 352, 8}), 0);
    EXPECT_EQ(callOk("comp_get_num", {component, 96, 256, 8}), 0);
    EXPECT_EQ(callOk("comp_get_num", {component, 64, 256, 4}), 0);
    const uint64_t callsBeforeOob = runtime.HostCallCount();
    const auto oob = runtime.CallI32(
        "comp_get_num", {component, 64, 65536, 8});
    EXPECT_EQ(oob.status, WasmStatus::Trap);
    EXPECT_EQ(runtime.HostCallCount(), callsBeforeOob);
    auto* camera = dynamic_cast<Engine::CameraComponent*>(
        marker->GetComponentByName("Camera"));
    ASSERT_NE(camera, nullptr);
    EXPECT_FLOAT_EQ(camera->GetZoom(), 2.5f);

    ASSERT_EQ(callOk("comp_get_bool", {component, 80, 256, 4}), 1);
    EXPECT_EQ(readI32(256), 1);
    ASSERT_EQ(callOk("comp_set_bool", {component, 80, 0}), 1);
    ASSERT_EQ(callOk("comp_get_bool", {component, 80, 256, 4}), 1);
    EXPECT_EQ(readI32(256), 0);
    EXPECT_FALSE(camera->IsEnabled());

    // Setters verify the reflected property type before encoding.
    EXPECT_EQ(callOk("comp_set_bool", {component, 64, 1}), 0);
    EXPECT_EQ(callOk("comp_set_str", {component, 64, 160}), 0);
    EXPECT_EQ(callOk("comp_set_num", {component, 96, 352, 8}), 0);

    ASSERT_EQ(callOk("comp_set_str", {component, 96, 160}), 1);
    ASSERT_EQ(callOk("comp_get_str", {component, 96, 256, 64}), 11);
    char text[64] = {};
    ASSERT_TRUE(runtime.ReadMemory(256, text, sizeof(text)));
    EXPECT_STREQ(text, "0 0 800 600");
    EXPECT_EQ(camera->GetViewport(), "0 0 800 600");
    // Truncated output keeps the reported full length and NUL termination.
    ASSERT_EQ(callOk("comp_get_str", {component, 96, 256, 6}), 11);
    char truncated[6] = {};
    ASSERT_TRUE(runtime.ReadMemory(256, truncated, sizeof(truncated)));
    EXPECT_STREQ(truncated, "0 0 8");
    EXPECT_EQ(callOk("comp_get_str", {component, 64, 256, 64}), -1);
    EXPECT_EQ(callOk("comp_set_str", {component, 128, 160}), 0);
    std::vector<uint8_t> overlong(1025, 'x');
    ASSERT_TRUE(runtime.WriteMemory(512, overlong.data(), overlong.size()));
    ASSERT_TRUE(runtime.WriteMemory(512 + overlong.size(), "\0", 1));
    EXPECT_EQ(callOk("comp_set_str", {component, 96, 512}), 0);
    EXPECT_EQ(camera->GetViewport(), "0 0 800 600");

    ASSERT_EQ(callOk("comp_remove", {markerI, 32}), 1);
    EXPECT_EQ(callOk("comp_has", {markerI, 32}), 0);
    EXPECT_EQ(callOk("comp_get", {markerI, 32}), 0);
    EXPECT_EQ(callOk("comp_kind", {component, 64}), 0);
    EXPECT_EQ(callOk("comp_get_num", {component, 64, 256, 8}), 0);
}

TEST(WasmRuntimeTest, GameplayBaseDomainTimeRandomLogAndHudParity) {
    Engine::Scripting::ScriptAPI::Reset();
    Engine::Scripting::ScriptAPI::ResetClockOrigin();
    struct ScriptReset {
        ~ScriptReset() { Engine::Scripting::ScriptAPI::Reset(); }
    } reset;

    WasmConfig config;
    config.randomSeed = 0x123456789ABCDEF0ull;
    config.pluginId = "Acme.Plugin";
    config.pluginVersion = "2.3.4";
    WasmRuntime runtime(config);
    std::string error;
    ASSERT_EQ(runtime.Load(BuildGameplayHostModule(), &error), WasmStatus::Ok)
        << error;
    auto writeText = [&](uint32_t offset, const char* text) {
        ASSERT_TRUE(runtime.WriteMemory(offset, text,
                                        std::strlen(text) + 1));
    };
    writeText(64, "warn from wasm");
    writeText(96, "error from wasm");
    writeText(128, "hp 100");

    auto warn = runtime.CallI32("warn", {64});
    ASSERT_TRUE(warn.Ok()) << warn.error;
    EXPECT_EQ(warn.returnValue, 1);
    auto logError = runtime.CallI32("error", {96});
    ASSERT_TRUE(logError.Ok()) << logError.error;
    EXPECT_EQ(logError.returnValue, 1);

    auto ui = runtime.CallI32("ui", {128});
    ASSERT_TRUE(ui.Ok()) << ui.error;
    EXPECT_EQ(ui.returnValue, 1);
    EXPECT_TRUE(Engine::Scripting::ScriptAPI::HasHudText());
    const char* hudText = Engine::Scripting::ScriptAPI::GetHudText();
    EXPECT_STREQ(hudText ? hudText : "", "hp 100");
    Engine::Scripting::ScriptAPI::ClearHudText();
    EXPECT_FALSE(Engine::Scripting::ScriptAPI::HasHudText());

    auto storeNow = runtime.CallI32("store_now");
    ASSERT_TRUE(storeNow.Ok()) << storeNow.error;
    int64_t firstMicros = 0;
    ASSERT_TRUE(runtime.ReadMemory(0, &firstMicros, sizeof(firstMicros)));
    EXPECT_GE(firstMicros, 0);
    EXPECT_LT(firstMicros, 60'000'000);
    auto storeLater = runtime.CallI32("store_now");
    ASSERT_TRUE(storeLater.Ok()) << storeLater.error;
    int64_t secondMicros = 0;
    ASSERT_TRUE(runtime.ReadMemory(0, &secondMicros, sizeof(secondMicros)));
    EXPECT_GE(secondMicros, firstMicros);

    auto nextRandomLow32 = [](uint64_t& state) {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return static_cast<uint32_t>(z);
    };
    uint64_t state = config.randomSeed;
    for (int i = 0; i < 4; ++i) {
        auto random = runtime.CallI32("random");
        ASSERT_TRUE(random.Ok()) << random.error;
        EXPECT_EQ(static_cast<uint32_t>(random.returnValue),
                  nextRandomLow32(state));
    }

    // Plugin metadata parity with Lua plugin_id/plugin_version: field 0=id,
    // field 1=version; index<0 returns length, else byte value or -1.
    auto call = [&](const char* name, std::initializer_list<int32_t> args) {
        auto result = runtime.CallI32(name, args);
        EXPECT_TRUE(result.Ok()) << name << ": " << result.error;
        return result.returnValue;
    };
    auto readPluginInfo = [&](int32_t field) {
        const int32_t length = call("plugin_info", {field, -1});
        if (length < 0) return std::string();
        std::string value;
        for (int32_t i = 0; i < length; ++i) {
            const int32_t byte = call("plugin_info", {field, i});
            EXPECT_GE(byte, 0);
            EXPECT_LE(byte, 255);
            value.push_back(static_cast<char>(byte));
        }
        return value;
    };
    EXPECT_EQ(call("api_version", {}), 21);
    EXPECT_EQ(readPluginInfo(0), "Acme.Plugin");
    EXPECT_EQ(readPluginInfo(1), "2.3.4");
    EXPECT_EQ(call("plugin_info", {2, -1}), -1);
    EXPECT_EQ(call("plugin_info", {0, 1000}), -1);

    // Loading the module again resets the deterministic stream to the seed.
    ASSERT_EQ(runtime.Load(BuildGameplayHostModule(), &error), WasmStatus::Ok)
        << error;
    const uint32_t expectedFirst = [&]() {
        uint64_t resetState = config.randomSeed;
        return nextRandomLow32(resetState);
    }();
    auto firstAfterReload = runtime.CallI32("random");
    ASSERT_TRUE(firstAfterReload.Ok()) << firstAfterReload.error;
    EXPECT_EQ(static_cast<uint32_t>(firstAfterReload.returnValue),
              expectedFirst);
}

TEST(WasmRuntimeTest, WasiFileAccessIsOptInAndLimitedToPreopenDirectory) {
    const auto stamp =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const auto tempDir = std::filesystem::temp_directory_path() /
                         ("nova_wasi_" + std::to_string(stamp));
    std::filesystem::create_directories(tempDir);
    struct DirCleanup {
        std::filesystem::path path;
        ~DirCleanup() {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    } cleanup{tempDir};
    {
        std::ofstream out(tempDir / "hello.txt",
                          std::ios::binary | std::ios::trunc);
        out << "nova-wasi";
    }
    const auto module = BuildWasiFileModule();
    std::string error;
    {
        WasmRuntime denied;
        EXPECT_EQ(denied.Load(module, &error), WasmStatus::LoadFailed);
        EXPECT_NE(error.find("wasi_snapshot_preview1"), std::string::npos)
            << error;
    }
    WasmConfig config;
    config.enableWasi = true;
    config.wasiPreopenDir = tempDir.string();
    WasmRuntime runtime(config);
    ASSERT_EQ(runtime.Load(module, &error), WasmStatus::Ok) << error;
    ASSERT_TRUE(runtime.WriteMemory(0, "hello.txt", 10));
    const uint32_t iovec[2] = {64, 32};
    ASSERT_TRUE(runtime.WriteMemory(16, iovec, sizeof(iovec)));
    auto read = runtime.CallI32("read_file");
    ASSERT_TRUE(read.Ok()) << read.error;
    EXPECT_EQ(read.returnValue, 9);
    char buffer[32] = {};
    ASSERT_TRUE(runtime.ReadMemory(64, buffer, sizeof(buffer)));
    EXPECT_STREQ(buffer, "nova-wasi");

    const auto socketModule = BuildWasiSocketModule();
    WasmRuntime socketRuntime(config);
    EXPECT_EQ(socketRuntime.Load(socketModule, &error), WasmStatus::LoadFailed);
    EXPECT_NE(error.find("sock_open"), std::string::npos) << error;

    uint8_t address[24] = {0};
    address[4] = 127;
    address[5] = 0;
    address[6] = 0;
    address[7] = 1;
    WasmConfig netConfig = config;
    netConfig.enableWasiNetwork = true;
    netConfig.wasiAddrPool = {"127.0.0.1/32"};
    WasmRuntime netRuntime(netConfig);
    ASSERT_EQ(netRuntime.Load(socketModule, &error), WasmStatus::Ok) << error;
    ASSERT_TRUE(netRuntime.WriteMemory(48, address, sizeof(address)));
    auto allowedBind = netRuntime.CallI32("open_and_bind");
    ASSERT_TRUE(allowedBind.Ok()) << allowedBind.error;
    EXPECT_EQ(allowedBind.returnValue, 0)
        << "loopback bind should succeed inside address pool";

    WasmConfig deniedConfig = netConfig;
    deniedConfig.wasiAddrPool = {"10.0.0.0/8"};
    WasmRuntime deniedNet(deniedConfig);
    ASSERT_EQ(deniedNet.Load(socketModule, &error), WasmStatus::Ok) << error;
    ASSERT_TRUE(deniedNet.WriteMemory(48, address, sizeof(address)));
    auto deniedBind = deniedNet.CallI32("open_and_bind");
    ASSERT_TRUE(deniedBind.Ok()) << deniedBind.error;
    EXPECT_EQ(deniedBind.returnValue, 2)
        << "WASI EACCES expected outside the address pool";
}

TEST(WasmRuntimeTest, RuntimePoolLeasesIndependentInstancesAndRunsConcurrently) {
    const uint64_t baselineInstances = WasmRuntime::LiveInstanceCount();
    const uint64_t baselineModules = WasmRuntime::LiveModuleCount();
    const auto module = BuildAddModule();
    WasmRuntimePool::Config config;
    config.instanceCount = 3;
    WasmRuntimePool pool(config);
    std::string error;
    ASSERT_EQ(pool.Load(module, &error), WasmStatus::Ok) << error;
    EXPECT_TRUE(pool.IsLoaded());
    EXPECT_EQ(pool.InstanceCount(), 3u);
    EXPECT_EQ(pool.AvailableCount(), 3u);
    EXPECT_GE(WasmRuntime::LiveInstanceCount(), baselineInstances + 3u);

    auto first = pool.TryAcquire();
    auto second = pool.TryAcquire();
    auto third = pool.TryAcquire();
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    ASSERT_TRUE(third);
    EXPECT_NE(first.Get(), second.Get());
    EXPECT_NE(first.Get(), third.Get());
    EXPECT_NE(second.Get(), third.Get());
    EXPECT_FALSE(pool.TryAcquire());
    EXPECT_EQ(pool.AvailableCount(), 0u);

    auto add = first->CallI32("add", {40, 2});
    ASSERT_TRUE(add.Ok()) << add.error;
    EXPECT_EQ(add.returnValue, 42);
    WasmRuntime* firstRuntime = first.Get();
    first.Reset();
    EXPECT_EQ(pool.AvailableCount(), 1u);
    auto reused = pool.TryAcquire();
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused.Get(), firstRuntime);
    second.Reset();
    third.Reset();
    reused.Reset();
    EXPECT_EQ(pool.AvailableCount(), 3u);

    std::atomic<int> failures{0};
    std::vector<std::thread> workers;
    for (int worker = 0; worker < 6; ++worker) {
        workers.emplace_back([&pool, &failures, worker] {
            for (int index = 0; index < 200; ++index) {
                auto result = pool.CallI32("add", {worker, index});
                if (!result.Ok() || result.returnValue != worker + index)
                    failures.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& worker : workers) worker.join();
    EXPECT_EQ(failures.load(std::memory_order_relaxed), 0);

    pool.Unload();
    EXPECT_FALSE(pool.IsLoaded());
    EXPECT_EQ(pool.AvailableCount(), 0u);
    EXPECT_EQ(WasmRuntime::LiveInstanceCount(), baselineInstances);
    EXPECT_EQ(WasmRuntime::LiveModuleCount(), baselineModules);

    ASSERT_EQ(pool.Load(module, &error), WasmStatus::Ok) << error;
    auto reloaded = pool.CallI32("add", {1, 2});
    ASSERT_TRUE(reloaded.Ok()) << reloaded.error;
    EXPECT_EQ(reloaded.returnValue, 3);
    pool.Unload();
    EXPECT_EQ(WasmRuntime::LiveInstanceCount(), baselineInstances);
}

#if defined(NOVA_WASM_HOST_FLOAT_ABI)
TEST(WasmRuntimeTest, FloatHostImportsSupportF64ArgumentsAndReturns) {
    Engine::Scripting::ScriptAPI::Reset();
    Engine::Scripting::ScriptAPI::ResetClockOrigin();
    struct ScriptReset {
        ~ScriptReset() { Engine::Scripting::ScriptAPI::Reset(); }
    } reset;
    Engine::Scene scene("wasm_float_host");
    auto marker = std::make_shared<Engine::GameObject>("Marker");
    scene.AddObject(marker);
    Engine::Scripting::GameplayAPI::Reset();
    struct GameplayReset {
        ~GameplayReset() { Engine::Scripting::GameplayAPI::Reset(); }
    } gameplayReset;
    Engine::Scripting::GameplayAPI::SetScene(&scene);
    const uint32_t markerHandle =
        Engine::Scripting::GameplayAPI::HandleAdopt(marker);
    ASSERT_NE(markerHandle, 0u);

    WasmConfig config;
    config.randomSeed = 0x123456789ABCDEF0ull;
    WasmRuntime runtime(config);
    std::string error;
    ASSERT_EQ(runtime.Load(BuildFloatHostModule(), &error), WasmStatus::Ok)
        << error;
    ASSERT_TRUE(runtime.WriteMemory(0, "Marker", std::strlen("Marker") + 1));

    auto storeTime = runtime.CallI32("store_time");
    ASSERT_TRUE(storeTime.Ok()) << storeTime.error;
    double seconds = -1.0;
    ASSERT_TRUE(runtime.ReadMemory(32, &seconds, sizeof(seconds)));
    EXPECT_GE(seconds, 0.0);
    EXPECT_LT(seconds, 60.0);
    auto storeLater = runtime.CallI32("store_time");
    ASSERT_TRUE(storeLater.Ok()) << storeLater.error;
    double laterSeconds = -1.0;
    ASSERT_TRUE(runtime.ReadMemory(32, &laterSeconds, sizeof(laterSeconds)));
    EXPECT_GE(laterSeconds, seconds);

    auto nextBits = [](uint64_t& state) {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        z ^= z >> 31;
        return z;
    };
    uint64_t state = config.randomSeed;
    const double expectedDouble =
        static_cast<double>(nextBits(state) >> 11) *
        (1.0 / 9007199254740992.0);
    auto storeRandom = runtime.CallI32("store_random_f64");
    ASSERT_TRUE(storeRandom.Ok()) << storeRandom.error;
    double randomValue = 0.0;
    ASSERT_TRUE(runtime.ReadMemory(40, &randomValue, sizeof(randomValue)));
    EXPECT_DOUBLE_EQ(randomValue, expectedDouble);
    const float expectedFloat =
        static_cast<float>(
            static_cast<double>(nextBits(state) >> 40) *
            (1.0 / 16777216.0));
    auto storeRandomF32 = runtime.CallI32("store_random_f32");
    ASSERT_TRUE(storeRandomF32.Ok()) << storeRandomF32.error;
    float randomF32 = 0.0f;
    ASSERT_TRUE(runtime.ReadMemory(48, &randomF32, sizeof(randomF32)));
    EXPECT_FLOAT_EQ(randomF32, expectedFloat);
    const uint32_t expectedLow =
        static_cast<uint32_t>(nextBits(state));
    auto randomU32 = runtime.CallI32("random_u32");
    ASSERT_TRUE(randomU32.Ok()) << randomU32.error;
    EXPECT_EQ(static_cast<uint32_t>(randomU32.returnValue), expectedLow);

    auto moved = runtime.CallI32("translate_f64");
    ASSERT_TRUE(moved.Ok()) << moved.error;
    EXPECT_EQ(moved.returnValue, 1);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().x, 1.5f);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().y, -2.25f);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().z, 3.75f);
    auto movedF32 = runtime.CallI32("translate_f32");
    ASSERT_TRUE(movedF32.Ok()) << movedF32.error;
    EXPECT_EQ(movedF32.returnValue, 1);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().x, 2.0f);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().y, -2.5f);
    EXPECT_FLOAT_EQ(marker->GetTransform().GetPosition().z, 4.75f);
    ASSERT_TRUE(runtime.WriteMemory(0, "Missing", std::strlen("Missing") + 1));
    auto invalid = runtime.CallI32("translate_f64");
    ASSERT_TRUE(invalid.Ok()) << invalid.error;
    EXPECT_EQ(invalid.returnValue, 0);
    auto invalidF32 = runtime.CallI32("translate_f32");
    ASSERT_TRUE(invalidF32.Ok()) << invalidF32.error;
    EXPECT_EQ(invalidF32.returnValue, 0);
}
#endif

TEST(WasmScriptInstanceTest, LifecycleDeltaConversionReloadAndFaultIsolation) {
    const auto module = BuildLifecycleModule();
    const auto temp = std::filesystem::temp_directory_path();
    const std::string suffix =
        std::to_string(std::chrono::steady_clock::now()
                           .time_since_epoch()
                           .count());
    const auto scriptPath = temp / ("nova_lifecycle_" + suffix + ".wasm");
    {
        std::ofstream out(scriptPath, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(module.data()),
                  static_cast<std::streamsize>(module.size()));
    }
    struct FileCleanup {
        std::filesystem::path path;
        ~FileCleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{scriptPath};

    WasmScriptInstance instance;
    ASSERT_TRUE(instance.Initialize(scriptPath.string()))
        << instance.GetLastError();
    EXPECT_TRUE(instance.IsValid());
    EXPECT_TRUE(instance.HasOnUpdate());
    ASSERT_TRUE(instance.OnCreate()) << instance.GetLastError();
    EXPECT_EQ(instance.GetOnCreateCount(), 1u);
    int32_t value = 0;
    ASSERT_TRUE(instance.GetRuntime()->ReadMemory(0, &value, sizeof(value)));
    EXPECT_EQ(value, 1);

    ASSERT_TRUE(instance.OnUpdate(0.5f)) << instance.GetLastError();
    ASSERT_TRUE(instance.GetRuntime()->ReadMemory(4, &value, sizeof(value)));
    EXPECT_EQ(value, 500000);
    ASSERT_TRUE(instance.OnFixedUpdate(0.25f)) << instance.GetLastError();
    ASSERT_TRUE(instance.GetRuntime()->ReadMemory(8, &value, sizeof(value)));
    EXPECT_EQ(value, 250000);

    EXPECT_FALSE(instance.OnUpdate(-0.1f));
    EXPECT_FALSE(instance.GetLastError().empty());
    EXPECT_FALSE(instance.OnUpdate(std::numeric_limits<float>::quiet_NaN()));
    ASSERT_TRUE(instance.OnUpdate(0.0f)) << instance.GetLastError();
    ASSERT_TRUE(instance.GetRuntime()->ReadMemory(4, &value, sizeof(value)));
    EXPECT_EQ(value, 0);

    // Reload is a fresh instance: old OnDestroy runs, counters restart, and
    // linear memory is not carried over (no implicit persistence).
    ASSERT_TRUE(instance.Reload()) << instance.GetLastError();
    EXPECT_TRUE(instance.IsValid());
    EXPECT_EQ(instance.GetOnCreateCount(), 0u);
    EXPECT_EQ(instance.GetOnDestroyCount(), 0u);
    ASSERT_TRUE(instance.GetRuntime()->ReadMemory(0, &value, sizeof(value)));
    EXPECT_NE(value, 1);
    ASSERT_TRUE(instance.OnCreate()) << instance.GetLastError();
    EXPECT_EQ(instance.GetOnCreateCount(), 1u);
    ASSERT_TRUE(instance.GetRuntime()->ReadMemory(0, &value, sizeof(value)));
    EXPECT_EQ(value, 1);

    instance.Shutdown();
    EXPECT_FALSE(instance.IsValid());
    EXPECT_EQ(instance.GetOnCreateCount(), 1u);
    EXPECT_EQ(instance.GetOnDestroyCount(), 1u);

    // Corrupt binaries fail closed and leave the instance invalid.
    {
        std::ofstream out(scriptPath, std::ios::binary | std::ios::trunc);
        out << "not wasm";
    }
    WasmScriptInstance invalid;
    EXPECT_FALSE(invalid.Initialize(scriptPath.string()));
    EXPECT_FALSE(invalid.IsValid());
    EXPECT_FALSE(invalid.GetLastError().empty());
    EXPECT_FALSE(invalid.OnCreate());
}

TEST(WasmScriptInstanceTest, ConfigForwardsWasiNetworkOptInAndPolicies) {
    const auto module = BuildWasiSocketModule();
    const auto temp = std::filesystem::temp_directory_path();
    const std::string suffix =
        std::to_string(std::chrono::steady_clock::now()
                           .time_since_epoch()
                           .count());
    const auto scriptPath = temp / ("nova_wasi_net_" + suffix + ".wasm");
    {
        std::ofstream out(scriptPath, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(module.data()),
                  static_cast<std::streamsize>(module.size()));
    }
    struct FileCleanup {
        std::filesystem::path path;
        ~FileCleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{scriptPath};

    WasmScriptInstance::Config config;
    config.enableWasi = true;
    config.wasiPreopenDir = temp.string();
    // File opt-in alone must still reject socket imports.
    WasmScriptInstance denied;
    EXPECT_FALSE(denied.Initialize(scriptPath.string(), config));
    EXPECT_NE(denied.GetLastError().find("sock_open"), std::string::npos)
        << denied.GetLastError();
    EXPECT_FALSE(denied.IsValid());

    config.enableWasiNetwork = true;
    config.wasiAddrPool = {"127.0.0.1/32"};
    config.wasiNsLookup = {"localhost"};
    WasmScriptInstance allowed;
    ASSERT_TRUE(allowed.Initialize(scriptPath.string(), config))
        << allowed.GetLastError();
    const auto& stored = allowed.GetConfig();
    EXPECT_TRUE(stored.enableWasi);
    EXPECT_TRUE(stored.enableWasiNetwork);
    EXPECT_EQ(stored.wasiPreopenDir, config.wasiPreopenDir);
    EXPECT_EQ(stored.wasiAddrPool, config.wasiAddrPool);
    EXPECT_EQ(stored.wasiNsLookup, config.wasiNsLookup);
    auto* runtime = allowed.GetRuntime();
    ASSERT_NE(runtime, nullptr);
    EXPECT_TRUE(runtime->Config().enableWasi);
    EXPECT_TRUE(runtime->Config().enableWasiNetwork);
    EXPECT_EQ(runtime->Config().wasiAddrPool, config.wasiAddrPool);
    EXPECT_EQ(runtime->Config().wasiNsLookup, config.wasiNsLookup);

    uint8_t address[24] = {0};
    address[4] = 127;
    address[5] = 0;
    address[6] = 0;
    address[7] = 1;
    ASSERT_TRUE(runtime->WriteMemory(48, address, sizeof(address)));
    auto bind = runtime->CallI32("open_and_bind");
    ASSERT_TRUE(bind.Ok()) << bind.error;
    EXPECT_EQ(bind.returnValue, 0)
        << "script instance network opt-in must reach the runtime";
    allowed.Shutdown();

    // The allowlist must be enforced through the script-instance config too.
    config.wasiAddrPool = {"10.0.0.0/8"};
    config.wasiNsLookup.clear();
    WasmScriptInstance outOfPool;
    ASSERT_TRUE(outOfPool.Initialize(scriptPath.string(), config))
        << outOfPool.GetLastError();
    runtime = outOfPool.GetRuntime();
    ASSERT_NE(runtime, nullptr);
    ASSERT_TRUE(runtime->WriteMemory(48, address, sizeof(address)));
    auto deniedBind = runtime->CallI32("open_and_bind");
    ASSERT_TRUE(deniedBind.Ok()) << deniedBind.error;
    EXPECT_EQ(deniedBind.returnValue, 2)
        << "WASI EACCES expected outside the script instance address pool";
    outOfPool.Shutdown();
}
