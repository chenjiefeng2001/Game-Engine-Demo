# EngineAgent Python Native SDK

In-process pybind11 extension over the stable EngineAgent C ABI (`ABI v1.10`).
The extension links the native `EngineAgent` static core directly (no IPC/HTTP),
and exposes:

- `Session`: RAII native session (entities, typed `EntityHandle`, batch
  transforms/properties/align/scatter, transactions/budget, path sandbox,
  audit/schema/action introspection, deterministic stepper, trace export/replay,
  branch RAII context manager `BranchScope`, PIE control + input injection,
  human preemption, diff summary).
- `FrameSource` / `FrameObserver` / `FrameObservation` / `FrameChannelView`:
  zero-copy multi-channel frame observation over caller-owned NumPy buffers.
  Channel views implement the **Python Buffer Protocol** (read-only NumPy arrays)
  and **DLPack** (`__dlpack__` / `__dlpack_device__`; DLPack 1.0 versioned
  read-only capsule with legacy capsule fallback), with ROI and integer
  downsample expressed purely as pointer/strides.
- Domain adapters over the existing C++ header-only modules:
  `UvAdapter`, `MaterialGraphAdapter`, `AnimationAdapter`, `RigAdapter`,
  `SculptAdapter`, `ProceduralMeshAdapter` (UV repair/pin/pack, material DAG
  compile/auto-repair/preview, animation sampling/retiming, rig auto-bind and
  pose deformation, sculpt brush/mask/compositing, procedural mesh
  primitives/cleanup/edits).
- Stateless spatial / health oracles: `spatial_raycast`,
  `spatial_find_overlaps`, `spatial_find_penetrations`,
  `spatial_find_floating`, `spatial_is_supported`,
  `spatial_classify_relation`, `spatial_find_aabbs_in_frustum`,
  `spatial_query_occlusion`, `health_collect_issues` plus relative-relation,
  severity and health issue-code constants.
- `EngineAgentError` with `.code` and `.audit_sequence` attributes using the
  stable ABI error codes.

## Build

Requirements: Python 3.10+ with development headers, `pip install pybind11`,
NumPy and pytest (for tests). CMake locates `Python3` and the pybind11 include
directory via `python -m pybind11 --includes`-equivalent introspection.

```powershell
cmake --build build\Debug --config Debug --target engine_agent_py
```

The package is staged into `build/<Config>/python/engine_agent/` together with
`OpenAL32.dll` on Windows. Example scripts and tests locate it automatically.

## Test

```powershell
python -m pytest agent\python\tests\test_engine_agent_py.py -q
```

## End-to-end demos

```powershell
python agent\python\examples\demo_scene_branch_trace.py
python agent\python\examples\demo_preemption_pie.py
python agent\python\examples\demo_observation_control_loop.py
python agent\python\examples\demo_oracle_audit.py
```

Each demo prints a `DEMO_OK <name> <summary>` line and covers a distinct agent
workflow:

1. Scene editing agent: batch creation/transactions, speculative branch
   auto-rollback and committed branch, stepper determinism, diff summary and
   trace replay hash verification.
2. Human-first co-pilot: preemption blocking all agent mutations, PIE snapshot
   isolation (runtime spawns/transforms discarded on stop), input injection and
   paused single-step gating.
3. Vision observe-decide-act-step loop: 80 frames of in-place NumPy buffer
   updates observed through Buffer Protocol and DLPack read-only views with
   zero-copy pointer verification and deterministic repeated-run checksums.
4. Spatial/health oracle audit: overlap/penetration/floating/raycast/occlusion
   queries plus health issue collection with deterministic repair actions.
