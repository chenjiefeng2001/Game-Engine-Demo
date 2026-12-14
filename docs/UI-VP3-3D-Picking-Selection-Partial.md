# UI-VP3 - 3D Picking & Selection

**Status**: CLOSED — COMPLETE — PRODUCTION 3D PICKING & SELECTION WORKFLOW DELIVERED

## Implemented

- Production 3D Object-ID pass for mesh geometry:
  - `mesh_pick.vert` + existing integer `pick.frag` write Entity IDs to
    `GL_COLOR_ATTACHMENT1`;
  - `MeshRenderer::RenderObjectIds` draws mesh VAO spans with `u_MVP` and
    `u_EntityID`;
  - `Application` runs the 3D ID pass after the color pass and restores draw
    buffers;
  - the 3D pass runs for Direct and RenderGraph paths.
- CPU broadphase:
  - `EngineHost::AnyMeshUnderPickRay` builds the camera ray from the current
    published camera, tests mesh world AABBs (parent transforms included), and
    only enables the 3D narrowphase when a mesh candidate intersects.
- Object-ID attachment is cleared before the 2D/3D passes for every pick
  request, preventing stale IDs from a previous frame.
- Shared selection integration:
  - viewport pick hits call `HierarchySelectionService` with replace/add/toggle;
  - the hierarchy ListBox synchronizes multi-selection from the shared set;
  - hierarchy selection updates the shared primary/anchor IDs.
- Pointer selection:
  - left click requests a pick on release;
  - Ctrl toggles; Shift adds;
  - left drag opens a marquee. On release it submits one Region Pick request
    (no per-move readbacks); the frame result is applied through the shared
    selection service with Ctrl/Shift replace/add/toggle semantics.
- VP3-B precise GPU-region marquee:
  - ABI v1.23, 76 ops; additive Fetch-only
    `ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT = 75`;
  - existing 32-byte `PickResultPacket` is unchanged;
  - Region submission reuses `PICK` with `arg0 = 1` and
    `floatArg = [x0,y0,x1,y1]` in framebuffer top-left canonical pixels;
  - `RegionPickResultHeader` is 64 bytes + sorted `RegionPickEntity` IDs; IDs
    are stable Scene Entity IDs, not Object-ID/GameObject IDs;
  - Fetch is two-stage: header-only returns `total_count` without consuming;
    complete delivery requires `written_count == total_count`; incomplete
    buffers are not truncated or consumed; results are consumed once;
  - Direct and RenderGraph read the production Object-ID attachment over the
    clipped rectangle into the reusable `m_RegionPickScratch` buffer, discard
    background/no-hit sentinels and invalid IDs, deduplicate, then publish one
    Coordinator result;
  - CPU broadphase projects each mesh world AABB into the region and gates the
    GPU pass; it is conservative across the near plane and never filters
    occluders out of the GPU read;
  - surface/scene generation and request validity are checked after readback;
    resize in the request frame publishes `REGION_PICK_STALE`;
  - region and point picks share `capacity=1` / `PICK_BUSY` with no separate
    queue or Latest-Wins path.
- PICK-01 root cause: the transport test selected the first arbitrary content
  pixel, which could be a DebugDraw axis. The happy path now prefers a
  cyan/blue pickable sprite pixel. `test_pick_transport` is 9/9 PASS.

## Evidence

- `test_bridge` Debug 177/177; Release 177/177.
- `test_pick_transport` Debug 9/9; Release 9/9.
- Native `Production3DObjectIdPickHitsMesh`: Direct and RenderGraph both return
  `HIT` with a resolved `entity_index`; a ray that misses the mesh returns
  `NO_HIT` and performs no 3D ID draws.
- Native `Production3DObjectIdPickOverlapDirectAndRenderGraph`:
  - stable RevisionStore project, two mesh entities, parent/child relation;
  - Object-ID attachment readback through a runtime test seam;
  - front overlap, back-only visible region, hidden Mesh exclusion;
  - Frame ID, RequestSequence, Surface/Scene Generation;
  - capacity=1 PICK_BUSY: second request rejected without replacing the first,
    first result keeps identity, later request accepted after release;
  - Direct and RenderGraph both PASS.
  - Region cases in the same fixture: full viewport returns both stable scene
    IDs; whole-region reverse drag returns both; overlap-only region returns
    only the visible front entity (occluded back excluded); empty region
    returns Completed with 0 IDs; hidden entity excluded; resize request frame
    returns Stale/0; header-only query does not consume; complete fetch is
    delivered once; point/region share PICK_BUSY.
- Real Debug Editor multi-mesh:
  - Direct and RenderGraph both select front mesh in overlap and back child
    in its exclusive visible region;
  - empty-space click clears selection;
  - rapid center + back-down click: first request accepted, second PICK_BUSY,
    final selection remains the first entity; no busy result overwrite;
  - precise marquee: full viewport left-to-right and right-to-left both selected
    both meshes (badge 2, hierarchy multi-highlight, Inspector BackChild);
  - Ctrl marquee toggled both off (badge 0); Shift marquee added both back
    (badge 2); empty top-left marquee cleared selection (badge 0);
  - repeated after switching Direct -> RenderGraph (badge 2, frame advanced);
  - compact/resized viewport (984x448) repeated full-region selection for both
    Direct and RenderGraph; Ctrl/Shift semantics passed after resize.
- First-frame Camera pending is retained until 3D resources create the camera;
  it is no longer dropped before the camera exists.
- Managed focused viewport/selection/ABI suite: 19/19 PASS (Debug and Release).
- Real Release Editor (`--m1import-host` fixture): Direct and RenderGraph
  full marquee badge 2, Ctrl toggle badge 0, Shift add badge 2.
- Real Debug Editor:
  - 2D sprite click selected `Pad_W` and synchronized the hierarchy row and
    selection badge;
  - marquee drag selected 4 entities and highlighted the matching hierarchy
    rows;
  - proper RevisionStore-published Mesh fixture: click on visible triangle
    selected `PickMesh`, synchronized the hierarchy row, selection badge and
    Inspector entity/transform;
  - the same click was repeated after switching to RenderGraph: badge 1 and
    hierarchy/Inspector remained synchronized.

## Final status

- VP3-A, VP3-B, VP3-C, VP3-D, VP3-E, VP3-E0, VP3-F and VP3-G are CLOSED.
- Hover highlight and selection outline/multi-highlight are implemented with
  the same Object-ID attachment and Direct/RenderGraph parity.
- Shared selection, keyboard commands and AddToSelection UIA are integrated.
- B6 `MeshGuidValue` timeout remains a separate known issue.
- VP3 is CLOSED — COMPLETE; UI-VP4 is CLOSED — COMPLETE; VP5 is next.