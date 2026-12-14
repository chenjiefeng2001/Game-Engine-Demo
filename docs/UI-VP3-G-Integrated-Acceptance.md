# UI-VP3-G — Integrated Verification

**Status**: CLOSED / PASS

## Automated baselines

| Test | Debug | Release |
|---|---:|---:|
| `test_bridge` | 178/178 | 178/178 |
| `test_pick_transport` | 9/9 | 9/9 |
| `test_renderer` | 24/24 | 24/24 |
| `test_viewport_resize` | 17/17 | 15/15 |
| Managed focused viewport/selection/ABI | 23/23 | 23/23 |
| HierarchySelectionTests | 7/7 | 7/7 |

ABI remains **v1.23 / 76 ops**. Picking remains
`capacity=1 + PICK_BUSY`; no new queue and no Latest-Wins.

## Native evidence

- VP3-A point picking: Direct/RenderGraph, overlap, parent/child, hidden,
  generation and busy contract.
- VP3-B region picking: full/reverse region, partial/occlusion, hidden, empty,
  stale, header/count delivery, consumed once.
- VP3-C hover: stable entity mapping, current-frame/generation metadata, no
  pick result, invalid pointer clear, resize invalidation, pixel delta.
- VP3-D selection visual: multi-ID mapping and pixel delta.

## Real Editor evidence

- Direct and RenderGraph, Debug and Release:
  - point pick, marquee, Ctrl/Shift, empty clear;
  - hover input and no selection mutation;
  - selection highlight and multi-selection;
  - standard and resized/compact layouts.

## Known issue

`B6 MeshGuidValue` timeout remains `KNOWN ISSUE — NOT CLOSED`; it is isolated
from VP3 picking/selection and is not misreported as passing.

## Final state

`UI-VP3 — CLOSED — COMPLETE — PRODUCTION 3D PICKING & SELECTION WORKFLOW DELIVERED`
