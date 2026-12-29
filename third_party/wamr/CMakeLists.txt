# Vendored WebAssembly Micro Runtime (WAMR) 2.4.3 configuration for Nova.
#
# Scope (U3.2): classic interpreter only, no AOT/JIT/fast-interp and no libc
# builtins. Host imports are limited to explicitly registered "nova" symbols
# supplied by Engine::Wasm::WasmRuntime; WASI preview1 (libc-WASI) is compiled
# in but rejected at load time unless WasmConfig opts into it, with file and
# socket access further restricted by the host allowlists. Instruction metering
# is compiled in so each host -> guest call has a hard fuel limit.

if(NOT DEFINED WAMR_ROOT_DIR)
    set(WAMR_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
if(WIN32)
    set(WAMR_BUILD_PLATFORM "windows")
elseif(APPLE)
    set(WAMR_BUILD_PLATFORM "darwin")
else()
    set(WAMR_BUILD_PLATFORM "linux")
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64|AARCH64)$")
    set(WAMR_BUILD_TARGET "AARCH64")
elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(WAMR_BUILD_TARGET "X86_64")
else()
    set(WAMR_BUILD_TARGET "X86_32")
endif()

set(WAMR_BUILD_INTERP 1)
set(WAMR_BUILD_FAST_INTERP 0)
set(WAMR_BUILD_AOT 0)
set(WAMR_BUILD_JIT 0)
set(WAMR_BUILD_FAST_JIT 0)
set(WAMR_BUILD_LIBC_BUILTIN 0)
set(WAMR_BUILD_LIBC_WASI 1)
set(WAMR_BUILD_LIBC_EMCC 0)
set(WAMR_BUILD_LIB_RATS 0)
set(WAMR_BUILD_LIB_PTHREAD 0)
set(WAMR_BUILD_LIB_WASI_THREADS 0)
set(WAMR_BUILD_INSTRUCTION_METERING 1)
# x86_64 and AArch64 use the upstream assembly trampolines (MASM on MSVC
# Windows, GAS/SysV on Linux, AArch64 GAS on Linux/Darwin, armasm64 on MSVC
# Windows ARM64) so host imports can carry f32/f64 arguments and returns in
# the platform's int/float register slots. Other targets keep the portable C
# fallback and do not register float host imports.
if(WAMR_BUILD_TARGET STREQUAL "X86_64" OR WAMR_BUILD_TARGET STREQUAL "AMD_64" OR WAMR_BUILD_TARGET STREQUAL "AARCH64")
    set(WAMR_BUILD_INVOKE_NATIVE_GENERAL 0)
else()
    set(WAMR_BUILD_INVOKE_NATIVE_GENERAL 1)
endif()
# Software bounds checks let linear memory use our tracked allocator instead of
# 8 GiB guard mappings (WAMR requires HW bound-check disabled for usage-aware
# allocators) and make OOB access deterministic without signal handlers.
set(WAMR_DISABLE_HW_BOUND_CHECK 1)
set(WAMR_BUILD_ALLOC_WITH_USAGE 1)
set(WAMR_BUILD_SIMD 0)
set(WAMR_BUILD_REF_TYPES 0)
# Bulk memory is part of the Wasm 2.0 baseline and also keeps
# WASMModuleInstanceExtraCommon non-empty in C (MSVC rejects empty structs).
set(WAMR_BUILD_BULK_MEMORY 1)
set(WAMR_BUILD_LOG 0)
set(WAMR_BUILD_MULTI_MODULE 0)
# Keep standard 64 KiB wasm pages instead of WAMR's one-shrunk-page layout.
set(WAMR_BUILD_SHRUNK_MEMORY 0)
set(WAMR_BUILD_DEBUG_INTERP 0)
set(WAMR_BUILD_MINI_LOADER 0)
set(WAMR_BUILD_SHARED_MEMORY 0)
set(WAMR_BUILD_THREAD_MGR 0)
set(WAMR_BUILD_TAIL_CALL 0)
set(WAMR_BUILD_EXCE_HANDLING 0)
set(WAMR_BUILD_GC 0)
set(WAMR_BUILD_MEMORY64 0)
set(WAMR_BUILD_MULTI_MEMORY 0)
set(WAMR_DISABLE_APP_ENTRY 1)
set(CMAKE_C_STANDARD 99)

list(APPEND CMAKE_MODULE_PATH "${WAMR_ROOT_DIR}/build-scripts")
include("${WAMR_ROOT_DIR}/build-scripts/runtime_lib.cmake")

add_library(wamr STATIC ${WAMR_RUNTIME_LIB_SOURCE})
target_include_directories(wamr PUBLIC "${WAMR_ROOT_DIR}/core/iwasm/include")
if(MSVC)
    target_compile_options(wamr PRIVATE /w)
else()
    target_compile_options(wamr PRIVATE -w)
endif()
if(WIN32)
    target_link_libraries(wamr PUBLIC ntdll ws2_32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(wamr PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()
set_target_properties(wamr PROPERTIES FOLDER "ThirdParty")
