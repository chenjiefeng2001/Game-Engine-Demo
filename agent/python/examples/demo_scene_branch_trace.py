"""End-to-end demo 1: scene editing agent with transactions, speculative
branch rollback/commit, deterministic stepping, diff summary and trace replay.
"""

import hashlib
import json

from _bootstrap import add_sdk_to_path

add_sdk_to_path()
import engine_agent as ea  # noqa: E402


def run_scene_agent() -> dict:
    with ea.Session(
        permissions=ea.PERMISSION_ALL,
        max_entities_per_transaction=16,
        max_step_milliseconds=8,
        actor_tag="agent:demo-scene",
    ) as session:
        created = session.batch_create_entities(
            [
                {"name": "Terrain", "position": (0, -1, 0)},
                {"name": "Hero", "position": (2, 0, 0)},
                {"name": "CrateA", "position": (4, 0, 0)},
                {"name": "CrateB", "position": (6, 0, 0)},
            ]
        )
        terrain, hero, crate_a, crate_b = created
        session.batch_set_properties(
            [
                (hero, "hp", "100"),
                (crate_a, "durability", "10"),
                (crate_b, "durability", "10"),
            ]
        )

        session.begin_transaction()
        session.batch_align_entities([crate_a, crate_b], 0, 4.0)
        assert session.budget_info["modified_entities"] == 2
        session.record_entity_modifications(2)
        assert session.budget_info["modified_entities"] == 4
        session.commit_transaction()

        session.configure_stepper(20260406, 0.02)
        session.step_frames(3)
        step = session.stepper_info
        assert step["frame_index"] == 3 and step["state_hash"] != 0

        # Speculative branch: risky edit is rolled back automatically when the
        # context manager exits without commit.
        with session.begin_branch() as risky:
            session.batch_set_properties(
                [(hero, "hp", "5"), (crate_a, "durability", "1")]
            )
            session.batch_set_transforms([(hero, (99, 99, 99))])
            assert session.get_entity_property(hero, "hp") == "5"
            assert risky.is_active
        assert session.get_entity_property(hero, "hp") == "100"
        assert session.get_entity_property(crate_a, "durability") == "10"
        assert session.get_entity_transform(hero)["position"] == (
            2.0,
            0.0,
            0.0,
        )

        # Desired changes inside a committed branch survive and enter history.
        with session.begin_branch() as accepted:
            session.batch_set_properties(
                [(hero, "hp", "80"), (crate_a, "durability", "4")]
            )
            session.batch_scatter_entities(
                [crate_a, crate_b], (4, 0, 0), (2, 0, 0), 2
            )
            accepted.commit()
        assert not accepted.is_active
        assert session.get_entity_property(hero, "hp") == "80"
        assert session.get_entity_property(crate_a, "durability") == "4"

        session.clear_diff_summary()
        session.record_pass_timing("shadow", True, 0.75)
        session.record_pass_timing("opaque", False, 1.25)
        session.step_frames(2)
        diff = session.diff_info
        assert diff["pass_count"] == 2
        assert abs(diff["gpu_total_ms"] - 0.75) < 1e-6

        session.step_frames(1)
        final_step = session.stepper_info
        trace = session.export_trace_jsonl()
        replayed_hash = ea.replay_stepper_trace_jsonl(trace)
        assert replayed_hash == final_step["state_hash"]
        assert session.audit_count > 0
        audit = session.get_audit_entry(0)
        assert audit["actor_tag"] == "agent:demo-scene"

        return {
            "entities": session.entity_count,
            "state_hash": str(final_step["state_hash"]),
            "trace_sha256": hashlib.sha256(trace.encode("utf-8")).hexdigest(),
            "hero_hp": session.get_entity_property(hero, "hp"),
            "crate_a_position": session.get_entity_transform(crate_a)[
                "position"
            ],
            "trace_lines": len(trace.strip().splitlines()),
        }


def main() -> None:
    result = run_scene_agent()
    print("DEMO_OK scene_branch_trace " + json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
