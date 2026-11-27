using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Automation;
using AvaloniaEditor.Native;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

[TestClass]
public sealed class ViewportGizmoUITests
{
    private const string ChatTitleFragment = "M1IMPORT-HOST";
    private static readonly TimeSpan UiTimeout = TimeSpan.FromSeconds(60);

    [TestMethod]
    public void Gizmo_translate_rotate_scale_stable_scene_id_space_and_undo()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp4gizmo_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            PrepareGizmoProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectFirstHierarchyItem(main);
            WaitForValue(main, "PosX", "2.0");
            WaitForValue(main, "RotZ", "45.0");
            WaitForValue(main, "ScaleX", "2.0");

            var handle = new IntPtr(main!.Current.NativeWindowHandle);
            ShowWindow(handle, SwRestore);
            _ = SetForegroundWindow(handle);
            Thread.Sleep(300);

            ClickWhenEnabled(main, "GizmoTranslateBtn");
            var worldHints = WaitForGizmoHints(main);
            Assert.IsTrue(worldHints.Contains("depth=1", StringComparison.Ordinal),
                          "actual scene depth is fetched for occlusion: " + worldHints);
            Assert.AreNotEqual("", ParseField(worldHints, "label0"),
                               "X label is visible in World space: " + worldHints);
            var worldDirection = AxisDirection(worldHints);
            string worldLabel = ParseField(worldHints, "label0");
            DragGizmoAxis(main, handle);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0", UiTimeout,
                      "world translate changes PosX");
            string movedX = ReadValue(main!, "PosX");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");
            ClickWhenEnabled(main, "RedoSceneBtn");
            WaitForValue(main, "PosX", movedX);
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");
            EscapeCancelGizmo(main, handle);
            WaitForValue(main, "PosX", "2.0");

            ClickWhenEnabled(main, "GizmoSpaceToggle");
            var localHints = WaitForGizmoHints(main);
            Assert.IsTrue(localHints.Contains("space=1", StringComparison.Ordinal),
                          "space toggle reports Local: " + localHints);
            Assert.AreNotEqual(worldLabel, ParseField(localHints, "label0"),
                               "X label follows the Local axis: " + localHints);
            var localDirection = AxisDirection(localHints);
            double directionDelta = Math.Abs(worldDirection.X * localDirection.X +
                                             worldDirection.Y * localDirection.Y);
            Assert.IsTrue(directionDelta < 0.999,
                          "Local X axis screen direction differs from World: "
                          + worldDirection + " vs " + localDirection);
            DragGizmoAxis(main, handle);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0" ||
                            ReadValue(main!, "PosY") != "0.0",
                      UiTimeout, "local translate changes world-space position");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");
            WaitForValue(main, "PosY", "0.0");

            ClickWhenEnabled(main, "GizmoRotateBtn");
            DragGizmoRing(main, handle, axis: 0);
            WaitUntil(() => ReadValue(main!, "RotX") != "0.0", UiTimeout,
                      "rotate gizmo changes RotX");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "RotX", "0.0");
            WaitForValue(main, "RotZ", "45.0");

            ClickWhenEnabled(main, "GizmoScaleBtn");
            WaitForGizmoHints(main);
            DragGizmoAxis(main, handle);
            WaitUntil(() => ReadValue(main!, "ScaleX") != "2.0", UiTimeout,
                      "scale gizmo changes ScaleX");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "ScaleX", "2.0");

            var renderer = WaitFor(() =>
                FindByAutomationId(main, "ViewportRendererPathSelector"),
                UiTimeout, "ViewportRendererPathSelector");
            SelectComboBoxItem(renderer, 1);
            Thread.Sleep(600);
            ClickWhenEnabled(main, "GizmoTranslateBtn");
            var renderGraphHints = WaitForGizmoHints(main);
            Assert.IsTrue(renderGraphHints.Contains("depth=1", StringComparison.Ordinal),
                          "RenderGraph gizmo uses actual scene depth: "
                          + renderGraphHints);
            DragGizmoAxis(main, handle);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0", UiTimeout,
                      "RenderGraph translate changes PosX");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");

            SetWindowPos(handle, IntPtr.Zero, 0, 0, 916, 639,
                         SwpNoMove | SwpNoZOrder | SwpNoActivate);
            Thread.Sleep(1000);
            ClickWhenEnabled(main, "GizmoTranslateBtn");
            var compactHints = WaitForGizmoHints(main);
            Assert.IsTrue(compactHints.Contains("depth=1", StringComparison.Ordinal),
                          "compact viewport gizmo uses depth: " + compactHints);
            Assert.AreNotEqual("", ParseField(compactHints, "label0"),
                               "compact viewport keeps axis labels: " + compactHints);
            DragGizmoAxis(main, handle);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0", UiTimeout,
                      "compact viewport translate changes PosX");

            SetWindowPos(handle, IntPtr.Zero, 0, 0, 1440, 900,
                         SwpNoMove | SwpNoZOrder | SwpNoActivate);
            Thread.Sleep(700);
            ClickWhenEnabled(main, "DeleteEntityBtn");
            WaitUntil(() => ReadValue(main!, "GizmoScreenHints") == "", UiTimeout,
                      "gizmo clears when the selected entity is deleted");
            Console.WriteLine("[VP4UI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP4UI] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Gizmo_multi_selection_center_pivot_group_translate_and_undo()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp4group_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            PrepareMultiGizmoProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectHierarchyItem(main, 0);
            WaitForValue(main, "PosX", "2.0");
            AddToSelection(main, 1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");

            var handle = new IntPtr(main!.Current.NativeWindowHandle);
            ShowWindow(handle, SwRestore);
            _ = SetForegroundWindow(handle);
            Thread.Sleep(300);

            ClickWhenEnabled(main, "GizmoTranslateBtn");
            string centerHints = WaitForGizmoHints(main);
            var centerOrigin = Origin(centerHints);
            Assert.IsTrue(centerHints.Contains("pivot=0", StringComparison.Ordinal),
                          "default pivot is Center: " + centerHints);

            ClickWhenEnabled(main, "GizmoPivotToggle");
            string pivotHints = WaitForGizmoHints(main);
            Assert.IsTrue(pivotHints.Contains("pivot=1", StringComparison.Ordinal),
                          "pivot toggle reports Pivot: " + pivotHints);
            var pivotOrigin = Origin(pivotHints);
            double pivotDelta = Math.Sqrt(
                Math.Pow(centerOrigin.X - pivotOrigin.X, 2) +
                Math.Pow(centerOrigin.Y - pivotOrigin.Y, 2));
            Assert.IsTrue(pivotDelta > 5,
                          "Center and Pivot overlay origins differ: " + pivotDelta);

            ClickWhenEnabled(main, "GizmoPivotToggle");
            string restoredHints = WaitForGizmoHints(main);
            Assert.IsTrue(restoredHints.Contains("pivot=0", StringComparison.Ordinal),
                          "pivot toggle restores Center: " + restoredHints);

            DragGizmoAxis(main, handle);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0", UiTimeout,
                      "group translate changes primary PosX");
            SelectHierarchyItem(main, 1);
            WaitUntil(() => ReadValue(main!, "PosX") != "-2.0", UiTimeout,
                      "group translate changes second member PosX");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "-2.0");
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "group undo restores the first member");

            SelectHierarchyItem(main, 0);
            AddToSelection(main, 1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            var beforeRotate = new[]
            {
                ReadValue(main, "PosX"), ReadValue(main, "PosY"),
                ReadValue(main, "PosZ"), ReadValue(main, "RotX"),
                ReadValue(main, "RotY"), ReadValue(main, "RotZ")
            };
            ClickWhenEnabled(main, "GizmoRotateBtn");
            DragGizmoRing(main, handle, axis: 0);
            WaitUntil(() => RotationChanged(main, beforeRotate), UiTimeout,
                      "group rotate changes the primary member");
            ClickWhenEnabled(main, "UndoSceneBtn");
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "group rotate undo restores the first member");
            Assert.IsTrue(SelectRowWithPosition(main, "-2.0", "2.0"),
                          "group rotate undo restores the second member");

            SelectHierarchyItem(main, 0);
            AddToSelection(main, 1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            ClickWhenEnabled(main, "GizmoScaleBtn");
            string scaleHints = WaitForGizmoHints(main);
            var scaleCenter = HintPoint(scaleHints, "center");
            DragFromTo(handle, scaleCenter.X, scaleCenter.Y,
                       scaleCenter.X + 40, scaleCenter.Y);
            WaitUntil(() => ReadValue(main!, "ScaleX") != "1.0", UiTimeout,
                      "group uniform scale changes the primary member");
            ClickWhenEnabled(main, "UndoSceneBtn");
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "group scale undo restores positions");
            Assert.IsTrue(SelectRowWithPosition(main, "-2.0", "2.0"),
                          "group scale undo restores the second member");

            Console.WriteLine("[VP4GROUPUI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP4GROUPUI] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Gizmo_depth_occlusion_hides_occluded_handles_and_restores()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp4depth_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "models"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "models", "vp4_quad.obj"),
                BuildQuadObj());
            File.WriteAllText(Path.Combine(scratch, "assets", "models", "vp4_quad.mtl"),
                "newmtl MatVP4\nKd 1 1 1\n");
            PrepareGizmoProject(scratch);
            string guid = ImportMesh(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectTab(main, "Asset Browser");
            SelectMeshAsset(main);
            ClickWhenEnabled(main, "AddMeshToSceneBtn");
            WaitUntil(() => HierarchyItems(main).Count >= 2, UiTimeout,
                      "occluder mesh appears in hierarchy");
            WaitForViewportNonClear(main, 1024, UiTimeout);
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "select gizmo target behind the occluder");

            var handle = new IntPtr(main!.Current.NativeWindowHandle);
            ShowWindow(handle, SwRestore);
            _ = SetForegroundWindow(handle);
            Thread.Sleep(300);
            ClickWhenEnabled(main, "GizmoTranslateBtn");
            string occludedHints = WaitForGizmoHints(main);
            Assert.IsTrue(occludedHints.Contains("depth=1", StringComparison.Ordinal),
                          "actual scene depth was fetched: " + occludedHints);
            string axisEnds = ParseField(occludedHints, "axisEnds");
            Assert.AreEqual("000", axisEnds,
                            "fully occluded axis handles are hidden: " + occludedHints);
            Assert.IsFalse(occludedHints.Contains(";ring0=", StringComparison.Ordinal) ||
                           occludedHints.Contains(";ring1=", StringComparison.Ordinal) ||
                           occludedHints.Contains(";ring2=", StringComparison.Ordinal),
                           "fully occluded rotation rings are hidden: " + occludedHints);

            var renderer = WaitFor(() =>
                FindByAutomationId(main, "ViewportRendererPathSelector"),
                UiTimeout, "ViewportRendererPathSelector");
            SelectComboBoxItem(renderer, 1);
            Thread.Sleep(600);
            string renderGraphOccluded = WaitForGizmoHints(main);
            Assert.IsTrue(renderGraphOccluded.Contains("depth=1", StringComparison.Ordinal),
                          "RenderGraph depth is fetched: " + renderGraphOccluded);
            Assert.AreEqual("000", ParseField(renderGraphOccluded, "axisEnds"),
                            "RenderGraph hides fully occluded handles: "
                            + renderGraphOccluded);

            Assert.IsTrue(SelectRowWithPosition(main, "0.0", "0.0"),
                          "select the occluder mesh");
            SetValue(main, "PosX", "100");
            ClickWhenEnabled(main, "ApplyTransformBtn");
            WaitForValue(main, "PosX", "100.0");
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "select gizmo target after moving the occluder");
            ClickWhenEnabled(main, "GizmoTranslateBtn");
            string visibleHints = WaitForGizmoHints(main);
            Assert.IsTrue(visibleHints.Contains("depth=1", StringComparison.Ordinal),
                          "actual scene depth was fetched after clearing occlusion: "
                          + visibleHints);
            Assert.AreNotEqual("000", ParseField(visibleHints, "axisEnds"),
                               "unoccluded axis handles return: " + visibleHints);
            Assert.IsTrue(visibleHints.Contains(";ring0=", StringComparison.Ordinal) ||
                          visibleHints.Contains(";ring1=", StringComparison.Ordinal) ||
                          visibleHints.Contains(";ring2=", StringComparison.Ordinal),
                          "rotation rings are visible after clearing occlusion: "
                          + visibleHints);

            Console.WriteLine("[VP4DEPTHUI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP4DEPTHUI] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Gizmo_plane_center_and_label_handles_drive_transactions()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp4handles_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            PrepareHandleProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectFirstHierarchyItem(main);
            WaitForValue(main, "PosX", "2.0");
            WaitForValue(main, "PosY", "0.0");
            WaitForValue(main, "ScaleX", "1.0");

            var handle = new IntPtr(main!.Current.NativeWindowHandle);
            ShowWindow(handle, SwRestore);
            _ = SetForegroundWindow(handle);
            Thread.Sleep(300);

            ClickWhenEnabled(main, "GizmoTranslateBtn");
            string hints = WaitForGizmoHints(main);
            var label = HintPoint(hints, "label0");
            var axisDirection = AxisDirection(hints);
            DragFromTo(handle, label.X, label.Y,
                       label.X + axisDirection.X * 40,
                       label.Y + axisDirection.Y * 40);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0", UiTimeout,
                      "label hit drives axis translate");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");

            hints = WaitForGizmoHints(main);
            var plane = HintPoint(hints, "plane0");
            DragFromTo(handle, plane.X, plane.Y, plane.X + 36, plane.Y + 36);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0" ||
                            ReadValue(main!, "PosY") != "0.0",
                      UiTimeout, "plane handle changes two axes");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");
            WaitForValue(main, "PosY", "0.0");

            hints = WaitForGizmoHints(main);
            var center = HintPoint(hints, "center");
            DragFromTo(handle, center.X, center.Y,
                       center.X + 40, center.Y - 20);
            WaitUntil(() => ReadValue(main!, "PosX") != "2.0" ||
                            ReadValue(main!, "PosY") != "0.0",
                      UiTimeout, "screen-plane center handle translates");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");
            WaitForValue(main, "PosY", "0.0");

            ClickWhenEnabled(main, "GizmoScaleBtn");
            hints = WaitForGizmoHints(main);
            center = HintPoint(hints, "center");
            DragFromTo(handle, center.X, center.Y, center.X + 40, center.Y);
            WaitUntil(() => ReadValue(main!, "ScaleX") != "1.0" &&
                            ReadValue(main!, "ScaleY") != "1.0" &&
                            ReadValue(main!, "ScaleZ") != "1.0",
                      UiTimeout, "uniform center scale changes all axes");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "ScaleX", "1.0");
            WaitForValue(main, "ScaleY", "1.0");
            WaitForValue(main, "ScaleZ", "1.0");

            hints = WaitForGizmoHints(main);
            plane = HintPoint(hints, "plane0");
            DragFromTo(handle, plane.X, plane.Y, plane.X + 36, plane.Y + 36);
            WaitUntil(() => ReadValue(main!, "ScaleX") != "1.0" ||
                            ReadValue(main!, "ScaleY") != "1.0",
                      UiTimeout, "plane scale changes the two plane axes");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "ScaleX", "1.0");
            WaitForValue(main, "ScaleY", "1.0");

            Console.WriteLine("[VP4HANDLEUI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP4HANDLEUI] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Grid_toggle_size_opacity_and_renderer_paths()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp5grid_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            PrepareHandleProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectFirstHierarchyItem(main);
            WaitForViewportNonClear(main, 1, UiTimeout);
            Thread.Sleep(500);
            int gridOn = ReadNonClear(main);

            ToggleWhenEnabled(main, "ViewportGridToggle");
            Thread.Sleep(700);
            int gridOff = ReadNonClear(main);
            Assert.IsTrue(gridOff < gridOn,
                          "grid pixels disappear when hidden: on=" + gridOn
                          + " off=" + gridOff);

            ToggleWhenEnabled(main, "ViewportGridToggle");
            Thread.Sleep(700);
            int gridBack = ReadNonClear(main);
            Assert.IsTrue(gridBack > gridOff,
                          "grid pixels return when shown: " + gridBack);

            SelectTab(main, "Viewport");
            SetValue(main, "GridSizeValue", "2");
            SetValue(main, "GridOpacityValue", "0.3");
            SelectTab(main, "Console");
            SelectTab(main, "Viewport");
            Assert.AreEqual("2", ReadValue(main, "GridSizeValue"));
            Assert.AreEqual("0.3", ReadValue(main, "GridOpacityValue"));
            ToggleWhenEnabled(main, "ViewportGridToggle");
            Thread.Sleep(500);
            ToggleWhenEnabled(main, "ViewportGridToggle");
            Thread.Sleep(700);
            int gridSize2 = ReadNonClear(main);
            Assert.IsTrue(gridSize2 < gridOn,
                          "larger grid cells reduce rendered grid pixels: "
                          + gridSize2 + " vs " + gridOn);
            SelectTab(main, "Console");

            var renderer = WaitFor(() =>
                FindByAutomationId(main, "ViewportRendererPathSelector"),
                UiTimeout, "ViewportRendererPathSelector");
            SelectComboBoxItem(renderer, 1);
            Thread.Sleep(700);
            int renderGraphGrid = ReadNonClear(main);
            Assert.IsTrue(renderGraphGrid > 0,
                          "grid renders through RenderGraph: " + renderGraphGrid);

            Console.WriteLine("[VP5GRIDUI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP5GRIDUI] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Snap_translate_rotate_scale_undo_and_redo()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp5snap_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            PrepareHandleProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectFirstHierarchyItem(main);
            WaitForValue(main, "PosX", "2.0");
            SelectTab(main, "Viewport");
            SetValue(main, "TranslateSnapStep", "0.5");
            SetValue(main, "RotateSnapStep", "15");
            SetValue(main, "ScaleSnapStep", "0.5");
            SelectTab(main, "Console");
            Thread.Sleep(300);

            var handle = new IntPtr(main!.Current.NativeWindowHandle);
            ShowWindow(handle, SwRestore);
            _ = SetForegroundWindow(handle);
            Thread.Sleep(300);

            ToggleWhenEnabled(main, "TranslateSnapToggle");
            ClickWhenEnabled(main, "GizmoTranslateBtn");
            DragGizmoAxis(main, handle);
            WaitForValue(main, "PosX", "2.5");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");
            ClickWhenEnabled(main, "RedoSceneBtn");
            WaitForValue(main, "PosX", "2.5");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "PosX", "2.0");
            ToggleWhenEnabled(main, "TranslateSnapToggle");

            ToggleWhenEnabled(main, "RotateSnapToggle");
            ClickWhenEnabled(main, "GizmoRotateBtn");
            DragGizmoRing(main, handle, axis: 0);
            WaitUntil(() => IsMultipleOf(ReadValue(main!, "RotX"), 15),
                      UiTimeout, "rotate snap quantizes RotX to 15 degrees");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "RotX", "0.0");
            ToggleWhenEnabled(main, "RotateSnapToggle");

            ToggleWhenEnabled(main, "ScaleSnapToggle");
            ClickWhenEnabled(main, "GizmoScaleBtn");
            string scaleHints = WaitForGizmoHints(main);
            var center = HintPoint(scaleHints, "center");
            DragFromTo(handle, center.X, center.Y, center.X + 100, center.Y);
            WaitForValue(main, "ScaleX", "2.0");
            ClickWhenEnabled(main, "UndoSceneBtn");
            WaitForValue(main, "ScaleX", "1.0");
            ToggleWhenEnabled(main, "ScaleSnapToggle");

            Console.WriteLine("[VP5SNAPUI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP5SNAPUI] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Multi_selection_translate_snap_keeps_group_spacing()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp5msnap_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            PrepareMultiGizmoProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectHierarchyItem(main, 0);
            AddToSelection(main, 1);
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            SelectTab(main, "Viewport");
            SetValue(main, "TranslateSnapStep", "0.5");
            SelectTab(main, "Console");

            var handle = new IntPtr(main!.Current.NativeWindowHandle);
            ShowWindow(handle, SwRestore);
            _ = SetForegroundWindow(handle);
            Thread.Sleep(300);
            ToggleWhenEnabled(main, "TranslateSnapToggle");
            ClickWhenEnabled(main, "GizmoTranslateBtn");
            DragGizmoAxis(main, handle);
            Thread.Sleep(400);
            Assert.IsTrue(IsMultipleOf(ReadValue(main, "PosX"), 0.5),
                          "first snapped member: " + ReadValue(main, "PosX"));
            var rows = HierarchyItems(main);
            Assert.IsTrue(rows.Count >= 2);
            var second = rows[1];
            ((SelectionItemPattern)second.GetCurrentPattern(
                SelectionItemPattern.Pattern)).Select();
            Thread.Sleep(300);
            Assert.IsTrue(IsMultipleOf(ReadValue(main, "PosX"), 0.5),
                          "second snapped member: " + ReadValue(main, "PosX"));
            ClickWhenEnabled(main, "UndoSceneBtn");
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "snapped group undo restores first member");
            Assert.IsTrue(SelectRowWithPosition(main, "-2.0", "2.0"),
                          "snapped group undo restores second member");
            ToggleWhenEnabled(main, "TranslateSnapToggle");

            Console.WriteLine("[VP5MSNAPUI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP5MSNAPUI] SCRATCH PRESERVED: " + scratch);
        }
    }

    private static int ReadNonClear(AutomationElement root)
    {
        string stats = ReadValue(root, "ViewportFrameStats");
        int index = stats.IndexOf("nonClear=", StringComparison.Ordinal);
        if (index < 0) return -1;
        string value = stats[(index + "nonClear=".Length)..];
        int end = value.IndexOf(' ');
        if (end >= 0) value = value[..end];
        return int.TryParse(value, out int pixels) ? pixels : -1;
    }

    private static bool IsMultipleOf(string text, double step)
    {
        if (!double.TryParse(text, System.Globalization.NumberStyles.Float,
                             System.Globalization.CultureInfo.InvariantCulture,
                             out double value))
            return false;
        return Math.Abs(value / step - Math.Round(value / step)) < 0.01;
    }

    private static void ToggleWhenEnabled(AutomationElement root,
                                          string automationId)
    {
        AutomationElement element = WaitFor(() =>
        {
            var e = FindByAutomationId(root, automationId);
            return e is not null && e.Current.IsEnabled ? e : null;
        }, UiTimeout, automationId + " enabled");
        if (element.TryGetCurrentPattern(ScrollItemPattern.Pattern,
                                         out var scroll))
        {
            try { ((ScrollItemPattern)scroll).ScrollIntoView(); }
            catch { }
            Thread.Sleep(200);
        }
        if (element.TryGetCurrentPattern(TogglePattern.Pattern, out var pattern))
            ((TogglePattern)pattern).Toggle();
        else
            ((InvokePattern)element.GetCurrentPattern(InvokePattern.Pattern))
                .Invoke();
        Thread.Sleep(250);
    }

    [TestMethod]
    public void Overlays_and_game_view_hide_real_editor_layers()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp6overlays_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "models"));
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
                "{\"version\":1,\"assets\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
                "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
            File.WriteAllText(Path.Combine(scratch, "assets", "models", "vp4_quad.obj"),
                BuildQuadObj());
            File.WriteAllText(Path.Combine(scratch, "assets", "models", "vp4_quad.mtl"),
                "newmtl MatVP4\nKd 1 1 1\n");
            PrepareOverlayProject(scratch);
            ImportMesh(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            SelectTab(main, "Asset Browser");
            SelectMeshAsset(main);
            ClickWhenEnabled(main, "AddMeshToSceneBtn");
            WaitUntil(() => HierarchyItems(main).Count >= 2, UiTimeout,
                      "overlay mesh appears");
            WaitForViewportNonClear(main, 1024, UiTimeout);
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "select overlay test target");
            var handle = new IntPtr(main!.Current.NativeWindowHandle);
            ShowWindow(handle, SwRestore);
            _ = SetForegroundWindow(handle);
            Thread.Sleep(300);
            Thread.Sleep(500);
            int baseline = ReadNonClear(main);
            SelectTab(main, "Viewport");
            Assert.IsTrue(ReadValue(main, "ViewModeStatus").Contains(
                              "Lit", StringComparison.Ordinal),
                          "production view mode is Lit");

            ToggleWhenEnabled(main, "BoundsOverlayCheck");
            Thread.Sleep(700);
            int boundsOn = ReadNonClear(main);
            Assert.IsTrue(boundsOn > baseline,
                          "mesh bounds overlay adds pixels: " + boundsOn
                          + " vs " + baseline);
            Assert.IsTrue(SelectRowWithPosition(main, "0.0", "0.0"),
                          "select occluder mesh before collider overlay");
            SetValue(main, "PosX", "100");
            ClickWhenEnabled(main, "ApplyTransformBtn");
            WaitForValue(main, "PosX", "100.0");
            Assert.IsTrue(SelectRowWithPosition(main, "2.0", "0.0"),
                          "reselect collider target");
            Thread.Sleep(500);
            int colliderBaseline = ReadNonClear(main);
            ToggleWhenEnabled(main, "ColliderOverlayCheck");
            Thread.Sleep(700);
            int colliderOn = ReadNonClear(main);
            Assert.IsTrue(colliderOn > colliderBaseline,
                          "collider overlay adds pixels: " + colliderOn
                          + " vs " + colliderBaseline);
            ToggleWhenEnabled(main, "ColliderOverlayCheck");
            Thread.Sleep(500);

            SelectTab(main, "Console");
            ClickWhenEnabled(main, "GizmoTranslateBtn");
            WaitForGizmoHints(main);
            SelectTab(main, "Viewport");
            ToggleWhenEnabled(main, "TransformGizmoCheck");
            WaitUntil(() => ReadValue(main!, "GizmoScreenHints") == "", UiTimeout,
                      "transform gizmo overlay hides");
            ToggleWhenEnabled(main, "TransformGizmoCheck");
            WaitForGizmoHints(main);

            ClickWhenEnabled(main, "CameraGizmoToggle");
            WaitUntil(() => ReadValue(main!, "ViewportChromeHints")
                            .Contains("cameraGizmo=0", StringComparison.Ordinal),
                      UiTimeout, "camera gizmo property hides");
            WaitUntil(() => ReadValue(main!, "OrientationGizmoHints") == "",
                      UiTimeout, "orientation camera gizmo hides");
            ClickWhenEnabled(main, "CameraGizmoToggle");
            WaitUntil(() => ReadValue(main!, "OrientationGizmoHints") ==
                            "visible", UiTimeout,
                      "orientation camera gizmo returns");

            ClickWhenEnabled(main, "GizmoTranslateBtn");
            WaitForGizmoHints(main);
            Thread.Sleep(500);
            int restoreBaseline = ReadNonClear(main);
            ToggleWhenEnabled(main, "GameViewToggle");
            WaitUntil(() => ReadValue(main!, "GizmoScreenHints") == "", UiTimeout,
                      "game view hides transform gizmo");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            WaitUntil(() => ReadValue(main!, "ViewportChromeHints")
                            .Contains("toolbar=0", StringComparison.Ordinal),
                      UiTimeout, "game view hides viewport toolbar");
            Thread.Sleep(700);
            int gameNonClear = ReadNonClear(main);
            Assert.IsTrue(gameNonClear < restoreBaseline,
                          "game view hides native editor overlays: "
                          + gameNonClear + " vs " + restoreBaseline);
            ToggleWhenEnabled(main, "GameViewToggle");
            WaitForGizmoHints(main);
            WaitUntil(() => ReadValue(main!, "ViewportChromeHints")
                            .Contains("toolbar=1", StringComparison.Ordinal),
                      UiTimeout, "viewport toolbar returns after game view");
            Thread.Sleep(700);
            int restored = ReadNonClear(main);
            Assert.IsTrue(restored >= restoreBaseline - 200,
                          "editor overlays restore after game view: "
                          + restored + " vs " + restoreBaseline);

            SelectTab(main, "Viewport");
            var renderer = WaitFor(() =>
                FindByAutomationId(main, "ViewportRendererPathSelector"),
                UiTimeout, "ViewportRendererPathSelector");
            SelectComboBoxItem(renderer, 1);
            Thread.Sleep(700);
            int renderGraphBase = ReadNonClear(main);
            ToggleWhenEnabled(main, "ColliderOverlayCheck");
            Thread.Sleep(700);
            int renderGraphCollider = ReadNonClear(main);
            Assert.IsTrue(renderGraphCollider > renderGraphBase,
                          "RenderGraph collider overlay adds pixels: "
                          + renderGraphCollider + " vs " + renderGraphBase);
            ToggleWhenEnabled(main, "ColliderOverlayCheck");

            SetWindowPos(handle, IntPtr.Zero, 0, 0, 916, 639,
                         SwpNoMove | SwpNoZOrder | SwpNoActivate);
            Thread.Sleep(1000);
            var overlayButton = WaitFor(() =>
                FindByAutomationId(main, "ViewportOverlaysBtn"),
                UiTimeout, "compact ViewportOverlaysBtn");
            Assert.IsTrue(overlayButton.Current.IsEnabled,
                          "compact overlay overflow entry stays usable");

            var buttons = Descendants(main, ControlType.Button)
                .Select(b => b.Current.Name).ToList();
            Assert.IsFalse(buttons.Any(n =>
                n.Contains("Unlit", StringComparison.OrdinalIgnoreCase) ||
                n.Contains("Wireframe", StringComparison.OrdinalIgnoreCase)),
                "no fake Unlit/Wireframe controls are exposed");
            Assert.IsNotNull(FindByAutomationId(main, "ViewportOverlaysBtn"),
                             "capability-driven overlay toolbar entry is present");

            Console.WriteLine("[VP6UI] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP6UI] SCRATCH PRESERVED: " + scratch);
        }
    }

    private static void PrepareOverlayProject(string scratch)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int index = EditorBridgeApi.EditorSession_CreateEntity(session, "OverlayTarget");
            Assert.IsTrue(index >= 0, "create overlay target failed");
            ulong id = EditorBridgeApi.EditorSession_GetEntitySceneId(session, index);
            SetTransform(session, id, 2f, 0f, 0f, 0f, 0f, 0f, 1f, 1f, 1f);
            Assert.AreEqual(0, EditorBridgeApi.EditorSession_AddComponent(
                session, index, "Collider"), "add collider failed");
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static void PrepareHandleProject(string scratch)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int index = EditorBridgeApi.EditorSession_CreateEntity(session, "GizmoTarget");
            Assert.IsTrue(index >= 0, "create gizmo target failed");
            ulong id = EditorBridgeApi.EditorSession_GetEntitySceneId(session, index);
            SetTransform(session, id, 2f, 0f, 0f, 0f, 0f, 0f, 1f, 1f, 1f);
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static void SelectComboBoxItem(AutomationElement comboBox, int index)
    {
        if (comboBox.TryGetCurrentPattern(ExpandCollapsePattern.Pattern,
                                          out var expand))
        {
            ((ExpandCollapsePattern)expand).Expand();
            Thread.Sleep(200);
        }
        var items = comboBox.FindAll(TreeScope.Descendants,
            new PropertyCondition(AutomationElement.ControlTypeProperty,
                                  ControlType.ListItem));
        if (index < items.Count &&
            items[index].TryGetCurrentPattern(SelectionItemPattern.Pattern,
                                              out var selection))
        {
            ((SelectionItemPattern)selection).Select();
        }
        if (comboBox.TryGetCurrentPattern(ExpandCollapsePattern.Pattern,
                                          out var collapse))
        {
            ((ExpandCollapsePattern)collapse).Collapse();
        }
    }

    private static void DragFromTo(IntPtr hwnd, double x0, double y0,
                                   double x1, double y1)
    {
        SendMouse(hwnd, WmMouseMove, x0, y0, false);
        SendMouse(hwnd, WmLeftButtonDown, x0, y0, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmMouseMove, (x0 + x1) * 0.5, (y0 + y1) * 0.5, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmMouseMove, x1, y1, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmLeftButtonUp, x1, y1, false);
    }

    private static AvaloniaPointData HintPoint(string hints, string name)
    {
        if (name == "center")
        {
            var parts = hints.Split(';');
            return new AvaloniaPointData(ParseDouble(parts[1]), ParseDouble(parts[2]));
        }
        string field = ParseField(hints, name);
        Assert.AreNotEqual("", field, "hint " + name + ": " + hints);
        string[] xy = field.Split(',');
        Assert.AreEqual(2, xy.Length, "hint " + name + ": " + hints);
        return new AvaloniaPointData(ParseDouble(xy[0]), ParseDouble(xy[1]));
    }

    private static double ParseDouble(string value)
        => double.Parse(value, System.Globalization.CultureInfo.InvariantCulture);

    private static string ParseField(string hints, string name)
    {
        string prefix = name + "=";
        var part = hints.Split(';').FirstOrDefault(p =>
            p.StartsWith(prefix, StringComparison.Ordinal));
        return part is null ? "" : part[prefix.Length..];
    }

    private static string ImportMesh(string root)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                root, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int index = EditorBridgeApi.EditorSession_ImportAsset(session,
                "assets/models/vp4_quad.obj", 2);
            Assert.IsTrue(index >= 0, "mesh import returned " + index);
            IntPtr buffer = Marshal.AllocHGlobal(128);
            try
            {
                int length = EditorBridgeApi.EditorSession_GetAssetGuid(
                    session, index, buffer, 128);
                Assert.IsTrue(length > 0, "mesh GUID length " + length);
                return Marshal.PtrToStringUTF8(buffer) ?? "";
            }
            finally { Marshal.FreeHGlobal(buffer); }
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static string BuildQuadObj()
    {
        double[] right = { -0.70710678, 0.0, 0.70710678 };
        double[] up = { 0.35355339, 0.86602540, 0.35355339 };
        double[] normal = { -0.61237244, 0.5, -0.61237244 };
        var sb = new System.Text.StringBuilder();
        foreach (var (u, v) in new[] { (-4.0, -4.0), (4.0, -4.0), (4.0, 4.0), (-4.0, 4.0) })
        {
            double x = right[0] * u + up[0] * v;
            double y = right[1] * u + up[1] * v;
            double z = right[2] * u + up[2] * v;
            sb.AppendLine(System.FormattableString.Invariant($"v {x} {y} {z}"));
        }
        foreach (var (u, v) in new[] { (0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0) })
            sb.AppendLine(System.FormattableString.Invariant($"vt {u} {v}"));
        for (int i = 0; i < 4; ++i)
            sb.AppendLine(System.FormattableString.Invariant(
                $"vn {normal[0]} {normal[1]} {normal[2]}"));
        sb.AppendLine("f 1/1/1 2/2/2 3/3/3");
        sb.AppendLine("f 1/1/1 3/3/3 4/4/4");
        return "mtllib vp4_quad.mtl\nusemtl MatVP4\n" + sb;
    }

    private static void SelectTab(AutomationElement root, string name)
    {
        var tab = Descendants(root, ControlType.TabItem)
            .FirstOrDefault(t => t.Current.Name == name);
        Assert.IsNotNull(tab, "tab not found: " + name);
        ((SelectionItemPattern)tab.GetCurrentPattern(SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(250);
    }

    private static void SelectMeshAsset(AutomationElement root)
    {
        AutomationElement list = WaitFor(() => FindByAutomationId(root, "AssetList"),
            UiTimeout, "AssetList");
        WaitUntil(() => Descendants(list, ControlType.ListItem)
            .Any(i => i.Current.Name.Contains(".mesh", StringComparison.OrdinalIgnoreCase)),
            UiTimeout, "mesh asset row");
        var item = Descendants(list, ControlType.ListItem)
            .First(i => i.Current.Name.Contains(".mesh", StringComparison.OrdinalIgnoreCase));
        ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(300);
    }

    private static void SetValue(AutomationElement root, string id, string value)
    {
        AutomationElement element = WaitFor(() => FindByAutomationId(root, id),
            UiTimeout, id);
        ((ValuePattern)element.GetCurrentPattern(ValuePattern.Pattern)).SetValue(value);
        Thread.Sleep(200);
    }

    private static void WaitForViewportNonClear(AutomationElement root, int minimum,
                                                 TimeSpan timeout)
    {
        WaitUntil(() =>
        {
            string stats = ReadValue(root, "ViewportFrameStats");
            int index = stats.IndexOf("nonClear=", StringComparison.Ordinal);
            if (index < 0) return false;
            string value = stats[(index + "nonClear=".Length)..];
            int end = value.IndexOf(' ');
            if (end >= 0) value = value[..end];
            return int.TryParse(value, out int pixels) && pixels >= minimum;
        }, timeout, "viewport non-clear pixels >= " + minimum);
    }

    private static void PrepareMultiGizmoProject(string scratch)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int first = EditorBridgeApi.EditorSession_CreateEntity(session, "GizmoA");
            int second = EditorBridgeApi.EditorSession_CreateEntity(session, "GizmoB");
            Assert.IsTrue(first >= 0 && second >= 0, "create gizmo group failed");
            ulong firstId = EditorBridgeApi.EditorSession_GetEntitySceneId(session, first);
            ulong secondId = EditorBridgeApi.EditorSession_GetEntitySceneId(session, second);
            SetTransform(session, firstId, 2f, 0f, 0f, 0f, 0f, 0f, 1f, 1f, 1f);
            SetTransform(session, secondId, -2f, 2f, 0f, 0f, 0f, 0f, 1f, 1f, 1f);
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally
        {
            EditorBridgeApi.EditorSession_Destroy(session);
        }
    }

    private static void PrepareGizmoProject(string scratch)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int index = EditorBridgeApi.EditorSession_CreateEntity(session, "GizmoTarget");
            Assert.IsTrue(index >= 0, "create gizmo target failed");
            ulong id = EditorBridgeApi.EditorSession_GetEntitySceneId(session, index);
            Assert.AreNotEqual(0UL, id, "gizmo target has no stable Scene ID");
            SetTransform(session, id, 2f, 0f, 0f, 0f, 0f, 45f, 2f, 1f, 1f);
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally
        {
            EditorBridgeApi.EditorSession_Destroy(session);
        }
    }

    private static void SetTransform(IntPtr session, ulong entityId,
        float px, float py, float pz, float rx, float ry, float rz,
        float sx, float sy, float sz)
    {
        IntPtr pos = Marshal.AllocHGlobal(12);
        IntPtr euler = Marshal.AllocHGlobal(12);
        IntPtr scale = Marshal.AllocHGlobal(12);
        try
        {
            Marshal.Copy(new[] { px, py, pz }, 0, pos, 3);
            Marshal.Copy(new[] { rx, ry, rz }, 0, euler, 3);
            Marshal.Copy(new[] { sx, sy, sz }, 0, scale, 3);
            Assert.AreEqual(0, EditorBridgeApi.EditorSession_SetEntityTransformById(
                session, entityId, pos, euler, scale));
        }
        finally
        {
            Marshal.FreeHGlobal(pos);
            Marshal.FreeHGlobal(euler);
            Marshal.FreeHGlobal(scale);
        }
    }

    private static AvaloniaPointData AxisDirection(string hints)
    {
        var parts = hints.Split(';');
        Assert.IsTrue(parts.Length >= 5, "gizmo hints: " + hints);
        double ox = Parse(parts[1]), oy = Parse(parts[2]);
        double ex = Parse(parts[3]), ey = Parse(parts[4]);
        double vx = ex - ox, vy = ey - oy;
        double length = Math.Sqrt(vx * vx + vy * vy);
        Assert.IsTrue(length > 8, "gizmo axis must be visible");
        return new AvaloniaPointData(vx / length, vy / length);

        static double Parse(string value) => double.Parse(value,
            System.Globalization.CultureInfo.InvariantCulture);
    }

    private readonly record struct AvaloniaPointData(double X, double Y);

    private static void EscapeCancelGizmo(AutomationElement main, IntPtr hwnd)
    {
        string hints = WaitForGizmoHints(main);
        var parts = hints.Split(';');
        double ox = Parse(parts[1]), oy = Parse(parts[2]);
        double ex = Parse(parts[3]), ey = Parse(parts[4]);
        double vx = ex - ox, vy = ey - oy;
        SendMouse(hwnd, WmMouseMove, ox + vx * 0.20, oy + vy * 0.20, false);
        SendMouse(hwnd, WmLeftButtonDown, ox + vx * 0.20, oy + vy * 0.20, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmMouseMove, ox + vx * 0.65, oy + vy * 0.65, true);
        Thread.Sleep(80);
        keybd_event(VkEscape, 0, 0, UIntPtr.Zero);
        keybd_event(VkEscape, 0, KeyEventKeyUp, UIntPtr.Zero);
        Thread.Sleep(80);
        SendMouse(hwnd, WmLeftButtonUp, ox + vx * 0.65, oy + vy * 0.65, false);
        Thread.Sleep(300);

        static double Parse(string value) => double.Parse(value,
            System.Globalization.CultureInfo.InvariantCulture);
    }

    private static void DragGizmoAxis(AutomationElement main, IntPtr hwnd)
    {
        string hints = WaitForGizmoHints(main);
        var parts = hints.Split(';');
        double ox = Parse(parts[1]), oy = Parse(parts[2]);
        double ex = Parse(parts[3]), ey = Parse(parts[4]);
        double vx = ex - ox, vy = ey - oy;
        SendMouse(hwnd, WmMouseMove, ox + vx * 0.20, oy + vy * 0.20, false);
        SendMouse(hwnd, WmLeftButtonDown, ox + vx * 0.20, oy + vy * 0.20, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmMouseMove, ox + vx * 0.50, oy + vy * 0.50, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmMouseMove, ox + vx * 0.80, oy + vy * 0.80, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmLeftButtonUp, ox + vx * 0.80, oy + vy * 0.80, false);

        static double Parse(string value) => double.Parse(value,
            System.Globalization.CultureInfo.InvariantCulture);
    }

    private static void DragGizmoRing(AutomationElement main, IntPtr hwnd, int axis)
    {
        string hints = WaitForGizmoHints(main);
        var parts = hints.Split(';');
        double ox = Parse(parts[1]), oy = Parse(parts[2]);
        string prefix = "ring" + axis + "=";
        string? ringPart = parts.FirstOrDefault(p =>
            p.StartsWith(prefix, StringComparison.Ordinal));
        if (ringPart is null)
            throw new AssertFailedException("gizmo ring " + axis + " not visible: " + hints);
        string[] xy = ringPart[prefix.Length..].Split(',');
        double rx = Parse(xy[0]), ry = Parse(xy[1]);
        double vx = rx - ox, vy = ry - oy;
        double length = Math.Sqrt(vx * vx + vy * vy);
        Assert.IsTrue(length > 8, "gizmo ring radius must be visible");
        double tx = -vy / length, ty = vx / length;
        SendMouse(hwnd, WmMouseMove, rx, ry, false);
        SendMouse(hwnd, WmLeftButtonDown, rx, ry, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmMouseMove, rx + tx * 40, ry + ty * 40, true);
        Thread.Sleep(80);
        SendMouse(hwnd, WmLeftButtonUp, rx + tx * 40, ry + ty * 40, false);

        static double Parse(string value) => double.Parse(value,
            System.Globalization.CultureInfo.InvariantCulture);
    }

    private static string WaitForGizmoHints(AutomationElement root)
    {
        string hints = "";
        WaitUntil(() =>
        {
            if (FindByAutomationId(root, "GizmoScreenHints") is null) return false;
            hints = ReadValue(root, "GizmoScreenHints");
            return hints.StartsWith("visible;", StringComparison.Ordinal);
        }, UiTimeout, "gizmo screen hints");
        return hints;
    }

    private static void SelectFirstHierarchyItem(AutomationElement root)
        => SelectHierarchyItem(root, 0);

    private static void SelectHierarchyItem(AutomationElement root, int index)
    {
        var item = HierarchyItems(root)[index];
        ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(300);
    }

    private static void AddToSelection(AutomationElement root, int index)
    {
        var item = HierarchyItems(root)[index];
        ((SelectionItemPattern)item.GetCurrentPattern(
            SelectionItemPattern.Pattern)).AddToSelection();
        Thread.Sleep(300);
    }

    private static IReadOnlyList<AutomationElement> HierarchyItems(AutomationElement root)
    {
        AutomationElement list = WaitFor(() => FindByAutomationId(root, "HierarchyList"),
            UiTimeout, "HierarchyList");
        WaitUntil(() => Descendants(list, ControlType.ListItem).Any(),
            UiTimeout, "hierarchy items");
        return Descendants(list, ControlType.ListItem).ToList();
    }

    private static bool RotationChanged(AutomationElement root, string[] before)
    {
        string[] ids = { "PosX", "PosY", "PosZ", "RotX", "RotY", "RotZ" };
        for (int i = 0; i < ids.Length; ++i)
            if (ReadValue(root, ids[i]) != before[i]) return true;
        return false;
    }

    private static void WaitForBadge(AutomationElement root, string id,
                                     string expected)
    {
        WaitUntil(() => ReadValue(root, id) == expected, UiTimeout,
                  id + " == " + expected);
    }

    private static bool SelectRowWithPosition(AutomationElement root,
                                              string posX, string posY)
    {
        int count = HierarchyItems(root).Count;
        for (int i = 0; i < count; ++i)
        {
            SelectHierarchyItem(root, i);
            Thread.Sleep(250);
            if (ReadValue(root, "PosX") == posX &&
                ReadValue(root, "PosY") == posY)
                return true;
        }
        return false;
    }

    private static AvaloniaPointData Origin(string hints)
    {
        var parts = hints.Split(';');
        Assert.IsTrue(parts.Length >= 5, "gizmo hints: " + hints);
        return new AvaloniaPointData(
            double.Parse(parts[1], System.Globalization.CultureInfo.InvariantCulture),
            double.Parse(parts[2], System.Globalization.CultureInfo.InvariantCulture));
    }

    private static void ClickWhenEnabled(AutomationElement root, string automationId)
    {
        AutomationElement button = WaitFor(() =>
        {
            var e = FindByAutomationId(root, automationId);
            return e is not null && e.Current.IsEnabled ? e : null;
        }, UiTimeout, automationId + " enabled");
        ((InvokePattern)button.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(300);
    }

    private static void WaitForValue(AutomationElement root, string id, string expected)
    {
        WaitUntil(() => ReadValue(root, id) == expected, UiTimeout, id + " == " + expected);
    }

    private static string ReadValue(AutomationElement root, string id)
    {
        var element = FindByAutomationId(root, id);
        if (element is null) return "";
        try
        {
            return ((ValuePattern)element.GetCurrentPattern(ValuePattern.Pattern))
                .Current.Value;
        }
        catch
        {
            return element.Current.Name;
        }
    }

    private static AutomationElement? FindByAutomationId(AutomationElement root, string id)
    {
        var condition = new PropertyCondition(
            AutomationElement.AutomationIdProperty, id);
        return root.FindFirst(TreeScope.Descendants, condition);
    }

    private static IEnumerable<AutomationElement> Descendants(
        AutomationElement root, ControlType type)
    {
        var condition = new PropertyCondition(
            AutomationElement.ControlTypeProperty, type);
        var found = root.FindAll(TreeScope.Descendants, condition);
        foreach (AutomationElement element in found) yield return element;
    }

    private static AutomationElement WaitFor(Func<AutomationElement?> probe,
                                             TimeSpan timeout, string what)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            var element = probe();
            if (element is not null) return element;
            Thread.Sleep(100);
        }
        throw new TimeoutException("timeout waiting for " + what);
    }

    private static void WaitUntil(Func<bool> condition, TimeSpan timeout, string what)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            if (condition()) return;
            Thread.Sleep(100);
        }
        throw new TimeoutException("timeout waiting for " + what);
    }

    private static string LocateRepoRoot()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        for (; dir is not null; dir = dir.Parent)
            if (File.Exists(Path.Combine(dir.FullName,
                    "editor_avalonia", "AvaloniaEditor.csproj")))
                return dir.FullName;
        throw new InvalidOperationException("repo root not found");
    }

    private static string LocateEditorExe(string repo)
    {
        string config = Environment.GetEnvironmentVariable("B6UI_CONFIG") ?? "Debug";
        string candidate = Path.Combine(repo, "editor_avalonia", "bin", config,
            "net9.0", "AvaloniaEditor.exe");
        if (File.Exists(candidate)) return candidate;
        throw new FileNotFoundException("AvaloniaEditor.exe not found", candidate);
    }

    private static Process Launch(string editor, string repo, string scratch)
    {
        var psi = new ProcessStartInfo(editor)
        {
            UseShellExecute = false,
            WorkingDirectory = repo,
        };
        string layoutState = Path.Combine(scratch, "layout-state.json");
        psi.Environment["AVALONIA_LAYOUT_STATE_PATH"] = layoutState;
        if (!File.Exists(layoutState))
            File.WriteAllText(layoutState,
                "{\"Width\":1440,\"Height\":900,\"Maximized\":false," +
                "\"HierarchyWidth\":240,\"InspectorWidth\":320," +
                "\"BottomHeight\":220,\"CompactPanel\":\"Hierarchy\"}");
        // VP8-B 之后工作区偏好是**独立持久文件**：不隔离就会读到上一个 gate
        // 写进用户真实配置的值（网格尺寸已是 2、空间已是 Local），
        // 于是"再设成 2 应该变"之类的断言会因为起点不同而失败。
        psi.Environment["AVALONIA_VIEWPORT_WORKSPACE_PATH"] =
            Path.Combine(scratch, "viewport_workspace.json");
        string cameraState = Path.Combine(scratch, "viewport_camera.json");
        psi.Environment["AVALONIA_VIEWPORT_CAMERA_PATH"] = cameraState;
        if (!File.Exists(cameraState))
            File.WriteAllText(cameraState,
                "{\"Projection\":0,\"FocusX\":0,\"FocusY\":0,\"FocusZ\":0," +
                "\"Yaw\":45,\"Pitch\":-30,\"Distance\":10,\"FovDegrees\":60," +
                "\"OrthoSize\":5,\"NearPlane\":0.1,\"FarPlane\":1000}");
        psi.ArgumentList.Add("--m1import-host");
        psi.ArgumentList.Add(scratch);
        return Process.Start(psi)
               ?? throw new InvalidOperationException("AvaloniaEditor process did not start");
    }

    private static AutomationElement WaitForMainWindow(Process process, TimeSpan timeout)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            if (process.HasExited)
                throw new InvalidOperationException("AvaloniaEditor exited, exit=" + process.ExitCode);
            foreach (AutomationElement window in TopLevelWindows())
            {
                try
                {
                    if (window.Current.ProcessId == process.Id &&
                        window.Current.Name.Contains(ChatTitleFragment,
                                                    StringComparison.Ordinal))
                        return window;
                }
                catch (Exception ex) when (ex is ElementNotAvailableException
                                           or COMException)
                {
                }
            }
            Thread.Sleep(200);
        }
        throw new TimeoutException("AvaloniaEditor main window did not reach host title");
    }

    private static IEnumerable<AutomationElement> TopLevelWindows()
    {
        var condition = new PropertyCondition(
            AutomationElement.ControlTypeProperty, ControlType.Window);
        var windows = AutomationElement.RootElement.FindAll(TreeScope.Children, condition);
        foreach (AutomationElement window in windows) yield return window;
    }

    private static void CloseProcess(ref Process? process)
    {
        if (process is null) return;
        try
        {
            if (!process.HasExited)
            {
                process.CloseMainWindow();
                if (!process.WaitForExit(5000)) process.Kill(entireProcessTree: true);
            }
        }
        catch { try { process.Kill(entireProcessTree: true); } catch { } }
        finally { process.Dispose(); process = null; }
    }

    private static void TryDelete(string path)
    {
        try { if (Directory.Exists(path)) Directory.Delete(path, true); } catch { }
    }

    private const int SwRestore = 9;
    private const uint SwpNoMove = 0x0002;
    private const uint SwpNoZOrder = 0x0004;
    private const uint SwpNoActivate = 0x0010;
    private const byte VkEscape = 0x1B;
    private const uint KeyEventKeyUp = 0x0002;
    private const uint WmMouseMove = 0x0200;
    private const uint WmLeftButtonDown = 0x0201;
    private const uint WmLeftButtonUp = 0x0202;

    [StructLayout(LayoutKind.Sequential)]
    private struct NativePoint { public int X; public int Y; }

    private static void SendMouse(IntPtr hwnd, uint message, double screenX,
                                  double screenY, bool leftDown)
    {
        var point = new NativePoint { X = (int)screenX, Y = (int)screenY };
        ScreenToClient(hwnd, ref point);
        IntPtr lParam = (IntPtr)((point.Y << 16) | (point.X & 0xFFFF));
        SendMessage(hwnd, message, (IntPtr)(leftDown ? 1 : 0), lParam);
    }

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(IntPtr handle, int command);
    [DllImport("user32.dll")]
    private static extern bool SetForegroundWindow(IntPtr handle);
    [DllImport("user32.dll")]
    private static extern bool SetWindowPos(IntPtr hwnd, IntPtr insertAfter,
                                            int x, int y, int cx, int cy,
                                            uint flags);
    [DllImport("user32.dll")]
    private static extern bool ScreenToClient(IntPtr hwnd,
                                              ref NativePoint point);
    [DllImport("user32.dll")]
    private static extern IntPtr SendMessage(IntPtr hwnd, uint message,
                                             IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    private static extern void keybd_event(byte key, byte scan, uint flags,
                                           UIntPtr extraInfo);
}
