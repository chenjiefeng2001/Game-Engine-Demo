"""End-to-end demo 3: zero-copy vision Observe -> Decide -> Act -> Step loop.

NumPy frame surfaces are wrapped by the native FrameObserver; ROI/downsample
views are consumed through the Python Buffer Protocol (read-only NumPy arrays)
and DLPack (read-only DLPack 1.0 capsules) without copying pixels. Two runs with
the same seed and inputs produce identical state hashes and decisions.
"""

import hashlib
import json

import numpy as np

from _bootstrap import add_sdk_to_path

add_sdk_to_path()
import engine_agent as ea  # noqa: E402


def run_loop(steps: int = 80) -> dict:
    height, width = 48, 64
    color = np.zeros((height, width, 4), dtype=np.uint8)
    depth = np.zeros((height, width), dtype=np.float32)
    object_id = np.zeros((height, width), dtype=np.uint32)
    normal = np.zeros((height, width, 3), dtype=np.float32)
    normal[..., 1] = 1.0
    velocity = np.zeros((height, width, 2), dtype=np.float32)

    xs = np.arange(width, dtype=np.float32)[None, :]
    ys = np.arange(height, dtype=np.float32)[:, None]
    base_depth = (xs * 0.05 + ys * 0.03).astype(np.float32)
    x_grid = np.broadcast_to(xs, (height, width))
    y_grid = np.broadcast_to(ys, (height, width))
    base_color = np.stack(
        [
            (x_grid + y_grid).astype(np.uint8),
            (x_grid * 2).astype(np.uint8),
            (y_grid * 3).astype(np.uint8),
            np.full((height, width), 255, dtype=np.uint8),
        ],
        axis=-1,
    )
    base_ids = ((np.floor(xs / 16) + 2 * np.floor(ys / 16)) % 4).astype(
        np.uint32
    )

    with ea.Session(
        permissions=ea.PERMISSION_ALL,
        max_entities_per_transaction=64,
        actor_tag="agent:demo-vision",
    ) as session:
        agent = session.create_entity("VisionAgent")
        session.batch_set_properties([(agent, "target_id", "2")])
        session.configure_stepper(9001, 0.01)
        observer = ea.FrameObserver()
        checksum = hashlib.sha256()
        source_ptr = color.ctypes.data

        for step in range(1, steps + 1):
            # Mutate the caller-owned frame buffers in place (no reallocation).
            depth[...] = base_depth + np.float32(step * 0.01)
            color[...] = (base_color.astype(np.uint16) + step).astype(np.uint8)
            object_id[...] = (base_ids + step) % 4
            velocity[..., 0] = np.float32(step * 0.005)
            velocity[..., 1] = -velocity[..., 0]

            source = ea.FrameSource(
                step,
                color=color,
                depth=depth,
                object_id=object_id,
                normal=normal,
                velocity=velocity,
            )
            channels = ea.CHANNEL_ALL if step % 2 == 0 else (
                ea.CHANNEL_COLOR | ea.CHANNEL_DEPTH | ea.CHANNEL_OBJECT_ID
            )
            observation = observer.observe(
                source,
                channels=channels,
                roi_x=4,
                roi_y=4,
                roi_width=40,
                roi_height=24,
                downsample=4,
            )
            assert observation.complete
            depth_frame = np.from_dlpack(observation.depth)
            color_frame = np.asarray(observation.color)
            case_frame = np.asarray(observation.object_id)
            assert not depth_frame.flags.writeable
            assert not color_frame.flags.writeable
            assert observation.color.data_ptr == (
                color.ctypes.data + 4 * color.strides[0] + 4 * color.strides[1]
            )
            assert observation.depth.data_ptr == (
                depth.ctypes.data + 4 * depth.strides[0] + 4 * depth.strides[1]
            )
            if step % 2 == 0:
                assert observation.normal is not None
                assert np.from_dlpack(observation.normal).shape == (6, 10, 3)

            target_id = ((2 + step) % 4)
            target_pixels = int(np.count_nonzero(case_frame == target_id))
            mean_depth = float(depth_frame.mean())
            lamp = int(color_frame[..., 0].max())
            decision_x = mean_depth + target_pixels * 0.01
            decision_y = lamp * 0.001
            checksum.update(
                f"{step}:{target_pixels}:{mean_depth:.5f}:{lamp}".encode()
            )

            session.batch_set_transforms(
                [(agent, (decision_x, decision_y, float(step) * 0.1))]
            )
            session.step_frames(1)

        assert color.ctypes.data == source_ptr
        assert observer.observed_count == steps
        info = session.stepper_info
        assert info["frame_index"] == steps
        return {
            "steps": steps,
            "state_hash": str(info["state_hash"]),
            "observed_count": observer.observed_count,
            "checksum": checksum.hexdigest(),
            "agent_position": session.get_entity_transform(agent)["position"],
            "color_base_pointer": source_ptr,
        }


def main() -> None:
    first = run_loop()
    second = run_loop()
    assert first["state_hash"] == second["state_hash"]
    assert first["checksum"] == second["checksum"]
    assert first["agent_position"] == second["agent_position"]
    print("DEMO_OK observation_control_loop " + json.dumps(first, sort_keys=True))


if __name__ == "__main__":
    main()
