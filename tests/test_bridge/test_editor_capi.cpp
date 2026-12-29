/**
 * @file test_editor_capi.cpp
 * @brief EditorBridge C-ABI 契约测试（AV-005 Phase 0 Evidence Gate�?
 *
 * 验证：句柄生命周�?/ 工程打开 / 实体 CRUD / 事件回调 / 错误通道�?
 * 走真�?DLL 导出（链�?EditorBridge），路径�?gate 相同�?GP01 工程�?
 */

#include <gtest/gtest.h>
#include "editor_bridge/capi.h"
#include "Engine/Application.h"
#include "Engine/Rendering/DebugDraw/DebugDraw.h"
// HRC-3 P1：production render 的像素证据需要读�?presentation target�?
// P1 阶段**刻意不新�?C 导出**（那�?P2 �?additive Fetch op），因此这里白色盒地
// 包含 bridge 内部头，只为 native contract test 取证。managed 侧通道留给 P2�?
#include "EngineHost.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/LogRing.h"

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <thread>
#include <vector>
#include <map>
#include <algorithm>
#include <cstdio>

namespace {

struct CapturedEvent {
    int32_t type = 0;
    std::string payload;
};

static void CaptureCallback(int32_t type, const char* payload,
                            void* userData) {
    auto* log = static_cast<std::vector<CapturedEvent>*>(userData);
    log->push_back({type, payload ? payload : ""});
}

static void SetFailureFlag(const char* name, bool enabled) {
#ifdef _WIN32
    _putenv_s(name, enabled ? "1" : "");
#else
    if (enabled) setenv(name, "1", 1);
    else unsetenv(name);
#endif
}

class EditorBridgeTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        m_Session = EditorSession_Create();
        ASSERT_NE(m_Session, nullptr);
    }
    void TearDown() override { EditorSession_Destroy(m_Session); }

    static constexpr const char* kManifest = "assets/gp01/manifest.json";
    static constexpr const char* kScene    = "assets/gp01/Main.scene";

    /// 写类用例的隔�?scratch。布局�?scratch>/assets/gp01/<GP01 内容>�?
    /// 注意：MakeScratchFacing() 会把 CWD 切到 scratch 根，因此切完�?
    /// 一律用 kManifest/kScene（相对路径），它们会精确落到副本上�?
    // gate_p2 曾被 ASan 僵尸进程锁为 CWD（ledger §6 同类），换名避开�?
    // 每个用例�?remove_all + 重拷贝，保证隔离�?
    static constexpr const char* kScratchDir = "gp01_editor_scratch/gate_p3";

    /// 复制 repo GP01 �?scratch（保�?assets/gp01 前缀）并�?CWD �?scratch 根�?
    /// 返回先前�?CWD 供还原�?
    static std::string MakeScratchFacing();

    EditorSessionHandle m_Session = nullptr;
};

TEST_F(EditorBridgeTest, SessionLifecycle) {
    // 双重销毁安全性由调用方保证；此处验证创建即得非空、错误通道初始为空
    char buf[256] = {};
    EXPECT_EQ(EditorSession_GetLastError(m_Session, buf, sizeof(buf)), 0);
}

TEST_F(EditorBridgeTest, LegacyExceptionStaysInsideCAbi) {
    SetFailureFlag("EDITOR_BRIDGE_FAIL_LEGACY_OPERATION", true);
    EXPECT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), -1);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_LEGACY_OPERATION", false);
}

TEST_F(EditorBridgeTest, NullHandleContract) {
    EXPECT_EQ(EditorSession_GetEntityCount(nullptr), -1);
    EXPECT_EQ(EditorSession_GetAssetCount(nullptr), -1);
    EXPECT_EQ(EditorSession_CreateEntity(nullptr, "X"), -1);
    EXPECT_EQ(EditorSession_OpenProject(nullptr, "a", "b"), 0);
    EXPECT_NE(EditorSession_OpenProject(m_Session, nullptr, kScene), 1);
}

TEST(EngineHostAbiTest, ResultLayout) {
    EXPECT_EQ(sizeof(RuntimeResult), 76u);
    EXPECT_EQ(offsetof(RuntimeResult, operation_id), 16u);
    EXPECT_EQ(offsetof(RuntimeResult, state_before), 48u);
    EXPECT_EQ(offsetof(RuntimeResult, raw_dt_seconds), 68u);
}

TEST(EngineHostAbiTest, LogRecordLayoutIsFrozen) {
    // T-6-B A-10：自然对齐�?392B，不�?pack(1)�?
    EXPECT_EQ(sizeof(EngineLogRecordV1), 2392u);
    EXPECT_EQ(alignof(EngineLogRecordV1), 8u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, sequence), 0u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, timestampUtcUs), 8u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, level), 16u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, flags), 17u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, categoryLength), 18u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, sourceLength), 20u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, messageLength), 22u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, category), 24u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, source), 88u);
    EXPECT_EQ(offsetof(EngineLogRecordV1, message), 344u);
    EXPECT_EQ(ENGINE_HOST_LOG_RECORD_BYTES, 2392u);
    EXPECT_EQ(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 76544u);
    EXPECT_EQ(ENGINE_HOST_LOG_FLAG_CATEGORY_TRUNCATED, 0x01u);
    EXPECT_EQ(ENGINE_HOST_LOG_FLAG_SOURCE_TRUNCATED, 0x02u);
    EXPECT_EQ(ENGINE_HOST_LOG_FLAG_MESSAGE_TRUNCATED, 0x04u);
    EXPECT_EQ(sizeof(EngineLogRecordV2), 6520u);
    EXPECT_EQ(alignof(EngineLogRecordV2), 8u);
    EXPECT_EQ(offsetof(EngineLogRecordV2, frameId), 2392u);
    EXPECT_EQ(offsetof(EngineLogRecordV2, threadId), 2400u);
    EXPECT_EQ(offsetof(EngineLogRecordV2, contextId), 2408u);
    EXPECT_EQ(offsetof(EngineLogRecordV2, stackLength), 2416u);
    EXPECT_EQ(offsetof(EngineLogRecordV2, reserved), 2420u);
    EXPECT_EQ(offsetof(EngineLogRecordV2, stack), 2424u);
    EXPECT_EQ(ENGINE_HOST_LOG_POLL_BUFFER_V2_BYTES, 208640u);
    EXPECT_EQ(ENGINE_HOST_LOG_FLAG_STACK_TRUNCATED, 0x08u);
}

TEST(EngineHostAbiTest, LogPollStatsLayoutIsFrozen) {
    EXPECT_EQ(sizeof(EngineLogPollStatsV1), 40u);
    EXPECT_EQ(alignof(EngineLogPollStatsV1), 8u);
    EXPECT_EQ(offsetof(EngineLogPollStatsV1, structSize), 0u);
    EXPECT_EQ(offsetof(EngineLogPollStatsV1, recordCount), 4u);
    EXPECT_EQ(offsetof(EngineLogPollStatsV1, nextSequence), 8u);
    EXPECT_EQ(offsetof(EngineLogPollStatsV1, droppedTotal), 16u);
    EXPECT_EQ(offsetof(EngineLogPollStatsV1, oldestSequence), 24u);
    EXPECT_EQ(offsetof(EngineLogPollStatsV1, newestSequence), 32u);
}

TEST(EngineHostAbiTest, V133SharedTextureAndMaskConstantsAreFrozen) {
    EXPECT_EQ(sizeof(PresentationSharedTextureV1), 64u);
    EXPECT_EQ(alignof(PresentationSharedTextureV1), 1u);
    EXPECT_EQ(offsetof(PresentationSharedTextureV1, handle), 16u);
    EXPECT_EQ(offsetof(PresentationSharedTextureV1, frame_id), 40u);
    EXPECT_EQ(offsetof(PresentationSharedTextureV1, status), 48u);
    EXPECT_EQ(ENGINE_HOST_PICK_ARG_CIRCLE, 2);
    EXPECT_EQ(ENGINE_HOST_PICK_ARG_POLYGON, 3);
    EXPECT_EQ(ENGINE_HOST_PICK_MAX_POLYGON_POINTS, 256);
    EXPECT_EQ(ENGINE_HOST_VIEWPORT_SLOT_COUNT, 4);
}

TEST(EngineHostAbiTest, T6BIncrementKeepsFrozenSurfaces) {
    // T-6-B 只做 additive：EV_COUNT / RuntimeResult 不变�?
    EXPECT_EQ(EV_COUNT, 14);
    EXPECT_EQ(sizeof(RuntimeResult), 76u);
    EXPECT_EQ(ENGINE_HOST_ABI_VERSION, ((1 << 16) | 65));
}

TEST(EngineHostAbiTest, SkeletonLifecycle) {
    RuntimeResult result = {};
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    EXPECT_EQ(EngineHost_GetApiVersion(), ENGINE_HOST_ABI_VERSION);
    int32_t baselineUsers = 0;
    int32_t baselineInitCount = 0;
    int32_t baselineTerminateCount = 0;
    EXPECT_EQ(EngineHost_GetGlfwLifetimeState(&baselineUsers,
                                             &baselineInitCount,
                                             &baselineTerminateCount), 0);
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    EXPECT_EQ(result.struct_size, sizeof(RuntimeResult));
    EXPECT_EQ(result.abi_version, static_cast<uint32_t>(ENGINE_HOST_ABI_VERSION));
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_BOOTSTRAP);
    EXPECT_EQ(result.state_after, ENGINE_HOST_STATE_READY);
    const uint64_t ownerThreadId = result.owner_thread_id;
    int32_t graphicsReady = 0;
    int32_t graphicsCurrent = 0;
    EXPECT_EQ(EngineHost_GetGraphicsState(host, &graphicsReady, &graphicsCurrent), 0);
    EXPECT_EQ(graphicsReady, 1);
    EXPECT_EQ(graphicsCurrent, 1);
    // A second session must be refused while the persistent host owns the
    // platform. Where the fail-soft legacy factory is let through anyway
    // (Linux GLFW lifetime rules), destroy it: an assertion alone would leak a
    // live session that shadows every later console test.
    if (EditorSessionHandle duplicateSession = EditorSession_Create()) {
        ADD_FAILURE() << "EditorSession_Create succeeded while an EngineHost exists";
        EditorSession_Destroy(duplicateSession);
    }
    RuntimeResult duplicateResult = {};
    EXPECT_EQ(EngineHost_Create(&duplicateResult), nullptr);
    EXPECT_EQ(duplicateResult.status, ENGINE_HOST_STATUS_INIT_FAILED);
    EXPECT_EQ(duplicateResult.stage, ENGINE_HOST_STAGE_PLATFORM);
    int32_t activeUsers = 0;
    int32_t initCount = 0;
    int32_t terminateCount = 0;
    EXPECT_EQ(EngineHost_GetGlfwLifetimeState(&activeUsers,
                                             &initCount,
                                             &terminateCount), 0);
    EXPECT_EQ(activeUsers, baselineUsers + 1);
    EXPECT_GE(initCount, baselineInitCount + 1);
    uint64_t makeCurrentCount = 0;
    uint64_t uncurrentCount = 0;
    int32_t emergencyRequested = 0;
    int32_t emergencyCompleted = 0;
    int32_t graphicsTeardownAttempted = 0;
    int32_t graphicsTeardownSucceeded = 0;
    int32_t lifecycleTimedOut = 0;
    EXPECT_EQ(EngineHost_GetTeardownState(host,
                                          &emergencyRequested,
                                          &emergencyCompleted,
                                          &graphicsTeardownAttempted,
                                          &graphicsTeardownSucceeded,
                                          &lifecycleTimedOut), 0);
    EXPECT_EQ(emergencyRequested, 0);
    EXPECT_EQ(emergencyCompleted, 0);
    EXPECT_EQ(graphicsTeardownAttempted, 0);
    EXPECT_EQ(graphicsTeardownSucceeded, 0);
    EXPECT_EQ(lifecycleTimedOut, 0);
    EXPECT_EQ(EngineHost_GetGraphicsCounters(host,
                                            &makeCurrentCount,
                                            &uncurrentCount), 0);
    EXPECT_GE(makeCurrentCount, 1u);

    EXPECT_EQ(EngineHost_PumpOneFrame(host, 0.016f, nullptr), -1);
    EXPECT_EQ(EngineHost_OpenProject(host, "a", "b", &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SESSION_FAILED);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_OPEN_PROJECT);

    EXPECT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SKIPPED_NOT_PLAYING);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_TICK);
    EXPECT_FLOAT_EQ(result.raw_dt_seconds, 0.016f);
    EXPECT_FLOAT_EQ(result.effective_dt_seconds, 0.016f);
    EXPECT_EQ(result.frame_id, 1u);

    EXPECT_EQ(EngineHost_PumpOneFrame(host, -1.0f, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_TICK_FAULT);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_TICK);
    EXPECT_EQ(result.frame_id, 1u);
    EXPECT_EQ(result.owner_thread_id, ownerThreadId);
    const int32_t diagnosticLength = EngineHost_GetLastDiagnostic(host, nullptr, 0);
    EXPECT_GT(diagnosticLength, 0);
    char diagnosticCanary = 'x';
    EXPECT_EQ(EngineHost_GetLastDiagnostic(host, &diagnosticCanary, 0),
              diagnosticLength);
    EXPECT_EQ(diagnosticCanary, 'x');
    char diagnostic[128] = {};
    EXPECT_EQ(EngineHost_GetLastDiagnostic(host, diagnostic, sizeof(diagnostic)),
              diagnosticLength);
    EXPECT_STRNE(diagnostic, "");

    EXPECT_EQ(EngineHost_PumpOneFrame(host, 0.5f, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SKIPPED_NOT_PLAYING);
    EXPECT_FLOAT_EQ(result.raw_dt_seconds, 0.5f);
    EXPECT_FLOAT_EQ(result.effective_dt_seconds, 0.1f);
    EXPECT_EQ(result.frame_id, 2u);

    EXPECT_EQ(EngineHost_Shutdown(host, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_SHUTDOWN);
    EXPECT_EQ(result.state_after, ENGINE_HOST_STATE_STOPPED);
    EXPECT_EQ(EngineHost_GetTeardownState(host,
                                          &emergencyRequested,
                                          &emergencyCompleted,
                                          &graphicsTeardownAttempted,
                                          &graphicsTeardownSucceeded,
                                          &lifecycleTimedOut), 0);
    EXPECT_EQ(emergencyRequested, 0);
    EXPECT_EQ(emergencyCompleted, 0);
    EXPECT_EQ(graphicsTeardownAttempted, 1);
    EXPECT_EQ(graphicsTeardownSucceeded, 1);
    EXPECT_EQ(lifecycleTimedOut, 0);
    EXPECT_EQ(EngineHost_Shutdown(host, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE);
    EXPECT_EQ(EngineHost_GetGraphicsCounters(host,
                                            &makeCurrentCount,
                                            &uncurrentCount), 0);
    EXPECT_GE(makeCurrentCount, 1u);
    EXPECT_GE(uncurrentCount, 1u);
    EXPECT_EQ(EngineHost_Stop(host, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(EngineHost_GetGraphicsState(host, &graphicsReady, &graphicsCurrent), 0);
    EXPECT_EQ(graphicsReady, 0);
    EXPECT_EQ(graphicsCurrent, 0);

    EXPECT_EQ(EngineHost_GetLastFrameResult(host, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SKIPPED_NOT_PLAYING);
    EXPECT_EQ(result.frame_id, 2u);
    EXPECT_EQ(result.owner_thread_id, ownerThreadId);
    EngineHost_Destroy(host);
    EXPECT_EQ(EngineHost_GetGlfwLifetimeState(&activeUsers,
                                             &initCount,
                                             &terminateCount), 0);
    EXPECT_EQ(activeUsers, baselineUsers);
    EXPECT_GE(terminateCount, baselineTerminateCount + 1);

    RuntimeResult secondResult = {};
    EngineHostHandle secondHost = EngineHost_Create(&secondResult);
    ASSERT_NE(secondHost, nullptr);
    EXPECT_EQ(secondResult.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(EngineHost_Shutdown(secondHost, &secondResult), 0);
    EXPECT_EQ(secondResult.status, ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE);
    EngineHost_Destroy(secondHost);
}

TEST(EngineHostAbiTest, GraphicsFailureRollback) {
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    const char* names[] = {
        "EDITOR_BRIDGE_FAIL_GLFW_INIT",
        "EDITOR_BRIDGE_FAIL_GL_CONTEXT",
        "EDITOR_BRIDGE_FAIL_GLAD"
    };
    const int32_t stages[] = {
        ENGINE_HOST_STAGE_PLATFORM,
        ENGINE_HOST_STAGE_GL_CONTEXT,
        ENGINE_HOST_STAGE_GLAD
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        SetFailureFlag(names[i], true);
        RuntimeResult result = {};
        EXPECT_EQ(EngineHost_Create(&result), nullptr);
        EXPECT_EQ(result.stage, stages[i]);
        SetFailureFlag(names[i], false);
    }

    RuntimeResult result = {};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(EngineHost_Shutdown(host, &result), 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE);
    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, BootstrapFailureRollback) {
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_BOOTSTRAP_CURRENT", true);
    RuntimeResult result = {};
    EXPECT_EQ(EngineHost_Create(&result), nullptr);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_GL_FAILED);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_GL_CONTEXT);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_BOOTSTRAP_CURRENT", false);
}

TEST(EngineHostAbiTest, RuntimeResourceFailureRollback) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    int32_t baselineUsers = 0;
    int32_t baselineInitCount = 0;
    int32_t baselineTerminateCount = 0;
    ASSERT_EQ(EngineHost_GetGlfwLifetimeState(&baselineUsers,
                                              &baselineInitCount,
                                              &baselineTerminateCount), 0);
    struct FailureCase {
        const char* name;
        int32_t status;
        int32_t stage;
    };
    const FailureCase cases[] = {
        {"EDITOR_BRIDGE_FAIL_FBO", ENGINE_HOST_STATUS_GL_FAILED, ENGINE_HOST_STAGE_FBO},
        {"EDITOR_BRIDGE_FAIL_APPLICATION_INIT", ENGINE_HOST_STATUS_INIT_FAILED, ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM},
        {"EDITOR_BRIDGE_FAIL_SESSION_ATTACH", ENGINE_HOST_STATUS_SESSION_FAILED, ENGINE_HOST_STAGE_SESSION},
    };
    for (const auto& failure : cases) {
        SetFailureFlag(failure.name, true);
        RuntimeResult result = {};
        EXPECT_EQ(EngineHost_Create(&result), nullptr);
        EXPECT_EQ(result.status, failure.status);
        EXPECT_EQ(result.stage, failure.stage);
        SetFailureFlag(failure.name, false);
        int32_t users = 0;
        int32_t initCount = 0;
        int32_t terminateCount = 0;
        ASSERT_EQ(EngineHost_GetGlfwLifetimeState(&users,
                                                  &initCount,
                                                  &terminateCount), 0);
        EXPECT_EQ(users, baselineUsers);
    }
}

TEST(EngineHostAbiTest, RuntimeFailureIsObservableAndBounded) {
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_RUNTIME_COMMAND", true);
    RuntimeResult result = {};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    EXPECT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_TICK_FAULT);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_TICK);

    int32_t emergencyRequested = 0;
    int32_t emergencyCompleted = 0;
    int32_t graphicsTeardownAttempted = 0;
    int32_t graphicsTeardownSucceeded = 0;
    int32_t lifecycleTimedOut = 0;
    EXPECT_EQ(EngineHost_GetTeardownState(host,
                                          &emergencyRequested,
                                          &emergencyCompleted,
                                          &graphicsTeardownAttempted,
                                          &graphicsTeardownSucceeded,
                                          &lifecycleTimedOut), 0);
    EXPECT_EQ(emergencyRequested, 1);
    EXPECT_EQ(emergencyCompleted, 0);
    EXPECT_EQ(lifecycleTimedOut, 0);

    EXPECT_EQ(EngineHost_Shutdown(host, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SHUTDOWN_FAILED);
    EXPECT_EQ(EngineHost_GetTeardownState(host,
                                          &emergencyRequested,
                                          &emergencyCompleted,
                                          &graphicsTeardownAttempted,
                                          &graphicsTeardownSucceeded,
                                          &lifecycleTimedOut), 0);
    EXPECT_EQ(emergencyRequested, 1);
    EXPECT_EQ(emergencyCompleted, 1);
    EXPECT_EQ(graphicsTeardownAttempted, 1);
    EXPECT_EQ(graphicsTeardownSucceeded, 1);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_RUNTIME_COMMAND", false);
    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, EmergencyWithoutCurrentContextIsBounded) {
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result = {};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_RUNTIME_COMMAND", true);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_BOOTSTRAP_CURRENT", true);
    EXPECT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_TICK_FAULT);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_RUNTIME_COMMAND", false);

    int32_t emergencyRequested = 0;
    int32_t emergencyCompleted = 0;
    int32_t graphicsTeardownAttempted = 0;
    int32_t graphicsTeardownSucceeded = 0;
    int32_t lifecycleTimedOut = 0;
    EXPECT_EQ(EngineHost_GetTeardownState(host,
                                          &emergencyRequested,
                                          &emergencyCompleted,
                                          &graphicsTeardownAttempted,
                                          &graphicsTeardownSucceeded,
                                          &lifecycleTimedOut), 0);
    EXPECT_EQ(emergencyRequested, 1);

    EXPECT_EQ(EngineHost_Shutdown(host, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SHUTDOWN_FAILED);
    EXPECT_EQ(EngineHost_GetTeardownState(host,
                                          &emergencyRequested,
                                          &emergencyCompleted,
                                          &graphicsTeardownAttempted,
                                          &graphicsTeardownSucceeded,
                                          &lifecycleTimedOut), 0);
    EXPECT_EQ(emergencyCompleted, 0);
    EXPECT_EQ(graphicsTeardownAttempted, 1);
    EXPECT_EQ(graphicsTeardownSucceeded, 1);
    int32_t graphicsReady = 0;
    int32_t graphicsCurrent = 0;
    EXPECT_EQ(EngineHost_GetGraphicsState(host,
                                           &graphicsReady,
                                           &graphicsCurrent), -1);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_BOOTSTRAP_CURRENT", false);
    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, GraphicsTeardownFailureIsObservable) {
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result = {};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_GRAPHICS_TEARDOWN", true);
    EXPECT_EQ(EngineHost_Shutdown(host, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SHUTDOWN_FAILED);

    int32_t emergencyRequested = 0;
    int32_t emergencyCompleted = 0;
    int32_t graphicsTeardownAttempted = 0;
    int32_t graphicsTeardownSucceeded = 0;
    int32_t lifecycleTimedOut = 0;
    EXPECT_EQ(EngineHost_GetTeardownState(host,
                                          &emergencyRequested,
                                          &emergencyCompleted,
                                          &graphicsTeardownAttempted,
                                          &graphicsTeardownSucceeded,
                                          &lifecycleTimedOut), 0);
    EXPECT_EQ(graphicsTeardownAttempted, 1);
    EXPECT_EQ(graphicsTeardownSucceeded, 0);
    int32_t graphicsReady = 0;
    int32_t graphicsCurrent = 0;
    EXPECT_EQ(EngineHost_GetGraphicsState(host,
                                          &graphicsReady,
                                          &graphicsCurrent), -1);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_GRAPHICS_TEARDOWN", false);
    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, CreationThreadContract) {
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    EXPECT_EQ(EngineHost_GetApiVersion(), ENGINE_HOST_ABI_VERSION);
    RuntimeResult result = {};
    EngineHostHandle host = nullptr;
    std::thread worker([&]() {
        host = EngineHost_Create(&result);
    });
    worker.join();
    EXPECT_EQ(host, nullptr);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_WRONG_THREAD);
    EXPECT_EQ(result.stage, ENGINE_HOST_STAGE_PLATFORM);
}

TEST(EngineHostAbiTest, LegacyCreationRequiresRegisteredMainThread) {
    EXPECT_EQ(EditorBridge_RegisterMainThread(), 1);
    EditorSessionHandle session = nullptr;
    std::thread worker([&]() {
        session = EditorSession_Create();
    });
    worker.join();
    EXPECT_EQ(session, nullptr);
}

TEST(EngineHostAbiTest, RuntimeTickHonorsSimulationPause) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    RuntimeResult result = {};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    auto* hostImpl = static_cast<editor_bridge::EngineHost*>(host);
    ASSERT_EQ(EngineHost_OpenProject(host,
                                     "assets/gp01/manifest.json",
                                     "assets/gp01/Main.scene",
                                     &result), 0);
    ASSERT_EQ(EngineHost_Play(host, -1, &result), 0);
    const auto tickCount = [&]() -> uint64_t {
        int32_t applicationReady = 0, fboReady = 0, sessionAttached = 0;
        int32_t readbackVerified = 0;
        uint32_t fboId = 0, fboWidth = 0, fboHeight = 0;
        uint64_t frameCount = 0, ticks = 0;
        EXPECT_EQ(EngineHost_GetRuntimeProofState(
                      host, &applicationReady, &fboReady, &sessionAttached,
                      &readbackVerified, &fboId, &fboWidth, &fboHeight,
                      &frameCount, &ticks), 0);
        return ticks;
    };
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_EQ(tickCount(), 1u);

    hostImpl->SetRuntimePauseForTesting(true);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_EQ(tickCount(), 1u)
        << "Physics pause gate must gate the EditorSession runtime tick";
    hostImpl->SetRuntimePauseForTesting(false);
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
    EXPECT_EQ(tickCount(), 2u);

    ASSERT_EQ(EngineHost_Stop(host, &result), 0);
    ASSERT_EQ(EngineHost_CloseProject(host, &result), 0);
    ASSERT_EQ(EngineHost_Shutdown(host, &result), 0);
}

TEST(EngineHostAbiTest, RuntimeTickAppliesTimeScaleOnce) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "nova_host_timescale_audit";
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root / "assets" / "project");
    struct Cleanup {
        std::filesystem::path root;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(root, ec);
        }
    } cleanup{root};
    {
        std::ofstream out(root / "assets" / "project" / "manifest.json",
                          std::ios::binary | std::ios::trunc);
        out << R"({"version":1,"assets":[]})";
    }
    {
        std::ofstream out(root / "assets" / "project" / "Main.scene",
                          std::ios::binary | std::ios::trunc);
        out << R"({"format":"engine.scene","version":2,"entities":[]})";
    }
    {
        std::ofstream out(root / "assets" / "project" / "fixed.lua",
                          std::ios::binary | std::ios::trunc);
        out << "_PERSIST = _PERSIST or { steps = 0 }\n"
               "function OnCreate() _PERSIST.steps = 0 end\n"
               "function OnUpdate(dt) end\n"
               "function OnFixedUpdate(fixedDt)\n"
               "  _PERSIST.steps = (_PERSIST.steps or 0) + 1\n"
               "end\n";
    }

    RuntimeResult result = {};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);
    auto* hostImpl = static_cast<editor_bridge::EngineHost*>(host);
    struct TimeScaleReset {
        editor_bridge::EngineHost* host;
        ~TimeScaleReset() { host->SetTimeScaleForTesting(1.0f); }
    } reset{hostImpl};
    hostImpl->SetTimeScaleForTesting(2.0f);
    ASSERT_EQ(EngineHost_OpenProjectRooted(
                  host, root.string().c_str(),
                  "assets/project/manifest.json",
                  "assets/project/Main.scene", &result), 0);
    auto* session = hostImpl->SessionForTesting();
    ASSERT_NE(session, nullptr);
    const int32_t entity = EditorSession_CreateEntity(session, "Timed");
    ASSERT_GE(entity, 0);
    const int32_t script =
        EditorSession_ImportAsset(session, "assets/project/fixed.lua", 1);
    ASSERT_GE(script, 0);
    ASSERT_EQ(EditorSession_AssignScript(session, script, entity), 0);
    ASSERT_EQ(EngineHost_Play(host, -1, &result), 0);

    // 0.01 s at timescale 2 -> 0.02 s once-scaled -> exactly one 1/60 s step.
    // A second EngineHost-side multiply would advance ~2-4 steps instead.
    ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.01f, &result), 0);
    EXPECT_EQ(EditorSession_RuntimePersistInt(session, "steps", -1), 1);

    ASSERT_EQ(EngineHost_Stop(host, &result), 0);
    ASSERT_EQ(EngineHost_CloseProject(host, &result), 0);
    ASSERT_EQ(EngineHost_Shutdown(host, &result), 0);
}

TEST(EngineHostAbiTest, RuntimeSeamProofThreeCycles) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    int32_t baselineUsers = 0;
    int32_t baselineInitCount = 0;
    int32_t baselineTerminateCount = 0;
    ASSERT_EQ(EngineHost_GetGlfwLifetimeState(&baselineUsers,
                                              &baselineInitCount,
                                              &baselineTerminateCount), 0);

    for (int cycle = 0; cycle < 3; ++cycle) {
        RuntimeResult result = {};
        EngineHostHandle host = EngineHost_Create(&result);
        ASSERT_NE(host, nullptr) << "cycle=" << cycle;
        EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);

        int32_t applicationReady = 0;
        int32_t fboReady = 0;
        int32_t sessionAttached = 0;
        int32_t readbackVerified = 0;
        uint32_t fboId = 0;
        uint32_t fboWidth = 0;
        uint32_t fboHeight = 0;
        uint64_t frameCount = 0;
        uint64_t tickCount = 0;
        ASSERT_EQ(EngineHost_GetRuntimeProofState(host,
                                                  &applicationReady,
                                                  &fboReady,
                                                  &sessionAttached,
                                                  &readbackVerified,
                                                  &fboId,
                                                  &fboWidth,
                                                  &fboHeight,
                                                  &frameCount,
                                                  &tickCount), 0);
        EXPECT_EQ(applicationReady, 1);
        EXPECT_EQ(fboReady, 1);
        EXPECT_EQ(sessionAttached, 1);
        EXPECT_EQ(readbackVerified, 0);
        EXPECT_NE(fboId, 0u);
        EXPECT_EQ(fboWidth, 64u);
        EXPECT_EQ(fboHeight, 64u);
        int32_t applicationPresent = 0;
        int32_t timeInitialized = 0;
        int32_t sceneInitialized = 0;
        int32_t jobSystemPresent = 0;
        int32_t resourceManagerPresent = 0;
        int32_t fileWatcherPresent = 0;
        ASSERT_EQ(EngineHost_GetGlobalProofState(host,
                                                &applicationPresent,
                                                &timeInitialized,
                                                &sceneInitialized,
                                                &jobSystemPresent,
                                                &resourceManagerPresent,
                                                &fileWatcherPresent), 0);
        EXPECT_EQ(applicationPresent, 1);
        EXPECT_EQ(timeInitialized, 1);
        EXPECT_EQ(sceneInitialized, 0);
        EXPECT_EQ(jobSystemPresent, 0);
        EXPECT_EQ(resourceManagerPresent, 0);
        EXPECT_EQ(fileWatcherPresent, 0);

        ASSERT_EQ(EngineHost_OpenProject(host,
                                         "assets/gp01/manifest.json",
                                         "assets/gp01/Main.scene",
                                         &result), 0)
            << "cycle=" << cycle;
        ASSERT_EQ(EngineHost_Play(host, -1, &result), 0)
            << "cycle=" << cycle;
        for (uint64_t frame = 1; frame <= 3; ++frame) {
            ASSERT_EQ(EngineHost_PumpOneFrame(host, 0.016f, &result), 0);
            EXPECT_EQ(result.frame_id, frame);
            EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
        }
        ASSERT_EQ(EngineHost_GetRuntimeProofState(host,
                                                  &applicationReady,
                                                  &fboReady,
                                                  &sessionAttached,
                                                  &readbackVerified,
                                                  &fboId,
                                                  &fboWidth,
                                                  &fboHeight,
                                                  &frameCount,
                                                  &tickCount), 0);
        EXPECT_EQ(readbackVerified, 1);
        EXPECT_EQ(frameCount, 3u);
        EXPECT_EQ(tickCount, 3u);
        EXPECT_EQ(EngineHost_Stop(host, &result), 0);
        EXPECT_EQ(EngineHost_CloseProject(host, &result), 0);
        EXPECT_EQ(sessionAttached, 1);
        ASSERT_EQ(EngineHost_GetRuntimeProofState(host,
                                                  &applicationReady,
                                                  &fboReady,
                                                  &sessionAttached,
                                                  &readbackVerified,
                                                  &fboId,
                                                  &fboWidth,
                                                  &fboHeight,
                                                  &frameCount,
                                                  &tickCount), 0);
        EXPECT_EQ(applicationReady, 1);
        EXPECT_EQ(fboReady, 1);
        EXPECT_EQ(sessionAttached, 0);
        EXPECT_EQ(EngineHost_Shutdown(host, &result), 0);
        EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE);
        EXPECT_EQ(EngineHost_GetRuntimeProofState(host,
                                                  &applicationReady,
                                                  &fboReady,
                                                  &sessionAttached,
                                                  &readbackVerified,
                                                  &fboId,
                                                  &fboWidth,
                                                  &fboHeight,
                                                  &frameCount,
                                                  &tickCount), 0);
        EXPECT_EQ(applicationReady, 0);
        EXPECT_EQ(fboReady, 0);
        EXPECT_EQ(sessionAttached, 0);
        EXPECT_EQ(fboId, 0u);
        ASSERT_EQ(EngineHost_GetGlobalProofState(host,
                                                &applicationPresent,
                                                &timeInitialized,
                                                &sceneInitialized,
                                                &jobSystemPresent,
                                                &resourceManagerPresent,
                                                &fileWatcherPresent), 0);
        EXPECT_EQ(applicationPresent, 0);
        EXPECT_EQ(timeInitialized, 0);
        EXPECT_EQ(sceneInitialized, 0);
        EXPECT_EQ(jobSystemPresent, 0);
        EXPECT_EQ(resourceManagerPresent, 0);
        EXPECT_EQ(fileWatcherPresent, 0);
        EngineHost_Destroy(host);

        int32_t users = 0;
        int32_t initCount = 0;
        int32_t terminateCount = 0;
        ASSERT_EQ(EngineHost_GetGlfwLifetimeState(&users,
                                                  &initCount,
                                                  &terminateCount), 0);
        EXPECT_EQ(users, baselineUsers);
    }
}

TEST(EngineHostAbiTest, NullContracts) {
    EXPECT_EQ(EngineHost_Create(nullptr), nullptr);
    RuntimeResult result = {};
    EXPECT_EQ(EngineHost_Shutdown(nullptr, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);
    EXPECT_EQ(EngineHost_Shutdown(nullptr, nullptr), -1);
    EngineHost_Destroy(nullptr);
}

TEST(EngineHostAbiTest, LogPollValidationAndBootstrapSmoke) {
    RuntimeResult result = {};
    EngineLogPollStatsV1 stats = {};
    std::vector<uint8_t> buffer(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 0);

    // null / 悬垂句柄：返回错误且不得触碰 host
    EXPECT_EQ(EngineHost_PollEngineLogs(nullptr, 0, buffer.data(),
                                        static_cast<int32_t>(buffer.size()),
                                        &stats, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);
    EXPECT_EQ(EngineHost_PollEngineLogs(nullptr, 0, buffer.data(),
                                        static_cast<int32_t>(buffer.size()),
                                        &stats, nullptr), -1);

    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    // 参数校验：outBuffer / stats / capacity
    EXPECT_EQ(EngineHost_PollEngineLogs(host, 0, nullptr,
                                        static_cast<int32_t>(buffer.size()),
                                        &stats, &result), -1);
    EXPECT_EQ(EngineHost_PollEngineLogs(host, 0, buffer.data(),
                                        static_cast<int32_t>(buffer.size()),
                                        nullptr, &result), -1);
    EXPECT_EQ(EngineHost_PollEngineLogs(
                  host, 0, buffer.data(),
                  ENGINE_HOST_LOG_POLL_BUFFER_BYTES - 1, &stats, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);

    // 正常 poll：返回�?= 记录数（0..32）；stats/result 契约
    const int32_t count = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats,
        &result);
    ASSERT_GE(count, 0);
    EXPECT_LE(count, 32);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(stats.structSize, sizeof(EngineLogPollStatsV1));
    EXPECT_EQ(stats.recordCount, static_cast<uint32_t>(count));
    // EngineHost 初始�?Application，Log::Init �?bootstrap 日志必然存在
    EXPECT_GE(stats.newestSequence, 1u);
    EXPECT_GE(stats.oldestSequence, 1u);
    if (count > 0) {
        const auto* records =
            reinterpret_cast<const EngineLogRecordV1*>(buffer.data());
        EXPECT_EQ(records[0].sequence, stats.oldestSequence);
        EXPECT_EQ(records[count - 1].sequence, stats.nextSequence);
    }

    // afterSequence == newest：空队列成功返回 0，且回显 cursor
    const uint64_t newest = stats.newestSequence;
    const int32_t empty = EngineHost_PollEngineLogs(
        host, newest, buffer.data(), static_cast<int32_t>(buffer.size()), &stats,
        &result);
    EXPECT_EQ(empty, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(stats.nextSequence, newest);

    EngineHost_Destroy(host);

    // 销毁后：注册表拒绝，不访问已释放内�?
    result = {};
    EXPECT_EQ(EngineHost_PollEngineLogs(host, 0, buffer.data(),
                                        static_cast<int32_t>(buffer.size()),
                                        &stats, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);
}

// ================================================================
// T-6-B B3：EngineHost poll / bootstrap / 生命周期
// ================================================================

TEST(EngineHostAbiTest, LogPollV2ValidationAndCursor) {
    std::vector<uint8_t> buffer(ENGINE_HOST_LOG_POLL_BUFFER_V2_BYTES, 0);
    EngineLogPollStatsV1 stats = {};
    RuntimeResult result = {};
    EXPECT_EQ(EngineHost_PollEngineLogsV2(nullptr, 0, buffer.data(),
                                          static_cast<int32_t>(buffer.size()),
                                          &stats, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);

    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    result = {};
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    EXPECT_EQ(EngineHost_PollEngineLogsV2(host, 0, buffer.data(),
                                          ENGINE_HOST_LOG_POLL_BUFFER_V2_BYTES - 1,
                                          &stats, &result), -1);
    EXPECT_EQ(EngineHost_PollEngineLogsV2(host, 0, nullptr,
                                          static_cast<int32_t>(buffer.size()),
                                          &stats, &result), -1);
    EXPECT_EQ(EngineHost_PollEngineLogsV2(host, 0, buffer.data(),
                                          static_cast<int32_t>(buffer.size()),
                                          nullptr, &result), -1);

    // Startup may have queued more than one 32-record batch, so drain until
    // the batch is no longer full before asserting the empty-cursor behavior.
    uint64_t cursor = 0;
    int32_t count = 0;
    for (int32_t batch = 0; batch < 128; ++batch) {
        result = {};
        count = EngineHost_PollEngineLogsV2(
            host, cursor, buffer.data(), static_cast<int32_t>(buffer.size()),
            &stats, &result);
        ASSERT_GE(count, 0);
        EXPECT_LE(count, 32);
        EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
        EXPECT_EQ(stats.structSize, sizeof(EngineLogPollStatsV1));
        EXPECT_EQ(stats.recordCount, static_cast<uint32_t>(count));
        cursor = stats.nextSequence;
        if (count < 32) break;
    }
    const uint64_t newest = cursor;
    EXPECT_EQ(EngineHost_PollEngineLogsV2(
        host, newest, buffer.data(), static_cast<int32_t>(buffer.size()),
        &stats, &result), 0);
    EXPECT_EQ(stats.nextSequence, newest);

    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, B3CursorAndBatch) {
    RuntimeResult result = {};
    EngineLogPollStatsV1 stats = {};
    std::vector<uint8_t> buffer(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 0);

    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    // 1) 第一�?poll（afterSequence=0）取�?bootstrap 日志
    int32_t count = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    ASSERT_GE(count, 0);
    EXPECT_LE(count, 32);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    uint64_t cursor = stats.newestSequence;
    uint64_t oldest0 = stats.oldestSequence;
    EXPECT_GE(oldest0, 1u);

    // 2) afterSequence 推进：全部消�?
    uint64_t seq = 0;
    int total = 0;
    do {
        int32_t n = EngineHost_PollEngineLogs(
            host, seq, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
        ASSERT_GE(n, 0);
        EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
        if (n == 0) break;
        const auto* recs = reinterpret_cast<const EngineLogRecordV1*>(buffer.data());
        for (int i = 1; i < n; ++i) EXPECT_LT(recs[i - 1].sequence, recs[i].sequence);
        seq = stats.newestSequence;
        total += n;
        EXPECT_LE(n, 32);
    } while (stats.recordCount == 32);
    EXPECT_GE(total, 1);

    // 3) 全部消费后：空队列返�?0 + SUCCESS
    int32_t empty = EngineHost_PollEngineLogs(
        host, cursor, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    EXPECT_EQ(empty, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    EXPECT_EQ(stats.recordCount, 0u);
    EXPECT_EQ(stats.nextSequence, cursor);

    // 4) afterSequence 推进 1 条：cursor 前进
    //    （ring 中至少有 bootstrap 日志；取 oldest 之前�?0 应返回全部）
    int32_t nAll = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    EXPECT_GE(nAll, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);

    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, B3Concurrency) {
    RuntimeResult result = {};
    EngineLogPollStatsV1 stats = {};
    std::vector<uint8_t> buffer(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 0);

    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    std::atomic<bool> stop{false};
    // poll-only 并发：验�?PollEngineLogs 在多线程下不崩溃/数据竞争
    std::vector<std::thread> pollers;
    for (int t = 0; t < 4; ++t) {
        pollers.emplace_back([&]() {
            EngineLogPollStatsV1 s = {};
            RuntimeResult r = {};
            std::vector<uint8_t> buf(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 0);
            for (int i = 0; i < 25 && !stop.load(); ++i) {
                int32_t n = EngineHost_PollEngineLogs(
                    host, 0, buf.data(), static_cast<int32_t>(buf.size()), &s, &r);
                EXPECT_GE(n, 0);
                EXPECT_LE(n, 32);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    }
    // 主线程也 poll
    for (int i = 0; i < 25; ++i) {
        int32_t n = EngineHost_PollEngineLogs(
            host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
        EXPECT_GE(n, 0);
        EXPECT_LE(n, 32);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    stop.store(true);
    for (auto& th : pollers) th.join();

    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, B3ProjectLifecycleDoesNotBreakPoll) {
    RuntimeResult result = {};
    EngineLogPollStatsV1 stats = {};
    std::vector<uint8_t> buffer(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 0);

    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    // 不打开工程也能 poll
    int32_t n0 = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    EXPECT_GE(n0, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);

    // 打开工程
    RuntimeResult r2 = {};
    EXPECT_EQ(EngineHost_OpenProject(host, "assets/gp01/manifest.json",
                                    "assets/gp01/Main.scene", &r2), 0);
    // poll 仍然成功
    int32_t n1 = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    EXPECT_GE(n1, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);

    // 关闭工程
    RuntimeResult r3 = {};
    EngineHost_CloseProject(host, &r3);
    int32_t n2 = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    EXPECT_GE(n2, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);

    EngineHost_Destroy(host);
}

TEST(EngineHostAbiTest, B3DestroyRejectsPoll) {
    RuntimeResult result = {};
    EngineLogPollStatsV1 stats = {};
    std::vector<uint8_t> buffer(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 0);

    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    // poll 成功
    int32_t n = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    EXPECT_GE(n, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);

    EngineHost_Destroy(host);

    // 销毁后：注册表拒绝，不访问已释放内�?
    result = {};
    EXPECT_EQ(EngineHost_PollEngineLogs(host, 0, buffer.data(),
                                        static_cast<int32_t>(buffer.size()),
                                        &stats, &result), -1);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_INVALID_STATE);
}

TEST(EngineHostAbiTest, B3PreInitBoundary) {
    // A-2：EngineHost 创建�?bootstrap 日志可读；创建前不保�?ring 存在
    RuntimeResult result = {};
    EngineLogPollStatsV1 stats = {};
    std::vector<uint8_t> buffer(ENGINE_HOST_LOG_POLL_BUFFER_BYTES, 0);

    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    EngineHostHandle host = EngineHost_Create(&result);
    ASSERT_NE(host, nullptr);

    int32_t n = EngineHost_PollEngineLogs(
        host, 0, buffer.data(), static_cast<int32_t>(buffer.size()), &stats, &result);
    EXPECT_GE(n, 0);
    EXPECT_EQ(result.status, ENGINE_HOST_STATUS_SUCCESS);
    // bootstrap 日志至少 1 条（Log::Init 之后�?
    EXPECT_GE(stats.newestSequence, 1u);

    EngineHost_Destroy(host);
}

TEST_F(EditorBridgeTest, OpenProjectRoundTrip) {
    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);

    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    const int32_t entities = EditorSession_GetEntityCount(m_Session);
    EXPECT_EQ(entities, 10);                       // GP01 基线�?0 objects
    EXPECT_GE(EditorSession_GetAssetCount(m_Session), 33);   // 33 assets

    ASSERT_FALSE(events.empty());
    EXPECT_EQ(events[0].type, EV_PROJECT_LOADED);
    EXPECT_NE(events[0].payload.find("objects=10"), std::string::npos);
}

TEST_F(EditorBridgeTest, CreateEntityAndEvents) {
    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    events.clear();

    const int32_t before = EditorSession_GetEntityCount(m_Session);
    const int32_t idx = EditorSession_CreateEntity(m_Session, "Probe");
    EXPECT_EQ(idx, before);                        // 追加到末�?
    EXPECT_EQ(EditorSession_GetEntityCount(m_Session), before + 1);

    char name[64] = {};
    EXPECT_EQ(EditorSession_GetEntityName(m_Session, idx, name, sizeof(name)),
              static_cast<int32_t>(strlen("Probe")));
    EXPECT_STREQ(name, "Probe");

    // 空名 �?自动命名 Entity_N（首个不跳号，GP-DX 语义�?
    const int32_t idx2 = EditorSession_CreateEntity(m_Session, nullptr);
    char name2[64] = {};
    EditorSession_GetEntityName(m_Session, idx2, name2, sizeof(name2));
    EXPECT_STREQ(name2, "Entity");

    ASSERT_EQ(events.size(), static_cast<size_t>(2));
    EXPECT_EQ(events[0].type, EV_ENTITY_CREATED);
    EXPECT_EQ(events[0].payload, "Probe");
}

TEST_F(EditorBridgeTest, DuplicateEntityCAbiAllocatesNewRootId) {
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t parentIndex = EditorSession_CreateEntity(m_Session, "DupParent");
    const int32_t childIndex = EditorSession_CreateEntity(m_Session, "DupChild");
    const uint64_t parentId = EditorSession_GetEntitySceneId(m_Session, parentIndex);
    const uint64_t childId = EditorSession_GetEntitySceneId(m_Session, childIndex);
    ASSERT_NE(parentId, 0u);
    ASSERT_NE(childId, 0u);
    ASSERT_EQ(EditorSession_SetEntityParent(m_Session, childId, parentId, 0), 0);
    const int32_t beforeTotal = EditorSession_GetTotalEntityCount(m_Session);

    uint64_t copyId = 0;
    ASSERT_EQ(EditorSession_DuplicateEntity(m_Session, parentId, 1, &copyId), 0);
    ASSERT_NE(copyId, 0u);
    EXPECT_NE(copyId, parentId);
    EXPECT_EQ(EditorSession_GetEntityChildCount(m_Session, copyId), 1);
    const uint64_t childCopyId = EditorSession_GetEntityChildId(m_Session, copyId, 0);
    ASSERT_NE(childCopyId, 0u);
    EXPECT_NE(childCopyId, childId);
    EXPECT_EQ(EditorSession_GetEntityParentId(m_Session, childCopyId), copyId);
    EXPECT_EQ(EditorSession_CanUndoSceneEdit(m_Session), 1);
    const int32_t undo = EditorSession_UndoSceneEdit(m_Session);
    char undoError[512] = {};
    EditorSession_GetLastError(m_Session, undoError, sizeof(undoError));
    ASSERT_EQ(undo, 0) << undoError;
    EXPECT_EQ(EditorSession_GetTotalEntityCount(m_Session), beforeTotal);
    EXPECT_EQ(EditorSession_GetEntityParentId(m_Session, childId), parentId);
}

TEST_F(EditorBridgeTest, ErrorChannelOnBadPath) {
    char buf[256] = {};
    EXPECT_EQ(EditorSession_OpenProject(m_Session, "no/such.json",
                                        "no/such.scene"), 0);
    EditorSession_GetLastError(m_Session, buf, sizeof(buf));
    EXPECT_NE(std::strlen(buf), 0u);               // 失败必有可读原因

    // 失败后无场景：实体操作拒绝而非崩溃
    EXPECT_EQ(EditorSession_CreateEntity(m_Session, "Ghost"), -1);
    EXPECT_EQ(EditorSession_GetEntityCount(m_Session), -1);
}

TEST_F(EditorBridgeTest, SaveProjectRequiresOpen) {
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 0);
    char buf[256] = {};
    EditorSession_GetLastError(m_Session, buf, sizeof(buf));
    EXPECT_NE(std::strstr(buf, "no project"), nullptr);
}

// ── Phase 1（P1-B/P1-C）：Transform 读写 + 资产查询 ──────────────

TEST_F(EditorBridgeTest, TransformRoundTrip) {
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);

    float pos[3] = {};
    // Player 是场景内已知实体；先按名定位（GG1 契约路径�?
    int playerIdx = -1;
    for (int32_t i = 0; i < EditorSession_GetEntityCount(m_Session); ++i) {
        char name[64] = {};
        EditorSession_GetEntityName(m_Session, i, name, sizeof(name));
        if (std::strcmp(name, "Player") == 0) { playerIdx = i; break; }
    }
    ASSERT_GE(playerIdx, 0);
    EXPECT_EQ(EditorSession_GetEntityPosition(m_Session, playerIdx, pos), 0);

    const float moved[3] = {pos[0], pos[1], pos[2] + 5.0f};
    EXPECT_EQ(EditorSession_SetEntityPosition(m_Session, playerIdx, moved), 0);

    float back[3] = {};
    EXPECT_EQ(EditorSession_GetEntityPosition(m_Session, playerIdx, back), 0);
    EXPECT_NEAR(back[2], moved[2], 1e-4f);   // 写后读一�?

    ASSERT_FALSE(events.empty());
    EXPECT_EQ(events.back().type, EV_ENTITY_MOVED);
    EXPECT_NE(events.back().payload.find("idx="), std::string::npos);

    // 越界写拒�?
    const float junk[3] = {0, 0, 0};
    EXPECT_NE(EditorSession_SetEntityPosition(m_Session, 9999, junk), 0);
}

TEST_F(EditorBridgeTest, ViewportPickGuardsAndMissesOnSpriteScene) {
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    // Viewport not yet sized: pick is a guarded miss.
    EXPECT_EQ(EditorSession_ViewportPick(m_Session, 0.0f, 0.0f), -1);

    // GP01's scene is sprite-only (no MeshComponents), so the CPU
    // triangle pick deterministically misses everywhere; the hit
    // path itself is covered by the EngineHost pick-detail tests
    // over mesh scenes.
    EditorSession_SetViewportSize(m_Session, 800, 600);
    EditorSession_SetViewportCameraPosition(m_Session, 0.0f, 0.0f, 4.0f);
    EXPECT_EQ(EditorSession_ViewportPick(m_Session, 0.0f, 0.0f), -1);
    EXPECT_EQ(EditorSession_ViewportPick(m_Session, 50.0f, 50.0f), -1);
}

TEST_F(EditorBridgeTest, AssetQueryContract) {
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t n = EditorSession_GetAssetCount(m_Session);
    ASSERT_GE(n, 33);

    int textures = 0, scripts = 0;
    for (int32_t i = 0; i < n; ++i) {
        char path[256] = {};
        EXPECT_GE(EditorSession_GetAssetPath(m_Session, i, path, sizeof(path)), 0);
        const int32_t t = EditorSession_GetAssetType(m_Session, i);
        ASSERT_TRUE(t == 0 || t == 1);
        if (t == 0) ++textures; else ++scripts;
    }
    EXPECT_GT(textures, 0);
    EXPECT_GT(scripts, 0);
    EXPECT_NE(EditorSession_GetAssetPath(m_Session, n + 5, nullptr, 0), 0);
}

// ── Phase 2 (AV-G2)：Delete / Rename / AssignSprite / Script / Dirty ──

TEST_F(EditorBridgeTest, DeleteEntityAndEvent) {
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);
    events.clear();

    const int32_t before = EditorSession_GetEntityCount(m_Session);
    char gone[64] = {};
    EditorSession_GetEntityName(m_Session, 0, gone, sizeof(gone));

    EXPECT_EQ(EditorSession_DeleteEntity(m_Session, 0), 0);
    EXPECT_EQ(EditorSession_GetEntityCount(m_Session), before - 1);

    // 越界 / 空会话拒�?
    EXPECT_NE(EditorSession_DeleteEntity(m_Session, 9999), 0);

    EXPECT_EQ(events[0].type, EV_ENTITY_DELETED);
    EXPECT_NE(events[0].payload.find("idx=0"), std::string::npos);
    EXPECT_NE(events[0].payload.find("name=" + std::string(gone)),
              std::string::npos);
}

TEST_F(EditorBridgeTest, RenameEntityRules) {
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);
    events.clear();

    EXPECT_EQ(EditorSession_RenameEntity(m_Session, 0, "HeroRenamed"), 0);
    char name[64] = {};
    EditorSession_GetEntityName(m_Session, 0, name, sizeof(name));
    EXPECT_STREQ(name, "HeroRenamed");
    EXPECT_EQ(events[0].type, EV_ENTITY_RENAMED);
    EXPECT_NE(events[0].payload.find("new=HeroRenamed"), std::string::npos);

    // 空名拒绝；越界拒�?
    EXPECT_NE(EditorSession_RenameEntity(m_Session, 0, "   "), 0);
    EXPECT_NE(EditorSession_RenameEntity(m_Session, 9999, "X"), 0);
    char name2[64] = {};
    EditorSession_GetEntityName(m_Session, 0, name2, sizeof(name2));
    EXPECT_STREQ(name2, "HeroRenamed");   // 失败的写不生�?
}

TEST_F(EditorBridgeTest, AssignSpriteTwiceIdempotentTexture) {
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    // 找第一�?Texture 资产
    const int32_t n = EditorSession_GetAssetCount(m_Session);
    int texIdx = -1;
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(m_Session, i) == 0) { texIdx = i; break; }
    ASSERT_GE(texIdx, 0);

    char spritePath[256] = {};
    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);
    events.clear();

    EXPECT_EQ(EditorSession_AssignSprite(m_Session, texIdx, 0), 0);
    // 先取回再断言：EXPECT_EQ 两实参求值顺序未定义，不能在同表达式�?
    // �?strlen(spritePath) 与返回值比对�?
    const int32_t spriteLen =
        EditorSession_GetEntitySprite(m_Session, 0, spritePath,
                                      sizeof(spritePath));
    EXPECT_EQ(spriteLen, static_cast<int32_t>(strlen(spritePath)));
    EXPECT_GT(std::strlen(spritePath), 0u);

    // 重复 assign 幂等：仍是同一路径，不再叠加组�?
    EXPECT_EQ(EditorSession_AssignSprite(m_Session, texIdx, 0), 0);
    char again[256] = {};
    EditorSession_GetEntitySprite(m_Session, 0, again, sizeof(again));
    EXPECT_STREQ(spritePath, again);

    // �?Texture 资产拒绝
    int scriptIdx = -1;
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(m_Session, i) == 1) { scriptIdx = i; break; }
    ASSERT_GE(scriptIdx, 0);
    EXPECT_NE(EditorSession_AssignSprite(m_Session, scriptIdx, 0), 0);

    EXPECT_EQ(events[0].type, EV_ENTITY_ASSIGNED);
}

TEST_F(EditorBridgeTest, ScriptBindingContract) {
    // P3-B：实体级 scriptGuid 绑定是序列化契约内数据（场景 JSON "script"），
    // 只写 binding �?+ dirty + 事件。持久化证据 = 落盘 JSON �?script 字段
    // （同测试�?Destroy+Create 二次会话�?ASan/Windows 下会触发 GL 上下�?
    // 重建死锁，ledger §6 僵尸模式 —�?重开一致性由 AV-G2 gate 覆盖）�?
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    const int32_t n = EditorSession_GetAssetCount(m_Session);
    int scriptIdx = -1;
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(m_Session, i) == 1) { scriptIdx = i; break; }
    ASSERT_GE(scriptIdx, 0);
    int texIdx = -1;
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(m_Session, i) == 0) { texIdx = i; break; }
    ASSERT_GE(texIdx, 0);

    // GP01 场景�?Director(0) 已绑�?game.lua；选一个未绑定的实体验�?assign
    int target = -1;
    for (int32_t i = 0; i < EditorSession_GetEntityCount(m_Session); ++i) {
        char buf[256] = {};
        EditorSession_GetEntityScript(m_Session, i, buf, sizeof(buf));
        if (buf[0] == '\0') { target = i; break; }
    }
    ASSERT_GE(target, 0) << "expected an entity without script binding";

    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);
    events.clear();

    char before[256] = {};
    EXPECT_EQ(EditorSession_GetEntityScript(m_Session, target, before, sizeof(before)), 0);

    EXPECT_EQ(EditorSession_AssignScript(m_Session, scriptIdx, target), 0);
    char after[256] = {};
    EXPECT_GT(EditorSession_GetEntityScript(m_Session, target, after, sizeof(after)), 0);
    EXPECT_NE(after[0], '\0');
    EXPECT_EQ(events[0].type, EV_ENTITY_SCRIPT_ASSIGNED);

    // �?Script 资产拒绝（Texture 不能 Assign 为脚本）
    EXPECT_NE(EditorSession_AssignScript(m_Session, texIdx, target), 0);
    EXPECT_EQ(EditorSession_IsDirty(m_Session), 1);

    // Save �?读回场景 JSON：脚�?GUID 出现次数�?1（Director）变�?2
    // （目标实体也�?script 字段 = 真实落盘证据�?
    char scriptGuidHex[64] = {};
    ASSERT_GE(EditorSession_GetAssetGuid(m_Session, scriptIdx, scriptGuidHex,
                                         sizeof(scriptGuidHex)), 0);
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);
    {
        std::ifstream f("assets/gp01/Main.scene", std::ios::binary);
        ASSERT_TRUE(f.good()) << "saved scene readable";
        std::string text((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        const std::string guid(scriptGuidHex);
        size_t pos = 0, count = 0;
        while ((pos = text.find(guid, pos)) != std::string::npos) { ++count; pos += guid.size(); }
        EXPECT_GE(count, 2u)
            << "script GUID must appear >=2 times (Director + assigned entity), got "
            << count;
    }

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, ScriptReadWriteViaRegistry) {
    const std::string oldcwd = MakeScratchFacing();
    // CWD 已在 scratch 根：相对路径落到副本，写操作不污�?repo 资产
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    const int32_t n = EditorSession_GetAssetCount(m_Session);
    int scriptIdx = -1;
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(m_Session, i) == 1) { scriptIdx = i; break; }
    ASSERT_GE(scriptIdx, 0);

    // game.lua 现为 ~12.6KB：缓冲必须大于文件，否则�?cap-1 截断
    char original[16384] = {};
    ASSERT_GE(EditorSession_ScriptRead(m_Session, scriptIdx, original,
                                       sizeof(original)), 0);
    EXPECT_GT(std::strlen(original), 100u);   // 真实 game.lua 非空

    // 追加一行注释并写回，再读回验证
    std::string edited = std::string(original) + "\n-- audit: AV-G2 script edit\n";
    ASSERT_LT(edited.size(), sizeof(original) - 1);   // 缓冲足够容纳改写
    EXPECT_EQ(EditorSession_ScriptSave(m_Session, scriptIdx, edited.c_str()), 0);
    char reread[16384] = {};
    EXPECT_EQ(EditorSession_ScriptRead(m_Session, scriptIdx, reread,
                                       sizeof(reread)),
              static_cast<int32_t>(edited.size()));
    EXPECT_STREQ(reread, edited.c_str());

    // 非脚本资产拒�?
    int texIdx = -1;
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(m_Session, i) == 0) { texIdx = i; break; }
    ASSERT_GE(texIdx, 0);
    EXPECT_LT(EditorSession_ScriptRead(m_Session, texIdx, original,
                                       sizeof(original)), 0);

    // 本轮改写�?scratch 副本上可丢弃；还�?CWD 而不必还原原�?
    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, ImportAssetContract) {
    // P3-C：Import 幂等 + 事件 + 持久化（SaveManifest 落盘 GUID 稳定）�?
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    const int32_t before = EditorSession_GetAssetCount(m_Session);
    ASSERT_GT(before, 0);

    // 复制一个已有纹理到 scratch 的新路径作为导入源（文件必须真实存在�?
    namespace fs = std::filesystem;
    const char* importPath = "assets/gp01/tex/imported_tex.png";
    fs::copy("assets/gp01/tex/pad.png", importPath,
             fs::copy_options::overwrite_existing);

    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);
    events.clear();

    int32_t idx = EditorSession_ImportAsset(m_Session, importPath, 0);
    ASSERT_GE(idx, 0) << "import texture should succeed";
    EXPECT_EQ(EditorSession_GetAssetCount(m_Session), before + 1);
    EXPECT_EQ(EditorSession_IsDirty(m_Session), 1);   // Import -> Dirty
    ASSERT_GE(events.size(), 1u);
    EXPECT_EQ(events[0].type, EV_ASSET_IMPORTED);

    char guid[64] = {};
    ASSERT_GE(EditorSession_GetAssetGuid(m_Session, idx, guid, sizeof(guid)), 0);
    EXPECT_GT(std::strlen(guid), 0u);

    // 幂等：同路径再次导入返回同一资产索引（幂等）
    int32_t again = EditorSession_ImportAsset(m_Session, importPath, 0);
    EXPECT_EQ(again, idx);
    EXPECT_EQ(EditorSession_GetAssetCount(m_Session), before + 1);

    // 文件不存�?�?拒绝（不登记、不假成功）
    EXPECT_LT(EditorSession_ImportAsset(m_Session,
                                        "assets/gp01/tex/no_such_file.png", 0), 0);
    // 非法类型拒绝
    EXPECT_LT(EditorSession_ImportAsset(m_Session, importPath, 42), 0);

    // 持久化证据：Save �?读回 manifest，GUID 出现
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);
    {
        std::ifstream f("assets/gp01/manifest.json", std::ios::binary);
        ASSERT_TRUE(f.good());
        std::string text((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        EXPECT_NE(text.find(guid), std::string::npos)
            << "imported GUID must persist to manifest";
        EXPECT_NE(text.find(importPath), std::string::npos)
            << "imported path must persist to manifest";
    }

    (void)oldcwd;
    fs::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, AssetIndexStableAcrossImports) {
    // P3-C 契约：资�?index 在会话内必须稳定。ContentRegistry::GetAllEntries()
    // 迭代 unordered_map，二次导入触发重排会让旧 index 指向别的资产
    // （实证：导入纹理后导入脚本，rename 落到�?game.lua）。bridge 层按 GUID
    // 排序兜底 �?新增/改名不位移既有索引�?
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    namespace fs = std::filesystem;
    const char* pathA = "assets/gp01/tex/stable_a.png";
    fs::copy("assets/gp01/tex/pad.png", pathA,
             fs::copy_options::overwrite_existing);
    const int32_t idxA = EditorSession_ImportAsset(m_Session, pathA, 0);
    ASSERT_GE(idxA, 0);

    char guidA[64] = {};
    ASSERT_GE(EditorSession_GetAssetGuid(m_Session, idxA, guidA, sizeof(guidA)), 0);
    EXPECT_GT(std::strlen(guidA), 0u);

    // 导入第二个资产（触发 registry 重排的路径）
    const char* pathB = "assets/gp01/tex/stable_b.png";
    fs::copy("assets/gp01/tex/pad.png", pathB,
             fs::copy_options::overwrite_existing);
    ASSERT_GE(EditorSession_ImportAsset(m_Session, pathB, 0), 0);

    // idxA 仍必须指向同一个资产：GUID 不变 + path 不变
    char guidA2[64] = {};
    ASSERT_GE(EditorSession_GetAssetGuid(m_Session, idxA, guidA2, sizeof(guidA2)), 0);
    EXPECT_STREQ(guidA, guidA2)
        << "asset index must be stable across imports (was: " << guidA2 << ")";
    char pathAtIdx[256] = {};
    ASSERT_GE(EditorSession_GetAssetPath(m_Session, idxA, pathAtIdx, sizeof(pathAtIdx)), 0);
    EXPECT_STREQ(pathAtIdx, pathA)
        << "index must still resolve to the same asset";

    (void)oldcwd;
    fs::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, RenameAssetKeepsGuidAndBinding) {
    // P3-C：Rename 改路径不�?GUID（DL-02：绑定稳定）�?
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    // 找一个脚本资产做 rename 目标（game.lua�?
    const int32_t n = EditorSession_GetAssetCount(m_Session);
    int scriptIdx = -1;
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(m_Session, i) == 1) { scriptIdx = i; break; }
    ASSERT_GE(scriptIdx, 0);

    char oldPath[512] = {};
    ASSERT_GE(EditorSession_GetAssetPath(m_Session, scriptIdx, oldPath,
                                         sizeof(oldPath)), 0);
    char oldGuid[64] = {};
    ASSERT_GE(EditorSession_GetAssetGuid(m_Session, scriptIdx, oldGuid,
                                         sizeof(oldGuid)), 0);

    // 空名/带路径分隔符拒绝
    EXPECT_NE(EditorSession_RenameAsset(m_Session, scriptIdx, ""), 0);
    EXPECT_NE(EditorSession_RenameAsset(m_Session, scriptIdx, "a/b"), 0);
    EXPECT_NE(EditorSession_RenameAsset(m_Session, 99999, "x"), 0);

    std::vector<CapturedEvent> events;
    EditorSession_SetEventCallback(m_Session, &CaptureCallback, &events);
    events.clear();

    EXPECT_EQ(EditorSession_RenameAsset(m_Session, scriptIdx, "game_v2"), 0);
    EXPECT_EQ(EditorSession_IsDirty(m_Session), 1);
    ASSERT_GE(events.size(), 1u);
    EXPECT_EQ(events[0].type, EV_ASSET_RENAMED);

    // GUID 不变，路径变�?game_v2.lua（扩展名按原文件补全�?
    char newGuid[64] = {};
    ASSERT_GE(EditorSession_GetAssetGuid(m_Session, scriptIdx, newGuid,
                                         sizeof(newGuid)), 0);
    EXPECT_STREQ(oldGuid, newGuid) << "rename must keep GUID (binding stable)";
    char newPath[512] = {};
    ASSERT_GE(EditorSession_GetAssetPath(m_Session, scriptIdx, newPath,
                                         sizeof(newPath)), 0);
    EXPECT_NE(std::string(newPath).find("game_v2.lua"), std::string::npos)
        << "path must reflect new basename, got: " << newPath;

    // 物理文件确实改名（Save 后读回可验证�?
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);
    {
        std::ifstream f("assets/gp01/manifest.json", std::ios::binary);
        ASSERT_TRUE(f.good());
        std::string text((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        EXPECT_NE(text.find("game_v2.lua"), std::string::npos);
        EXPECT_EQ(text.find("game.lua"), std::string::npos)
            << "old path should be gone from manifest after rename";
    }
    EXPECT_TRUE(std::filesystem::exists("assets/gp01/game_v2.lua"));
    EXPECT_FALSE(std::filesystem::exists("assets/gp01/game.lua"));

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, DirtyStateContract) {
    const std::string oldcwd = MakeScratchFacing();
    // CWD 已在 scratch 根：SaveProject 会真实写盘，落在副本�?
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    EXPECT_EQ(EditorSession_IsDirty(m_Session), 0);   // 打开�?Clean

    float pos[3] = {};
    int playerIdx = -1;
    for (int32_t i = 0; i < EditorSession_GetEntityCount(m_Session); ++i) {
        char name[64] = {};
        EditorSession_GetEntityName(m_Session, i, name, sizeof(name));
        if (std::strcmp(name, "Player") == 0) { playerIdx = i; break; }
    }
    ASSERT_GE(playerIdx, 0);
    EditorSession_GetEntityPosition(m_Session, playerIdx, pos);
    const float moved[3] = {pos[0], pos[1], pos[2] + 1.0f};
    EXPECT_EQ(EditorSession_SetEntityPosition(m_Session, playerIdx, moved), 0);
    EXPECT_EQ(EditorSession_IsDirty(m_Session), 1);   // Edit -> Dirty

    // Save 会写回磁盘（因此这里必须真实保存再恢复，保证后续用例基线干净�?
        EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);
        EXPECT_EQ(EditorSession_IsDirty(m_Session), 0);   // Save -> Clean
        // HRC-3 P1.1 / B2-L4：与本文件其它所�?MakeScratchFacing() 调用点一致地恢复 CWD�?
        // 本用例此�?*�?*�?oldcwd 而从不恢复，导致进程 CWD 泄漏�?kScratchDir�?
        // 之后所有使用相对路�?assets/gp01/... 的用例都�?scratch 副本里解析资产�?
        (void)oldcwd;
        std::filesystem::current_path(oldcwd);
    }

// ── Phase 3-D (P3-D)：Runtime Play / Reload(_PERSIST) / Stop / 错误恢复 ──

/// 把一�?Lua 写入 scratch（适用 CWD 已在 scratch 根时）�?
static void WriteScratchScript(const char* rel, const std::string& content) {
    std::filesystem::create_directories(
        std::filesystem::path(rel).parent_path());
    std::ofstream f(rel, std::ios::binary | std::ios::trunc);
    f << content;
}

/// 找（可选的）脚本资产索引：�?registry 序第一�?Script；未找到返回 -1�?
static int FindScriptIndex(EditorSessionHandle s) {
    const int32_t n = EditorSession_GetAssetCount(s);
    for (int32_t i = 0; i < n; ++i)
        if (EditorSession_GetAssetType(s, i) == 1) return i;
    return -1;
}

TEST_F(EditorBridgeTest, RuntimePlayReloadPersistStop) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    // 导入一�?_PERSIST 探针脚本（D3b gold：初�?1 �?Reload �?2�?
    const char* probeRel = "assets/gp01/scripts/probe.lua";
    WriteScratchScript(probeRel,
        "_PERSIST = _PERSIST or {}\n"
        "_PERSIST.n = (_PERSIST.n or 0) + 1\n"
        "function OnUpdate(dt) end\n");
    const int32_t probeIdx = EditorSession_ImportAsset(m_Session, probeRel, 1);
    ASSERT_GE(probeIdx, 0);

    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    // Play 前取 _PERSIST 探针：非运行态返回默认�?
    EXPECT_EQ(EditorSession_RuntimePersistInt(m_Session, "n", 42), 42);

    EXPECT_EQ(EditorSession_Play(m_Session, probeIdx), 1);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);
    EditorSessionRuntimeStats stats = {};
    EXPECT_EQ(EditorSession_GetRuntimeStats(m_Session, &stats), 1);
    EXPECT_EQ(stats.playing, 1);
    EXPECT_EQ(stats.script_valid, 1);
    EXPECT_EQ(stats.stop_count, 0u);
    EXPECT_EQ(EditorSession_RuntimePersistInt(m_Session, "n", 0), 1)
        << "fresh play: _PERSIST.n must be 1";

    // Reload：保�?_PERSIST �?n=2（S4�?
    EXPECT_EQ(EditorSession_Reload(m_Session), 1);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);
    EXPECT_EQ(EditorSession_RuntimePersistInt(m_Session, "n", 0), 2)
        << "reload must preserve _PERSIST (1 -> 2)";

    // Stop �?回编辑�?
    EditorSession_Stop(m_Session);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    EXPECT_EQ(EditorSession_GetRuntimeStats(m_Session, &stats), 1);
    EXPECT_EQ(stats.playing, 0);
    EXPECT_EQ(stats.stop_count, 1u);
    EXPECT_EQ(stats.hud_dirty, 0);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, RuntimePlayDirectorAndTick) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    SetFailureFlag("EDITOR_BRIDGE_FAIL_PLAY_BIND", true);
    EXPECT_EQ(EditorSession_Play(m_Session, -1), 0);
    SetFailureFlag("EDITOR_BRIDGE_FAIL_PLAY_BIND", false);
    EditorSessionRuntimeStats rollbackStats = {};
    EXPECT_EQ(EditorSession_GetRuntimeStats(m_Session, &rollbackStats), 1);
    EXPECT_EQ(rollbackStats.playing, 0);
    EXPECT_EQ(rollbackStats.script_valid, 0);
    EXPECT_EQ(rollbackStats.hud_dirty, 0);

    // assetIndex<0 = 项目 director（场景首�?scriptGuid �?game.lua），应可�?
    EXPECT_EQ(EditorSession_Play(m_Session, -1), 1);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);
    // OnUpdate 单帧推进（无输入 provider �?input.is_down=false，安全）
    EditorSession_RuntimeTick(m_Session, 0.016f);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);

    EditorSession_Stop(m_Session);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    // Reload 在非运行态被�?
    EXPECT_EQ(EditorSession_Reload(m_Session), 0);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, RuntimeLuaErrorRecovery) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t scriptIdx = FindScriptIndex(m_Session);
    ASSERT_GE(scriptIdx, 0);

    // ── 语法错误的脚本：Play 失败，Diagnostic 非空，Session 不崩 ──
    WriteScratchScript("assets/gp01/broken.lua", "function broken( end end end");
    const int32_t brokenIdx = EditorSession_ImportAsset(m_Session,
                                                        "assets/gp01/broken.lua", 1);
    ASSERT_GE(brokenIdx, 0);

    EXPECT_EQ(EditorSession_Play(m_Session, brokenIdx), 0);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    char err[512] = {};
    EXPECT_GT(EditorSession_GetRuntimeError(m_Session, err, sizeof(err)), 0);
    EXPECT_GT(std::strlen(err), 0u) << "Lua syntax error must be surfaced";

    WriteScratchScript("assets/gp01/create_fail.lua",
        "function OnCreate() error('create failure') end\n");
    const int32_t createFailIdx = EditorSession_ImportAsset(
        m_Session, "assets/gp01/create_fail.lua", 1);
    ASSERT_GE(createFailIdx, 0);
    EXPECT_EQ(EditorSession_Play(m_Session, createFailIdx), 0);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    EditorSessionRuntimeStats failedStats = {};
    EXPECT_EQ(EditorSession_GetRuntimeStats(m_Session, &failedStats), 1);
    EXPECT_EQ(failedStats.script_valid, 0);
    EXPECT_EQ(failedStats.hud_dirty, 0);
    EXPECT_EQ(failedStats.stop_count, 0u);

    // 修复�?Play 恢复
    WriteScratchScript("assets/gp01/broken.lua",
        "_PERSIST = _PERSIST or {}\nfunction OnUpdate(dt) end\n");
    EXPECT_EQ(EditorSession_Play(m_Session, brokenIdx), 1);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);

    // ── 运行中途把脚本改成语法错误 �?Reload 失败（加载即 pcall 捕获），Session 存活 ──
    WriteScratchScript("assets/gp01/broken.lua",
        "function broke( end end end\n");
    EXPECT_EQ(EditorSession_Reload(m_Session), 0);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1) << "session survives failed reload";
    EXPECT_GT(EditorSession_GetRuntimeError(m_Session, err, sizeof(err)), 0)
        << "Lua load error must be surfaced after failed reload";

    // 修复 �?Reload 恢复
    WriteScratchScript("assets/gp01/broken.lua",
        "_PERSIST = _PERSIST or {}\nfunction OnUpdate(dt) end\n");
    EXPECT_EQ(EditorSession_Reload(m_Session), 1);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);

    WriteScratchScript("assets/gp01/broken.lua",
        "function OnCreate() error('reload create failure') end\n");
    EXPECT_EQ(EditorSession_Reload(m_Session), 0);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    EXPECT_EQ(EditorSession_GetRuntimeStats(m_Session, &failedStats), 1);
    EXPECT_EQ(failedStats.script_valid, 0);
    EXPECT_EQ(failedStats.hud_dirty, 0);
    EXPECT_EQ(failedStats.stop_count, 1u);

    EditorSession_Stop(m_Session);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, MissingGuidAssetWarnsAndEntityRemains) {
    // AV-G3 E3：场景引�?registry 不存在的 GUID �?契约内告�?+ 实体保留 + Editor 可用�?
    const std::string oldcwd = MakeScratchFacing();

    namespace fs = std::filesystem;
    // E3.scene：Player(有效 sprite) + GhostDangling(dangling script GUID)
    WriteScratchScript("assets/gp01/E3.scene",
        "{\n"
        "  \"format\": \"engine.scene\", \"version\": 1,\n"
        "  \"entities\": [\n"
        "    { \"name\": \"Player\", \"position\": [0,0,4], \"sprite\": \"d1000000000000000000000000000001\" },\n"
        "    { \"name\": \"GhostDangling\", \"position\": [1,0,2], \"script\": \"ffffffffffffffffffffffffffffffff\" }\n"
        "  ]\n"
        "}\n");

    // 打开成功（非致命），实体整批保留
    EXPECT_EQ(EditorSession_OpenProject(m_Session, kManifest, "assets/gp01/E3.scene"), 1);
    EXPECT_EQ(EditorSession_GetEntityCount(m_Session), 2);

    // 无脚本绑定（缺失资产的实体照常存在但不带该组件）
    int ghost = -1;
    for (int32_t i = 0; i < EditorSession_GetEntityCount(m_Session); ++i) {
        char name[64] = {};
        EditorSession_GetEntityName(m_Session, i, name, sizeof(name));
        if (std::strcmp(name, "GhostDangling") == 0) { ghost = i; break; }
    }
    ASSERT_GE(ghost, 0);
    char scr[256] = {};
    EXPECT_EQ(EditorSession_GetEntityScript(m_Session, ghost, scr, sizeof(scr)), 0);
    EXPECT_EQ(scr[0], '\0') << "dangling script GUID -> no binding, entity remains";

    // 告警可读（E3 观察通道�?
    char warn[1024] = {};
    EXPECT_GT(EditorSession_GetWarnings(m_Session, warn, sizeof(warn)), 0);
    EXPECT_NE(std::strstr(warn, "missing"), nullptr);
    EXPECT_NE(std::strstr(warn, "GhostDangling"), nullptr);

    // Editor 仍可用（可保存回�?E3.scene�?
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);
    EXPECT_TRUE(std::filesystem::exists("assets/gp01/E3.scene"));

    // 干净工程打开 �?无告�?
    EXPECT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    warn[0] = '\0';
    EXPECT_EQ(EditorSession_GetWarnings(m_Session, warn, sizeof(warn)), 0);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

std::string EditorBridgeTest::MakeScratchFacing() {
    namespace fs = std::filesystem;
    const fs::path scratch(kScratchDir);
    std::error_code scanEc;
    if (fs::exists(scratch)) {
        for (const auto& entry : fs::directory_iterator(scratch, scanEc)) {
            // The process-wide async logger keeps logs/engine.log open for the
            // lifetime of the DLL, so deleting that directory fails on Windows.
            if (entry.path().filename() == "logs") continue;
            std::error_code removeEc;
            fs::remove_all(entry.path(), removeEc);
        }
    }
    // 目标�?scratch>/assets/gp01/<内容>
    const fs::path dst = fs::path(kScratchDir) / "assets" / "gp01";
    fs::create_directories(dst);
    fs::copy("assets/gp01", dst,
             fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    const std::string old = fs::current_path().string();
    fs::current_path(kScratchDir);   // �?assets/gp01/... 落点到副�?
    return old;
}

// ════════════════════════════════════════════════════════════
// F1：Component Contract v1 �?Camera 合同组件（生命周�?边界/落盘/重启�?
// ════════════════════════════════════════════════════════════

static int FindEntityIndexByName(EditorSessionHandle s, const char* target) {
    const int32_t n = EditorSession_GetEntityCount(s);
    for (int32_t i = 0; i < n; ++i) {
        char name[128] = {};
        EditorSession_GetEntityName(s, i, name, sizeof(name));
        if (std::strcmp(name, target) == 0) return i;
    }
    return -1;
}

TEST_F(EditorBridgeTest, F1CameraComponentLifecycle) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    const int32_t idx = EditorSession_CreateEntity(m_Session, "CamTarget");
    ASSERT_GE(idx, 0);

    // 挂载 Camera：成功，类型为稳定串 "Camera"
    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Camera"), 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, idx, "Camera"), 1);
    EXPECT_EQ(EditorSession_GetComponentCount(m_Session, idx), 1);
    char tn[64] = {};
    EXPECT_EQ(EditorSession_GetComponentTypeAt(m_Session, idx, 0, tn,
                                               sizeof(tn)),
              static_cast<int32_t>(std::strlen("Camera")));
    EXPECT_STREQ(tn, "Camera");

    // 重复 Add 幂等：仍�?1 份，不叠�?
    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Camera"), 0);
    EXPECT_EQ(EditorSession_GetComponentCount(m_Session, idx), 1);

    // 反射属性读写（zoom / enabled / viewport / bounds�?
    char v[256] = {};
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "zoom", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("1")));
    EXPECT_STREQ(v, "1");          // 默认 zoom=1

    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "zoom", "2.5"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "zoom", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("2.5")));
    EXPECT_STREQ(v, "2.5");

    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "enabled", "false"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "enabled", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("false")));
    EXPECT_STREQ(v, "false");

    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "viewport", "0 0 800 600"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "viewport", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("0 0 800 600")));
    EXPECT_STREQ(v, "0 0 800 600");
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "bounds", "1 2 3 4"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "bounds", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("1 2 3 4")));
    EXPECT_STREQ(v, "1 2 3 4");

    // Clip / projection fields are part of the component contract now; the
    // editor frustum overlay reads them instead of fixed constants.
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "fov", "45"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "fov", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("45")));
    EXPECT_STREQ(v, "45");

    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "near", "0.25"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "near", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("0.25")));
    EXPECT_STREQ(v, "0.25");

    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "far", "250"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "far", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("250")));
    EXPECT_STREQ(v, "250");

    // Out-of-range clip values are clamped or rejected instead of stored.
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "fov", "500"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "fov", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("179")));
    EXPECT_STREQ(v, "179");
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "near", "-1"), 0);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "near", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("0.25")));
    EXPECT_STREQ(v, "0.25");

    EXPECT_EQ(EditorSession_IsDirty(m_Session), 1);

    // 移除：处�?-> 无，计数归零
    EXPECT_EQ(EditorSession_RemoveComponent(m_Session, idx, "Camera"), 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, idx, "Camera"), 0);
    EXPECT_EQ(EditorSession_GetComponentCount(m_Session, idx), 0);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, F1ComponentContractNegativePaths) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t idx = EditorSession_CreateEntity(m_Session, "Neg");
    ASSERT_GE(idx, 0);

    // 未知契约类型拒绝（Add / Has / property 任一�?
    EXPECT_LT(EditorSession_AddComponent(m_Session, idx, "Nope"), 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, idx, "Nope"), 0);
    EXPECT_LT(EditorSession_RemoveComponent(m_Session, idx, "Nope"), 0);

    // 越界实体 / 空会�?
    EXPECT_LT(EditorSession_AddComponent(m_Session, 99999, "Camera"), 0);
    EXPECT_LT(EditorSession_GetComponentProperty(m_Session, 99999, "Camera",
                                                 "zoom", nullptr, 0), 0);

    // 音符挂载�?SetComponentProperty 拒绝
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "zoom", "5"), 0);
    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Camera"), 0);

    // 未知属�?/ 坏�?/ 不可�?拒绝
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "nope", "1"), 0);
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "zoom", "abc"), 0);
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "enabled", "maybe"), 0);

    // 失败写不改�?
    char v[64] = {};
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Camera",
                                                 "zoom", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("1")));
    EXPECT_STREQ(v, "1");

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, F1CameraSaveLoadColdRestart) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t idx = EditorSession_CreateEntity(m_Session, "CameraRig");
    ASSERT_GE(idx, 0);

    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Camera"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "zoom", "3"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "enabled", "false"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "viewport", "0 0 800 600"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "bounds", "1 2 3 4"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "fov", "55"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "near", "0.2"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Camera",
                                                 "far", "900"), 0);
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);

    // 落盘证据：场�?JSON �?components[] �?Camera 类型的�?
    {
        std::ifstream f("assets/gp01/Main.scene", std::ios::binary);
        ASSERT_TRUE(f.good());
        std::string text((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        EXPECT_NE(text.find("components"), std::string::npos)
            << "scene must now carry components[]";
        EXPECT_NE(text.find("Camera"), std::string::npos)
            << "scene must persist Camera component";
        EXPECT_NE(text.find("\"zoom\": 3"), std::string::npos);
        EXPECT_NE(text.find("\"fov\""), std::string::npos);
        EXPECT_NE(text.find("\"near\""), std::string::npos);
        EXPECT_NE(text.find("\"far\""), std::string::npos);
    }

    // 冷重启等价：重新 OpenProject �?LoadSnapshotFromFile→Instantiate 重建
    EXPECT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t reloadIdx = FindEntityIndexByName(m_Session, "CameraRig");
    ASSERT_GE(reloadIdx, 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, reloadIdx, "Camera"), 1);
    char v[256] = {};
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Camera",
                                                 "zoom", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("3")));
    EXPECT_STREQ(v, "3");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Camera",
                                                 "enabled", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("false")));
    EXPECT_STREQ(v, "false");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Camera",
                                                 "viewport", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("0 0 800 600")));
    EXPECT_STREQ(v, "0 0 800 600");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Camera",
                                                 "bounds", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("1 2 3 4")));
    EXPECT_STREQ(v, "1 2 3 4");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Camera",
                                                 "fov", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("55")));
    EXPECT_STREQ(v, "55");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Camera",
                                                 "near", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("0.2")));
    EXPECT_STREQ(v, "0.2");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Camera",
                                                 "far", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("900")));
    EXPECT_STREQ(v, "900");

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, F1UnknownComponentTypeLoadWarnsAndEntityRemains) {
    const std::string oldcwd = MakeScratchFacing();
    // 场景引用一个未注册的契约组件类�?�?契约：告�?+ 实体照常加载 + 无该组件
    WriteScratchScript("assets/gp01/F1Neg.scene",
        std::string("{\n")
        + "  \"format\": \"engine.scene\", \"version\": 1,\n"
        + "  \"entities\": [ { \"name\": \"Probe\", \"position\": [0,0,0],\n"
        + "     \"components\": [ { \"type\": \"NoSuchComponent\", \"data\": {} } ] } ]\n"
        + "}\n");
    EXPECT_EQ(EditorSession_OpenProject(m_Session, kManifest,
                                        "assets/gp01/F1Neg.scene"), 1);
    EXPECT_EQ(EditorSession_GetEntityCount(m_Session), 1);

    const int32_t probe = FindEntityIndexByName(m_Session, "Probe");
    ASSERT_GE(probe, 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, probe, "NoSuchComponent"), 0);

    char warn[1024] = {};
    EXPECT_GT(EditorSession_GetWarnings(m_Session, warn, sizeof(warn)), 0);
    EXPECT_NE(std::strstr(warn, "unknown contract component type"), nullptr);
    EXPECT_NE(std::strstr(warn, "NoSuchComponent"), nullptr);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

// ════════════════════════════════════════════════════════════
// F2：Collider Contract（F2-A 声明式上卷）—�?生命周期/边界/落盘/冷重�?
//   不绑�?Physics（F2-B 才做）；验证多字�?Box) / 多类�?Bool/String/Float/Int)
//   反射�?components[] 组件化往返，证明 F1 模板�?Camera 特例�?
// ════════════════════════════════════════════════════════════

TEST_F(EditorBridgeTest, F2ColliderContractLifecycle) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    const int32_t idx = EditorSession_CreateEntity(m_Session, "ColTarget");
    ASSERT_GE(idx, 0);

    // 挂载 Collider：稳定类型名 "Collider"（与 Camera 同源注册表）
    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Collider"), 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, idx, "Collider"), 1);
    EXPECT_EQ(EditorSession_GetComponentCount(m_Session, idx), 1);
    char tn[64] = {};
    EXPECT_EQ(EditorSession_GetComponentTypeAt(m_Session, idx, 0, tn, sizeof(tn)),
              static_cast<int32_t>(std::strlen("Collider")));
    EXPECT_STREQ(tn, "Collider");

    // 重复 Add 幂等：仍�?1 份，不叠加（单实例语义）
    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Collider"), 0);
    EXPECT_EQ(EditorSession_GetComponentCount(m_Session, idx), 1);

    // 默认�?
    char v[256] = {};
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "shape", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("Circle")));
    EXPECT_STREQ(v, "Circle");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "radius", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("0.5")));
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "enabled", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("true")));

    // 多字段写读：�?Box + 半宽半高 + 传感�?+ 碰撞配置（四类型全覆盖）
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "shape", "Box"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "halfX", "2.0"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "halfY", "1.5"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "isSensor", "true"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "category", "2"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "mask", "12"), 0);

    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "shape", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("Box")));
    EXPECT_STREQ(v, "Box");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "halfX", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("2")));
    EXPECT_STREQ(v, "2");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "halfY", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("1.5")));
    EXPECT_STREQ(v, "1.5");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "isSensor", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("true")));
    EXPECT_STREQ(v, "true");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "category", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("2")));
    EXPECT_STREQ(v, "2");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "mask", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("12")));
    EXPECT_STREQ(v, "12");

    EXPECT_EQ(EditorSession_IsDirty(m_Session), 1);

    // 移除：处�?-> 无，计数归零
    EXPECT_EQ(EditorSession_RemoveComponent(m_Session, idx, "Collider"), 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, idx, "Collider"), 0);
    EXPECT_EQ(EditorSession_GetComponentCount(m_Session, idx), 0);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, F2ColliderSaveLoadColdRestart) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t idx = EditorSession_CreateEntity(m_Session, "ColRig");
    ASSERT_GE(idx, 0);

    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Collider"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "shape", "Box"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "halfX", "4.0"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "halfY", "3.0"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "isSensor", "true"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "category", "8"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "mask", "31"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "enabled", "false"), 0);

    const int32_t circleIdx = EditorSession_CreateEntity(m_Session, "ColCircle");
    ASSERT_GE(circleIdx, 0);
    EXPECT_EQ(EditorSession_AddComponent(m_Session, circleIdx, "Collider"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, circleIdx, "Collider",
                                                 "shape", "Circle"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, circleIdx, "Collider",
                                                 "radius", "2.25"), 0);
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);

    // 落盘证据：场�?JSON �?components[] �?Collider 及其参数
    {
        std::ifstream f("assets/gp01/Main.scene", std::ios::binary);
        ASSERT_TRUE(f.good());
        std::string text((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        EXPECT_NE(text.find("Collider"), std::string::npos)
            << "scene must persist Collider component";
        EXPECT_NE(text.find("\"shape\": \"Box\""), std::string::npos);
        EXPECT_NE(text.find("\"halfX\": 4"), std::string::npos);
        EXPECT_NE(text.find("\"category\": 8"), std::string::npos);
        EXPECT_NE(text.find("\"enabled\": false"), std::string::npos);
        EXPECT_NE(text.find("\"radius\": 2.25"), std::string::npos);
    }

    // 冷重启等价：重新 OpenProject �?Deserialize �?Attach 还原
    EXPECT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t reloadIdx = FindEntityIndexByName(m_Session, "ColRig");
    ASSERT_GE(reloadIdx, 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, reloadIdx, "Collider"), 1);
    char v[256] = {};
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Collider",
                                                 "shape", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("Box")));
    EXPECT_STREQ(v, "Box");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Collider",
                                                 "halfX", v, sizeof(v)), 1);
    EXPECT_STRCASEEQ(v, "4");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Collider",
                                                 "halfY", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("3")));
    EXPECT_STRCASEEQ(v, "3");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Collider",
                                                 "isSensor", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("true")));
    EXPECT_STREQ(v, "true");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Collider",
                                                 "category", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("8")));
    EXPECT_STREQ(v, "8");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Collider",
                                                 "mask", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("31")));
    EXPECT_STREQ(v, "31");
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadIdx, "Collider",
                                                 "enabled", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("false")));
    EXPECT_STREQ(v, "false");

    const int32_t reloadCircleIdx = FindEntityIndexByName(m_Session, "ColCircle");
    ASSERT_GE(reloadCircleIdx, 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, reloadCircleIdx, "Collider"), 1);
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, reloadCircleIdx, "Collider",
                                                 "shape", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("Circle")));
    EXPECT_STREQ(v, "Circle");
    EXPECT_GT(EditorSession_GetComponentProperty(m_Session, reloadCircleIdx, "Collider",
                                                 "radius", v, sizeof(v)), 0);
    EXPECT_NEAR(std::stof(v), 2.25f, 1e-6f);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, F2ColliderNegativePaths) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t idx = EditorSession_CreateEntity(m_Session, "ColNeg");
    ASSERT_GE(idx, 0);

    // 未知契约类型拒绝（Add�?
    EXPECT_LT(EditorSession_AddComponent(m_Session, idx, "Nope"), 0);

    // 越界实体
    EXPECT_LT(EditorSession_AddComponent(m_Session, 99999, "Collider"), 0);

    // 挂载�?SetComponentProperty 拒绝
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "radius", "5"), 0);
    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Collider"), 0);

    // 未知属�?/ 坏值拒绝（浮点、形状、布尔）
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "nope", "1"), 0);
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "radius", "abc"), 0);
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "shape", "Triangle"), 0);
    EXPECT_LT(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "isSensor", "maybe"), 0);

    // 失败写不改值（shape 仍为默认 Circle�?
    char v[64] = {};
    EXPECT_EQ(EditorSession_GetComponentProperty(m_Session, idx, "Collider",
                                                 "shape", v, sizeof(v)),
              static_cast<int32_t>(std::strlen("Circle")));
    EXPECT_STREQ(v, "Circle");

    // 移除不存在的组件拒绝
    EXPECT_EQ(EditorSession_RemoveComponent(m_Session, idx, "Collider"), 0);
    EXPECT_LT(EditorSession_RemoveComponent(m_Session, idx, "Collider"), 0);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
    }

// ════════════════════════════════════════════════════════════
// T-1-B：RigidBody 序列�?/ 冷启（三字段 components[]�?
// ════════════════════════════════════════════════════════════

TEST_F(EditorBridgeTest, T1BRigidBodySaveLoadColdRestart) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t idx = EditorSession_CreateEntity(m_Session, "RigidRig");
    ASSERT_GE(idx, 0);

    EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "RigidBody"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "RigidBody",
                                                 "motionType", "Kinematic"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "RigidBody",
                                                 "linearDamping", "0.25"), 0);
    EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "RigidBody",
                                                 "angularDamping", "0.5"), 0);
    EXPECT_EQ(EditorSession_SaveProject(m_Session), 1);

    // 落盘证据：RigidBody 三字段进�?components[]，且无运行时句柄�?
    {
        std::ifstream f("assets/gp01/Main.scene", std::ios::binary);
        ASSERT_TRUE(f.good());
        std::string text((std::istreambuf_iterator<char>(f)),
                         std::istreambuf_iterator<char>());
        EXPECT_NE(text.find("RigidBody"), std::string::npos);
        EXPECT_NE(text.find("\"motionType\": \"Kinematic\""), std::string::npos);
        EXPECT_NE(text.find("\"linearDamping\": 0.25"), std::string::npos);
        EXPECT_NE(text.find("\"angularDamping\": 0.5"), std::string::npos);
        EXPECT_EQ(text.find("runtimeBodyID"), std::string::npos);
        EXPECT_EQ(text.find("\"bodyID\""), std::string::npos);
    }

    // 冷重启等价：重新 OpenProject �?LoadSnapshotFromFile �?Instantiate�?
    EXPECT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t reloadIdx = FindEntityIndexByName(m_Session, "RigidRig");
    ASSERT_GE(reloadIdx, 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, reloadIdx, "RigidBody"), 1);

    char v[128] = {};
    EXPECT_GT(EditorSession_GetComponentProperty(m_Session, reloadIdx, "RigidBody",
                                                 "motionType", v, sizeof(v)), 0);
    EXPECT_STREQ(v, "Kinematic");

    EXPECT_GT(EditorSession_GetComponentProperty(m_Session, reloadIdx, "RigidBody",
                                                 "linearDamping", v, sizeof(v)), 0);
    EXPECT_NEAR(std::stof(v), 0.25f, 1e-5f);

    EXPECT_GT(EditorSession_GetComponentProperty(m_Session, reloadIdx, "RigidBody",
                                                 "angularDamping", v, sizeof(v)), 0);
    EXPECT_NEAR(std::stof(v), 0.5f, 1e-5f);

    // T-1-A 过渡数据：空 data 必须可加载为默认值，而不�?DataBad�?
    // 先移�?scratch 内的 revision，让 OpenProject �?legacy scene 路径�?
    {
        std::error_code ec;
        std::filesystem::remove_all(".engine-content", ec);
        ASSERT_FALSE(ec) << ec.message();
    }
    WriteScratchScript("assets/gp01/T1BEmpty.scene",
        std::string("{\n")
        + "  \"format\": \"engine.scene\", \"version\": 1,\n"
        + "  \"entities\": [ { \"name\": \"Legacy\", \"position\": [0,0,0],\n"
        + "     \"components\": [ { \"type\": \"RigidBody\", \"data\": {} } ] } ]\n"
        + "}\n");
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest,
                                        "assets/gp01/T1BEmpty.scene"), 1);
    const int32_t legacyIdx = FindEntityIndexByName(m_Session, "Legacy");
    ASSERT_GE(legacyIdx, 0);
    EXPECT_EQ(EditorSession_HasComponent(m_Session, legacyIdx, "RigidBody"), 1);

    EXPECT_GT(EditorSession_GetComponentProperty(m_Session, legacyIdx, "RigidBody",
                                                 "motionType", v, sizeof(v)), 0);
    EXPECT_STREQ(v, "Dynamic");
    EXPECT_GT(EditorSession_GetComponentProperty(m_Session, legacyIdx, "RigidBody",
                                                 "linearDamping", v, sizeof(v)), 0);
    EXPECT_NEAR(std::stof(v), 0.0f, 1e-6f);
    EXPECT_GT(EditorSession_GetComponentProperty(m_Session, legacyIdx, "RigidBody",
                                                 "angularDamping", v, sizeof(v)), 0);
    EXPECT_NEAR(std::stof(v), 0.0f, 1e-6f);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, T1CPlayStartsAndStopsPhysicsRuntime) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t idx = EditorSession_CreateEntity(m_Session, "PhysBody");
    ASSERT_GE(idx, 0);
    const float position[3] = {0.0f, 3.0f, 0.0f};
    ASSERT_EQ(EditorSession_SetEntityPosition(m_Session, idx, position), 0);

    ASSERT_EQ(EditorSession_AddComponent(m_Session, idx, "Collider"), 0);
    ASSERT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "shape", "Box"), 0);
    ASSERT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "halfX", "0.5"), 0);
    ASSERT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                 "halfY", "0.5"), 0);
    ASSERT_EQ(EditorSession_AddComponent(m_Session, idx, "RigidBody"), 0);
    ASSERT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "RigidBody",
                                                 "motionType", "Dynamic"), 0);

    ASSERT_EQ(EditorSession_Play(m_Session, -1), 1);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);
    for (int i = 0; i < 5; ++i) {
        EditorSession_RuntimeTick(m_Session, 1.0f / 60.0f);
    }
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);

    EditorSession_Stop(m_Session);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    EXPECT_EQ(EditorSession_Play(m_Session, -1), 1);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 1);
    EditorSession_Stop(m_Session);

    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

TEST_F(EditorBridgeTest, T1FEndToEndPhysicsSaveReopenPlayStopReplay) {
    const std::string oldcwd = MakeScratchFacing();
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);

    auto makeBoxEntity = [&](const char* name, float x, float y,
                             float halfX, float halfY) {
        const int32_t idx = EditorSession_CreateEntity(m_Session, name);
        EXPECT_GE(idx, 0);
        const float pos[3] = {x, y, 0.0f};
        EXPECT_EQ(EditorSession_SetEntityPosition(m_Session, idx, pos), 0);
        EXPECT_EQ(EditorSession_AddComponent(m_Session, idx, "Collider"), 0);
        EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                     "shape", "Box"), 0);
        EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                     "halfX", std::to_string(halfX).c_str()), 0);
        EXPECT_EQ(EditorSession_SetComponentProperty(m_Session, idx, "Collider",
                                                     "halfY", std::to_string(halfY).c_str()), 0);
        return idx;
    };

    const int32_t groundIdx = makeBoxEntity("T1F_Ground", 0.0f, 0.0f, 5.0f, 0.5f);
    const int32_t bodyIdx = makeBoxEntity("T1F_Body", 0.0f, 3.0f, 0.5f, 0.5f);
    ASSERT_EQ(EditorSession_AddComponent(m_Session, bodyIdx, "RigidBody"), 0);
    ASSERT_EQ(EditorSession_SetComponentProperty(m_Session, bodyIdx, "RigidBody",
                                                 "motionType", "Dynamic"), 0);
    ASSERT_EQ(EditorSession_SaveProject(m_Session), 1);

    WriteScratchScript("assets/gp01/t1f_physics.lua",
        "_PERSIST = _PERSIST or {}\n"
        "function OnUpdate(dt)\n"
        "  _PERSIST.updates = (_PERSIST.updates or 0) + 1\n"
        "  local h = Engine.entity.find('T1F_Body')\n"
        "  _PERSIST.found = h and 1 or 0\n"
        "  if h then\n"
        "    local x, y, z = Engine.transform.get_position(h)\n"
        "    _PERSIST.y_milli = math.floor(y * 1000.0)\n"
        "    if _PERSIST.updates == 90 then\n"
        "      local r = Engine.component.get(h, 'RigidBody')\n"
        "      assert(r)\n"
        "      assert(Engine.component.set_string(r, 'motionType', 'Static'))\n"
        "      _PERSIST.phase = 2\n"
        "    end\n"
        "  end\n"
        "end\n");
    const int32_t importedScript = EditorSession_ImportAsset(
        m_Session, "assets/gp01/t1f_physics.lua", 1);
    ASSERT_GE(importedScript, 0);
    ASSERT_EQ(EditorSession_SaveProject(m_Session), 1);

    // 冷启动：重新打开 revision，实体与脚本资产仍在�?
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t reloadedBody = FindEntityIndexByName(m_Session, "T1F_Body");
    ASSERT_GE(reloadedBody, 0);
    char v[128] = {};
    ASSERT_GT(EditorSession_GetComponentProperty(m_Session, reloadedBody, "RigidBody",
                                                 "motionType", v, sizeof(v)), 0);
    EXPECT_STREQ(v, "Dynamic");

    int scriptIdx = -1;
    for (int32_t i = 0; i < EditorSession_GetAssetCount(m_Session); ++i) {
        char path[512] = {};
        if (EditorSession_GetAssetPath(m_Session, i, path, sizeof(path)) <= 0) continue;
        if (std::strstr(path, "t1f_physics.lua")) { scriptIdx = i; break; }
    }
    ASSERT_GE(scriptIdx, 0) << "script asset must survive the cold reopen";

    ASSERT_EQ(EditorSession_Play(m_Session, scriptIdx), 1);
    for (int i = 0; i < 60; ++i) EditorSession_RuntimeTick(m_Session, 1.0f / 60.0f);
    const int32_t yMid = EditorSession_RuntimePersistInt(m_Session, "y_milli", -1);
    EXPECT_EQ(EditorSession_RuntimePersistInt(m_Session, "found", 0), 1);
    EXPECT_EQ(EditorSession_RuntimePersistInt(m_Session, "updates", 0), 60);
    EXPECT_GT(yMid, 500) << "dynamic body must not fall through the ground";
    EXPECT_LT(yMid, 3000) << "dynamic body must actually move before stopping";

    for (int i = 0; i < 35; ++i) EditorSession_RuntimeTick(m_Session, 1.0f / 60.0f);
    EXPECT_EQ(EditorSession_RuntimePersistInt(m_Session, "phase", 0), 2)
        << "Lua must write motionType=Static at update 90";
    const int32_t yStatic = EditorSession_RuntimePersistInt(m_Session, "y_milli", -1);
    for (int i = 0; i < 30; ++i) EditorSession_RuntimeTick(m_Session, 1.0f / 60.0f);
    EXPECT_EQ(EditorSession_RuntimePersistInt(m_Session, "y_milli", -1), yStatic)
        << "Static body must stop moving after the Lua write";

    EditorSession_Stop(m_Session);
    EXPECT_EQ(EditorSession_IsPlaying(m_Session), 0);
    float editPos[3] = {};
    ASSERT_EQ(EditorSession_GetEntityPosition(m_Session, reloadedBody, editPos), 0);
    EXPECT_NEAR(editPos[1], 3.0f, 1e-5f) << "runtime physics must not mutate edit state";

    ASSERT_EQ(EditorSession_SaveProject(m_Session), 1);
    ASSERT_EQ(EditorSession_OpenProject(m_Session, kManifest, kScene), 1);
    const int32_t savedBody = FindEntityIndexByName(m_Session, "T1F_Body");
    ASSERT_GE(savedBody, 0);
    ASSERT_EQ(EditorSession_GetEntityPosition(m_Session, savedBody, editPos), 0);
    EXPECT_NEAR(editPos[1], 3.0f, 1e-5f);
    ASSERT_GT(EditorSession_GetComponentProperty(m_Session, savedBody, "RigidBody",
                                                 "motionType", v, sizeof(v)), 0);
    EXPECT_STREQ(v, "Dynamic");

    // 再次 Play：新的运行时从编辑态重建，不得复用上次 body 句柄�?
    ASSERT_EQ(EditorSession_Play(m_Session, scriptIdx), 1);
    for (int i = 0; i < 30; ++i) EditorSession_RuntimeTick(m_Session, 1.0f / 60.0f);
    EXPECT_LT(EditorSession_RuntimePersistInt(m_Session, "y_milli", -1), 3000);
    EditorSession_Stop(m_Session);

    (void)groundIdx;
    (void)oldcwd;
    std::filesystem::current_path(oldcwd);
}

    // ================================================================
    // HRC-3 P1（V1-a）：production scene render �?native contract test
    //
    // 证明两件事（缺一不可）：
    //   1. production render 路径**真的执行�?*，且画的�?session 的真�?renderable�?
    //   2. presentation target 的像�?*确定性地**不同�?clear-only 帧�?
    //
    // 语义纪律（见 A3→HRC-3 契约）：
    // - "像素 �?clear color" 只有�?*前置条件成立**时才是场景内容证据：fixture 必须�?
    //   至少一个真�?SpriteComponent，且 production render 是唯一能产出该帧的路径�?
    //   前置不成立时�?"insufficient scene content" 失败�?*不制造通过**�?
    // - 64×64 探针 FBO（G2P-01）与 presentation target 完全独立，本测试不碰探针语义�?
    // ================================================================
    // HRC-3 P1：production render · 验收�?*已激�?*，P1 CLOSED�?
    // 历史：B1 �?合法 draw 却不产生任何片元"，根因是 presentation FBO �?
    // Clear() 内部 Unbind 导致渲染画进默认帧缓冲；B2 为跨 host 拆除顺序 +
    // DirtyStateContract �?CWD 泄漏（测试隔离缺陷）。二者均已修复并验证�?
    // 门控 kEnableProductionSceneRender 现为 true，详�?
    // docs/Editor-Avalonia-HRC3-P1-Investigation-Report.md�?
    // 不允许用 clear-only �?/ default quad / 合成图案伪�?scene proof�?
    TEST(EngineHostAbiTest, ProductionSceneFrameRendersSessionContent) {
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        auto result = RuntimeResult{};
        EngineHostHandle handle = EngineHost_Create(&result);
        ASSERT_NE(handle, nullptr);
        auto* host = static_cast<editor_bridge::EngineHost*>(handle);
        // RuntimeResult 不带诊断字符串（诊断�?EngineHost_GetLastDiagnostic 独立缓冲）�?
        char diagnostic[256] = {};
        const auto lastDiagnostic = [&]() {
            EngineHost_GetLastDiagnostic(handle, diagnostic, sizeof(diagnostic));
            return std::string(diagnostic);
        };

        // presentation target 的尺寸来�?capi.h 单一来源（D4 已后�?�?固定尺寸）�?
        EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_WIDTH);
        EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_HEIGHT);

        // 未打开 project 时不渲染任何内容（不是失败，也不�?渲染了空�?）�?
        EXPECT_EQ(host->LastProductionRenderableCount(), 0u);

        ASSERT_EQ(EngineHost_OpenProject(handle,
                                         "assets/gp01/manifest.json",
                                         "assets/gp01/Main.scene",
                                         &result), 0)
            << "gp01 open failed: " << lastDiagnostic();
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0)
            << "first frame failed: " << lastDiagnostic();
    // HRC-3 P1（激活时修正的用例期望缺陷）：本用例不进�?play，按 HRC-2 冻结�?frame 契约�?
    // 帧状态是 SKIPPED_NOT_PLAYING�?）而不�?SUCCESS�?）——两者都�?*非失�?*状态�?
    // 原断言 `== SUCCESS` �?未在播放"误当成失败。此处只断言"不是失败"�?
    // 不改�?HRC-2 的状态语义；"渲染未退化为 clear-only"由下面的 renderables>0 与像素断言承担�?
    EXPECT_TRUE(result.status == ENGINE_HOST_STATUS_SUCCESS ||
                result.status == ENGINE_HOST_STATUS_SKIPPED_NOT_PLAYING)
        << "production render must not degrade into a failure-free clear-only frame; status="
        << result.status;

        // ── 前置条件：fixture 必须真的有可渲染内容 ──
        const uint32_t renderables = host->LastProductionRenderableCount();
        ASSERT_GT(renderables, 0u)
            << "insufficient scene content: gp01 produced 0 renderables, so a "
               "pixel-difference assertion would be meaningless";

        // �?pump 一帧，�?presentation target 一定有稳定内容�?
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0)
            << "second frame failed: " << lastDiagnostic();
        EXPECT_GT(host->LastProductionRenderableCount(), 0u);

        // ── 像素证据：目标帧必须不是"只有 clear color"的帧 ──
        std::vector<uint8_t> pixels;
        const int32_t readBytes = host->ReadPresentationPixels(pixels);
        const size_t expectedBytes = static_cast<size_t>(host->PresentationTargetWidth()) *
                                     static_cast<size_t>(host->PresentationTargetHeight()) * 4u;
        ASSERT_EQ(static_cast<size_t>(readBytes), expectedBytes)
            << "presentation readback returned " << readBytes << " bytes (expected "
            << expectedBytes << ")";
        ASSERT_FALSE(pixels.empty());

        // production render 之前我们�?target 清成 (0.05, 0.05, 0.07, 1.0)�?
        // 统计"既不�?clear color 也不是纯�?的像素数量：真实 sprite 帧必须有�?
        const uint8_t clearR = 13, clearG = 13, clearB = 18;   // 0.05/0.05/0.07 �?13/13/18
        size_t contentPixels = 0;
        std::map<uint32_t, size_t> histogram;   // 颜色 �?像素数（诊断用）
        for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
            const int r = pixels[i], g = pixels[i + 1], b = pixels[i + 2];
            const uint32_t key = (static_cast<uint32_t>(r) << 16) |
                                 (static_cast<uint32_t>(g) << 8) |
                                 static_cast<uint32_t>(b);
            ++histogram[key];
            const bool isClear = std::abs(r - clearR) <= 2 && std::abs(g - clearG) <= 2 &&
                                 std::abs(b - clearB) <= 2;
            const bool isBlack = r <= 2 && g <= 2 && b <= 2;
            if (!isClear && !isBlack) ++contentPixels;
        }
        // 诊断：把出现最多的几种颜色写进失败信息，避�?0 像素"无从判断�?
        std::string histogramText;
        {
            std::vector<std::pair<size_t, uint32_t>> top;   // (count, color)
            for (const auto& entry : histogram) top.emplace_back(entry.second, entry.first);
            std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) {
                return a.first > b.first;
            });
            for (size_t i = 0; i < top.size() && i < 6; ++i) {
                char buf[16];
                std::snprintf(buf, sizeof(buf), "%06X", top[i].second);
                histogramText += std::string(" #") + buf + "=" + std::to_string(top[i].first);
            }
        }
        // 阈值取"确定但不为零"：清屏帧恒为 0，任何真实绘制都远大于此�?
        EXPECT_GT(contentPixels, static_cast<size_t>(1000))
            << "presentation frame carries no scene content (" << contentPixels
            << " non-background pixels) �?clear-only success is not acceptable (P1-H5). "
            << "renderables=" << renderables << " top colors:" << histogramText;

        // determinism：同一状态再读一次，内容像素数必须完全一致（�?flaky）�?
        std::vector<uint8_t> pixelsAgain;
        ASSERT_GT(host->ReadPresentationPixels(pixelsAgain), 0);
        EXPECT_EQ(pixelsAgain, pixels) << "presentation readback is not deterministic";

        EngineHost_Destroy(handle);
    }

    // ================================================================
    // HRC-3 P2：Atomic Frame Fetch / ABI v1.2（native contract 层）
    //
    // 分层：本文件只证�?**native** 契约�?
    // managed mirror / viewport UI gate 属于后续层，不在此混合�?
    // ================================================================

    TEST(EngineHostAbiTest, P2AbiVersionIncrementIsAdditiveOnly) {
        // 版本演进：v1.2 �?P2 fetch op；v1.3 �?PICK；v1.4 reserved->entity_index�?
        // v1.5 �?SET_VIEWPORT_SIZE 并把容量常量拆成"默认/最�?�?
        // v1.6（M1-A）追�?RootedOpen 导出�?
        // v1.7（M1-E）追�?EditorSession_ReattachAsset 导出�?
        // v1.8（M1-F）追加测试专用故障注入钩子；
        // v1.9（T-6-B）追�?EngineHost_PollEngineLogs 与自然对齐日�?POD�?
        // 均不新增 op、不改既有结构体与取值。始�?append-only�?
        EXPECT_EQ(ENGINE_HOST_ABI_VERSION, ((1 << 16) | 65));
        EXPECT_EQ(ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 28);
        EXPECT_EQ(ENGINE_HOST_OP_PICK, 29);
        EXPECT_EQ(ENGINE_HOST_OP_SET_VIEWPORT_SIZE, 30);
        EXPECT_EQ(ENGINE_HOST_OP_SET_CAMERA_INPUT, 31);
        EXPECT_EQ(ENGINE_HOST_OP_GET_ASSET_STATUS, 32);
        EXPECT_EQ(ENGINE_HOST_OP_GET_MATERIAL_JSON, 33);
        EXPECT_EQ(ENGINE_HOST_OP_UPDATE_MATERIAL, 34);
        EXPECT_EQ(ENGINE_HOST_OP_GET_ASSET_DEPENDENCIES, 35);
        EXPECT_EQ(ENGINE_HOST_OP_REIMPORT_ASSET, 36);
        EXPECT_EQ(ENGINE_HOST_OP_CREATE_PREFAB_FROM_ENTITY, 60);
        EXPECT_EQ(ENGINE_HOST_OP_INSTANTIATE_PREFAB, 61);
        EXPECT_EQ(ENGINE_HOST_OP_GET_LAST_INSTANTIATED_ENTITY_ID, 62);
        EXPECT_EQ(ENGINE_HOST_OP_GET_PREFAB_INSTANCE_JSON, 63);
        EXPECT_EQ(ENGINE_HOST_OP_REVERT_OVERRIDE, 64);
        EXPECT_EQ(ENGINE_HOST_OP_APPLY_PREFAB_OVERRIDES, 65);
        EXPECT_EQ(ENGINE_HOST_OP_GET_PREFAB_RECONCILIATION_STATUS, 66);
        EXPECT_EQ(ENGINE_HOST_OP_PREVIEW_PREFAB_RECONCILIATION, 67);
        EXPECT_EQ(ENGINE_HOST_OP_APPLY_PREFAB_RECONCILIATION, 68);
        EXPECT_EQ(ENGINE_HOST_OP_RESOLVE_RECONCILIATION_CONFLICT, 69);
        EXPECT_EQ(ENGINE_HOST_OP_GET_COMPONENT_COUNT_BY_ID, 70);
        EXPECT_EQ(ENGINE_HOST_OP_GET_COMPONENT_TYPE_AT_BY_ID, 71);
        EXPECT_EQ(ENGINE_HOST_OP_GET_COMPONENT_PROPERTY_BY_ID, 72);
        EXPECT_EQ(ENGINE_HOST_OP_SET_COMPONENT_PROPERTY_BY_ID, 73);
        EXPECT_EQ(ENGINE_HOST_OP_MOVE_ENTITY_SIBLING, 74);
        EXPECT_EQ(ENGINE_HOST_OP_SET_VIEWPORT_GRID, 76);
        EXPECT_EQ(ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS, 77);
        EXPECT_EQ(ENGINE_HOST_OP_SET_VIEW_MODE, 78);
        EXPECT_EQ(ENGINE_HOST_OP_GET_VIEW_MODE, 79);
        EXPECT_EQ(ENGINE_HOST_OP_GET_DRAW_CALLS, 80);
        EXPECT_EQ(ENGINE_HOST_OP_SET_FLY_SPEED, 81);
        EXPECT_EQ(ENGINE_HOST_OP_GET_FLY_SPEED, 82);
        EXPECT_EQ(ENGINE_HOST_OP_APPLY_SCENE_PROJECTION, 83);
        EXPECT_EQ(ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA, 84);
        EXPECT_EQ(ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE, 85);
        EXPECT_EQ(ENGINE_HOST_OP_SET_GAME_VIEW, 86);
        EXPECT_EQ(ENGINE_HOST_OP_GET_GAME_VIEW_FRAME, 87);
        EXPECT_EQ(ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA, 88);
        EXPECT_EQ(ENGINE_HOST_OP_GET_TRANSPORT_STATE, 89);
        EXPECT_EQ(ENGINE_HOST_OP_SET_PRESENTATION_SURFACE, 90);
        EXPECT_EQ(ENGINE_HOST_OP_GET_PRESENTATION_SURFACE_STATE, 91);
        EXPECT_EQ(ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE, 92);
        EXPECT_EQ(ENGINE_HOST_OP_SET_VIEWPORT_SSAO, 93);
        EXPECT_EQ(ENGINE_HOST_OP_GET_RENDER_STATS, 94);
        EXPECT_EQ(ENGINE_HOST_OP_GET_ENVIRONMENT_STATE, 95);
        EXPECT_EQ(ENGINE_HOST_OP_SET_ENVIRONMENT_ENABLED, 96);
        EXPECT_EQ(ENGINE_HOST_OP_GET_SKINNING_BONES, 97);
        EXPECT_EQ(ENGINE_HOST_OP_SET_WEIGHT_BONE, 98);
        EXPECT_EQ(ENGINE_HOST_OP_SET_ENVIRONMENT_SOURCE, 99);
        EXPECT_EQ(ENGINE_HOST_OP_GET_MATERIAL_PREVIEW, 100);
        EXPECT_EQ(ENGINE_HOST_OP_BAKE_LIGHT_PROBE, 101);
        EXPECT_EQ(ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE, 102);
        EXPECT_EQ(ENGINE_HOST_OP_BAKE_NAVMESH, 103);
        EXPECT_EQ(ENGINE_HOST_OP_FIND_NAVMESH_PATH, 104);
        EXPECT_EQ(ENGINE_HOST_OP_GET_NAVMESH_PATH, 105);
        EXPECT_EQ(ENGINE_HOST_OP_GET_NAVMESH_STATE, 106);
        EXPECT_EQ(ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT, 107);
        EXPECT_EQ(ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT, 108);
        EXPECT_EQ(ENGINE_HOST_OP_SET_ANIMATION_TRANSPORT, 117);
        EXPECT_EQ(ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE, 118);
        EXPECT_EQ(ENGINE_HOST_OP_GET_ANIMATION_CLIPS, 119);
        EXPECT_EQ(ENGINE_HOST_OP_SET_ANIMATION_CLIP, 120);
        EXPECT_EQ(ENGINE_HOST_OP_SET_MESH_VERTEX_POSITIONS, 121);
        EXPECT_EQ(ENGINE_HOST_OP_DELETE_MESH_FACES, 122);
        EXPECT_EQ(ENGINE_HOST_OP_DELETE_MESH_VERTICES, 123);
        EXPECT_EQ(ENGINE_HOST_OP_EXTRUDE_MESH_FACES, 124);
        EXPECT_EQ(ENGINE_HOST_OP_SAVE_MESH_ASSET, 125);
        EXPECT_EQ(ENGINE_HOST_OP_REPLACE_MESH_GEOMETRY, 126);
        EXPECT_EQ(ENGINE_HOST_OP_SPLIT_MESH_EDGES, 127);
        EXPECT_EQ(ENGINE_HOST_OP_SET_CUSTOM_GIZMO, 128);
        EXPECT_EQ(ENGINE_HOST_OP_COUNT,
                  ENGINE_HOST_OP_SET_CUSTOM_GIZMO + 1);
        EXPECT_EQ(ENGINE_HOST_OP_COUNT, 129);
        // 既有 status 取值不变，新值是追加
        EXPECT_EQ(ENGINE_HOST_STATUS_EDIT_ACCEPTED, 10);
        EXPECT_EQ(ENGINE_HOST_STATUS_NO_NEW_FRAME, 11);
        EXPECT_EQ(ENGINE_HOST_STATUS_PICK_BUSY, 12);
        // RuntimeResult 仍是 76B（ABI increment 不得改结构体�?
        EXPECT_EQ(sizeof(RuntimeResult), 76u);
        // Slice E：容量按**最大尺�?*计算（默认尺寸仍�?800x600）�?
        EXPECT_EQ(ENGINE_HOST_FRAME_PACKET_HEADER_BYTES, 16);
        EXPECT_EQ(ENGINE_HOST_PRESENTATION_WIDTH, 800);
        EXPECT_EQ(ENGINE_HOST_PRESENTATION_HEIGHT, 600);
        EXPECT_EQ(ENGINE_HOST_PRESENTATION_MAX_WIDTH, 3840);
        EXPECT_EQ(ENGINE_HOST_PRESENTATION_MAX_HEIGHT, 2160);
        EXPECT_EQ(ENGINE_HOST_FRAME_PACKET_MAX_BYTES,
                  16 + ENGINE_HOST_PRESENTATION_MAX_WIDTH * ENGINE_HOST_PRESENTATION_MAX_HEIGHT * 4);
        // `..._BYTES` �?v1.5 起是**最大容�?*的别名�?
        EXPECT_EQ(ENGINE_HOST_FRAME_PACKET_BYTES, ENGINE_HOST_FRAME_PACKET_MAX_BYTES);
        // 单帧所需字节数随尺寸变化（默认尺寸仍是原来的 1,920,016）�?
        EXPECT_EQ(ENGINE_HOST_FRAME_PACKET_BYTES_FOR(800, 600), 1920016);
    }

    TEST(EngineHostAbiTest, P2FrameFetchIsAtomicAndSignalsNoNewFrame) {
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        auto result = RuntimeResult{};
        EngineHostHandle handle = EngineHost_Create(&result);
        ASSERT_NE(handle, nullptr);

        // -- Fetch-only 边界：Dispatch 必须拒绝 --
        {
            auto bad = RuntimeResult{};
            EXPECT_EQ(EngineHost_Dispatch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME, 0, 0,
                                           nullptr, nullptr, nullptr, nullptr, &bad),
                      -1);
            EXPECT_EQ(bad.status, ENGINE_HOST_STATUS_INVALID_STATE);
        }

        // -- 未开项目（因此还没有任何帧）：同样必须是明确�?没有新帧"，而不是失败，
        //    而且一个字节都不能写。fetch 本身不是错误，只是此刻不存在可交出的新帧�?
        {
            std::vector<uint8_t> noFrame(ENGINE_HOST_FRAME_PACKET_BYTES, 0xCD);
            auto r = RuntimeResult{};
            const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                0, nullptr, nullptr, nullptr,
                                                noFrame.data(),
                                                static_cast<int32_t>(noFrame.size()), &r);
            EXPECT_EQ(rc, 0);
            EXPECT_EQ(r.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);
            for (size_t i = 0; i < noFrame.size(); ++i) {
                ASSERT_EQ(noFrame[i], 0xCD) << "no frame yet must not write packet byte " << i;
            }
        }

        ASSERT_EQ(EngineHost_OpenProject(handle, "assets/gp01/manifest.json",
                                         "assets/gp01/Main.scene", &result), 0);

        // -- 开项目但还没有任何帧：明确"没有新帧"，且不写任何字节 --
        std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_BYTES, 0xCD);
        {
            auto r = RuntimeResult{};
            const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                0, nullptr, nullptr, nullptr,
                                                packet.data(),
                                                static_cast<int32_t>(packet.size()), &r);
            EXPECT_EQ(rc, 0);
            EXPECT_EQ(r.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);
            for (size_t i = 0; i < packet.size(); ++i) {
                ASSERT_EQ(packet[i], 0xCD) << "no-new-frame must not write packet byte " << i;
            }
        }

        // -- 容量不足必须被拒（外层最小容量 = header；见 12b9f2c6）--
        {
            std::vector<uint8_t> tiny(ENGINE_HOST_FRAME_PACKET_HEADER_BYTES - 1);
            auto r = RuntimeResult{};
            EXPECT_EQ(EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                       0, nullptr, nullptr, nullptr,
                                       tiny.data(), static_cast<int32_t>(tiny.size()), &r),
                      -1);
            EXPECT_EQ(r.status, ENGINE_HOST_STATUS_INVALID_STATE);
        }

        // -- 泵一帧后：有新帧，packet 原子取到 frame_id + 像素 --
        auto frameResult = RuntimeResult{};
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &frameResult), 0);
        uint64_t firstFrameId = 0;
        {
            std::fill(packet.begin(), packet.end(), 0xCD);
            auto r = RuntimeResult{};
            const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                0, nullptr, nullptr, nullptr,
                                                packet.data(),
                                                static_cast<int32_t>(packet.size()), &r);
            // v1.5：Fetch 返回的是**该帧实际字节�?*（header 里的尺寸），
            // 而不是最大容量。调用方按最大容量分配、按返回字节数使用�?
            ASSERT_EQ(rc, ENGINE_HOST_FRAME_PACKET_BYTES_FOR(ENGINE_HOST_PRESENTATION_WIDTH,
                                                          ENGINE_HOST_PRESENTATION_HEIGHT));
            ASSERT_EQ(r.status, ENGINE_HOST_STATUS_SUCCESS);

            int32_t w = 0, h = 0;
            uint64_t frameId = 0;
            std::memcpy(&w, packet.data() + 0, sizeof(int32_t));
            std::memcpy(&h, packet.data() + 4, sizeof(int32_t));
            std::memcpy(&frameId, packet.data() + 8, sizeof(uint64_t));
            EXPECT_EQ(w, ENGINE_HOST_PRESENTATION_WIDTH);
            EXPECT_EQ(h, ENGINE_HOST_PRESENTATION_HEIGHT);
            EXPECT_GT(frameId, 0u) << "frame_id must correspond to a completed frame";
            // 原子性：packet �?frame_id 必须等于本次 runtime 记录�?frame_id
            EXPECT_EQ(frameId, frameResult.frame_id);
            firstFrameId = frameId;

            // 像素必须是真�?scene 内容（P1 已证明的 800x600 presentation FBO�?
            int32_t nonClear = 0;
            for (size_t i = ENGINE_HOST_FRAME_PACKET_HEADER_BYTES; i + 3 < packet.size(); i += 4) {
                const int rr = packet[i], gg = packet[i + 1], bb = packet[i + 2];
                const bool isClear = std::abs(rr - 13) <= 2 && std::abs(gg - 13) <= 2 &&
                                     std::abs(bb - 18) <= 2;
                if (!isClear) ++nonClear;
            }
            EXPECT_GT(nonClear, 0) << "frame packet must carry real rendered scene content";
        }

        // -- 不再泵帧：明�?没有新帧"，不静默重发旧像�?--
        {
            std::fill(packet.begin(), packet.end(), 0xCD);
            auto r = RuntimeResult{};
            const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                0, nullptr, nullptr, nullptr,
                                                packet.data(),
                                                static_cast<int32_t>(packet.size()), &r);
            EXPECT_EQ(rc, 0);
            EXPECT_EQ(r.status, ENGINE_HOST_STATUS_NO_NEW_FRAME);
            for (size_t i = 0; i < packet.size(); ++i) {
                ASSERT_EQ(packet[i], 0xCD) << "no-new-frame must not reuse the previous packet";
            }
        }

        // -- 再泵一帧：又有新帧，且 frame_id 前进 --
        {
            auto fr2 = RuntimeResult{};
            ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &fr2), 0);
            std::fill(packet.begin(), packet.end(), 0xCD);
            auto r = RuntimeResult{};
            const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                0, nullptr, nullptr, nullptr,
                                                packet.data(),
                                                static_cast<int32_t>(packet.size()), &r);
            // v1.5：Fetch 返回的是**该帧实际字节�?*（header 里的尺寸），
            // 而不是最大容量。调用方按最大容量分配、按返回字节数使用�?
            ASSERT_EQ(rc, ENGINE_HOST_FRAME_PACKET_BYTES_FOR(ENGINE_HOST_PRESENTATION_WIDTH,
                                                          ENGINE_HOST_PRESENTATION_HEIGHT));
            ASSERT_EQ(r.status, ENGINE_HOST_STATUS_SUCCESS);
            uint64_t frameId = 0;
            std::memcpy(&frameId, packet.data() + 8, sizeof(uint64_t));
            EXPECT_EQ(frameId, fr2.frame_id);
            EXPECT_GT(frameId, firstFrameId);
        }

        EngineHost_Destroy(handle);
    }

    // HRC-3 P1.5：宿主上报的视口尺寸必须驱动 presentation target。
    //
    // 单独成用例而不是并进上面那个：那个用例的"未打开 project 时不渲染"断言要求
    // host 尚未打开场景，任何提前 OpenProject 的插入都会让它误报失败，而它的像素
    // 证据是被当作冻结证据对待的，不该为一个新特性挪动。
    TEST(EngineHostAbiTest, PresentationTargetFollowsTheHostViewport) {
        ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
        auto result = RuntimeResult{};
        EngineHostHandle handle = EngineHost_Create(&result);
        ASSERT_NE(handle, nullptr);
        auto* host = static_cast<editor_bridge::EngineHost*>(handle);
        char diagnostic[256] = {};
        const auto lastDiagnostic = [&]() {
            EngineHost_GetLastDiagnostic(handle, diagnostic, sizeof(diagnostic));
            return std::string(diagnostic);
        };

        // bootstrap 用编译期常量作为**初始值**。
        EXPECT_EQ(host->PresentationTargetWidth(), ENGINE_HOST_PRESENTATION_WIDTH);
        EXPECT_EQ(host->PresentationTargetHeight(), ENGINE_HOST_PRESENTATION_HEIGHT);

        ASSERT_EQ(EngineHost_OpenProject(handle,
                                         "assets/gp01/manifest.json",
                                         "assets/gp01/Main.scene",
                                         &result), 0)
            << "gp01 open failed: " << lastDiagnostic();
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0)
            << "baseline frame failed: " << lastDiagnostic();

        auto* hostSession = host->SessionForTesting();
        ASSERT_NE(hostSession, nullptr) << "取不到宿主内部的 runtime session";

        // 换尺寸：呈现目标必须追上去，否则画面会画进上一尺寸的 attachment。
        constexpr int32_t kNewWidth = 1024;
        constexpr int32_t kNewHeight = 768;
        EditorSession_SetViewportSize(hostSession, kNewWidth, kNewHeight);
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0)
            << "frame after viewport resize failed: " << lastDiagnostic();
        EXPECT_EQ(host->PresentationTargetWidth(), kNewWidth)
            << "呈现目标没有追上宿主上报的视口宽度";
        EXPECT_EQ(host->PresentationTargetHeight(), kNewHeight)
            << "呈现目标没有追上宿主上报的视口高度";

        // 重复上报同一尺寸：去重不得把真变化也吃掉。
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);
        EXPECT_EQ(host->PresentationTargetWidth(), kNewWidth);

        // 零尺寸（最小化）：不得把目标清成 0，否则还原后无法重建。
        EditorSession_SetViewportSize(hostSession, 0, 0);
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);
        EXPECT_EQ(host->PresentationTargetWidth(), kNewWidth)
            << "最小化把呈现目标清成了 0 —— 还原后无法重建";
        EXPECT_EQ(host->PresentationTargetHeight(), kNewHeight);

        // 还原：换一个尺寸必须能重建回来。
        EditorSession_SetViewportSize(hostSession, 1280, 720);
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);
        EXPECT_EQ(host->PresentationTargetWidth(), 1280)
            << "最小化之后无法恢复 —— 策略卡在拒绝态";
        EXPECT_EQ(host->PresentationTargetHeight(), 720);

        // 极端比例不得除零或产出非法尺寸。
        EditorSession_SetViewportSize(hostSession, 4096, 1);
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);
        EXPECT_EQ(host->PresentationTargetWidth(), 4096);
        EXPECT_EQ(host->PresentationTargetHeight(), 1);

        // P1.3：fetch 必须能取回非默认尺寸的帧，且 header 携带运行时尺寸。
        // 这是旧代码完全做不到的事 —— 它会以"尺寸不匹配编译期常量"拒绝。
        EditorSession_SetViewportSize(hostSession, 640, 480);
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);
        EXPECT_EQ(host->PresentationTargetWidth(), 640);
        EXPECT_EQ(host->PresentationTargetHeight(), 480);

        std::vector<uint8_t> smallPacket(640 * 480 * 4 + 16, 0xCD);
        auto fetchResult = RuntimeResult{};
        const int32_t fetchRc = EngineHost_Fetch(handle,
                                                 ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                 0, nullptr, nullptr, nullptr,
                                                 smallPacket.data(),
                                                 static_cast<int32_t>(smallPacket.size()),
                                                 &fetchResult);
        ASSERT_EQ(fetchRc, 640 * 480 * 4 + 16)
            << "fetch 应返回运行时尺寸的容量，而非编译期常量";
        ASSERT_EQ(fetchResult.status, ENGINE_HOST_STATUS_SUCCESS);

        int32_t fw = 0, fh = 0;
        std::memcpy(&fw, smallPacket.data() + 0, sizeof(int32_t));
        std::memcpy(&fh, smallPacket.data() + 4, sizeof(int32_t));
        EXPECT_EQ(fw, 640) << "packet header 必须携带运行时宽度";
        EXPECT_EQ(fh, 480) << "packet header 必须携带运行时高度";

        // 容量不足时必须拒绝，而不是静默截断。
        std::vector<uint8_t> tiny(100);
        auto tinyResult = RuntimeResult{};
        const int32_t tinyRc = EngineHost_Fetch(handle,
                                                 ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                 0, nullptr, nullptr, nullptr,
                                                 tiny.data(),
                                                 static_cast<int32_t>(tiny.size()),
                                                 &tinyResult);
        EXPECT_LT(tinyRc, 0) << "容量不足时 fetch 必须拒绝";

        // P1.3 边界验证 1：capacity < 16（header）必须在提交前被拒绝。
        {
            std::vector<uint8_t> tooSmall(15);
            auto r = RuntimeResult{};
            const int32_t rc = EngineHost_Fetch(handle,
                                                 ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                 0, nullptr, nullptr, nullptr,
                                                 tooSmall.data(),
                                                 static_cast<int32_t>(tooSmall.size()),
                                                 &r);
            EXPECT_LT(rc, 0) << "capacity < header 必须被拒绝";
            EXPECT_EQ(r.status, ENGINE_HOST_STATUS_INVALID_STATE);
        }

        // P1.3 边界验证 4：零尺寸帧不能仅因 header 装得下就成功。
        // 宿主 FBO 尺寸不会变成 0（策略层拒绝），但即使 capacity 只有 header，
        // inner 校验仍要求 width*height*4 字节，因此不会成功。
        {
            std::vector<uint8_t> headerOnly(16);
            auto r = RuntimeResult{};
            const int32_t rc = EngineHost_Fetch(handle,
                                                 ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                                 0, nullptr, nullptr, nullptr,
                                                 headerOnly.data(),
                                                 static_cast<int32_t>(headerOnly.size()),
                                                 &r);
            EXPECT_LT(rc, 0) << "仅 header 大小的 buffer 必须被拒绝";
        }

        // 回到基线尺寸。
        EditorSession_SetViewportSize(hostSession, ENGINE_HOST_PRESENTATION_WIDTH,
                                      ENGINE_HOST_PRESENTATION_HEIGHT);
        ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);

        EngineHost_Destroy(handle);
    }

} // namespace


TEST(EngineHostAbiTest, P4BC54ProductionDebugDrawFrame) {
    ASSERT_EQ(EditorBridge_RegisterMainThread(), 1);
    auto result = RuntimeResult{};
    EngineHostHandle handle = EngineHost_Create(&result);
    ASSERT_NE(handle, nullptr);
    auto* host = static_cast<editor_bridge::EngineHost*>(handle);

    ASSERT_EQ(EngineHost_OpenProject(handle,
                                     "assets/gp01/manifest.json",
                                     "assets/gp01/Main.scene",
                                     &result), 0);

    host->SetProductionDebugDrawCallback(
        [](Engine::Rendering::DebugDraw::DebugDraw& dd) {
            dd.Line(Engine::Vec3{-1.0f, 0.0f, 0.0f},
                    Engine::Vec3{1.0f, 0.0f, 0.0f},
                    Engine::Vec4{1.0f, 0.0f, 0.0f, 1.0f}, 0.0f, false);
        });

    ASSERT_EQ(EngineHost_PumpOneFrame(handle, 0.016f, &result), 0);

    std::vector<uint8_t> packet(ENGINE_HOST_FRAME_PACKET_BYTES, 0xCD);
    const int32_t rc = EngineHost_Fetch(handle, ENGINE_HOST_OP_GET_PRESENTATION_FRAME,
                                        0, nullptr, nullptr, nullptr,
                                        packet.data(),
                                        static_cast<int32_t>(packet.size()), &result);
    ASSERT_GT(rc, 0);

    bool sawRed = false;
    for (size_t i = 0; i + 3 < packet.size(); i += 4) {
        if (packet[i] > 128 && packet[i+1] < 64 && packet[i+2] < 64) { sawRed = true; break; }
    }
    EXPECT_TRUE(sawRed) << "DebugDraw primitive not visible in production frame";

    EngineHost_Destroy(handle);
}
