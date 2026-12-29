cmake_minimum_required(VERSION 3.20)
project(EngineTests LANGUAGES C CXX)

# ── 包含 Google Test ──
# googletest 已在 third_party/googletest 中作为 submodule 添加
add_subdirectory(${CMAKE_SOURCE_DIR}/third_party/googletest
                 ${CMAKE_BINARY_DIR}/googletest
                 EXCLUDE_FROM_ALL)

# 禁用 gtest 的 /W4 警告（MSVC 下过于冗长）
if(MSVC)
    target_compile_options(gtest PRIVATE /wd4996)
    target_compile_options(gtest_main PRIVATE /wd4996)
    target_compile_options(gmock PRIVATE /wd4996)
endif()

# ── 通用链接库 ──
# 所有测试 target 链接 EngineCore 静态库
set(COMMON_LIBS EngineCore GTest::gtest GTest::gmock)

# ── L1: Core 单元测试 ──
add_executable(test_core
    test_core/math/Vector3Test.cpp
    test_core/memory/StackAllocatorTest.cpp
    test_core/time/TimeTest.cpp
    test_core/log/LogRingTest.cpp
    test_core/menu/MenuManagerTest.cpp
    test_core/core/PauseControllerTest.cpp
    test_core/InputBindingsTest.cpp
    test_core/GpuAllocatorFallbackTest.cpp
    test_core/DeferredLightingPassTest.cpp
    test_core/PostProcessPipelineTest.cpp
    test_core/PhysicsDebugDrawAdapterTest.cpp
    test_core/UndoTransformCommandTest.cpp
    test_core/UndoDeleteCommandTest.cpp
    test_core/UndoCreateCommandTest.cpp
    test_core/GPUProfilerHonestyTest.cpp
    test_core/VelocityHistoryTest.cpp
    main.cpp
)
target_link_libraries(test_core PRIVATE ${COMMON_LIBS})
add_test(NAME test_core COMMAND test_core)

# ── L1: ECS 单元测试 ──
add_executable(test_ecs
    test_ecs/EntityManagerTest.cpp
    main.cpp
)
target_link_libraries(test_ecs PRIVATE ${COMMON_LIBS})
add_test(NAME test_ecs COMMAND test_ecs)

# ── L2: 物理集成测试 ──
add_executable(test_physics
    test_physics/CPUSimulatorTest.cpp
    test_physics/GPUPhysicsRingTest.cpp
    test_physics/ColliderBindingTest.cpp
    test_physics/RigidBodyContractTest.cpp
    test_physics/PhysicsRuntime2DTest.cpp
    test_physics/PhysicsRuntime3DTest.cpp
    test_physics/PhysicsComponentSerializeTest.cpp
    main.cpp
)
target_link_libraries(test_physics PRIVATE ${COMMON_LIBS})
add_test(NAME test_physics COMMAND test_physics)

# ── L2: JobSystem 压力测试 ──
add_executable(test_job
    test_job/JobSystemStressTest.cpp
    main.cpp
)
target_link_libraries(test_job PRIVATE ${COMMON_LIBS})
add_test(NAME test_job COMMAND test_job)

# ── L2: 无头 GPU 测试 ──
# 蒙皮像素验证的四个用例在这里（GPUSkinningPixelTest.cpp），用例与断言在
# SkinningPixelCases.cpp 里只写一份；GL 与 Vulkan 各提供一份后端实现。
# Vulkan 后端文件本身用 ENGINE_HAS_VULKAN / ENGINE_HAS_SHADERC 守卫，未编译
# Vulkan 时它只提供一个返回 nullptr 的桩，因此这里无条件列出。
add_executable(test_renderer
    test_renderer/GL46DeviceTest.cpp
    test_renderer/GL46GraphicsTest.cpp
    test_renderer/LightProbeSelectionTest.cpp
    test_renderer/NavMeshMultiLayerTest.cpp
    test_renderer/ExtractSceneProbePixelTest.cpp
    test_renderer/ShadowMappingPixelTest.cpp
    test_renderer/MsaaResolvePixelTest.cpp
    test_renderer/HiZPyramidPixelTest.cpp
    test_renderer/HiZOcclusionPixelTest.cpp
    test_renderer/HiZPacketPixelTest.cpp
    test_renderer/HiZEndToEndPixelTest.cpp
    test_renderer/RenderedModePixelTest.cpp
    test_renderer/FxaaPixelTest.cpp
    test_renderer/SkinnedDrawPixelTest.cpp
    test_renderer/UvTransformBindingTest.cpp
    test_renderer/TransmissionPixelTest.cpp
    test_renderer/SkinnedShadowPixelTest.cpp
    test_renderer/GpuTimestampProfilerTest.cpp
    test_renderer/VulkanComputeTest.cpp
    test_renderer/RenderGraphSG6Test.cpp
    test_renderer/GPUSkinningPixelTest.cpp
    test_renderer/SkinningPixelCases.cpp
    test_renderer/SkinningPixelBackend.cpp
    test_renderer/SkinningPixelBackendGL.cpp
    test_renderer/SkinningPixelBackendVulkan.cpp
    main.cpp
)
target_link_libraries(test_renderer PRIVATE ${COMMON_LIBS} glfw)
target_include_directories(test_renderer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/test_renderer ${CMAKE_CURRENT_SOURCE_DIR}/../engine/src)
add_test(NAME test_renderer COMMAND test_renderer)
# GL 4.6 core context 创建 + compute dispatch + 两次 gl.Finish() 同步，
# 属真实 GPU 工作量（与 test_pick 同档）。此前本 target 是唯一没有
# CTest TIMEOUT 的 GPU target：一旦挂住，默认 `ctest` 会无限等待，
# 只能依赖调用方手动传 --timeout。历史上确实出现过一次 >150s 的
# 超时（当前无法复现，机制未确认），因此这里只补齐基础设施缺口：
# 给一个确定的上界，让挂起被确定性终止并报为 TIMEOUT/FAILED。
# 不加 retry、不加 delay、不改测试逻辑、不改 renderer。
# 上界因此放宽到 300s：新增的 Vulkan 后端会在 lavapipe 上真实光栅化并回读像素，
# 那是 CPU 光栅化的工作量（软件 Vulkan 单帧数十毫秒量级），180s 在慢 runner 上
# 余量不足。
set_tests_properties(test_renderer PROPERTIES TIMEOUT 300)

# ── L2: 脚本 C-ABI 绑定测试 ──
add_executable(test_scripting
    test_scripting/CABIBindingTest.cpp
    test_scripting/ScriptingMVPTest.cpp
    test_scripting/ScriptingGameplayTest.cpp
    main.cpp
)
target_link_libraries(test_scripting PRIVATE ${COMMON_LIBS} EngineAgent)
target_compile_definitions(test_scripting PRIVATE
    NOVA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_executable(test_content
    test_content/ProjectPathTest.cpp
    test_content/ManifestStrictLoadTest.cpp
    test_content/RevisionStoreTest.cpp
    test_content/MeshAssetResolverTest.cpp
    test_content/MeshComponentSerializationTest.cpp
    test_content/SceneCompositionTest.cpp
    test_content/PrefabCaptureTest.cpp
    test_content/PrefabSerializationTest.cpp
    test_content/PrefabOverrideTest.cpp
    test_content/PrefabApplyCandidateTest.cpp
    test_content/PrefabApplyRecordTest.cpp
    test_content/PrefabReconciliationTest.cpp
    test_content/EditorCameraExternalInputTest.cpp
    test_content/RigidBodySerializationTest.cpp
    test_content/ColliderSerializationTest.cpp
    test_content/ContentPipelineTest.cpp
    test_content/Dogfood05Test.cpp
    test_content/Dogfood06Test.cpp
    test_content/Dogfood07Test.cpp
    test_content/Dogfood08Test.cpp
    test_content/Dogfood09Test.cpp
    test_content/VS01Test.cpp
    test_content/ResourceLifecycleTest.cpp
    test_content/DXGoldenGateTest.cpp
    test_content/ShaderCompileRuleTest.cpp
)
target_link_libraries(test_content PRIVATE ${COMMON_LIBS} GTest::gtest_main)
add_test(NAME test_content COMMAND test_content)

# dogfood scene/manifest fixtures are gitignored (*.scene, *.manifest.json).
# A clean checkout must generate them before test_content runs. Reuse the
# engine's AssetBakery generator (same path CI uses) rather than committing
# generated JSON or silently skipping the dogfood cases.
add_dependencies(test_content AssetBakery)
add_test(NAME content_fixture_setup
    COMMAND $<TARGET_FILE:AssetBakery> --dogfood-scenes assets/scenes)
set_tests_properties(content_fixture_setup PROPERTIES
    FIXTURES_SETUP content_dogfood_fixtures
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    TIMEOUT 120)
set_tests_properties(test_content PROPERTIES
    FIXTURES_REQUIRED content_dogfood_fixtures)

add_test(NAME test_scripting COMMAND test_scripting)

# ── L2: WASM 第二运行时（U3.2：WAMR 经典解释器 + Fuel/内存/Import 门禁）──
add_executable(test_wasm
    test_wasm/WasmRuntimeTest.cpp
    main.cpp
)
target_link_libraries(test_wasm PRIVATE ${COMMON_LIBS})
add_test(NAME test_wasm COMMAND test_wasm)

# ── L2: 插件系统动态加载（9.286）──
# 插件是 MODULE 共享库，输出到独立子目录，避免宿主测试把同目录的
# 其它 DLL（OpenAL32 等）当作候选插件加载。
add_library(test_plugin MODULE test_plugin/TestPlugin.cpp)
target_link_libraries(test_plugin PRIVATE EngineCore)
set_target_properties(test_plugin PROPERTIES
    PREFIX ""
    OUTPUT_NAME "TestPlugin"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>")
# Stale-ABI control (9.312): same directory, incompatible version -> rejected.
add_library(test_plugin_stale_abi MODULE test_plugin/StaleAbiPlugin.cpp)
target_link_libraries(test_plugin_stale_abi PRIVATE EngineCore)
set_target_properties(test_plugin_stale_abi PROPERTIES
    PREFIX ""
    OUTPUT_NAME "StaleAbiPlugin"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>")
add_library(test_plugin_dependent MODULE test_plugin/DependentTestPlugin.cpp)
target_link_libraries(test_plugin_dependent PRIVATE EngineCore)
set_target_properties(test_plugin_dependent PROPERTIES
    PREFIX ""
    OUTPUT_NAME "TestDependentPlugin"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>/dependent"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>/dependent")
add_executable(test_plugin_host
    test_plugin/TestPluginHost.cpp
    main.cpp
)
target_link_libraries(test_plugin_host PRIVATE ${COMMON_LIBS})
target_compile_definitions(test_plugin_host PRIVATE
    TEST_PLUGIN_DIR="${CMAKE_CURRENT_BINARY_DIR}/plugins/$<CONFIG>"
    TEST_PLUGIN_FILE="$<TARGET_FILE:test_plugin>"
    TEST_DEPENDENT_PLUGIN_FILE="$<TARGET_FILE:test_plugin_dependent>")
add_dependencies(test_plugin_host test_plugin test_plugin_stale_abi test_plugin_dependent)
add_test(NAME test_plugin_host COMMAND test_plugin_host)

# ── D3D12 后端测试：独立进程 ──
# 同进程内先跑 Vulkan 再建 D3D12 设备会在 NVIDIA 驱动内部崩溃
# （nvwgf2umx.dll，PageHeap 下确定性复现的跨 API 驱动干扰）；拆分可执行文件
# 让 ctest 以独立进程运行两套件。见 D3D12DeviceTest.cpp 头注释。
# D3D12 头文件只在 Windows 上存在，两个套件都只在 Windows 构建。
if(WIN32)
add_executable(test_d3d12
    test_renderer/D3D12DeviceTest.cpp
    main.cpp
)
target_link_libraries(test_d3d12 PRIVATE ${COMMON_LIBS})
add_test(NAME test_d3d12 COMMAND test_d3d12)

# 9.361 Wave 1: isolated WARP 10-cycle teardown stress gate. Separate process
# from the hardware single-device test so a driver teardown fault cannot mask
# the others and so the pressure case owns its own WARP environment.
add_executable(test_d3d12_teardown
    test_renderer/D3D12TeardownStressTest.cpp
    main.cpp
)
target_link_libraries(test_d3d12_teardown PRIVATE ${COMMON_LIBS})
add_test(NAME test_d3d12_teardown COMMAND test_d3d12_teardown)
set_tests_properties(test_d3d12_teardown PROPERTIES TIMEOUT 600)
endif()

# ── L4: Game Production 契约测试（GP-P1，见 docs/GP-P1-Charter.md §11）──
add_executable(test_gp01
    test_gp01/GP01Test.cpp
    test_gp01/GP01CombatTest.cpp
    test_gp01/GP01ContentScaleTest.cpp
    test_gp01/GP01EditorWorkflowTest.cpp
    test_gp01/GP01SaveLoadTest.cpp
)
target_link_libraries(test_gp01 PRIVATE ${COMMON_LIBS} GTest::gtest_main)
add_test(NAME test_gp01 COMMAND test_gp01)

# ── L3: E2E 引擎生命周期测试 ──
add_executable(test_e2e
    test_e2e/EngineBootTest.cpp
    test_e2e/WindowVSyncTest.cpp
    test_e2e/RenderScaleTest.cpp
    test_e2e/AudioSettingsTest.cpp
    test_e2e/WindowApplicationTest.cpp
    main.cpp
)
target_link_libraries(test_e2e PRIVATE ${COMMON_LIBS})
add_test(NAME test_e2e COMMAND test_e2e)

# ── AV-005: EditorBridge C-ABI 契约测试（Avalonia 迁移 Phase 0）──
add_executable(test_bridge
    test_bridge/test_editor_capi.cpp
    test_bridge/test_project_root.cpp
    test_bridge/test_rename_script.cpp
    test_bridge/test_revision_commit.cpp
    test_bridge/test_import_service.cpp
    test_bridge/test_m1f_fault_matrix.cpp
    test_bridge/test_mesh_runtime_host.cpp
    ../bridge/src/EditorSession.cpp
    test_bridge/test_scene_composition.cpp
    test_bridge/test_scene_projection.cpp
    test_bridge/test_viewport_retirement.cpp
    test_bridge/test_viewport_camera_runtime_release.cpp
    test_bridge/test_viewport_pick_lifecycle_release.cpp
    test_bridge/test_viewport_hover.cpp
    test_bridge/test_gizmo_depth.cpp
    test_bridge/test_runtime_observation.cpp
    test_bridge/test_editor_console.cpp
    test_bridge/test_viewport_runtime_contract.cpp
    test_bridge/test_selection_mask.cpp
    test_bridge/test_prefab_asset.cpp
    test_bridge/test_prefab_instance.cpp
)
add_executable(m1f_crash_harness
    test_bridge/M1FCrashHarness.cpp
)
target_link_libraries(m1f_crash_harness PRIVATE EditorBridge)
add_custom_command(TARGET m1f_crash_harness POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:m1f_crash_harness>)
add_dependencies(test_bridge m1f_crash_harness)
target_compile_definitions(test_bridge PRIVATE
    M1F_CRASH_HARNESS="$<TARGET_FILE:m1f_crash_harness>")
target_link_libraries(test_bridge PRIVATE EditorBridge EngineCore GTest::gtest_main)# HRC-3 P1：production scene render 的像素证据需要读回 presentation target。
# P1 阶段刻意不新增 C 导出（那是 P2 的 additive Fetch op），因此该测试白色盒地
# 包含 bridge 内部头。这**不改变 C ABI**，只是测试取证通道。
target_include_directories(test_bridge PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../bridge/src ${CMAKE_CURRENT_SOURCE_DIR}/../engine/include ${CMAKE_CURRENT_SOURCE_DIR}/../engine/src)
add_test(NAME test_bridge COMMAND test_bridge)
set_tests_properties(test_bridge PROPERTIES TIMEOUT 300)

# ── U4.3 Agent Eval Suite（无头端到端：空白工程→灯/刚体/Lua→Play120→Stop还原）──
add_executable(test_agent_eval
    test_agent_eval/AgentEvalTest.cpp
    ../bridge/src/EditorSession.cpp
)
target_link_libraries(test_agent_eval PRIVATE EditorBridge EngineCore GTest::gtest_main)
target_compile_definitions(test_agent_eval PRIVATE
    TEST_PLUGIN_FILE="$<TARGET_FILE:test_plugin>")
add_dependencies(test_agent_eval test_plugin)
target_include_directories(test_agent_eval PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../bridge/src
    ${CMAKE_CURRENT_SOURCE_DIR}/../engine/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../engine/src)
if(TARGET EditorBridge AND WIN32)
    add_custom_command(TARGET test_agent_eval POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_agent_eval>)
endif()
if(TARGET OpenAL::OpenAL AND WIN32)
    add_custom_command(TARGET test_agent_eval POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:OpenAL::OpenAL> $<TARGET_FILE_DIR:test_agent_eval>)
endif()
add_test(NAME test_agent_eval COMMAND test_agent_eval)
set_tests_properties(test_agent_eval PROPERTIES TIMEOUT 180)

# ── E2.3: native IBL bake evidence (real HDR + GL convolutions) ──
add_executable(test_ibl
    test_ibl/test_ibl.cpp
)
target_link_libraries(test_ibl PRIVATE EngineCore GTest::gtest_main)
add_test(NAME test_ibl COMMAND test_ibl)
set_tests_properties(test_ibl PROPERTIES TIMEOUT 300
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# ── HRC-3 D3：pick request/result transport contract（ABI v1.3）──
# 刻意**独立成 target**，不并入 test_bridge：
#   1) 这些用例会反复增删，放进 test_editor_capi.cpp（2000+ 行 P1/P2 综合证据）
#      会让任何 block 移动都有破坏既有 evidence 的风险；
#   2) 独立进程意味着本组用例若 abort，不会污染 test_bridge 的 44/44 信号。
add_executable(test_pick_transport
    test_bridge/test_pick_transport.cpp
)
target_link_libraries(test_pick_transport PRIVATE EditorBridge EngineCore GTest::gtest_main)
# presentation readback seam 内部类型（与 test_bridge 同一做法：C++ 内部接口取证，
# 不改 C ABI）；EngineCore 以 PRIVATE 链接仅传导 usage requirements
# （engine/include、glm、third_party、imgui）。P6-0 修复：此前缺
# engine include 导致 EngineHost.h 编译失败（C1083）。
target_include_directories(test_pick_transport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../bridge/src)
# D3-H3 发现的 artifact 缺陷：本 target 原本**没有**自己的 DLL staging，
# 只能靠 test_bridge 的 POST_BUILD 副作用刷新，导致它可能加载**上一轮**的
# EditorBridge.dll —— 而 exe 仍能正常启动、输出看似可信。
# 与已记录的两次 stale-artifact 事件同类，因此这里自备 staging：
# test_pick_transport.exe 依赖的必须是**同一次构建**的 EditorBridge.dll。
add_custom_command(TARGET test_pick_transport POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_pick_transport>)
add_test(NAME test_pick_transport COMMAND test_pick_transport)
set_tests_properties(test_pick_transport PROPERTIES TIMEOUT 180)

# E Step 3 native resize/pick invalidation contract tests.
add_executable(test_viewport_resize
    test_bridge/test_viewport_resize.cpp
)
target_link_libraries(test_viewport_resize PRIVATE EditorBridge EngineCore GTest::gtest_main)
target_include_directories(test_viewport_resize PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../bridge/src)
add_custom_command(TARGET test_viewport_resize POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_viewport_resize>)
add_test(NAME test_viewport_resize COMMAND test_viewport_resize)
set_tests_properties(test_viewport_resize PROPERTIES TIMEOUT 180)

# ── HRC-3 D3 Step 3.1：native known-pixel pick proof ──
# 刻意**不**链接 EditorBridge：这是 native-only 证明，不经过 C ABI，
# 因此 D3 的 spatial semantics 不会被 ABI 层"顺手兜住"或掩盖。
# 链接 EngineCore 以直接使用 Application / Scene / OpenGLFramebuffer。
add_executable(test_pick
    test_pick/test_pick.cpp
)
target_link_libraries(test_pick PRIVATE EngineCore GTest::gtest_main)
add_test(NAME test_pick COMMAND test_pick)
# GL context 创建 + 双精灵渲染 + 逐像素 readback，比纯 CPU 测试慢
set_tests_properties(test_pick PROPERTIES TIMEOUT 180)

# UI-BATCH-1 gate: the whole GameHUD frame must reach the GPU as ONE
# DrawElements. Native-only (OpenGLGraphicsFactory persistent context +
# GameHUD + IPrimitiveBatch + IRenderContext::GetAndResetDrawCallCount),
# so a regression that re-adds per-line Commit() fails with a count > 1.
add_executable(test_ui_frame
    test_ui_frame/HudBatchTest.cpp
    test_ui_frame/UIGridTest.cpp
    test_ui_frame/LayoutKernelTest.cpp
    main.cpp
)
target_link_libraries(test_ui_frame PRIVATE ${COMMON_LIBS} glfw)
target_include_directories(test_ui_frame PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../engine/src)
add_test(NAME test_ui_frame COMMAND test_ui_frame)
set_tests_properties(test_ui_frame PROPERTIES TIMEOUT 180)

add_executable(test_hrc    test_hrc/test_hrc.cpp
)
target_link_libraries(test_hrc PRIVATE EditorBridge GTest::gtest_main)
add_test(NAME test_hrc COMMAND test_hrc)
set_tests_properties(test_hrc PROPERTIES TIMEOUT 120)
if(TARGET EditorBridge AND WIN32)
    # DLL 与 exe 同目录，保证 add_test 直接可跑
    add_custom_command(TARGET test_bridge POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_bridge>)
    add_custom_command(TARGET test_hrc POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_hrc>)
endif()

# ════════════════════════════════════════════════════════════════
# CTest 运行环境固化（与 tools/integrity_gate.ps1 直跑语义一致）
# ════════════════════════════════════════════════════════════════
# 1) 工作目录：所有测试以仓库根为 CWD。测试内部大量使用相对路径
#    （assets/gp01/...、gp01_editor_scratch/...、assets/scenes/...），
#    ctest 缺省在 build/tests 下运行会全部落空（manifest load failed）。
get_property(_ctest_test_targets DIRECTORY PROPERTY TESTS)
foreach(_t IN LISTS _ctest_test_targets)
    set_tests_properties(${_t} PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
endforeach()
unset(_ctest_test_targets)

# ── P1: Animation 子系统测试 ──
# 依据 docs/Engine-Capability-Audit.md §4：Animation 有 58 文件 / ~13k 行，
# 声称完整但**零测试** —— 风险加权最高的缺口（未测试的复杂代码只会静默失败）。
# 本 target 以**不变量**为断言依据（骨骼数守恒、权重和归一、末端误差阈值），
# 不得以"函数返回非零"之类的弱断言充数。
add_executable(test_animation
    test_animation/SkeletonTest.cpp
    test_animation/IKTest.cpp
    test_animation/BlendTreeTest.cpp
    test_animation/AnimationRetargetTest.cpp
    test_animation/AnimationCompressionTest.cpp
    test_animation/AnimationBatchTest.cpp
    main.cpp
)
target_link_libraries(test_animation PRIVATE ${COMMON_LIBS})
add_test(NAME test_animation COMMAND test_animation)

# ── P1: Audio 子系统测试 ──
# 依据 docs/Engine-Capability-Audit.md：Audio 声称完整但零测试。
# 首批只覆盖不依赖 OpenAL 设备的实现（AudioBusManager）。
# 该 target 链接 ${COMMON_LIBS}，因此沿用既有 DLL staging 规则。
add_executable(test_audio
    test_audio/AudioBusManagerTest.cpp
    test_audio/SpatialAudioManagerTest.cpp
    test_audio/AudioAssetManagerTest.cpp
    test_audio/ListenerTest.cpp
    test_audio/AudioLoaderTest.cpp
    test_audio/OpenALRuntimeTest.cpp
    test_audio/AudioSystemBusTest.cpp
    main.cpp
)
target_link_libraries(test_audio PRIVATE ${COMMON_LIBS})
add_test(NAME test_audio COMMAND test_audio)
# test_audio 引用 OpenAL 符号（AudioBusManager / SpatialAudioManager 均在
# EngineCore 内且带 OpenAL 导入），因此 PE 导入表需要 OpenAL32.dll。
# 其它测试（如 test_animation）不引用任何 OpenAL 符号，导入表里没有该条目，
# 所以从未暴露这个缺失 —— 这正是"只有新 target 才会撞上"的坑。
# Debug 配置下 MSBuild 会自动随引用拷贝，Release 不会，故显式 staging。
if(TARGET OpenAL::OpenAL)
  add_custom_command(TARGET test_audio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL::OpenAL> $<TARGET_FILE_DIR:test_audio>)
endif()

# ── P1: IO/Config 子系统测试 ──
# 依据 docs/Engine-Capability-Audit.md：Config / FileSystem / UserSettings
# 此前零直接测试。首批覆盖 Config（纯逻辑 + nlohmann/json，无设备依赖）。
add_executable(test_io
    test_io/IoConfigTest.cpp
    test_io/FileSystemTest.cpp
    test_io/UserSettingsTest.cpp
    test_io/EngineSettingsTest.cpp
    test_io/JsonSerializerTest.cpp
    test_io/ViewportSerializerTest.cpp
    test_io/ShaderGraphSerializeTest.cpp
    test_io/ConsolePanelPingTest.cpp
    test_io/ConsoleKeyBindingsTest.cpp
    test_io/ConsoleAudioTest.cpp
    test_io/ConsolePhysTest.cpp
    test_io/ConsoleRDebugTest.cpp
    test_io/ConsoleDisplayTest.cpp
    test_io/ConsoleConfigExecTest.cpp
    test_io/ConsoleCVarTest.cpp
    main.cpp
)
target_link_libraries(test_io PRIVATE ${COMMON_LIBS})
add_test(NAME test_io COMMAND test_io)

# ── T-5: Generic DebugDraw CPU/GL gates ──
# 独立 target，不把 Editor/Bridge/Sandbox 拉入；GL 测试复用
# OpenGLGraphicsFactory 的隐藏上下文与 OpenGLFramebuffer 的像素回读。
add_executable(test_debugdraw
    test_debugdraw/test_debugdraw.cpp
    test_debugdraw/ScreenGizmoGeometryTest.cpp
    test_debugdraw/ProfilerExportTest.cpp
    main.cpp
)
target_link_libraries(test_debugdraw PRIVATE ${COMMON_LIBS} glfw)
target_include_directories(test_debugdraw PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../engine/src)
target_compile_definitions(test_debugdraw PRIVATE $<$<CONFIG:Debug>:JPH_DEBUG_RENDERER>)
add_test(NAME test_debugdraw COMMAND test_debugdraw)
set_tests_properties(test_debugdraw PROPERTIES TIMEOUT 180)

# P6-1B Gate B1: glTF/GLB 解析器 + Import IR（合同 docs/P6-P1A-Asset-Import-Contract.md）
add_executable(test_assetimport
    test_assetimport/GltfParserTest.cpp
    test_assetimport/SecurityAndDeterminismTest.cpp
    test_assetimport/ObjMtlParserTest.cpp
    test_assetimport/FbxParserTest.cpp
    test_assetimport/PlyParserTest.cpp
    test_assetimport/SkinningS1Test.cpp
    test_assetimport/B3DigestAndEmissiveTest.cpp
    test_assetimport/B4TexturePreprocessTest.cpp
    test_assetimport/B4TextureSrgbGLTest.cpp
    test_assetimport/B5MeshAssetReaderTest.cpp
    test_assetimport/B5GpuMeshResourceTest.cpp
    test_assetimport/B5MaterialTextureRuntimeTest.cpp
    test_assetimport/B5MeshRuntimeSceneTest.cpp
    test_assetimport/EditorMeshAssetWritebackTest.cpp
    main.cpp
)
target_link_libraries(test_assetimport PRIVATE ${COMMON_LIBS} glfw)
target_include_directories(test_assetimport PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../engine/src ${CMAKE_CURRENT_SOURCE_DIR}/../third_party ${CMAKE_CURRENT_SOURCE_DIR}/test_debugdraw)
add_test(NAME test_assetimport COMMAND test_assetimport)
set_tests_properties(test_assetimport PROPERTIES TIMEOUT 180)

# P6-1B B3: 导入提交链（EditorSession model import + C-2 幂等 + 8 fault points）
add_executable(test_assetimport_commit
    test_assetimport_commit/TestImportCommit.cpp
    main.cpp
)
target_link_libraries(test_assetimport_commit PRIVATE EditorBridge EngineCore GTest::gtest GTest::gmock)
target_include_directories(test_assetimport_commit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../third_party)
# DLL staging 与 test_bridge/test_pick_transport 同规矩：exe 必须与同一次构建的
# EditorBridge.dll 配对（否则旧 DLL 会造成 bad type 漂移）。
add_custom_command(TARGET test_assetimport_commit POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_assetimport_commit>)
add_test(NAME test_assetimport_commit COMMAND test_assetimport_commit)
set_tests_properties(test_assetimport_commit PROPERTIES TIMEOUT 300 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# P6-1B B5-G5: production render end-to-end pixel proof
add_executable(test_mesh_pixel
    test_mesh_pixel/B5ProductionPixelTest.cpp
)
target_link_libraries(test_mesh_pixel PRIVATE EditorBridge EngineCore GTest::gtest_main)
target_include_directories(test_mesh_pixel PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../bridge/src ${CMAKE_CURRENT_SOURCE_DIR}/../third_party)
if(WIN32)
    add_custom_command(TARGET test_mesh_pixel POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_mesh_pixel>)
endif()
add_test(NAME test_mesh_pixel COMMAND test_mesh_pixel)
set_tests_properties(test_mesh_pixel PROPERTIES TIMEOUT 600 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")


# ── Phase 7-C: Gizmo ABI ↔ ViewportPanel state ──
# 依据 docs/Avalonia-Phase7-Viewport-Charter.md §3.4：9 个 Gizmo ABI 此前只写
# EditorSession 自己的成员，既不触达 ViewportPanel 也无消费者。本 target 锁住
# 修复后的映射与状态往返。
# 重点是 ABI 的 4 值协议（Select/Translate/Rotate/Scale）与 ViewportTool 的
# 5 值枚举（多一个 Hand）下标不对齐 —— 直接强转会静默错位一档。
# 刻意不构造 Application 来验证转发：那需要 GL factory + headless 初始化，
# 成本远高于本组用例能证明的东西。
add_executable(test_viewport_gizmo
    test_viewport_gizmo/test_viewport_gizmo_viewport.cpp
    test_viewport_gizmo/test_viewport_gizmo_mesh_edit.cpp
    test_viewport_gizmo/test_viewport_gizmo_uv.cpp
    test_viewport_gizmo/test_viewport_gizmo_material_graph.cpp
    test_viewport_gizmo/test_viewport_gizmo_animation.cpp
    test_viewport_gizmo/test_viewport_gizmo_rig_sculpt.cpp
    test_viewport_gizmo/test_viewport_gizmo_mesh_ops.cpp
    test_viewport_gizmo/test_viewport_gizmo_panels.cpp
)
target_link_libraries(test_viewport_gizmo PRIVATE EngineCore EditorBridge GTest::gtest_main)
target_include_directories(test_viewport_gizmo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../bridge/include)
# All eight split TUs share the same 80+ editor headers; precompile that
# surface once for this target so each subsystem file only compiles its tests.
target_precompile_headers(test_viewport_gizmo PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/test_viewport_gizmo/test_viewport_gizmo_common.h")
if(MSVC)
    target_compile_options(test_viewport_gizmo PRIVATE /bigobj)
endif()
add_test(NAME test_viewport_gizmo COMMAND test_viewport_gizmo)
if(TARGET EditorBridge AND WIN32)
    add_custom_command(TARGET test_viewport_gizmo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:EditorBridge> $<TARGET_FILE_DIR:test_viewport_gizmo>)
endif()

# ── 编辑器规范停靠布局登记完整性 ──
# 依据 docs/GP1-DX-UI-Audit.md §INV-2：引导链路已通，但窗口名→停靠节点的
# 映射原先是 lambda 里的硬编码字符串，漏登记既不编译失败也不运行失败，
# 只是静默退化成一个漂浮 OS 窗（SceneViewer/SceneManager 就是这样长期漏网）。
# 本 target 扫 engine/src 源码做守卫，让「默认可见但未停靠」变成显式失败。
# 刻意不创建 ImGui context、不建窗口：断言的是本仓库的登记完整性，不是
# ImGui 的行为。「OS 窗口数实际降到 1」那一层需要实机 EnumWindows 取证。
add_executable(test_editor_layout
    test_editor_layout/test_editor_layout.cpp
)
target_link_libraries(test_editor_layout PRIVATE EngineCore GTest::gtest_main)
add_test(NAME test_editor_layout COMMAND test_editor_layout)
# 本 target 读源码树，必须显式给工作目录：上面那段
# `get_property(... DIRECTORY PROPERTY TESTS)` 循环只覆盖**它之前**注册的测试，
# 本 target 注册在循环之后（与 test_animation 等同理），默认会在 build/tests 下
# 运行而找不到 engine/src。ctest 里表现为「扫描为空」的假失败。
set_tests_properties(test_editor_layout PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
add_executable(test_editor_camera
    test_editor_camera/test_editor_camera.cpp
)
target_link_libraries(test_editor_camera PRIVATE EngineCore GTest::gtest_main)
add_test(NAME test_editor_camera COMMAND test_editor_camera)
set_tests_properties(test_editor_camera PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# HRC-3 P1.5：presentation target 尺寸策略。纯逻辑（不碰 GL），因此可以在任何
# 机器上穷举 —— 而 FBO 重建需要 current context，实测本地不可靠。
add_executable(test_presentation_policy
    test_presentation_policy/test_presentation_policy.cpp
)
target_include_directories(test_presentation_policy PRIVATE ${CMAKE_SOURCE_DIR}/bridge/include)
target_link_libraries(test_presentation_policy PRIVATE GTest::gtest_main)
add_test(NAME test_presentation_policy COMMAND test_presentation_policy)

# ── EngineAgentCore ABI / handles / RuntimeGuard / ActorTag audit (AI-0) ──
add_executable(test_engine_agent
    test_agent/EngineAgentAbiTest.cpp
    test_agent/abi_c_compat.c
)
target_link_libraries(test_engine_agent PRIVATE EngineAgent EngineCore GTest::gtest_main)
if(MSVC)
  target_compile_options(test_engine_agent PRIVATE /bigobj)
endif()
if(TARGET EngineAgentNative)
  add_dependencies(test_engine_agent EngineAgentNative)
endif()
if(TARGET engine_agent_py)
  add_dependencies(test_engine_agent engine_agent_py)
endif()
add_test(NAME test_engine_agent COMMAND test_engine_agent)
set_tests_properties(test_engine_agent PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# GPU multi-target FBO -> AgentFrameSource readback adapter proof (AI-6.4).
# Separate executable: needs a real hidden OpenGL context and stays outside the
# multi-source test PCH loop (which only applies to >=3-source targets).
add_executable(test_engine_agent_gpu
    test_agent/EngineAgentGpuFrameSourceTest.cpp
)
target_link_libraries(test_engine_agent_gpu PRIVATE EngineAgent EngineCore GTest::gtest_main)
add_test(NAME test_engine_agent_gpu COMMAND test_engine_agent_gpu)
set_tests_properties(test_engine_agent_gpu PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(TARGET engine_agent_py)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    execute_process(
      COMMAND "${Python3_EXECUTABLE}" -c "import pytest, numpy"
      RESULT_VARIABLE ENGINE_AGENT_PYTEST_DEPS
      OUTPUT_QUIET ERROR_QUIET)
    if(ENGINE_AGENT_PYTEST_DEPS EQUAL 0)
      add_test(NAME test_engine_agent_py
        COMMAND "${Python3_EXECUTABLE}" -m pytest
                "${CMAKE_SOURCE_DIR}/agent/python/tests/test_engine_agent_py.py" -q)
      set_tests_properties(test_engine_agent_py PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
  endif()
endif()

# ── 共享 PCH：多源测试 target ≥3 个源文件才启用 ──
# 用例目标共 30+ 个、大多为 1–2 个源文件；只为 PCH 可摊薄的
# 多源 target 注入 test_pch.h（gtest + glm + nlohmann/json + STL，
# 刻意不引入 Engine 头，避免测试里 using namespace Engine 的局部辅助名
# 与 Engine 类型在无关 TU 中发生二义）。
get_property(_engine_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(_t IN LISTS _engine_test_targets)
    if(TARGET ${_t} AND _t MATCHES "^test_")
        get_target_property(_type ${_t} TYPE)
        if(_type STREQUAL "EXECUTABLE")
            get_target_property(_srcs ${_t} SOURCES)
            list(LENGTH _srcs _src_count)
            if(_src_count GREATER_EQUAL 3)
                target_precompile_headers(${_t} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/test_pch.h")
            endif()
            unset(_srcs)
            unset(_src_count)
        endif()
        unset(_type)
    endif()
endforeach()
unset(_engine_test_targets)
unset(_t)

# NOTE: this block must stay at the END of the file.
# get_property(... DIRECTORY PROPERTY TESTS) only returns the tests
# registered so far. Placed mid-file, later targets (test_animation /
# test_audio) never receive the env var, so a plain `ctest` run fails
# while a hand-run with the env set passes -- a CI-only trap.
if(ENABLE_ASAN AND MSVC)
    get_property(_asan_test_targets DIRECTORY PROPERTY TESTS)
    foreach(_t IN LISTS _asan_test_targets)
        set_tests_properties(${_t} PROPERTIES ENVIRONMENT
            "ASAN_WIN_CONTINUE_ON_INTERCEPTION_FAILURE=1")
    endforeach()
    unset(_asan_test_targets)
endif()
