# WAMR vendored subset (U3.2)

- Upstream: https://github.com/bytecodealliance/wasm-micro-runtime
- Version: 2.4.3 (`core/version.h`)
- Pinned commit: `e2666d712d07d3a156f040659eb1751d7f3f0ba6`
- License: Apache-2.0 WITH LLVM-exception (see `LICENSE`)

## Vendored scope

Only `core/` and the CMake helper scripts under `build-scripts/` are vendored so
the build is fully offline. Tests, samples, AOT/JIT compilers, WASI libraries
and toolchains are not vendored.

`CMakeLists.txt` builds a static `wamr` library with:

- classic interpreter (`WAMR_BUILD_INTERP=1`, `WAMR_BUILD_FAST_INTERP=0`)
- no AOT / JIT / fast-JIT
- libc-builtin disabled (`WASM_ENABLE_LIBC_BUILTIN=0`); libc-WASI compiled in
  (`WASM_ENABLE_LIBC_WASI=1`) but rejected at load time unless
  `WasmConfig::enableWasi` is set. File access is limited to
  `wasiPreopenDir`; socket imports additionally require
  `enableWasiNetwork` plus matching `wasiAddrPool` / `wasiNsLookup` entries.
  No default libc/host imports are exposed to guests.
- instruction metering enabled (`WASM_ENABLE_INSTRUCTION_METERING=1`)
- exception handling disabled (`WASM_ENABLE_EXCE_HANDLING=0`), so guest
  `try/catch` cannot swallow a fuel trap
- SIMD disabled, bulk memory enabled, GC/threads/memory64 disabled
- x86_64 and AArch64 use the upstream assembly invokeNative trampolines with
  `WAMR_BUILD_INVOKE_NATIVE_GENERAL=0`; only other targets fall back to the
  portable C invoker (where the host does not register f32/f64 imports).

## Local patch (Nova)

Stock WAMR 2.4.3 only exposes
`wasm_runtime_set_instruction_count_limit()`; the interpreters decrement a
local counter but never write the remaining value back to `exec_env`, and there
is no getter. The local patches are intentionally small:

- `core/iwasm/include/wasm_export.h`: declare
  `wasm_runtime_get_instruction_count_left(wasm_exec_env_t)`
- `core/iwasm/common/wasm_runtime_common.[ch]`: implement the getter
- `core/iwasm/interpreter/wasm_interp_classic.c` and `wasm_interp_fast.c`:
  persist the local `instructions_left` back to
  `exec_env->instructions_to_execute` on normal return and on trap
- `core/iwasm/interpreter/wasm_loader.c`: gate the `MULTI_MODULE == 0`
  one-page memory shrinking path on `WASM_ENABLE_SHRUNK_MEMORY != 0` so
  `WAMR_BUILD_SHRUNK_MEMORY=0` keeps standard 64 KiB page counts
- `core/iwasm/common/wasm_runtime_common.c`: downgrade expected module
  max-memory clamp messages from warning prints to verbose logs so host quota
  overrides do not pollute stdout
- Windows libc-wasi SSP fixes used by the opt-in file/socket paths:
  `get_handle_filepath` preserves the drive letter (`VOLUME_NAME_DOS`),
  `get_socket_filetype` reads `SO_TYPE` as `int`, `os_socket_create` uses
  `WSASocketA`, and `os_socket_bind` zeroes `sin_addr`/`sin_zero`.

This lets `Engine::Wasm::WasmRuntime` report deterministic per-call
`fuelConsumed = limit - remaining`, including on `FuelExceeded` traps.
