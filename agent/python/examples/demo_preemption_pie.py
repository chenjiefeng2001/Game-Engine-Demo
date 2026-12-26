"""End-to-end demo 2: human-first preemption gate, PIE snapshot isolation,
simulated input injection and deterministic stop restoration.
"""

import json

from _bootstrap import add_sdk_to_path

add_sdk_to_path()
import engine_agent as ea  # noqa: E402


def run_preemption_and_pie() -> dict:
    with ea.Session(
        permissions=ea.PERMISSION_ALL,
        max_entities_per_transaction=32,
        max_step_milliseconds=16,
        actor_tag="agent:demo-copilot",
    ) as session:
        player = session.create_entity("Player")
        session.batch_set_properties([(player, "score", "0")])
        session.configure_stepper(777, 0.01)
        original_count = session.entity_count
        original_position = session.get_entity_transform(player)["position"]

        # Human typing preempts every agent mutation until cleared.
        session.notify_human_input()
        assert session.is_preempted is True
        blocked_codes = []
        for action in (
            lambda: session.create_entity("Blocked"),
            lambda: session.batch_set_properties([(player, "score", "1")]),
            lambda: session.begin_branch(),
        ):
            try:
                action()
            except ea.EngineAgentError as error:
                blocked_codes.append(error.code)
        assert blocked_codes == [
            ea.ERR_PREEMPTED,
            ea.ERR_PREEMPTED,
            ea.ERR_PREEMPTED,
        ]
        assert session.entity_count == original_count
        assert session.get_entity_property(player, "score") == "0"
        session.clear_preemption()
        assert session.is_preempted is False

        session.batch_set_properties([(player, "score", "10")])
        session.pie_play()
        pie = session.pie_info
        assert pie["state"] == 1 and pie["play_count"] == 1

        # Runtime edits and spawned entities live only inside the PIE snapshot.
        runtime_spawn = session.create_entity("RuntimeSpawn")
        assert runtime_spawn.is_valid
        assert session.entity_count == original_count + 1
        session.batch_set_transforms([(player, (12, 3, -4))])
        assert session.get_entity_transform(player)["position"] == (
            12.0,
            3.0,
            -4.0,
        )

        session.pie_inject_input(
            [
                {"code": 65, "value": 1.0, "device": 0, "action": 0},
                (66, 1.0, 0, 1),
                {"code": 0, "value": 0.75, "device": 2, "action": 2},
            ]
        )
        assert session.pie_info["input_pending"] == 3
        session.pie_pause()
        assert session.pie_info["state"] == 2 and session.pie_info["step_requested"] is False
        session.pie_step()
        assert session.pie_info["step_requested"] is True
        session.step_frames(1)
        session.pie_stop()

        # Stop restores the authoritative editing snapshot and clears replay
        # queue state; agent edits from before Play remain intact.
        after = session.pie_info
        assert after["state"] == 0 and after["stop_count"] == 1
        assert after["input_pending"] == 0
        assert session.entity_count == original_count
        assert not session.is_entity_handle_valid(runtime_spawn)
        assert session.get_entity_transform(player)["position"] == original_position
        assert session.get_entity_property(player, "score") == "10"

        session.step_frames(2)
        info = session.stepper_info
        return {
            "blocked_codes": blocked_codes,
            "play_count": after["play_count"],
            "stop_count": after["stop_count"],
            "input_consumed": after["input_consumed"],
            "entities_after_stop": session.entity_count,
            "state_hash": str(info["state_hash"]),
            "player_position": session.get_entity_transform(player)["position"],
        }


def main() -> None:
    result = run_preemption_and_pie()
    print("DEMO_OK preemption_pie " + json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
