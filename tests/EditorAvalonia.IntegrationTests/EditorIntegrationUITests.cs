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

/// <summary>
/// UI-VP7 real-editor gates. The editor is started as the production process
/// (<c>--m1import-host</c>), the scene is prepared through the same bridge ABI
/// the editor uses, and every claim below is read back through OS UI Automation
/// or through the diagnostics the running shell publishes. No ViewModel is
/// inspected: keyboard, mouse and menu actions all go through the real window.
/// </summary>
[TestClass]
public sealed class EditorIntegrationUITests
{
    private const string ChatTitleFragment = "M1IMPORT-HOST";
    private static readonly TimeSpan UiTimeout = TimeSpan.FromSeconds(60);

    /// <summary>Every badge the hierarchy may show (VP7 frozen priority set).</summary>
    private static readonly string[] PrefabBadges =
        { "CONFLICT", "NO-SRC", "RECOVERY", "OUTDATED", "OVR", "PENDING", "PFX" };

    // ── VP7-1/2/3/9/10: keyboard command layer ───────────────────────

    [TestMethod]
    public void Keyboard_commands_delete_undo_redo_resync_and_text_guard()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp7keys_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            CreateEmptyProject(scratch);
            PrepareKeyboardProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            IntPtr handle = ActivateEditor(main);

            // A real click both selects the row and gives the pane keyboard
            // focus, exactly like a user's first action.
            ClickRowByName(main, "Alpha");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            WaitForValue(main, "PosX", "2.0");

            // One undoable transform edit, so the later undo really rebuilds
            // the hierarchy projection instead of being refused.
            SetValue(main, "PosX", "9");
            ClickWhenEnabled(main, "ApplyTransformBtn");
            WaitForValue(main, "PosX", "9.0");

            // VP7-3: Ctrl+A through the real window; every row is highlighted.
            PressCtrl(VkA);
            WaitForBadge(main, "HierarchySelectionCountBadge", "4");
            Assert.AreEqual(4, HierarchyItemCount(main), "hierarchy rows after Ctrl+A");
            Assert.AreEqual(4, SelectedRowCount(main),
                "Ctrl+A must highlight every hierarchy row");

            // VP7-3: a projection rebuild triggered by undo must not leave a
            // stale highlight behind.
            PressCtrl(VkZ);
            WaitForValue(main, "PosX", "2.0");
            WaitUntil(() => HierarchyItemCount(main!) == 4, UiTimeout,
                      "hierarchy rows after the undo rebuild");
            WaitForBadge(main, "HierarchySelectionCountBadge", "4");
            Assert.AreEqual(4, SelectedRowCount(main),
                "Ctrl+A selection must survive the undo rebuild");
            PressCtrl(VkY);
            WaitForValue(main, "PosX", "9.0");
            WaitForBadge(main, "HierarchySelectionCountBadge", "4");
            Assert.AreEqual(4, SelectedRowCount(main),
                "Ctrl+A selection must survive the redo rebuild");
            PressCtrl(VkZ);
            WaitForValue(main, "PosX", "2.0");

            // VP7-9: the Inspector reports the shared set and reads the primary
            // member's transform, not an unrelated entity.
            var inspectorCount = FindByAutomationId(main, "InspectorSelectionCount");
            Assert.IsNotNull(inspectorCount,
                "multi-selection shows the Inspector selection summary");
            string inspectorText = ReadValue(main, "InspectorSelectionCount");
            Assert.AreEqual("Selected: 4 entities", inspectorText,
                "Inspector selection count must match the shared set");
            Assert.IsTrue(new[] { "2.0", "-2.0", "0.0", "6.0" }.Contains(ReadValue(main, "PosX")),
                "Inspector transform must follow a selected member, actual PosX="
                + ReadValue(main, "PosX"));

            // VP7-2: three selected rows deleted in one transaction.
            SelectRowByName(main, "Alpha");
            AddToSelectionByName(main, "Beta");
            AddToSelectionByName(main, "Gamma");
            WaitForBadge(main, "HierarchySelectionCountBadge", "3");
            PressKey(VkDelete);
            WaitUntil(() => HierarchyItemCount(main!) == 1, UiTimeout,
                      "three selected rows are deleted as one batch");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            Assert.AreEqual("Delta", PrimarySelectedRowName(main),
                "selection advances to the surviving neighbour");
            Assert.IsFalse(HierarchyRowNames(main).Contains("Alpha"),
                "deleted entities are gone from the hierarchy");

            // VP7-2/VP7-10: the batch is one undo step; redo replays it; a
            // second undo/redo round keeps a valid, stale-free selection.
            PressCtrl(VkZ);
            WaitUntil(() => HierarchyItemCount(main!) == 4, UiTimeout,
                      "one undo restores the three deleted rows");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            Assert.AreEqual(1, SelectedRowCount(main),
                "undo restores the rows without resurrecting a stale highlight");
            Assert.IsTrue(HierarchyItemCount(main) == 4);
            PressCtrl(VkY);
            WaitUntil(() => HierarchyItemCount(main!) == 1, UiTimeout,
                      "redo removes the three rows again");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            PressCtrl(VkZ);
            WaitUntil(() => HierarchyItemCount(main!) == 4, UiTimeout,
                      "second undo keeps the selection reconcilable");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            Assert.AreEqual(1, SelectedRowCount(main),
                "selection kept a single valid row across two undo steps");

            // VP7-1: editing commands must not steal a text box's keyboard.
            FocusByAutomationId(main, "PosX");
            Thread.Sleep(300);
            int rowsBeforeTyping = HierarchyItemCount(main);
            PressKey(VkDelete);
            Thread.Sleep(900);
            Assert.AreEqual(rowsBeforeTyping, HierarchyItemCount(main),
                "Delete must not delete entities while a TextBox is focused");
            PressCtrl(VkY);
            Thread.Sleep(900);
            Assert.AreEqual(rowsBeforeTyping, HierarchyItemCount(main),
                "Ctrl+Y must not redo entities while a TextBox is focused");

            Console.WriteLine("[VP7KEYS] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP7KEYS] SCRATCH PRESERVED: " + scratch);
        }
    }

    // ── VP7-4: frame selected uses the shared selection ──────────────

    [TestMethod]
    public void Frame_selected_frames_the_shared_multi_selection()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp7frame_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            CreateEmptyProject(scratch);
            PrepareFrameProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            IntPtr handle = ActivateEditor(main);
            WaitForViewportNonClear(main, 1024, UiTimeout);

            // Baseline: the seeded camera (focus 0, distance 10).
            string seeded = WaitForCameraHints(main);
            Assert.IsTrue(TryReadCamera(seeded, out double distance0, out double focusX0),
                          "camera hints are readable: " + seeded);
            Assert.IsTrue(Math.Abs(distance0 - 10.0) < 0.01 || distance0 > 0,
                          "seeded camera distance is published: " + seeded);

            // VP7-4 (single): click FrameA alone, then F. Frames the entity.
            ClickRowByName(main, "FrameA");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            PressKey(VkF);
            string single = WaitUntilCameraChanged(main, focusX0, distance0);
            Assert.IsTrue(TryReadCamera(single, out double distanceSingle, out double focusSingle),
                          "single camera hints are readable: " + single);
            Assert.IsTrue(distanceSingle < 3.0,
                          "single-entity framing keeps a close camera: " + single);
            Assert.IsTrue(Math.Abs(focusSingle - 2.0) < 0.75,
                          "single-entity framing centers on the entity: " + single);

            // VP7-4 (multi): add FrameB through the shared selection, then F.
            AddToSelectionByName(main, "FrameB");
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            PressKey(VkF);
            string multi = WaitUntilCameraChanged(main, focusSingle, distanceSingle);
            Assert.IsTrue(TryReadCamera(multi, out double distanceMulti, out double focusMulti),
                          "multi camera hints are readable: " + multi);
            Assert.IsTrue(distanceMulti > 8.0,
                          "multi-selection framing pulls back over the aggregate bounds: " + multi);
            Assert.IsTrue(Math.Abs(focusMulti - (-3.0)) < 1.5,
                          "multi-selection framing centers the aggregate bounds: " + multi);

            // VP7-4 (hierarchy activate): Enter on the pane frames the same
            // shared selection as F (one command, not a second implementation).
            // Collapse to one row first so the multi framing is an observable
            // camera change (F above already left the camera on the aggregate).
            AddToSelectionByName(main, "FrameA");
            ClickRowByName(main, "FrameB");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            PressKey(VkF);
            string singleAgain = WaitUntilCameraChanged(main, focusMulti, distanceMulti);
            Assert.IsTrue(TryReadCamera(singleAgain, out double distanceSingle2, out double focusSingle2),
                          "second single camera hints are readable: " + singleAgain);
            Assert.IsTrue(Math.Abs(focusSingle2 - (-8.0)) < 0.75,
                          "second single framing centers on FrameB: " + singleAgain);

            AddToSelectionByName(main, "FrameA");
            WaitForBadge(main, "HierarchySelectionCountBadge", "2");
            PressKey(VkEnter);
            string enter = WaitUntilCameraChanged(main, focusSingle2, distanceSingle2);
            Assert.IsTrue(TryReadCamera(enter, out double distanceEnter, out double focusEnter),
                          "Enter camera hints are readable: " + enter);
            Assert.IsTrue(distanceEnter > 8.0,
                          "Enter on the hierarchy frames the shared multi-selection: " + enter);
            Assert.IsTrue(Math.Abs(focusEnter - (-3.0)) < 1.5,
                          "Enter framing centers the aggregate bounds: " + enter);

            Console.WriteLine("[VP7FRAME] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP7FRAME] SCRATCH PRESERVED: " + scratch);
        }
    }

    // ── VP7-5/6/7/8: prefab badges, summary, context menu, teardown ──

    [TestMethod]
    public void Prefab_badges_summary_context_menu_and_close_clears_selection()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): " + ex.Message);
        }

        string repo = LocateRepoRoot();
        string editor = LocateEditorExe(repo);
        string scratch = Path.Combine(Path.GetTempPath(),
            "engine_vp7prefab_" + Guid.NewGuid().ToString("N"));
        Process? process = null;
        AutomationElement? main = null;
        bool passed = false;
        try
        {
            CreateEmptyProject(scratch);
            PreparePrefabIntegrationProject(scratch);

            process = Launch(editor, repo, scratch);
            main = WaitForMainWindow(process, UiTimeout);
            IntPtr handle = ActivateEditor(main);
            WaitUntil(() => HierarchyItemCount(main!) == 3, UiTimeout,
                      "instance plus two plain entities are in the hierarchy");

            // VP7-5: only the real instance row carries a badge.
            var rows = HierarchyRowsWithText(main);
            var badgedRows = rows.Where(r => ContainsBadge(r.Text)).ToList();
            Assert.AreEqual(1, badgedRows.Count,
                "exactly one row shows a prefab badge. Rows: " + DescribeRows(rows));
            var instanceRow = badgedRows[0];
            string badge = PrefabBadges.First(b => instanceRow.Text.Contains(b, StringComparison.Ordinal));
            foreach (var row in rows.Where(r => !ReferenceEquals(r.Item, instanceRow.Item)))
            {
                Assert.IsFalse(ContainsBadge(row.Text),
                    "a plain entity row must not invent a prefab badge: " + row.Text);
            }
            Assert.IsTrue(HierarchyRowNames(main).Contains("PlainOne"), "plain row present");
            Assert.IsTrue(HierarchyRowNames(main).Contains("PlainTwo"), "plain row present");

            // VP7-6: the header summary is hierarchy-scoped, not the Inspector
            // single-instance string.
            ClickRowByBadge(main, badge);
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            string hierarchySummary = ReadValue(main, "HierarchyPrefabStatus");
            Assert.IsTrue(hierarchySummary.Contains("instance(s)", StringComparison.Ordinal),
                "hierarchy header reports a hierarchy-scoped summary: " + hierarchySummary);
            Assert.IsTrue(hierarchySummary.Contains("1 prefab instance(s)", StringComparison.Ordinal),
                "summary counts the projection's instances: " + hierarchySummary);
            string inspectorStatus = ReadValue(main, "PrefabInstanceStatus");
            Assert.IsTrue(inspectorStatus.Length > 0,
                "Inspector reports the selected instance: " + inspectorStatus);
            Assert.AreNotEqual(inspectorStatus, hierarchySummary,
                "hierarchy summary must not reuse the Inspector instance string");

            // VP7-7 (usable for instances): make a real override, then revert
            // it through the real hierarchy context menu.
            SetValue(main, "PosX", "5");
            ClickWhenEnabled(main, "ApplyTransformBtn");
            WaitForValue(main, "PosX", "5.0");
            WaitUntil(() => ReadValue(main!, "PrefabInstanceStatus")
                              .Contains("1 override(s)", StringComparison.Ordinal),
                      UiTimeout, "the instance records one override");

            ContextMenuPrefabEvidence instanceMenu =
                OpenContextMenuOnBadgeRow(main, process, badge);
            Assert.IsTrue(instanceMenu.RevertEnabled,
                "Revert Prefab Instance is enabled for a real instance");
            Assert.IsTrue(instanceMenu.ApplyEnabled,
                "Apply Prefab Overrides is enabled for a real instance");
            Assert.IsTrue(instanceMenu.CreateEnabled,
                "Create Prefab From Selection stays available");
            ClickMenuItem(process, instanceMenu.RevertElement!);
            WaitForValue(main, "PosX", "0.0");
            WaitUntil(() => ReadValue(main!, "PrefabInstanceStatus")
                              .Contains("0 override(s)", StringComparison.Ordinal),
                      UiTimeout, "the context-menu revert drops the override");
            DismissMenus();

            // VP7-7 (disabled for non-instances): a plain row must not offer
            // the prefab actions.
            ClickRowByName(main, "PlainOne");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            Assert.IsTrue(ReadValue(main, "PrefabInstanceStatus").Length == 0,
                "a plain entity has no Inspector prefab block");
            ContextMenuPrefabEvidence plainMenu =
                OpenContextMenuOnNamedRow(main, process, "PlainOne");
            Assert.IsFalse(plainMenu.ApplyEnabled,
                "Apply Prefab Overrides is disabled for a plain entity");
            Assert.IsFalse(plainMenu.RevertEnabled,
                "Revert Prefab Instance is disabled for a plain entity");
            Assert.IsTrue(plainMenu.CreateEnabled,
                "Create Prefab From Selection stays available for plain entities");
            DismissMenus();

            // VP7-8: closing the project clears the shared selection and the
            // hierarchy projection instead of leaving a stale highlight.
            ClickRowByName(main, "PlainTwo");
            WaitForBadge(main, "HierarchySelectionCountBadge", "1");
            CloseProjectThroughMenu(main, process);

            WaitForBadge(main, "HierarchySelectionCountBadge", "0");
            WaitUntil(() => HierarchyItemCount(main!) == 0, UiTimeout,
                      "closing the project empties the hierarchy");
            Assert.AreEqual(0, SelectedRowCount(main),
                "no row may stay highlighted after teardown");
            Assert.AreEqual("", ReadValue(main, "HierarchyPrefabStatus"),
                "the hierarchy prefab summary is cleared with the projection");
            Assert.AreEqual("", ReadValue(main, "PrefabInstanceStatus"),
                "the Inspector prefab block is cleared with the projection");
            Assert.IsNull(FindByAutomationId(main, "InspectorSelectionCount"),
                "the Inspector multi-selection summary is gone after teardown");

            Console.WriteLine("[VP7PREFAB] PASS scratch=" + scratch);
            passed = true;
        }
        finally
        {
            CloseProcess(ref process);
            if (passed) TryDelete(scratch);
            else Console.WriteLine("[VP7PREFAB] SCRATCH PRESERVED: " + scratch);
        }
    }

    // ── scene preparation (same ABI the editor uses) ─────────────────

    private static void CreateEmptyProject(string scratch)
    {
        Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
        File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
            "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
            "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
    }

    private static void PrepareKeyboardProject(string scratch)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int alpha = EditorBridgeApi.EditorSession_CreateEntity(session, "Alpha");
            int beta = EditorBridgeApi.EditorSession_CreateEntity(session, "Beta");
            int gamma = EditorBridgeApi.EditorSession_CreateEntity(session, "Gamma");
            int delta = EditorBridgeApi.EditorSession_CreateEntity(session, "Delta");
            Assert.IsTrue(alpha >= 0 && beta >= 0 && gamma >= 0 && delta >= 0,
                "create keyboard-project entities failed");
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, alpha),
                2f, 0f, 0f);
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, beta),
                -2f, 2f, 0f);
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, gamma),
                0f, 4f, 0f);
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, delta),
                6f, 0f, 0f);
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static void PrepareFrameProject(string scratch)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int first = EditorBridgeApi.EditorSession_CreateEntity(session, "FrameA");
            int second = EditorBridgeApi.EditorSession_CreateEntity(session, "FrameB");
            Assert.IsTrue(first >= 0 && second >= 0, "create frame entities failed");
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, first),
                2f, 0f, 0f);
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, second),
                -8f, 0f, 0f);
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static void PreparePrefabIntegrationProject(string scratch)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int source = EditorBridgeApi.EditorSession_CreateEntity(session, "PrefabSource");
            Assert.IsTrue(source >= 0, "create prefab source failed");
            ulong sourceId = EditorBridgeApi.EditorSession_GetEntitySceneId(session, source);
            Assert.AreNotEqual(0UL, sourceId);
            int asset = EditorBridgeApi.EditorSession_CreatePrefabFromEntity(
                session, sourceId, "Vp7Prefab");
            Assert.IsTrue(asset >= 0, "create prefab failed");
            Assert.AreEqual(0, EditorBridgeApi.EditorSession_InstantiatePrefab(
                session, asset, 0, out ulong instanceRoot));
            Assert.AreNotEqual(0UL, instanceRoot, "instantiate prefab failed");
            Assert.AreEqual(0, EditorBridgeApi.EditorSession_DeleteEntityById(session, sourceId),
                "delete prefab source failed");
            int plainOne = EditorBridgeApi.EditorSession_CreateEntity(session, "PlainOne");
            int plainTwo = EditorBridgeApi.EditorSession_CreateEntity(session, "PlainTwo");
            Assert.IsTrue(plainOne >= 0 && plainTwo >= 0, "create plain entities failed");
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, plainOne),
                3f, 0f, 0f);
            SetTransform(session, EditorBridgeApi.EditorSession_GetEntitySceneId(session, plainTwo),
                -3f, 0f, 0f);
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static void SetTransform(IntPtr session, ulong entityId, float x, float y, float z)
    {
        IntPtr pos = Marshal.AllocHGlobal(12);
        IntPtr euler = Marshal.AllocHGlobal(12);
        IntPtr scale = Marshal.AllocHGlobal(12);
        try
        {
            Marshal.Copy(new[] { x, y, z }, 0, pos, 3);
            Marshal.Copy(new[] { 0f, 0f, 0f }, 0, euler, 3);
            Marshal.Copy(new[] { 1f, 1f, 1f }, 0, scale, 3);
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

    // ── hierarchy / Inspector reads ─────────────────────────────────

    private readonly record struct RowEvidence(string Name, string Text, AutomationElement Item);

    private static IReadOnlyList<RowEvidence> HierarchyRowsWithText(AutomationElement root)
    {
        var result = new List<RowEvidence>();
        foreach (var item in HierarchyItems(root))
        {
            string text = ItemText(item);
            result.Add(new RowEvidence(SafeName(item), text, item));
        }
        return result;
    }

    private static bool ContainsBadge(string rowText)
        => PrefabBadges.Any(b => rowText.Contains(b, StringComparison.Ordinal));

    private static string DescribeRows(IEnumerable<RowEvidence> rows)
        => string.Join(" | ", rows.Select(r => "'" + r.Text + "'"));

    private static IReadOnlyList<string> HierarchyRowNames(AutomationElement root)
        => HierarchyRowsWithText(root).Select(r => r.Text).ToList();

    /// <summary>Row count without waiting (0 is a legal post-teardown value).</summary>
    private static int HierarchyItemCount(AutomationElement root)
    {
        AutomationElement? list = FindByAutomationId(root, "HierarchyList");
        if (list is null) return 0;
        var items = Descendants(list, ControlType.ListItem);
        return items.Count();
    }

    private static int SelectedRowCount(AutomationElement root)
    {
        int selected = 0;
        foreach (var item in HierarchyItems(root))
        {
            try
            {
                if (item.TryGetCurrentPattern(SelectionItemPattern.Pattern, out var pattern) &&
                    pattern is SelectionItemPattern selection && selection.Current.IsSelected)
                    selected++;
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
            {
            }
        }
        return selected;
    }

    private static string PrimarySelectedRowName(AutomationElement root)
        => string.Join(",", HierarchyItems(root)
            .Where(item =>
            {
                try
                {
                    return item.TryGetCurrentPattern(SelectionItemPattern.Pattern, out var pattern) &&
                           pattern is SelectionItemPattern selection && selection.Current.IsSelected;
                }
                catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
                {
                    return false;
                }
            })
            .Select(ItemText));

    private static string SafeName(AutomationElement element)
    {
        try { return element.Current.Name ?? ""; }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException) { return ""; }
    }

    private static string ItemText(AutomationElement item)
    {
        var text = string.Join(" ", Descendants(item, ControlType.Text)
            .Select(SafeName).Where(s => s.Length > 0));
        return text.Length > 0 ? text : SafeName(item);
    }

    // ── selection helpers (UIA, real input) ─────────────────────────

    private static void SelectRowByName(AutomationElement root, string name)
    {
        var row = RequireRowByName(root, name);
        ((SelectionItemPattern)row.GetCurrentPattern(
            SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(300);
    }

    private static void AddToSelectionByName(AutomationElement root, string name)
    {
        var row = RequireRowByName(root, name);
        ((SelectionItemPattern)row.GetCurrentPattern(
            SelectionItemPattern.Pattern)).AddToSelection();
        Thread.Sleep(300);
    }

    private static AutomationElement RequireRowByName(AutomationElement root, string name)
    {
        var row = HierarchyItems(root).FirstOrDefault(i =>
            ItemText(i).Contains(name, StringComparison.Ordinal));
        Assert.IsNotNull(row, "hierarchy row not found: " + name);
        return row!;
    }

    private static void ClickRowByName(AutomationElement root, string name)
        => ClickCenter(RequireRowByName(root, name));

    private static void ClickRowByBadge(AutomationElement root, string badge)
    {
        var row = HierarchyItems(root).FirstOrDefault(i =>
            ItemText(i).Contains(badge, StringComparison.Ordinal));
        Assert.IsNotNull(row, "badge row not found: " + badge);
        ClickCenter(row!);
        Thread.Sleep(300);
    }

    private static void ClickCenter(AutomationElement element)
    {
        var rect = element.Current.BoundingRectangle;
        Assert.IsFalse(rect.IsEmpty, "the row to click has no screen area");
        MoveCursorTo((int)(rect.Left + rect.Width * 0.6d),
                     (int)(rect.Top + rect.Height / 2d));
        mouse_event(MouseEventfLeftdown, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(60);
        mouse_event(MouseEventfLeftup, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(300);
    }

    private static void MoveCursorTo(int x, int y)
        => Assert.IsTrue(SetCursorPos(x, y), $"the cursor could not be moved to ({x}, {y})");

    // ── context menu (real right-click, UIA classification) ─────────

    private sealed record ContextMenuPrefabEvidence(
        bool CreateEnabled, bool ApplyEnabled, bool RevertEnabled,
        AutomationElement? RevertElement);

    private static ContextMenuPrefabEvidence OpenContextMenuOnBadgeRow(
        AutomationElement root, Process process, string badge)
    {
        var row = HierarchyItems(root).FirstOrDefault(i =>
            ItemText(i).Contains(badge, StringComparison.Ordinal));
        Assert.IsNotNull(row, "badge row not found: " + badge);
        return OpenContextMenu(row!, process);
    }

    private static ContextMenuPrefabEvidence OpenContextMenuOnNamedRow(
        AutomationElement root, Process process, string name)
    {
        var row = RequireRowByName(root, name);
        return OpenContextMenu(row, process);
    }

    private static ContextMenuPrefabEvidence OpenContextMenu(
        AutomationElement row, Process process)
    {
        var rect = row.Current.BoundingRectangle;
        Assert.IsFalse(rect.IsEmpty, "the row to right-click has no screen area");
        ActivateWindow(process.MainWindowHandle);
        MoveCursorTo((int)(rect.Left + rect.Width * 0.6d),
                     (int)(rect.Top + rect.Height / 2d));
        mouse_event(MouseEventfRightdown, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(80);
        mouse_event(MouseEventfRightup, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(500);

        WaitFor(() => FindMenuItemElement(process.Id, "Create Prefab From Selection",
                                          requireEnabled: false),
                UiTimeout, "the hierarchy context menu");
        var create = FindMenuItemElement(process.Id, "Create Prefab From Selection",
                                         requireEnabled: false);
        var apply = FindMenuItemElement(process.Id, "Apply Prefab Overrides",
                                        requireEnabled: false);
        var revert = FindMenuItemElement(process.Id, "Revert Prefab Instance",
                                         requireEnabled: false);
        Assert.IsNotNull(create, "context menu entry missing: Create Prefab From Selection");
        Assert.IsNotNull(apply, "context menu entry missing: Apply Prefab Overrides");
        Assert.IsNotNull(revert, "context menu entry missing: Revert Prefab Instance");
        return new ContextMenuPrefabEvidence(
            create!.Current.IsEnabled, apply!.Current.IsEnabled,
            revert!.Current.IsEnabled, revert);
    }

    private static void ClickMenuItem(Process process, AutomationElement element)
    {
        ActivateWindow(process.MainWindowHandle);
        var rect = element.Current.BoundingRectangle;
        Assert.IsFalse(rect.IsEmpty, "the menu entry has no screen area");
        MoveCursorTo((int)(rect.Left + rect.Width / 2d),
                     (int)(rect.Top + rect.Height / 2d));
        mouse_event(MouseEventfLeftdown, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(60);
        mouse_event(MouseEventfLeftup, 0, 0, 0, UIntPtr.Zero);
        Thread.Sleep(600);
    }

    private static void DismissMenus()
    {
        PressKey(VkEscape);
        Thread.Sleep(250);
    }

    private static void CloseProjectThroughMenu(AutomationElement main, Process process)
    {
        ActivateWindow(process.MainWindowHandle);
        ClickMenuItemNamed(process, "File");
        Thread.Sleep(400);
        ClickMenuItemNamed(process, "Close");
        bool confirmed = ConfirmUnsavedChanges(process);
        Console.WriteLine("[VP7PREFAB] unsaved confirmation=" + confirmed);
        Thread.Sleep(600);
    }

    private static void ClickMenuItemNamed(Process process, string name)
    {
        AutomationElement? element = null;
        var deadline = DateTime.UtcNow + UiTimeout;
        while (DateTime.UtcNow < deadline && element is null)
        {
            element = FindMenuItemElement(process.Id, name, requireEnabled: true);
            if (element is null) Thread.Sleep(300);
        }
        Assert.IsNotNull(element, "menu entry not found: " + name);
        ClickMenuItem(process, element!);
    }

    private static bool ConfirmUnsavedChanges(Process process)
    {
        AutomationElement? dialog = null;
        var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(8);
        while (DateTime.UtcNow < deadline && dialog is null)
        {
            dialog = TopLevelWindows().FirstOrDefault(w =>
            {
                try
                {
                    return w.Current.ProcessId == process.Id &&
                           w.Current.Name.Contains("Unsaved", StringComparison.Ordinal);
                }
                catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
                {
                    return false;
                }
            });
            if (dialog is null) Thread.Sleep(150);
        }
        // A clean project closes without a prompt, which is a legal outcome:
        // the gate that follows only requires that teardown clears selection.
        if (dialog is null) return false;
        var yes = Descendants(dialog, ControlType.Button)
            .FirstOrDefault(b => SafeName(b).Replace("&", "").Trim() == "Yes");
        Assert.IsNotNull(yes, "the confirmation dialog has a Yes button");
        ((InvokePattern)yes!.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(600);
        return true;
    }

    // ── keyboard: real injected keys ────────────────────────────────

    /// <summary>
    /// The editor window that last took the foreground. Injected keys go to
    /// whatever window Windows considers active, so every sequence re-claims
    /// the editor first; otherwise a concurrently launched editor (or a
    /// leftover menu/dialog) silently swallows the keystroke.
    /// </summary>
    private static IntPtr _keyboardTarget;

    private static void PressKey(byte vk)
    {
        ClaimKeyboardTarget();
        keybd_event(vk, 0, 0, UIntPtr.Zero);
        Thread.Sleep(40);
        keybd_event(vk, 0, KeyEventKeyUp, UIntPtr.Zero);
        Thread.Sleep(250);
    }

    private static void PressCtrl(byte vk)
    {
        ClaimKeyboardTarget();
        keybd_event(VkControl, 0, 0, UIntPtr.Zero);
        Thread.Sleep(60);
        keybd_event(vk, 0, 0, UIntPtr.Zero);
        Thread.Sleep(60);
        keybd_event(vk, 0, KeyEventKeyUp, UIntPtr.Zero);
        Thread.Sleep(60);
        keybd_event(VkControl, 0, KeyEventKeyUp, UIntPtr.Zero);
        Thread.Sleep(350);
    }

    private static void ClaimKeyboardTarget()
    {
        if (_keyboardTarget == IntPtr.Zero) return;
        if (GetForegroundWindow() == _keyboardTarget) return;
        ActivateWindow(_keyboardTarget);
    }

    /// <summary>
    /// Releases every modifier we inject. A lost key-up leaves Ctrl/Shift/Alt
    /// logically held in the OS input state, so the next test's mouse clicks
    /// become modified clicks (e.g. Ctrl+click toggles selection instead of
    /// grabbing a gizmo handle).
    /// </summary>
    private static void ReleaseAllModifiers()
    {
        keybd_event(VkShift, 0, KeyEventKeyUp, UIntPtr.Zero);
        keybd_event(VkControl, 0, KeyEventKeyUp, UIntPtr.Zero);
        keybd_event(VkMenu, 0, KeyEventKeyUp, UIntPtr.Zero);
        _keyboardTarget = IntPtr.Zero;
        Thread.Sleep(120);
    }

    private static void FocusByAutomationId(AutomationElement root, string id)
    {
        var element = WaitFor(() => FindByAutomationId(root, id), UiTimeout, id);
        element.SetFocus();
    }

    // ── camera diagnostics (published by the running shell) ─────────

    private static string WaitForCameraHints(AutomationElement root)
    {
        string hints = "";
        WaitUntil(() =>
        {
            if (FindByAutomationId(root, "ViewportCameraHints") is null) return false;
            hints = ReadValue(root, "ViewportCameraHints");
            return hints.Contains("distance=", StringComparison.Ordinal);
        }, UiTimeout, "viewport camera hints");
        return hints;
    }

    private static string WaitUntilCameraChanged(AutomationElement root,
                                                 double previousFocusX,
                                                 double previousDistance)
    {
        string hints = "";
        WaitUntil(() =>
        {
            hints = ReadValue(root, "ViewportCameraHints");
            if (!TryReadCamera(hints, out double distance, out double focusX)) return false;
            return Math.Abs(focusX - previousFocusX) > 0.5 ||
                   Math.Abs(distance - previousDistance) > 0.5;
        }, UiTimeout, "frame selected moves the camera");
        return hints;
    }

    private static bool TryReadCamera(string hints, out double distance, out double focusX)
    {
        distance = 0.0;
        focusX = 0.0;
        string distanceField = ParseField(hints, "distance");
        string focusField = ParseField(hints, "focus");
        if (distanceField.Length == 0 || focusField.Length == 0) return false;
        if (!double.TryParse(distanceField, System.Globalization.NumberStyles.Float,
                             System.Globalization.CultureInfo.InvariantCulture,
                             out distance))
            return false;
        string[] focus = focusField.Split(',');
        return focus.Length >= 1 &&
               double.TryParse(focus[0], System.Globalization.NumberStyles.Float,
                               System.Globalization.CultureInfo.InvariantCulture,
                               out focusX);
    }

    private static string ParseField(string hints, string name)
    {
        string prefix = name + "=";
        var part = hints.Split(';').FirstOrDefault(p =>
            p.StartsWith(prefix, StringComparison.Ordinal));
        return part is null ? "" : part[prefix.Length..];
    }

    // ── generic window helpers ─────────────────────────────────────

    private static IntPtr ActivateEditor(AutomationElement main)
    {
        var handle = new IntPtr(main.Current.NativeWindowHandle);
        _keyboardTarget = handle;
        ActivateWindow(handle);
        return handle;
    }

    private static void ActivateWindow(IntPtr handle)
    {
        ShowWindow(handle, SwShow);
        SetForegroundWindow(handle);
        if (GetForegroundWindow() != handle)
        {
            // A background test host cannot always move the foreground by
            // itself; a neutral ALT keystroke unlocks SetForegroundWindow.
            keybd_event(VkMenu, 0, 0, UIntPtr.Zero);
            keybd_event(VkMenu, 0, KeyEventKeyUp, UIntPtr.Zero);
            SetForegroundWindow(handle);
        }
        Thread.Sleep(250);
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
        => WaitUntil(() => ReadValue(root, id) == expected, UiTimeout, id + " == " + expected);

    private static void WaitForBadge(AutomationElement root, string id, string expected)
        => WaitUntil(() => ReadValue(root, id) == expected, UiTimeout, id + " == " + expected);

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
            return SafeName(element);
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

    private static IReadOnlyList<AutomationElement> HierarchyItems(AutomationElement root)
    {
        AutomationElement list = WaitFor(() => FindByAutomationId(root, "HierarchyList"),
            UiTimeout, "HierarchyList");
        return Descendants(list, ControlType.ListItem).ToList();
    }

    private static AutomationElement? FindMenuItemElement(int processId, string name,
                                                          bool requireEnabled)
    {
        foreach (var element in FindByControlType(processId, ControlType.MenuItem))
        {
            try
            {
                var current = element.Current;
                if (MenuItemNameEquals(current.Name, name) &&
                    (!requireEnabled || current.IsEnabled) &&
                    !current.BoundingRectangle.IsEmpty)
                    return element;
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
            {
            }
        }
        return null;
    }

    private static bool MenuItemNameEquals(string actual, string expected)
        => NormalizeMenuName(actual) == NormalizeMenuName(expected);

    private static string NormalizeMenuName(string name)
        => (name ?? "").Replace("_", "").Replace("&", "").Trim();

    private static IReadOnlyList<AutomationElement> FindByControlType(int processId,
                                                                       ControlType type)
    {
        var result = new List<AutomationElement>();
        try
        {
            var byPid = new PropertyCondition(AutomationElement.ProcessIdProperty, processId);
            var windows = AutomationElement.RootElement.FindAll(TreeScope.Children, byPid);
            var byType = new PropertyCondition(AutomationElement.ControlTypeProperty, type);
            foreach (var window in windows.Cast<AutomationElement>())
                result.AddRange(
                    window.FindAll(TreeScope.Descendants, byType).Cast<AutomationElement>());
        }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
        }
        return result;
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
        // VP8-B：工作区偏好是独立持久文件，必须隔离到 scratch，否则会读到
        // 别的 gate 留下的值（例如网格尺寸 / 坐标空间已不是默认）。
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
        ReleaseAllModifiers();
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

    private const int SwShow = 5;
    private const int SwRestore = 9;
    private const byte VkMenu = 0x12;
    private const byte VkControl = 0x11;
    private const byte VkShift = 0x10;
    private const byte VkEscape = 0x1B;
    private const byte VkDelete = 0x2E;
    private const byte VkEnter = 0x0D;
    private const byte VkA = 0x41;
    private const byte VkF = 0x46;
    private const byte VkY = 0x59;
    private const byte VkZ = 0x5A;
    private const uint KeyEventKeyUp = 0x0002;
    private const uint MouseEventfLeftdown = 0x0002;
    private const uint MouseEventfLeftup = 0x0004;
    private const uint MouseEventfRightdown = 0x0008;
    private const uint MouseEventfRightup = 0x0010;

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(IntPtr handle, int command);
    [DllImport("user32.dll")]
    private static extern bool SetForegroundWindow(IntPtr handle);
    [DllImport("user32.dll")]
    private static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")]
    private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")]
    private static extern void mouse_event(uint flags, uint dx, uint dy,
                                           uint data, UIntPtr extraInfo);
    [DllImport("user32.dll")]
    private static extern void keybd_event(byte key, byte scan, uint flags,
                                           UIntPtr extraInfo);
}
