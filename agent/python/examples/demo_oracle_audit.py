"""End-to-end demo 4: stateless spatial / health oracle audit over a scene
description, producing deterministic repair suggestions for an agent.
"""

import json

from _bootstrap import add_sdk_to_path

add_sdk_to_path()
import engine_agent as ea  # noqa: E402


def run_audit() -> dict:
    scene = [
        {"id": 1, "min": (0.0, 0.0, 0.0), "max": (1.0, 1.0, 1.0)},
        {"id": 2, "min": (0.5, 0.0, 0.0), "max": (1.5, 1.5, 1.0)},
        {"id": 3, "min": (3.0, 2.0, 0.0), "max": (4.0, 3.0, 1.0)},
        {"id": 4, "min": (0.0, 4.0, 0.0), "max": (1.0, 5.0, 1.0)},
    ]
    overlaps = ea.spatial_find_overlaps(scene)
    penetrations = ea.spatial_find_penetrations(scene)
    floating = ea.spatial_find_floating(scene, ground_y=0.0, tolerance=0.01)

    ray_hits = ea.spatial_raycast(
        (-10.0, 2.5, 0.5), (1.0, 0.0, 0.0), [scene[2]], 100.0
    )
    occlusion = ea.spatial_query_occlusion(
        (-10.0, 0.5, 0.5),
        {"min": (4.0, 0.0, 0.0), "max": (5.0, 1.0, 1.0)},
        [scene[0], scene[1]],
    )

    health_entities = [
        {
            "entity_id": 1,
            "name": "Ground",
            "scale": (1.0, 1.0, 1.0),
        },
        {
            "entity_id": 2,
            "name": "Crate",
            "scale": (1.0, 1.0, 1.0),
            "broken_asset_refs": 1,
            "uv_overlap_count": 2,
            "flipped_normals": 3,
        },
        {
            "entity_id": 3,
            "name": "Giant",
            "scale": (500.0, 1.0, 1.0),
        },
        {
            "entity_id": 4,
            "name": "Invalid",
            "scale": (0.0, 1.0, 1.0),
        },
    ]
    issues = ea.health_collect_issues(
        health_entities,
        shader_errors=[{"node_id": 7, "message": "undeclared identifier"}],
    )
    severity_counts = {
        "info": sum(1 for i in issues if i["severity"] == ea.HEALTH_SEVERITY_INFO),
        "warning": sum(
            1 for i in issues if i["severity"] == ea.HEALTH_SEVERITY_WARNING
        ),
        "error": sum(1 for i in issues if i["severity"] == ea.HEALTH_SEVERITY_ERROR),
    }
    actions = sorted({issue["suggested_action_id"] for issue in issues})
    assert overlaps == [{"a": 1, "b": 2}]
    assert len(penetrations) == 1
    assert floating == [3, 4]
    assert ray_hits and ray_hits[0]["id"] == 3
    assert occlusion["occluded"] is True and occlusion["occluder_id"] == 1
    assert actions == sorted(
        [
            "fix_shader_compile_error",
            "repair_broken_asset_references",
            "repack_uv_islands",
            "recalculate_normals_outside",
            "normalize_entity_scale",
            "reset_entity_scale",
        ]
    )
    return {
        "overlap_pairs": len(overlaps),
        "penetration_depth": penetrations[0]["depth"],
        "floating_ids": floating,
        "ray_hits": len(ray_hits),
        "occluded_by": occlusion["occluder_id"],
        "issue_count": len(issues),
        "severity_counts": severity_counts,
        "repair_actions": actions,
    }


def main() -> None:
    result = run_audit()
    print("DEMO_OK oracle_audit " + json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
