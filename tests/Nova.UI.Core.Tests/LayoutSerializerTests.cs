using Nova.UI.Core.Docking;
using Nova.UI.Core.Layout;
using Nova.UI.Core.Viewport;
using System.Text.Json.Nodes;

namespace Nova.UI.Core.Tests;

[TestClass]
public sealed class LayoutSerializerTests
{
    [TestMethod]
    public void Round_trip_preserves_normalized_values()
    {
        var layout = WorkspaceLayout.Default with
        {
            WindowWidth = 1440,
            WindowHeight = 900,
            HierarchyWidth = 280,
            InspectorWidth = 360,
            ConsoleHeight = 220,
            ShowConsole = false,
            ThemeId = "nova.light",
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNull(parsed.Layout.Dock);
        Assert.IsNotNull(parsed.DockWorkspace);
        Assert.AreEqual(DockWorkspace.CreateDefault().Digest, parsed.DockWorkspace!.Digest);
        Assert.AreEqual(280, parsed.Layout.HierarchyWidth, 0.001);
        Assert.AreEqual(360, parsed.Layout.InspectorWidth, 0.001);
        Assert.AreEqual(220, parsed.Layout.ConsoleHeight, 0.001);
        Assert.IsFalse(parsed.Layout.ShowConsole);
        Assert.AreEqual("nova.light", parsed.Layout.ThemeId);
    }

    [TestMethod]
    public void Corrupt_json_falls_back_to_defaults_without_throwing()
    {
        var parsed = WorkspaceLayoutSerializer.Deserialize("{ this is not json");

        Assert.IsTrue(parsed.UsedFallback);
        Assert.AreEqual(LayoutFallbackKind.Corrupt, parsed.FallbackKind);
        Assert.IsTrue(parsed.ShouldQuarantine);
        Assert.AreEqual(WorkspaceLayout.Default, parsed.Layout);
        Assert.IsNotNull(parsed.Reason);
    }

    [TestMethod]
    public void Unknown_schema_falls_back_to_defaults()
    {
        var json = WorkspaceLayoutSerializer.Serialize(WorkspaceLayout.Default)
            .Replace(
                $"\"schemaVersion\": {WorkspaceLayout.CurrentSchemaVersion}",
                "\"schemaVersion\": 99");

        var parsed = WorkspaceLayoutSerializer.Deserialize(json);
        Assert.IsTrue(parsed.UsedFallback);
        Assert.AreEqual(LayoutFallbackKind.UnsupportedSchema, parsed.FallbackKind);
        Assert.IsTrue(parsed.ShouldQuarantine);
        StringAssert.Contains(parsed.Reason, "schema");
        Assert.AreEqual(WorkspaceLayout.Default, parsed.Layout);
    }

    [TestMethod]
    public void Round_trip_preserves_viewport_bookmarks_and_ruler_segment()
    {
        var snapshot = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionOrthographic,
            1f, 2f, 3f,
            30f, -20f, 8f,
            60f, 5f,
            0.1f, 1000f,
            0.5f);

        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                Bookmarks =
                [
                    new ViewportCameraBookmark("Overview", snapshot),
                ],
                MeasureStart = new ViewportMeasurePoint(1f, 2f, 3f),
                MeasureEnd = new ViewportMeasurePoint(4f, 5f, 6f),
                TurntableOrbit = false,
            },
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        var viewport = parsed.Layout.Viewport;
        Assert.IsNotNull(viewport);
        Assert.IsNotNull(viewport.Bookmarks);
        Assert.AreEqual(1, viewport.Bookmarks!.Count);
        Assert.AreEqual("Overview", viewport.Bookmarks[0].Name);
        Assert.AreEqual(snapshot, viewport.Bookmarks[0].Snapshot);
        Assert.AreEqual(
            new ViewportMeasurePoint(1f, 2f, 3f),
            viewport.MeasureStart);
        Assert.AreEqual(
            new ViewportMeasurePoint(4f, 5f, 6f),
            viewport.MeasureEnd);
        Assert.IsFalse(viewport.TurntableOrbit);
    }

    [TestMethod]
    public void Ruler_measurements_round_trip_as_a_list()
    {
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                Measurements =
                [
                    new ViewportMeasureSegment(
                        new ViewportMeasurePoint(0f, 0f, 0f),
                        new ViewportMeasurePoint(3f, 4f, 0f)),
                    new ViewportMeasureSegment(
                        new ViewportMeasurePoint(10f, 0f, 0f),
                        new ViewportMeasurePoint(10f, 0f, 5f)),
                ],
                MeasureStart = new ViewportMeasurePoint(10f, 0f, 0f),
                MeasureEnd = new ViewportMeasurePoint(10f, 0f, 5f),
            },
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        var viewport = parsed.Layout.Viewport;
        Assert.IsNotNull(viewport);
        Assert.IsNotNull(viewport!.Measurements);
        Assert.AreEqual(2, viewport.Measurements!.Count);
        Assert.AreEqual(5d, viewport.Measurements[0].Length, 1e-6d);
        Assert.AreEqual(5d, viewport.Measurements[1].Length, 1e-6d);
        Assert.AreEqual(
            new ViewportMeasurePoint(10f, 0f, 0f),
            viewport.MeasureStart,
            "the v7 alias mirrors the last v8 segment");
        Assert.AreEqual(
            new ViewportMeasurePoint(10f, 0f, 5f),
            viewport.MeasureEnd,
            "the v7 alias mirrors the last v8 segment");
    }

    [TestMethod]
    public void Angle_measurement_vertex_round_trips_through_json()
    {
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                Measurements =
                [
                    new ViewportMeasureSegment(
                        new ViewportMeasurePoint(1f, 0f, 0f),
                        new ViewportMeasurePoint(0f, 0f, 1f),
                        new ViewportMeasurePoint(0f, 0f, 0f)),
                ],
                MeasureStart = new ViewportMeasurePoint(1f, 0f, 0f),
                MeasureEnd = new ViewportMeasurePoint(0f, 0f, 1f),
            },
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        var viewport = parsed.Layout.Viewport;
        Assert.IsNotNull(viewport?.Measurements);
        Assert.AreEqual(1, viewport!.Measurements!.Count);
        var segment = viewport.Measurements[0];
        Assert.IsTrue(segment.IsAngle);
        Assert.AreEqual(
            new ViewportMeasurePoint(0f, 0f, 0f), segment.Vertex);
        Assert.AreEqual(90d, segment.AngleDegrees, 1e-4d);
    }

    [TestMethod]
    public void Corrupt_angle_vertex_drops_the_annotation_instead_of_becoming_a_distance()
    {
        var normalized = LayoutValidator.Normalize(new WorkspaceLayout
        {
            Viewport = new ViewportWorkspaceState
            {
                Measurements =
                [
                    new ViewportMeasureSegment(
                        new ViewportMeasurePoint(1f, 0f, 0f),
                        new ViewportMeasurePoint(0f, 0f, 1f),
                        new ViewportMeasurePoint(float.NaN, 0f, 0f)),
                    new ViewportMeasureSegment(
                        new ViewportMeasurePoint(1f, 0f, 0f),
                        new ViewportMeasurePoint(0f, 0f, 1f)),
                ],
            },
        });

        var viewport = normalized.Viewport;
        Assert.IsNotNull(viewport?.Measurements);
        Assert.AreEqual(1, viewport!.Measurements!.Count,
            "only the well-formed distance segment survives");
        Assert.IsFalse(viewport.Measurements[0].IsAngle);
    }

    [TestMethod]
    public void Schema_v7_ruler_pair_migrates_into_the_measurement_list()
    {
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                MeasureStart = new ViewportMeasurePoint(1f, 2f, 3f),
                MeasureEnd = new ViewportMeasurePoint(4f, 5f, 6f),
            },
        };

        var node = JsonNode.Parse(
            WorkspaceLayoutSerializer.Serialize(layout))!.AsObject();
        node["schemaVersion"] = 7;
        node["viewport"]!.AsObject().Remove("measurements");

        var parsed = WorkspaceLayoutSerializer.Deserialize(node.ToJsonString());

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNotNull(parsed.Layout.Viewport);
        Assert.IsNotNull(parsed.Layout.Viewport!.Measurements);
        Assert.AreEqual(1, parsed.Layout.Viewport.Measurements!.Count);
        Assert.AreEqual(
            new ViewportMeasureSegment(
                new ViewportMeasurePoint(1f, 2f, 3f),
                new ViewportMeasurePoint(4f, 5f, 6f)),
            parsed.Layout.Viewport.Measurements[0]);
    }

    [TestMethod]
    public void Orbit_style_alone_is_persisted()
    {
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState { TurntableOrbit = false },
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNotNull(parsed.Layout.Viewport);
        Assert.IsFalse(parsed.Layout.Viewport!.TurntableOrbit);
        Assert.IsNull(parsed.Layout.Viewport.Bookmarks);
    }

    [TestMethod]
    public void Schema_v5_viewport_without_orbit_style_defaults_to_turntable()
    {
        var snapshot = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            0f, 0f, 0f, 45f, -30f, 10f, 60f, 5f, 0.1f, 1000f, 0f);
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                Bookmarks = [new ViewportCameraBookmark("Saved", snapshot)],
            },
        };

        var node = JsonNode.Parse(WorkspaceLayoutSerializer.Serialize(layout))!
            .AsObject();
        node["schemaVersion"] = 5;
        node["viewport"]!.AsObject().Remove("turntableOrbit");

        var parsed = WorkspaceLayoutSerializer.Deserialize(node.ToJsonString());

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNotNull(parsed.Layout.Viewport);
        Assert.IsTrue(parsed.Layout.Viewport!.TurntableOrbit,
            "older layouts default to turntable orbit");
    }

    [TestMethod]
    public void Display_preferences_round_trip_and_normalize()
    {
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                GridVisible = false,
                GridCellSize = 40f,
                GridOpacity = -2f,
                GridPlane = 9,
                OverlayMask = 0x7FFFFFFF,
                RenderMode = "Cavity",
                ShowNavigationHints = false,
                SnapEnabled = true,
                SnapMode = 99,
                SnapStep = -3f,
                RotationSnapDegrees = 0f,
                ScaleSnapStep = float.NaN,
                QuadView = true,
                ActiveViewportSlot = 9,
                QuadSplitX = -1f,
                QuadSplitY = 4f,
            },
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        var viewport = parsed.Layout.Viewport;
        Assert.IsNotNull(viewport);
        Assert.IsFalse(viewport!.GridVisible);
        Assert.AreEqual(40f, viewport.GridCellSize!.Value, 1e-4f);
        Assert.AreEqual(0f, viewport.GridOpacity!.Value, 1e-4f);
        Assert.AreEqual(2, viewport.GridPlane, "planes above YZ clamp to YZ");
        Assert.AreEqual(16383, viewport.OverlayMask,
            "the overlay mask stays inside the documented bits 0..13");
        Assert.AreEqual("Cavity", viewport.RenderMode);
        Assert.IsFalse(viewport.ShowNavigationHints);
        Assert.IsTrue(viewport.SnapEnabled);
        Assert.AreEqual(5, viewport.SnapMode,
            "unknown snap ordinals clamp to the last known mode (Face)");
        Assert.AreEqual(0.01f, viewport.SnapStep!.Value, 1e-4f);
        Assert.AreEqual(1f, viewport.RotationSnapDegrees!.Value, 1e-4f);
        Assert.IsNull(viewport.ScaleSnapStep,
            "a non-finite snap step falls back to the default and is omitted");
        Assert.IsTrue(viewport.QuadView);
        Assert.AreEqual(4, viewport.ActiveViewportSlot,
            "pane indexes clamp to the four native slots");
        Assert.AreEqual(0.1f, viewport.QuadSplitX!.Value, 1e-4f);
        Assert.AreEqual(0.9f, viewport.QuadSplitY!.Value, 1e-4f);
    }

    [TestMethod]
    public void Quad_slot_cameras_normalize_and_keep_slot_order()
    {
        var perspective = new ViewportCameraSnapshot(
            ViewportCameraState.ProjectionPerspective,
            0f, 0f, 0f, 90f, 0f, 10f, 60f, 5f, 0.1f, 1000f);
        var normalized = LayoutValidator.Normalize(new WorkspaceLayout
        {
            Viewport = new ViewportWorkspaceState
            {
                SlotCameras =
                [
                    new ViewportSlotCamera(4, perspective),
                    new ViewportSlotCamera(1, perspective),
                    new ViewportSlotCamera(9, perspective),
                    new ViewportSlotCamera(2, new ViewportCameraSnapshot(
                        ViewportCameraState.ProjectionOrthographic,
                        float.NaN, 0f, 0f, 0f, 0f, float.NaN, float.NaN, 5f,
                        float.NaN, 2000f)),
                ],
            },
        });

        var viewport = normalized.Viewport;
        Assert.IsNotNull(viewport);
        Assert.IsNotNull(viewport!.SlotCameras);
        Assert.AreEqual(2, viewport.SlotCameras!.Count,
            "slot 1 aliases the live camera, invalid slots are dropped");
        Assert.AreEqual(2, viewport.SlotCameras[0].Slot);
        Assert.AreEqual(4, viewport.SlotCameras[1].Slot);

        var slot2 = viewport.SlotCameras[0].Snapshot;
        Assert.AreEqual(ViewportCameraState.ProjectionOrthographic,
            slot2.Projection);
        Assert.AreEqual(10f, slot2.Distance, 1e-4f,
            "a non-finite distance falls back to the default");
        Assert.AreEqual(60f, slot2.FieldOfView, 1e-4f,
            "a non-finite field of view falls back to the default");
        Assert.IsTrue(slot2.FarPlane > slot2.NearPlane);
    }

    [TestMethod]
    public void Unknown_render_mode_is_not_restored()
    {
        var normalized = LayoutValidator.Normalize(new WorkspaceLayout
        {
            Viewport = new ViewportWorkspaceState
            {
                GridVisible = false,
                RenderMode = "Material Preview",
            },
        });

        Assert.IsNotNull(normalized.Viewport);
        Assert.IsFalse(normalized.Viewport!.GridVisible);
        Assert.IsNull(normalized.Viewport.RenderMode,
            "an unknown mode falls back to the Shaded default");
    }

    [TestMethod]
    public void Schema_v6_layout_without_display_preferences_still_loads()
    {
        var json = WorkspaceLayoutSerializer.Serialize(
                WorkspaceLayout.Default with { ThemeId = "nova.light" })
            .Replace(
                $"\"schemaVersion\": {WorkspaceLayout.CurrentSchemaVersion}",
                "\"schemaVersion\": 6");

        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNull(parsed.Layout.Viewport);
        Assert.AreEqual("nova.light", parsed.Layout.ThemeId);
    }

    [TestMethod]
    public void Normalization_sanitizes_viewport_state()
    {
        var bookmarks = Enumerable.Range(0, 70)
            .Select(index => new ViewportCameraBookmark(
                index % 5 == 0 ? "   " : $" View {index} ",
                new ViewportCameraSnapshot(
                    0, float.NaN, 0, 0, 0, 0, -3f, 0, 0,
                    float.NaN, -5f, 0)))
            .ToArray();

        var normalized = LayoutValidator.Normalize(new WorkspaceLayout
        {
            Viewport = new ViewportWorkspaceState
            {
                Bookmarks = bookmarks,
                MeasureStart = new ViewportMeasurePoint(float.NaN, 0f, 0f),
                MeasureEnd = new ViewportMeasurePoint(1f, 2f, 3f),
            },
        });

        var viewport = normalized.Viewport;
        Assert.IsNotNull(viewport);
        Assert.IsTrue(viewport.Bookmarks!.Count <= 64);
        Assert.IsTrue(viewport.Bookmarks.All(bookmark =>
            !string.IsNullOrWhiteSpace(bookmark.Name)));
        Assert.IsTrue(viewport.Bookmarks.All(bookmark => bookmark.Name == bookmark.Name.Trim()));
        Assert.AreEqual(0, viewport.Bookmarks[0].Snapshot.Projection);
        Assert.AreEqual(0f, viewport.Bookmarks[0].Snapshot.FocusX, 1e-4f);
        Assert.AreEqual(0.1f, viewport.Bookmarks[0].Snapshot.Distance, 1e-4f);
        Assert.IsTrue(viewport.Bookmarks[0].Snapshot.FarPlane
            > viewport.Bookmarks[0].Snapshot.NearPlane);
        Assert.IsNull(viewport.MeasureStart,
            "a segment with a non-finite endpoint is dropped whole");
        Assert.IsNull(viewport.MeasureEnd);
        Assert.IsNull(viewport.Measurements);
    }

    [TestMethod]
    public void Explicit_display_defaults_normalize_to_no_viewport_block()
    {
        var normalized = LayoutValidator.Normalize(new WorkspaceLayout
        {
            Viewport = new ViewportWorkspaceState
            {
                GridVisible = true,
                GridCellSize = 1f,
                GridOpacity = 0.5f,
                GridPlane = 0,
                OverlayMask = 25,
                RenderMode = "Shaded",
                ShowNavigationHints = true,
                SnapEnabled = false,
                SnapMode = 0,
                SnapStep = 0.25f,
                RotationSnapDegrees = 15f,
                ScaleSnapStep = 0.1f,
                QuadView = false,
                ActiveViewportSlot = 1,
                QuadSplitX = 0.5f,
                QuadSplitY = 0.5f,
                CursorX = 0f,
                CursorY = 0f,
                CursorZ = 0f,
            },
        });

        Assert.IsNull(normalized.Viewport,
            "defaults must collapse so applying the layout stays idempotent");
    }

    [TestMethod]
    public void Snap_preferences_round_trip_and_omit_defaults()
    {
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                SnapEnabled = true,
                SnapMode = 5,
                SnapStep = 1.5f,
                RotationSnapDegrees = 30f,
                ScaleSnapStep = 0.5f,
            },
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNotNull(parsed.Layout.Viewport);
        Assert.IsTrue(parsed.Layout.Viewport!.SnapEnabled);
        Assert.AreEqual(5, parsed.Layout.Viewport.SnapMode);
        Assert.AreEqual(1.5f, parsed.Layout.Viewport.SnapStep!.Value, 1e-4f);
        Assert.AreEqual(30f, parsed.Layout.Viewport.RotationSnapDegrees!.Value,
            1e-4f);
        Assert.AreEqual(0.5f, parsed.Layout.Viewport.ScaleSnapStep!.Value,
            1e-4f);
    }

    [TestMethod]
    public void Cursor_round_trips_and_omits_the_origin()
    {
        var layout = WorkspaceLayout.Default with
        {
            Viewport = new ViewportWorkspaceState
            {
                CursorX = 1.5f,
                CursorY = -2.25f,
                CursorZ = 3.75f,
            },
        };

        var json = WorkspaceLayoutSerializer.Serialize(layout);
        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNotNull(parsed.Layout.Viewport);
        Assert.AreEqual(1.5f, parsed.Layout.Viewport!.CursorX!.Value, 1e-4f);
        Assert.AreEqual(-2.25f, parsed.Layout.Viewport.CursorY!.Value, 1e-4f);
        Assert.AreEqual(3.75f, parsed.Layout.Viewport.CursorZ!.Value, 1e-4f);

        var origin = LayoutValidator.Normalize(new WorkspaceLayout
        {
            Viewport = new ViewportWorkspaceState
            {
                CursorX = 0f,
                CursorY = 0f,
                CursorZ = 0f,
            },
        });
        Assert.IsNull(origin.Viewport,
            "an origin cursor must not create a redundant viewport block");
    }

    [TestMethod]
    public void Cursor_coordinates_normalize_finite_and_in_range()
    {
        var normalized = LayoutValidator.Normalize(new WorkspaceLayout
        {
            Viewport = new ViewportWorkspaceState
            {
                CursorX = float.NaN,
                CursorY = 2_000_000f,
                CursorZ = -3f,
            },
        });

        Assert.IsNotNull(normalized.Viewport);
        Assert.IsNull(normalized.Viewport!.CursorX,
            "non-finite coordinates fall back to the omitted origin");
        Assert.AreEqual(1_000_000f, normalized.Viewport.CursorY!.Value, 1e-4f);
        Assert.AreEqual(-3f, normalized.Viewport.CursorZ!.Value, 1e-4f);
    }

    [TestMethod]
    public void Schema_v4_layout_without_viewport_state_still_loads()
    {
        var json = WorkspaceLayoutSerializer.Serialize(
                WorkspaceLayout.Default with { ThemeId = "nova.light" })
            .Replace(
                $"\"schemaVersion\": {WorkspaceLayout.CurrentSchemaVersion}",
                "\"schemaVersion\": 4");

        var parsed = WorkspaceLayoutSerializer.Deserialize(json);

        Assert.IsFalse(parsed.UsedFallback);
        Assert.IsNull(parsed.Layout.Viewport);
        Assert.AreEqual("nova.light", parsed.Layout.ThemeId);
    }

    [TestMethod]
    public void Normalization_clamps_greedy_and_invalid_layouts()
    {
        var normalized = LayoutValidator.Normalize(new WorkspaceLayout
        {
            WindowWidth = 1000,
            WindowHeight = 700,
            HierarchyWidth = 5000,
            InspectorWidth = double.NaN,
            ConsoleHeight = -4,
        });

        Assert.IsTrue(normalized.HierarchyWidth <= 640);
        Assert.IsTrue(normalized.InspectorWidth >= WorkspaceLayout.MinPanelWidth);
        Assert.IsTrue(normalized.InspectorWidth <= WorkspaceLayout.Default.InspectorWidth);
        Assert.AreEqual(WorkspaceLayout.MinConsoleHeight, normalized.ConsoleHeight, 0.001);
        Assert.IsTrue(normalized.HierarchyWidth + normalized.InspectorWidth <= 680);
    }
}
