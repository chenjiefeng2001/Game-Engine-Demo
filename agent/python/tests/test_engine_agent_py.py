import gc
import pathlib
import subprocess
import sys

import numpy as np
import pytest


def _bootstrap():
    root = pathlib.Path(__file__).resolve().parents[3]
    for relative in (
        "build/Debug/python",
        "build/Release/python",
        "build/python",
    ):
        candidate = root / relative
        if (candidate / "engine_agent" / "__init__.py").exists():
            sys.path.insert(0, str(candidate))
            return root
    raise RuntimeError("EngineAgent Python extension build output not found")


REPO_ROOT = _bootstrap()
import engine_agent as ea  # noqa: E402


def test_abi_constants_and_helpers():
    assert ea.abi_version() == ea.ABI_VERSION == (1 << 16) | 8
    assert ea.MAX_BATCH_ITEMS == 100000
    assert ea.MAX_PIE_INPUT_EVENTS == 4096
    assert ea.PERMISSION_ALL == 0x3F
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.replay_stepper_trace_jsonl("not jsonl")
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    handle = ea.EntityHandle(42)
    assert handle.value == 42 and handle.is_valid and int(handle) == 42
    assert handle == 42 and hash(handle) == hash(ea.EntityHandle(42))
    assert not ea.EntityHandle().is_valid


def test_session_entities_batch_paths_and_introspection(tmp_path):
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.Session(actor_tag="")
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.Session(actor_tag="x" * 64)
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.Session(permissions=0x80000000)
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.Session(max_entities_per_transaction=0)
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT

    (tmp_path / "assets").mkdir()
    with ea.Session(
        permissions=ea.PERMISSION_ALL, actor_tag="agent:pytest"
    ) as session:
        assert not session.closed
        assert session.actor_tag == "agent:pytest"
        assert session.permission_mask == ea.PERMISSION_ALL
        assert session.has_permission(ea.PERMISSION_FILE_IO)
        assert session.entity_count == 0

        hero = session.create_entity("Hero")
        assert hero.is_valid
        assert session.entity_count == 1
        assert session.is_entity_handle_valid(hero)
        temp = session.create_entity("Temp")
        session.destroy_entity(temp)
        assert not session.is_entity_handle_valid(temp)
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.destroy_entity(temp)
        assert excinfo.value.code == ea.ERR_INVALID_HANDLE

        assert session.audit_count > 0
        audit = session.get_audit_entry(0)
        assert audit["actor_tag"] == "agent:pytest"
        assert audit["action"]

        assert session.schema_count > 0
        schema = session.get_schema(0)
        assert schema["name"] and schema["field_count"] > 0
        field = session.get_schema_field(0, 0)
        assert field["name"]
        assert session.action_count > 0
        action = session.get_action(0)
        assert action["name"] and action["description"]

        session.set_project_root(str(tmp_path))
        resolved = session.validate_path("assets/ok.txt")
        assert pathlib.Path(resolved).is_absolute()
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.validate_path("../escape.txt")
        assert excinfo.value.code == ea.ERR_PATH_REJECTED

        created = session.batch_create_entities(
            [
                {"name": "BatchA", "position": (1, 2, 3)},
                ("BatchB", (4, 5, 6), (0, 0, 0), (1, 1, 1)),
            ]
        )
        assert len(created) == 2 and all(h.is_valid for h in created)
        assert session.entity_count == 3
        first, second = created
        assert session.get_entity_transform(first) == {
            "position": (1.0, 2.0, 3.0),
            "rotation": (0.0, 0.0, 0.0),
            "scale": (1.0, 1.0, 1.0),
        }

        session.batch_set_transforms(
            [
                (first, (7, 8, 9)),
                {"handle": second, "position": (10, 11, 12)},
            ]
        )
        assert session.get_entity_transform(first)["position"] == (
            7.0,
            8.0,
            9.0,
        )
        session.batch_set_properties(
            [
                (first, "hp", "100"),
                {"handle": second, "key": "hp", "value": "200"},
            ]
        )
        assert session.get_entity_property(first, "hp") == "100"
        assert session.get_entity_property(second, "hp") == "200"
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.get_entity_property(first, "missing")
        assert excinfo.value.code == ea.ERR_NOT_FOUND

        session.batch_align_entities([first, second], 0, 9.0)
        assert session.get_entity_transform(first)["position"][0] == 9.0
        assert session.get_entity_transform(second)["position"][0] == 9.0
        session.batch_scatter_entities(
            [first, second], (0, 0, 0), (2, 3, 4), 2
        )
        assert session.get_entity_transform(first)["position"] == (
            0.0,
            0.0,
            0.0,
        )
        assert session.get_entity_transform(second)["position"] == (
            2.0,
            0.0,
            0.0,
        )

        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.batch_set_properties([])
        assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.batch_align_entities([first] * 100001, 0, 0.0)
        assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.batch_set_properties([(first, "k" * 64, "v")])
        assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.batch_set_transforms([(first, (float("nan"), 0, 0))])
        assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT

        session.begin_transaction()
        session.record_entity_modifications(1)
        budget = session.budget_info
        assert budget["transaction_active"] is True
        assert budget["modified_entities"] == 1
        session.commit_transaction()
        assert session.budget_info["transaction_active"] is False


def test_branch_trace_pie_preemption_and_close():
    session = ea.Session(
        permissions=ea.PERMISSION_ALL, actor_tag="agent:pytest-pie"
    )
    try:
        entity = session.create_entity("Player")
        session.batch_set_properties([(entity, "hp", "100")])

        with session.begin_branch() as outer:
            session.batch_set_properties([(entity, "hp", "outer")])
            with session.begin_branch() as inner:
                assert inner.is_active
                session.batch_set_properties([(entity, "hp", "inner")])
                assert session.get_entity_property(entity, "hp") == "inner"
            assert session.get_entity_property(entity, "hp") == "outer"
            outer.commit()
        assert not outer.is_active
        with pytest.raises(ea.EngineAgentError) as excinfo:
            outer.commit()
        assert excinfo.value.code == ea.ERR_INVALID_STATE
        assert session.get_entity_property(entity, "hp") == "outer"

        scope = session.begin_branch()
        session.batch_set_properties([(entity, "hp", "rolled-back")])
        scope.rollback()
        assert not scope.is_active
        assert session.get_entity_property(entity, "hp") == "outer"
        with pytest.raises(ea.EngineAgentError) as excinfo:
            scope.rollback()
        assert excinfo.value.code == ea.ERR_INVALID_STATE

        session.configure_stepper(42, 0.01)
        session.step_frames(2)
        info = session.stepper_info
        assert info["configured"] and info["seed"] == 42
        assert info["frame_index"] == 2 and info["state_hash"] != 0
        trace = session.export_trace_jsonl()
        assert trace
        assert session.trace_count > 0
        assert ea.replay_stepper_trace_jsonl(trace) == info["state_hash"]

        session.pie_play()
        assert session.pie_info["state"] == 1
        session.pie_inject_input(
            [{"code": 1, "value": 1.0, "device": 0, "action": 0}]
        )
        assert session.pie_info["input_pending"] == 1
        session.pie_pause()
        assert session.pie_info["state"] == 2
        session.pie_stop()
        assert session.pie_info["state"] == 0
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.pie_inject_input([])
        assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.pie_inject_input([(1, 1.0, 0, 0)] * 4097)
        assert excinfo.value.code == ea.ERR_BUDGET_EXCEEDED

        session.clear_diff_summary()
        session.record_pass_timing("opaque", False, 1.25)
        assert session.diff_info["pass_count"] == 1

        session.notify_human_input()
        assert session.is_preempted
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.create_entity("Blocked")
        assert excinfo.value.code == ea.ERR_PREEMPTED
        with pytest.raises(ea.EngineAgentError) as excinfo:
            session.begin_branch()
        assert excinfo.value.code == ea.ERR_PREEMPTED
        session.clear_preemption()
        assert not session.is_preempted
        assert session.create_entity("AfterClear").is_valid
    finally:
        session.close()
    assert session.closed
    with pytest.raises(ea.EngineAgentError) as excinfo:
        session.create_entity("Closed")
    assert excinfo.value.code == ea.ERR_INVALID_HANDLE


def test_frame_observation_buffer_protocol_and_dlpack_zero_copy():
    height, width = 12, 16

    def elem_ptr(array, y, x):
        return int(array.ctypes.data) + y * int(array.strides[0]) + x * int(
            array.strides[1]
        )

    color = np.arange(height * width * 4, dtype=np.uint8).reshape(
        height, width, 4
    )
    depth = np.arange(height * width, dtype=np.float32).reshape(height, width)
    object_id = (
        np.arange(height * width, dtype=np.uint32) % 5
    ).reshape(height, width)
    normal = np.zeros((height, width, 3), dtype=np.float32)
    normal[..., 1] = 1.0
    velocity = np.zeros((height, width, 2), dtype=np.float32)
    velocity[..., 0] = 0.25

    source = ea.FrameSource(
        7,
        color=color,
        depth=depth,
        object_id=object_id,
        normal=normal,
        velocity=velocity,
    )
    assert source.frame_id == 7
    assert source.width == width and source.height == height
    observer = ea.FrameObserver()
    observation = observer.observe(
        source,
        channels=ea.CHANNEL_ALL,
        roi_x=2,
        roi_y=1,
        roi_width=10,
        roi_height=8,
        downsample=3,
    )
    assert observation.complete
    assert observation.frame_id == 7
    assert (observation.full_width, observation.full_height) == (16, 12)
    assert (
        observation.roi_x,
        observation.roi_y,
        observation.roi_width,
        observation.roi_height,
    ) == (2, 1, 10, 8)
    assert observation.downsample == 3

    expected_shape_color = (3, 4, 4)
    view = observation.color
    assert view is not None
    assert view.name == "color"
    assert tuple(view.shape) == expected_shape_color
    assert view.dtype == "uint8" and view.itemsize == 1
    assert view.data_ptr == elem_ptr(color, 1, 2)
    assert view.__dlpack_device__() == (1, 0)

    np_color = np.asarray(view)
    assert np_color.shape == expected_shape_color
    assert np_color.dtype == np.uint8
    assert not np_color.flags.writeable
    assert np_color.ctypes.data == view.data_ptr
    assert np_color[0, 0].tolist() == color[1, 2].tolist()
    with pytest.raises(ValueError):
        np_color[0, 0, 0] = 9

    dl_color = np.from_dlpack(view)
    assert dl_color.shape == expected_shape_color
    assert dl_color.dtype == np.uint8
    assert dl_color.ctypes.data == view.data_ptr
    assert not dl_color.flags.writeable
    assert dl_color[0, 0].tolist() == color[1, 2].tolist()
    color[1, 2, 0] = 233
    assert int(np_color[0, 0, 0]) == 233
    assert int(dl_color[0, 0, 0]) == 233
    with pytest.raises(ea.EngineAgentError) as excinfo:
        view.__dlpack__(dl_device=(2, 0), copy=None, max_version=(1, 0))
    assert excinfo.value.code == ea.ERR_NOT_SUPPORTED
    with pytest.raises(ea.EngineAgentError) as excinfo:
        view.__dlpack__(copy=True, max_version=(1, 0))
    assert excinfo.value.code == ea.ERR_NOT_SUPPORTED
    assert view.__dlpack__() is not None  # legacy dltensor capsule

    depth_view = observation.depth
    assert depth_view.shape == (3, 4)
    assert depth_view.dtype == "float32"
    assert depth_view.data_ptr == elem_ptr(depth, 1, 2)
    np_depth = np.asarray(depth_view)
    assert np_depth[0, 0] == depth[1, 2]
    assert np_depth[0, 1] == depth[1, 5]
    dl_depth = np.from_dlpack(depth_view)
    assert dl_depth[0, 1] == depth[1, 5]
    assert dl_depth.ctypes.data == depth_view.data_ptr

    norm_view = observation.normal
    assert norm_view.shape == (3, 4, 3)
    assert norm_view.dtype == "float32"
    assert np.asarray(norm_view)[0, 0].tolist() == [0.0, 1.0, 0.0]
    assert np.from_dlpack(norm_view).shape == (3, 4, 3)

    id_view = observation.object_id
    assert id_view.shape == (3, 4) and id_view.dtype == "uint32"
    assert np.asarray(id_view).dtype == np.uint32
    assert int(np.asarray(id_view)[0, 0]) == int(object_id[1, 2])
    assert np.from_dlpack(id_view).dtype == np.uint32

    vel_view = observation.velocity
    assert vel_view.shape == (3, 4, 2)
    assert np.asarray(vel_view)[0, 0].tolist() == [0.25, 0.0]
    assert np.from_dlpack(vel_view).shape == (3, 4, 2)

    subset = observer.observe(
        source, channels=ea.CHANNEL_COLOR | ea.CHANNEL_DEPTH
    )
    assert subset.color is not None and subset.depth is not None
    assert subset.normal is None and subset.object_id is None
    assert subset.velocity is None
    assert observer.observed_count == 2
    assert subset.normal is None
    assert subset.object_id is None

    with pytest.raises(ea.EngineAgentError) as excinfo:
        observer.observe(ea.FrameSource(6, color=color))
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    newer = observer.observe(ea.FrameSource(8, color=color), channels=ea.CHANNEL_COLOR)
    assert newer.frame_id == 8
    observer.reset()
    assert observer.observed_count == 0
    assert observer.observe(ea.FrameSource(1, color=color), channels=ea.CHANNEL_COLOR).frame_id == 1

    with pytest.raises(ea.EngineAgentError):
        ea.FrameSource(0, color=color)
    with pytest.raises(ea.EngineAgentError):
        ea.FrameSource(1)
    with pytest.raises(ea.EngineAgentError):
        ea.FrameSource(1, color=color.astype(np.float32))
    with pytest.raises(ea.EngineAgentError):
        ea.FrameSource(1, color=color[..., :3])
    with pytest.raises(ea.EngineAgentError):
        ea.FrameSource(1, color=color[:, ::2, :])
    with pytest.raises(ea.EngineAgentError):
        ea.FrameSource(
            1,
            color=color,
            depth=np.zeros((height, width + 1), dtype=np.float32),
        )
    with pytest.raises(ea.EngineAgentError):
        ea.FrameSource(1, color=color, depth=depth.astype(np.float64))

    fresh_observer = ea.FrameObserver()
    fresh_source = ea.FrameSource(1, color=color)
    with pytest.raises(ea.EngineAgentError):
        fresh_observer.observe(fresh_source, channels=0)
    with pytest.raises(ea.EngineAgentError):
        fresh_observer.observe(fresh_source, channels=ea.CHANNEL_ALL)
    with pytest.raises(ea.EngineAgentError):
        fresh_observer.observe(fresh_source, channels=ea.CHANNEL_COLOR,
                               downsample=0)
    with pytest.raises(ea.EngineAgentError):
        fresh_observer.observe(fresh_source, channels=ea.CHANNEL_COLOR,
                               downsample=65)
    with pytest.raises(ea.EngineAgentError):
        fresh_observer.observe(fresh_source, channels=ea.CHANNEL_COLOR,
                               roi_x=width - 1, roi_y=0, roi_width=4,
                               roi_height=4)
    with pytest.raises(ea.EngineAgentError):
        fresh_observer.observe(fresh_source, channels=ea.CHANNEL_COLOR,
                               roi_x=0, roi_y=0, roi_width=0, roi_height=4)

    # Keepalive: a DLPack tensor owns the source state even after Python
    # wrappers go out of scope.
    def make_tensor():
        local_color = np.arange(4 * 5 * 4, dtype=np.uint8).reshape(4, 5, 4)
        local_source = ea.FrameSource(1, color=local_color)
        local_obs = ea.FrameObserver().observe(
            local_source, channels=ea.CHANNEL_COLOR
        )
        return local_obs.color, np.from_dlpack(local_obs.color)

    _, keepalive_tensor = make_tensor()
    gc.collect()
    assert keepalive_tensor.shape == (4, 5, 4)
    assert keepalive_tensor[3, 4, 3] == 4 * 5 * 4 - 1


def test_three_end_to_end_demos_run():
    scripts = [
        REPO_ROOT / "agent" / "python" / "examples" / "demo_scene_branch_trace.py",
        REPO_ROOT / "agent" / "python" / "examples" / "demo_preemption_pie.py",
        REPO_ROOT / "agent" / "python" / "examples" / "demo_observation_control_loop.py",
    ]
    for script in scripts:
        result = subprocess.run(
            [sys.executable, str(script)],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            timeout=120,
        )
        assert result.returncode == 0, (
            f"{script.name} failed:\nstdout:\n{result.stdout}\n"
            f"stderr:\n{result.stderr}"
        )
        assert "DEMO_OK" in result.stdout, result.stdout
