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
    assert ea.abi_version() == ea.ABI_VERSION == (1 << 16) | 10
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


def test_spatial_and_health_oracle_bindings():
    ray_entities = [
        {"id": 10, "min": (-0.5, -1, -1), "max": (0.5, 1, 1)},
        (5, (-2, -1, -1), (-1.5, 1, 1)),
        {"id": 7, "bounds": {"min": (-2, 5, -1), "max": (2, 6, 1)}},
    ]
    hits = ea.spatial_raycast((-5, 0, 0), (1, 0, 0), ray_entities, 100.0)
    assert [hit["id"] for hit in hits] == [5, 10]
    assert abs(hits[0]["distance"] - 3.0) < 1e-5
    assert hits[1]["point"] == (-0.5, 0.0, 0.0)
    assert hits[1]["normal"] == (-1.0, 0.0, 0.0)
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.spatial_raycast((-5, 0, 0), (1, 0, 0), ray_entities, -1.0)
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.spatial_raycast(
            (-5, 0, 0), (1, 0, 0),
            [{"id": 1, "min": (0, float("nan"), 0), "max": (1, 1, 1)}], 10.0
        )
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.spatial_find_overlaps(
            [{"id": 1, "min": (0, 0, 0), "max": (1, 1, 1)}] * 1025
        )
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT

    overlap_entities = [
        {"id": 1, "min": (0, 0, 0), "max": (2, 2, 2)},
        {"id": 2, "min": (1, 1, 1), "max": (3, 3, 3)},
        {"id": 3, "min": (5, 5, 5), "max": (6, 6, 6)},
    ]
    assert ea.spatial_find_overlaps(overlap_entities) == [{"a": 1, "b": 2}]
    penetrations = ea.spatial_find_penetrations(overlap_entities)
    assert len(penetrations) == 1
    assert penetrations[0]["a"] == 1 and penetrations[0]["b"] == 2
    assert abs(penetrations[0]["depth"] - 1.0) < 1e-5
    assert penetrations[0]["normal"] == (1.0, 0.0, 0.0)

    support_entities = [
        {"id": 1, "min": (0, 0, 0), "max": (1, 1, 1)},
        {"id": 2, "min": (3, 2, 0), "max": (4, 3, 1)},
        {"id": 3, "min": (0.5, 1, 0), "max": (1.5, 2, 1)},
        {"id": 4, "min": (2, 2, 0), "max": (3, 3, 1)},
    ]
    assert ea.spatial_find_floating(support_entities, 0.0, 0.01) == [2, 4]
    assert ea.spatial_is_supported(
        (support_entities[2]["min"], support_entities[2]["max"]),
        3, support_entities, 0.0, 0.01
    )
    assert not ea.spatial_is_supported(
        {"min": (3, 2, 0), "max": (4, 3, 1)}, 2, support_entities, 0.0, 0.01
    )
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.spatial_is_supported(
            {"min": (0, 0, 0), "max": (1, 1, 1)}, 1, support_entities, 0.0, -1.0
        )
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT

    assert ea.spatial_classify_relation(
        {"min": (2, 2, 2), "max": (4, 4, 4)},
        {"min": (0, 0, 0), "max": (10, 10, 10)},
        (0, 0, 1),
    ) == ea.RELATIVE_INSIDE
    assert ea.spatial_classify_relation(
        {"min": (5, 0, 0), "max": (6, 1, 1)},
        {"min": (0, 0, 0), "max": (1, 1, 1)},
        (1, 0, 0),
    ) == ea.RELATIVE_IN_FRONT
    assert ea.spatial_classify_relation(
        {"min": (0, 5, 0), "max": (1, 6, 1)},
        {"min": (0, 0, 0), "max": (1, 1, 1)},
        (0, 0, 1),
    ) == ea.RELATIVE_ABOVE
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.spatial_classify_relation(
            {"min": (1, 1, 1), "max": (0, 0, 0)},
            {"min": (0, 0, 0), "max": (1, 1, 1)},
            (0, 0, 1),
        )
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT

    frustum_entities = [
        {"id": 7, "min": (-0.2, -0.2, -0.2), "max": (0.2, 0.2, 0.2)},
        {"id": 3, "min": (-0.8, -0.8, -0.8), "max": (-0.4, -0.4, -0.4)},
        {"id": 9, "min": (4, 4, 4), "max": (5, 5, 5)},
    ]
    identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    assert ea.spatial_find_aabbs_in_frustum(frustum_entities, identity) == [3, 7]
    nan_matrix = [float("nan")] + [0.0] * 15
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.spatial_find_aabbs_in_frustum(frustum_entities, nan_matrix)
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.spatial_find_aabbs_in_frustum(frustum_entities, [1, 2, 3])
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT

    occlusion = ea.spatial_query_occlusion(
        (-10, 0, 0),
        {"min": (4, -1, -1), "max": (6, 1, 1)},
        [
            {"id": 4, "min": (0, -1, -1), "max": (1, 1, 1)},
            {"id": 2, "min": (-9, -0.5, -0.5), "max": (-8.5, 0.5, 0.5)},
        ],
    )
    assert occlusion["occluded"] is True
    assert occlusion["occluder_id"] == 2 and occlusion["distance"] > 0.0
    behind = ea.spatial_query_occlusion(
        (-10, 0, 0), {"min": (4, -1, -1), "max": (6, 1, 1)},
        [{"id": 6, "min": (8, -1, -1), "max": (9, 1, 1)}],
    )
    assert behind == {"occluded": False, "occluder_id": 0, "distance": 0.0}

    clean = {"entity_id": 5, "name": "Clean", "scale": (1, 1, 1)}
    assert ea.health_collect_issues([clean]) == []
    broken = {
        "entity_id": 2,
        "name": "Broken",
        "scale": (float("nan"), 1.0, 1.0),
        "missing_asset_refs": 2,
        "broken_asset_refs": 1,
        "zero_weight_vertices": 3,
        "non_normalized_weight_vertices": 4,
        "uv_overlap_count": 5,
        "uv_max_stretch": 6.0,
        "flipped_normals": 7,
        "non_manifold_edges": 8,
    }
    huge = {"id": 9, "name": "Huge", "scale": (1000, 1, 1)}
    tiny = {"entity_id": 10, "name": "Tiny", "scale": (0.0001, 1, 1)}
    issues = ea.health_collect_issues(
        [clean, broken, huge, tiny],
        shader_errors=[
            {"node_id": 7, "message": "undeclared identifier"},
            (3, "type mismatch"),
        ],
    )
    assert len(issues) == 13
    assert issues[0]["entity_id"] == 0
    assert issues[0]["code"] == ea.HEALTH_ISSUE_SHADER_COMPILE_ERROR
    assert issues[0]["severity"] == ea.HEALTH_SEVERITY_ERROR
    assert issues[0]["detail"] == "type mismatch"
    invalid_scale = next(
        issue for issue in issues
        if issue["entity_id"] == 2 and issue["code"] == ea.HEALTH_ISSUE_INVALID_SCALE
    )
    assert invalid_scale["suggested_action_id"] == "reset_entity_scale"
    missing = next(
        issue for issue in issues
        if issue["entity_id"] == 2
        and issue["code"] == ea.HEALTH_ISSUE_MISSING_ASSET_GUID
    )
    assert missing["severity"] == ea.HEALTH_SEVERITY_WARNING
    assert missing["suggested_action_id"] == "relink_missing_assets"
    assert "2" in missing["detail"]
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.health_collect_issues(
            [clean], shader_errors=[{"node_id": 1, "message": ""}]
        )
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.health_collect_issues([{"entity_id": 1, "name": "x" * 128}])
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT
    with pytest.raises(ea.EngineAgentError) as excinfo:
        ea.health_collect_issues([clean], scale_min=0.0)
    assert excinfo.value.code == ea.ERR_INVALID_ARGUMENT


def test_domain_adapter_bindings():
    quad_positions = [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)]
    quad_indices = [0, 1, 2, 2, 3, 0]

    # UV adapter
    uv = ea.UvAdapter(quad_positions, quad_indices)
    assert uv.vertex_count == 4 and uv.triangle_count == 2
    before = uv.analyze()
    assert before["degenerate_faces"] == 2
    with pytest.raises(ea.EngineAgentError):
        uv.repair("planar_x", 0.01)  # XY plane collapses on X
    after = uv.repair("planar_z", 0.01)
    assert after["degenerate_faces"] == 0
    assert after["overlapping_faces"] == 0
    assert after["max_area_distortion"] <= 1.0
    assert after["max_angle_distortion_degrees"] == 0.0
    assert len(uv.uvs()) == 4
    uv.pin([0, 3])
    with pytest.raises(ea.EngineAgentError):
        uv.unwrap("planar_z")
    with pytest.raises(ea.EngineAgentError):
        uv.pack(0.01)
    uv.clear_pins()
    uv.write_to_mesh(0)
    exported = uv.export_mesh()
    assert len(exported["positions"]) == 4
    assert len(exported["indices"]) == 6
    assert exported["uvs"][0] == pytest.approx(uv.uvs()[0])
    with pytest.raises(ea.EngineAgentError):
        uv.write_to_mesh(3)
    with pytest.raises(ea.EngineAgentError):
        uv.unwrap("unknown_projection")
    with pytest.raises(ea.EngineAgentError):
        ea.UvAdapter(quad_positions, [0, 1, 99])
    assert uv.pack(0.01, True) is None

    # Material graph adapter
    material = ea.MaterialGraphAdapter()
    empty_compile = material.compile()
    assert empty_compile["ok"] is False
    assert any(
        issue["code"] == "compile.output.missing" and
        issue["severity"] == 1
        for issue in empty_compile["issues"]
    )
    repaired = material.auto_repair_compile()
    assert repaired["ok"] is True and len(repaired["repaired_node_ids"]) == 1
    assert material.node_count == 1
    output_id = material.nodes()[0]["id"]
    color_id = material.add_node("Color", -200, 0, "Tint")
    with pytest.raises(ea.EngineAgentError):
        material.add_node("NoSuchKind", 0, 0)
    with pytest.raises(ea.EngineAgentError):
        material.add_node("Output", 10, 10)
    link_id = material.add_link(color_id, 0, output_id, 0)
    assert material.link_count == 1
    material.set_node_values(color_id, [0.0, 1.0, 0.0, 1.0])
    compiled = material.compile()
    assert compiled["ok"] is True and "MaterialGraphSurface" in compiled["glsl"]
    preview = material.render_preview(32, 32)
    assert preview["width"] == 32 and preview["height"] == 32
    assert len(preview["rgba"]) == 32 * 32 * 4
    with pytest.raises(ea.EngineAgentError):
        material.set_node_values(color_id, [1, 2, 3])
    with pytest.raises(ea.EngineAgentError):
        material.set_node_values(color_id, [float("nan"), 0, 0, 1])
    assert material.nodes()[1]["kind"] == "Color"
    material.remove_link(link_id)
    material.remove_node(color_id)
    assert material.link_count == 0 and material.node_count == 1

    # Animation adapter
    anim = ea.AnimationAdapter()
    pos_track = anim.add_track("Position", "vec3")
    anim.set_track_target(pos_track, "Hero", "position")
    anim.add_keyframe(pos_track, 0.0, [0, 0, 0])
    anim.add_keyframe(pos_track, 1.0, [2, 0, 0])
    anim.add_keyframe(pos_track, 2.0, [4, 0, 0])
    assert anim.track_count == 1 and anim.duration == 2.0
    assert anim.sample_track(pos_track, 0.5) == pytest.approx(
        (1.0, 0.0, 0.0, 0.0)
    )
    pose = anim.sample_pose("Hero", 0.5)
    assert pose["has_position"] and pose["position"] == pytest.approx(
        (1.0, 0.0, 0.0)
    )
    assert not pose["has_rotation"]
    with pytest.raises(ea.EngineAgentError):
        anim.sample_pose("Missing", 0.5)
    anim.set_track_interpolation(pos_track, "step")
    assert anim.sample_pose("Hero", 0.75)["position"] == pytest.approx(
        (0.0, 0.0, 0.0)
    )
    anim.set_track_interpolation(pos_track, "linear")
    anim.retime(2.0, 0.0)
    assert anim.duration == 4.0
    assert anim.sample_track(pos_track, 2.0)[0] == pytest.approx(2.0)
    remaining = anim.reduce_track_keys(pos_track, 0.1)
    assert remaining == 2
    anim.retime(0.5, 0.0)
    assert anim.duration == 2.0
    float_track = anim.add_track("Curve", "float")
    anim.set_track_target(float_track, "Hero", "custom")
    anim.add_keyframe(float_track, 0.0, [0.0])
    anim.add_keyframe(float_track, 0.26, [26.0])
    anim.add_keyframe(float_track, 2.0, [100.0])
    anim.quantize_track(float_track, 0.5)
    assert anim.sample_track(float_track, 0.5)[0] == pytest.approx(26.0)
    anim.set_loop_mode("loop")
    with pytest.raises(ea.EngineAgentError):
        anim.add_keyframe(9999, 0.0, [0.0])
    with pytest.raises(ea.EngineAgentError):
        anim.add_keyframe(pos_track, -1.0, [0.0])
    with pytest.raises(ea.EngineAgentError):
        anim.add_keyframe(pos_track, 1.0, [float("inf"), 0.0])
    with pytest.raises(ea.EngineAgentError):
        anim.set_loop_mode("bounce")
    anim.remove_keyframe(pos_track, 1)
    with pytest.raises(ea.EngineAgentError):
        anim.remove_keyframe(pos_track, 9999)
    anim.remove_track(float_track)
    assert anim.track_count == 1

    # Rig adapter
    rig = ea.RigAdapter()
    root = rig.add_bone("Root", 0)
    child = rig.add_bone("Child", root, (2, 0, 0))
    assert rig.bone_count == 2
    rig.rename_bone(child, "Arm")
    with pytest.raises(ea.EngineAgentError):
        rig.rename_bone(root, "Arm")
    with pytest.raises(ea.EngineAgentError):
        rig.set_parent(root, child)
    with pytest.raises(ea.EngineAgentError):
        rig.set_bone_local_pose(child, (0, 0, 0), (0, 0, 0), (0, 0, 0))
    rig.set_vertex_positions([(-1, 0, 0), (1, 0, 0)])
    rig.auto_bind(4)
    assert rig.diagnose_weights() == []
    snapshot = rig.skin_snapshot()
    assert snapshot["vertex_count"] == 2 and snapshot["bone_count"] == 2
    assert sum(snapshot["weights"][0]) == pytest.approx(1.0)
    with pytest.raises(ea.EngineAgentError):
        rig.normalize_weights()  # already normalized
    bind_deformed = rig.deform_vertices()
    assert bind_deformed[1] == pytest.approx((1.0, 0.0, 0.0))
    rig.set_bone_local_pose(child, (5, 0, 0), (0, 0, 0), (1, 1, 1))
    posed = rig.deform_vertices()
    assert posed[1][0] > 2.0
    assert posed[0][0] == pytest.approx(-0.25, abs=0.05)
    pose_eval = rig.evaluate_pose()
    assert len(pose_eval["skinning"]) == 2
    assert len(pose_eval["skinning"][0]) == 16
    rig.reset_pose_to_bind()
    assert rig.deform_vertices()[1] == pytest.approx((1.0, 0.0, 0.0))
    mirrored = rig.mirror_weights(0, 0.01)
    assert mirrored == 2
    with pytest.raises(ea.EngineAgentError):
        rig.mirror_weights(4, 0.01)
    rig.cleanup_weights(0.01, 2)
    rig.smooth_weights([0, 1, 0], 1, 0.25)
    skeleton = rig.build_runtime_skeleton()
    assert skeleton["bone_count"] == 2 and skeleton["skinning_count"] == 2
    with pytest.raises(ea.EngineAgentError):
        rig.remove_bone(9999)

    # Sculpt adapter
    sculpt = ea.SculptAdapter(quad_positions, quad_indices, "Relief")
    assert sculpt.is_valid and sculpt.triangle_count == 2
    assert sculpt.diagnose() == []
    sculpt.set_locked([0], True)
    sculpt.brush("draw", (0, 0, 0), 1.5, 0.2, falloff=1.0)
    vertices = sculpt.mesh()["vertices"]
    assert vertices[0]["locked"] and vertices[0]["position"][1] == 0.0
    assert vertices[1]["position"][1] > 0.0
    sculpt.paint_mask((0, 0, 0), 2.0, 0.5)
    sculpt.invert_mask()
    assert sculpt.mesh()["vertices"][1]["mask"] == pytest.approx(0.5)
    sculpt.blur_mask(1)
    sculpt.grow_mask(1, 0.5)
    sculpt.shrink_mask(1, 0.5)
    sculpt.clear_mask()
    sculpt.recompute_normals()
    sculpt.smooth(1)
    sculpt.subdivide(1)
    assert sculpt.triangle_count == 8
    with pytest.raises(ea.EngineAgentError):
        sculpt.subdivide(4)
    with pytest.raises(ea.EngineAgentError):
        sculpt.brush("unknown", (0, 0, 0), 1.0, 0.1)
    with pytest.raises(ea.EngineAgentError):
        sculpt.symmetrize(5)
    closed_vertices = [
        (0.1, 0, 0), (0.2, 0, 0), (1, 0, 0), (0, 0, 1)
    ]
    closed = ea.SculptAdapter(closed_vertices, [0, 2, 3, 1, 2, 3])
    closed.decimate(1.0)
    assert closed.vertex_count == 3
    half = ea.SculptAdapter([(1, 0, 0), (2, 0, 0), (1, 0, 1)], [0, 1, 2])
    half.symmetrize(0, True, 1e-4)
    assert half.triangle_count == 2 and half.vertex_count == 6
    with pytest.raises(ea.EngineAgentError):
        ea.SculptAdapter([(0, 0, 0), (1, 0, 0)], [0, 1, 9])

    # Procedural mesh adapter
    proc = ea.ProceduralMeshAdapter()
    assert not proc.is_valid
    proc.create_cube(2.0)
    stats = proc.analyze()
    assert stats["vertex_count"] == 24 and stats["triangle_count"] == 12
    assert stats["surface_area"] == pytest.approx(24.0)
    assert stats["signed_volume"] == pytest.approx(8.0)
    assert stats["bounds_size"] == pytest.approx((2.0, 2.0, 2.0))
    identity = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    translate = list(identity)
    translate[12] = 5.0
    proc.bake_transform(translate)
    assert proc.center_to_origin() == pytest.approx((5.0, 0.0, 0.0))
    assert proc.analyze()["bounds_min"] == pytest.approx((-1.0, -1.0, -1.0))
    with pytest.raises(ea.EngineAgentError):
        proc.bake_transform([1, 2, 3])
    with pytest.raises(ea.EngineAgentError):
        proc.create_plane(0.0, 1.0)
    proc.create_plane(2.0, 2.0)
    proc.proportional_translate([0], (0, 1, 0), 3.0, "linear")
    positions = proc.mesh()["positions"]
    assert positions[0][1] == pytest.approx(1.0)
    assert positions[1][1] == pytest.approx(1.0 / 3.0, abs=1e-4)
    proc.subdivide_faces([0])
    assert proc.triangle_count == 5
    with pytest.raises(ea.EngineAgentError):
        proc.subdivide_faces([9999])
    proc.create_plane(2.0, 2.0)
    proc.extrude_faces([0], (0, 1, 0))
    assert proc.triangle_count > 2
    proc.create_plane(2.0, 2.0)
    proc.extrude_faces_along_normals([0], 0.5)
    assert proc.triangle_count > 2
    proc.create_plane(2.0, 2.0)
    proc.bevel_faces([0], 0.25, 0.1, 2)
    assert proc.triangle_count > 2
    proc.create_plane(2.0, 2.0)
    proc.cleanup(weld_by_distance=False)
    with pytest.raises(ea.EngineAgentError):
        proc.cleanup(weld_threshold=0.0)
    combined = ea.ProceduralMeshAdapter()
    combined.set_mesh(
        [(-1, 0, -1), (1, 0, -1), (1, 0, 1), (-1, 0, 1),
         (10, 0, 0), (11, 0, 0), (10, 0, 1)],
        [0, 1, 2, 2, 3, 0, 4, 5, 6],
    )
    parts = combined.split_components()
    assert [part["vertex_count"] for part in parts] == [4, 3]
    combined.remove_small_components(4)
    assert combined.analyze()["vertex_count"] == 4
    combined.set_mesh(
        [(-1, 0, -1), (1, 0, -1), (1, 0, 1), (-1, 0, 1),
         (10, 0, 0), (11, 0, 0), (10, 0, 1)],
        [0, 1, 2, 2, 3, 0, 4, 5, 6],
    )
    combined.keep_largest_component()
    assert combined.analyze()["vertex_count"] == 4
    half_proc = ea.ProceduralMeshAdapter()
    half_proc.set_mesh([(1, 0, 0), (2, 0, 0), (1, 0, 1)], [0, 1, 2])
    half_proc.symmetrize(0, True, 1e-4)
    assert half_proc.analyze()["vertex_count"] == 6
    half_proc.recalculate_normals()


def test_three_end_to_end_demos_run():
    scripts = [
        REPO_ROOT / "agent" / "python" / "examples" / "demo_scene_branch_trace.py",
        REPO_ROOT / "agent" / "python" / "examples" / "demo_preemption_pie.py",
        REPO_ROOT / "agent" / "python" / "examples" / "demo_observation_control_loop.py",
        REPO_ROOT / "agent" / "python" / "examples" / "demo_oracle_audit.py",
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
