using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Threading;
using System.Windows.Automation;
using AvaloniaEditor.Viewport;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8-B：**工作区偏好持久化**（真编辑器 × 真控件 × 真重启）。
///
/// 这个 gate 不接受"配置文件里有正确 JSON"作为唯一证据：手工写一个 JSON 文件
/// 谁都会，而用户的真实问题是"重启之后复选框还是我上次的样子吗"。所以每一步都
/// 走**真实控件**（工具栏按钮 / 复选框 / 项目保存），重启是**真的**关进程再拉起来，
/// 判定读的是重启后**界面自己**报出来的状态（<c>ViewportWorkspaceHints</c> +
/// 控件的 Toggle 状态）。
///
/// 契约的另一半是**不**持久化：选择集合、hover、进行中的 gizmo drag 都不能落盘。
/// 这里用"保存过的场景 + 选中 + 悬停 + 关闭 + 重启"来证明：实体还在（场景是工程
/// 内容），但选择是空的（选择不是工作区偏好）。
/// </summary>
[TestClass]
public sealed class ViewportPersistenceUITests
{
    private const double WindowWidthDip = 1210;
    private const double WindowHeightDip = 710;

    /// <summary>
    /// 重启后必须**逐字段**相同的那组偏好。刻意选成"与默认值全都不同"：
    /// 如果持久化实际上是空的、只是默认值恰好长得一样，这些断言就会失败。
    /// </summary>
    private static readonly (string Key, string Expected)[] ExpectedAfterRestart =
    {
        ("tool", "1"),      // Translate（默认 Select=0）
        ("space", "1"),     // Local（默认 World=0）
        ("pivot", "1"),     // Pivot（默认 Center=0）
        ("grid", "0"),      // 世界网格关闭（默认开）
        ("tsnap", "1"),     // 平移吸附开（默认关）
        ("rsnap", "1"),     // 旋转吸附开（默认关）
        ("ssnap", "1"),     // 缩放吸附开（默认关）
        ("camgizmo", "0"),  // 相机 gizmo 关闭（默认开）
        ("bounds", "1"),    // 包围盒开（默认关）
    };

    [TestMethod]
    public void WorkspacePreferences_survive_restart_and_never_persist_transient_state()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        string scratch = ViewportUiHarness.NewScratch("engine_vp8persist_");
        Process? process = null;
        bool passed = false;
        string workspacePath = Path.Combine(scratch, "viewport_workspace.json");
        try
        {
            ViewportUiHarness.CreateProjectSkeleton(scratch);

            // ── 第一次启动：用真实控件改偏好 ────────────────────────────
            process = ViewportUiHarness.Launch(editor, repo, scratch, Layout());
            AutomationElement main = ViewportUiHarness.WaitForMainWindow(
                process, ViewportUiHarness.UiTimeout);
            ViewportUiHarness.BringToFront(ViewportUiHarness.Handle(main));
            WaitForWorkspaceHints(main);

            ApplyDurablePreferences(main);

            // 改完立刻读一次：证据面必须跟着用户操作走。若这一步就失败，
            // 后面"重启后一致"可能只是读到了同一份过期快照。
            string live = ReadWorkspaceHints(main);
            AssertAppearance(live, "after the user changed the preferences");

            // 制造**瞬态**：创建一个实体、保存项目、选中它、并把真实光标停在视口上。
            // 这些都必须在重启后消失（场景在、选择不在）。
            ViewportUiHarness.ClickWhenEnabled(main, "HierarchyCreateEntityBtn");
            ViewportUiHarness.WaitUntil(
                () => ViewportUiHarness.HierarchyItems(main).Count >= 1,
                "the new entity appears in the hierarchy");
            ViewportUiHarness.ClickWhenEnabled(main, "SaveProjectBtn");
            ViewportUiHarness.SelectHierarchyItem(main, 0);
            HoverViewport(main);
            Assert.AreEqual("1",
                ViewportUiHarness.ReadText(main, "HierarchySelectionCountBadge"),
                "the entity must be selected before we test that selection is not persisted");

            ViewportUiHarness.CloseProcess(ref process);

            // ── 落盘证据：文件必须真的存在，且只含耐久字段 ──────────────
            Assert.IsTrue(File.Exists(workspacePath),
                "closing the editor must write the workspace preferences: " + workspacePath);
            string json = File.ReadAllText(workspacePath);
            Assert.IsTrue(json.Contains("\"SchemaVersion\":1", StringComparison.Ordinal),
                "the persisted workspace must carry the current schema: " + json);
            foreach (string forbidden in new[]
                     {
                         "MouseCaptured", "GizmoDragActive", "MarqueeActive",
                         "PendingPick", "ActiveGizmoEntityId", "Hover",
                         "HoveredEntityId", "SelectedEntityIds", "SelectionOutlineIds",
                         "Camera", "GameViewActive", "Interaction",
                     })
            {
                Assert.IsFalse(
                    json.Contains("\"" + forbidden + "\":", StringComparison.OrdinalIgnoreCase),
                    $"transient field '{forbidden}' must never be persisted: " + json);
            }

            // ── 第二次启动：同一 scratch（同一份配置文件） ──────────────
            process = ViewportUiHarness.Launch(editor, repo, scratch, Layout());
            AutomationElement restarted = ViewportUiHarness.WaitForMainWindow(
                process, ViewportUiHarness.UiTimeout);
            ViewportUiHarness.BringToFront(ViewportUiHarness.Handle(restarted));
            WaitForWorkspaceHints(restarted);

            string restored = ReadWorkspaceHints(restarted);
            AssertAppearance(restored, "after restarting the editor");

            // 控件自身也必须是"已保存的样子"：只在 ViewModel 里还原、却让复选框
            // 显示默认值，就是"看起来还原了、其实没有"的假持久化。
            AssertToggleState(restarted, "ViewportGridToggle", false, "grid visibility");
            AssertToggleState(restarted, "TranslateSnapToggle", true, "translate snap");
            AssertToggleState(restarted, "RotateSnapToggle", true, "rotate snap");
            AssertToggleState(restarted, "ScaleSnapToggle", true, "scale snap");

            // 瞬态的反向证据：场景回来了（实体在），选择没有回来。
            ViewportUiHarness.WaitUntil(
                () => ViewportUiHarness.HierarchyItems(restarted).Count >= 1,
                "the saved scene must load back after restart");
            Assert.AreEqual("0",
                ViewportUiHarness.ReadText(restarted, "HierarchySelectionCountBadge"),
                "selection is project content, not a workspace preference: it must not "
                + "be restored across a restart");

            // ── 关闭项目不得重置工作区偏好 ───────────────────────────────
            // 菜单项在没有展开 File 菜单时不在可视化 UIA 树里，所以要先展开菜单
            // （用户也要先点开 File 才能点到 _Close）。
            ClickMenuItem(restarted, "File", "FileCloseItem");
            string afterCloseProject = ReadWorkspaceHints(restarted);
            AssertAppearance(afterCloseProject, "after closing the project");
            Assert.AreEqual("0",
                ViewportUiHarness.ReadText(restarted, "HierarchySelectionCountBadge"),
                "closing the project must clear the selection");

            Console.WriteLine("[VP8B] PASS scratch=" + scratch
                              + " config=" + ViewportUiHarness.ActiveConfig);
            passed = true;
        }
        finally
        {
            ViewportUiHarness.CloseProcess(ref process);
            if (passed) ViewportUiHarness.TryDelete(scratch);
            else Console.WriteLine("[VP8B] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Corrupt_workspace_config_recovers_to_defaults_without_crashing()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        string scratch = ViewportUiHarness.NewScratch("engine_vp8corrupt_");
        Process? process = null;
        bool passed = false;
        string workspacePath = Path.Combine(scratch, "viewport_workspace.json");
        try
        {
            ViewportUiHarness.CreateProjectSkeleton(scratch);

            // 损坏的配置：不可解释。产品必须**回到默认**，而不是猜一半、
            // 也不能因此起不来（用户不该因为一个偏好文件损坏而丢掉编辑器）。
            File.WriteAllText(workspacePath, "{\"SchemaVersion\":1,\"Tool\":9,");

            process = ViewportUiHarness.Launch(editor, repo, scratch, Layout());
            AutomationElement main = ViewportUiHarness.WaitForMainWindow(
                process, ViewportUiHarness.UiTimeout);
            ViewportUiHarness.BringToFront(ViewportUiHarness.Handle(main));
            WaitForWorkspaceHints(main);

            string defaults = ReadWorkspaceHints(main);
            Assert.AreEqual(ViewportWorkspaceState.Default.Tool.ToString(),
                ViewportUiHarness.Field(defaults, "tool"),
                "a corrupt workspace must fall back to the default tool: " + defaults);
            Assert.AreEqual("1", ViewportUiHarness.Field(defaults, "grid"),
                "a corrupt workspace must fall back to the default grid visibility: "
                + defaults);
            Assert.AreEqual("1", ViewportUiHarness.Field(defaults, "origin"),
                "a corrupt workspace must keep the default overlays: " + defaults);

            // 编辑器仍然可用：面板在、能创建实体。
            Assert.IsNotNull(ViewportUiHarness.Find(main, "HierarchyList"),
                "a corrupt workspace must not take the shell down");
            ViewportUiHarness.ClickWhenEnabled(main, "HierarchyCreateEntityBtn");
            ViewportUiHarness.WaitUntil(
                () => ViewportUiHarness.HierarchyItems(main).Count >= 1,
                "the editor still creates entities after a corrupt workspace");

            ViewportUiHarness.CloseProcess(ref process);

            // 恢复必须留下**可用**的文件（下一次启动不该再遇到损坏配置）。
            string rewritten = File.ReadAllText(workspacePath);
            using var document = JsonDocument.Parse(rewritten);
            Assert.AreEqual(ViewportWorkspaceState.CurrentSchemaVersion,
                document.RootElement.GetProperty("SchemaVersion").GetInt32(),
                "the corrupt file must be rewritten as a valid workspace: " + rewritten);

            Console.WriteLine("[VP8B] corrupt-config recovery PASS scratch=" + scratch
                              + " config=" + ViewportUiHarness.ActiveConfig);
            passed = true;
        }
        finally
        {
            ViewportUiHarness.CloseProcess(ref process);
            if (passed) ViewportUiHarness.TryDelete(scratch);
            else Console.WriteLine("[VP8B] SCRATCH PRESERVED: " + scratch);
        }
    }

    // ── 驾驶 ─────────────────────────────────────────────────────────

    private static string Layout()
        => ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip);

    private static void AssertUiAutomationAvailable()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): "
                                + ex.Message);
        }
    }

    private static void WaitForWorkspaceHints(AutomationElement root)
        => ViewportUiHarness.WaitUntil(
            () => ReadWorkspaceHints(root).Contains("tool=", StringComparison.Ordinal),
            "ViewportWorkspaceHints is published");

    private static string ReadWorkspaceHints(AutomationElement root)
        => ViewportUiHarness.ReadText(root, "ViewportWorkspaceHints");

    /// <summary>
    /// 通过**真实控件**把每条耐久偏好设成"与默认不同"的值。
    /// 每一步都先读当前值再决定是否操作：gate 不能依赖"上一次运行留下的状态"。
    /// </summary>
    private static void ApplyDurablePreferences(AutomationElement root)
    {
        // toolbar：工具 → Translate
        ViewportUiHarness.ClickWhenEnabled(root, "GizmoTranslateBtn");
        // toolbar：坐标系 → Local（普通 Button，用证据面判断当前值）
        ToggleByHint(root, "GizmoSpaceToggle", "space", "1");
        // toolbar：pivot → Pivot
        ToggleByHint(root, "GizmoPivotToggle", "pivot", "1");
        // toolbar：世界网格 → 关
        ToggleByHint(root, "ViewportGridToggle", "grid", "0");
        // toolbar：三种吸附 → 开
        ToggleByHint(root, "TranslateSnapToggle", "tsnap", "1");
        ToggleByHint(root, "RotateSnapToggle", "rsnap", "1");
        ToggleByHint(root, "ScaleSnapToggle", "ssnap", "1");
        // toolbar：相机 gizmo → 关
        ToggleByHint(root, "CameraGizmoToggle", "camgizmo", "0");
        // 底部 Viewport 页：包围盒 → 开（该页只有在 Standard 布局下才可见）
        SelectBottomTab(root, "Viewport");
        ToggleByHint(root, "BoundsOverlayCheck", "bounds", "1");
    }

    /// <summary>
    /// 把某个控件切到目标值。控件类型不同（ToggleButton / CheckBox / Button），
    /// 所以用**产品的证据面**判断当前值，而不是猜控件的初始状态。
    /// </summary>
    private static void ToggleByHint(AutomationElement root, string automationId,
                                     string hintKey, string expectedValue)
    {
        AutomationElement element = ViewportUiHarness.WaitFor(
            () => ViewportUiHarness.Find(root, automationId), automationId);
        repeat:
        string hints = ReadWorkspaceHints(root);
        if (ViewportUiHarness.Field(hints, hintKey) == expectedValue) return;

        if (element.TryGetCurrentPattern(TogglePattern.Pattern, out var toggle))
            ((TogglePattern)toggle).Toggle();
        else
            ((InvokePattern)element.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(300);

        // 证据面必须跟着变化：不变化就是"控件改了但状态没改"或"证据面不刷新"。
        string after = ReadWorkspaceHints(root);
        Assert.AreNotEqual(hints, after,
            $"changing '{automationId}' must update ViewportWorkspaceHints "
            + $"({hintKey}={expectedValue} was requested)");
        if (ViewportUiHarness.Field(after, hintKey) != expectedValue) goto repeat;
    }

    private static void AssertToggleState(AutomationElement root, string automationId,
                                          bool expected, string what)
    {
        AutomationElement element = ViewportUiHarness.WaitFor(
            () => ViewportUiHarness.Find(root, automationId), automationId);
        if (!element.TryGetCurrentPattern(TogglePattern.Pattern, out var pattern))
        {
            Assert.Fail($"{automationId} does not expose TogglePattern");
            return;
        }
        var state = ((TogglePattern)pattern).Current.ToggleState;
        bool actual = state == ToggleState.On;
        Assert.AreEqual(expected, actual,
            $"the '{what}' control must show the persisted value after restart "
            + $"(toggle state was {state})");
    }

    private static void AssertAppearance(string hints, string when)
    {
        Assert.IsTrue(hints.Contains("tool=", StringComparison.Ordinal),
            "workspace hints are missing " + when + ": " + hints);
        foreach (var (key, expected) in ExpectedAfterRestart)
        {
            Assert.AreEqual(expected, ViewportUiHarness.Field(hints, key),
                $"[{when}] '{key}' must be the same as before the restart: {hints}");
        }
    }

    /// <summary>
    /// 展开顶级菜单后点其中一项。
    ///
    /// 为什么需要两步：折叠菜单的子项不在可视化 UIA 树里（Avalonia 只在展开时
    /// 创建子项的 peer），所以"直接按 AutomationId 找"必然超时。用户也是一样：
    /// 要先点开 File，再点 _Close。
    ///
    /// 展开用**真实鼠标**而不是 ExpandCollapsePattern：Avalonia 的顶级菜单
    /// 不暴露该 pattern（`Unsupported Pattern`），而真实点击走的是和用户完全
    /// 相同的输入路径，不依赖控件实现了哪个 UIA pattern。
    /// </summary>
    private static void ClickMenuItem(AutomationElement root, string menuTitle,
                                      string itemAutomationId)
    {
        AutomationElement menu = ViewportUiHarness.WaitFor(() =>
        {
            var found = ViewportUiHarness.Descendants(root, ControlType.MenuItem)
                .FirstOrDefault(e => e.Current.Name.Replace("_", "")
                                       .Trim() == menuTitle);
            return found is not null && !found.Current.BoundingRectangle.IsEmpty
                ? found : null;
        }, "the " + menuTitle + " menu");
        var bounds = menu.Current.BoundingRectangle;
        ViewportUiHarness.RealClickAt(
            ViewportUiHarness.Handle(root),
            bounds.X + bounds.Width / 2, bounds.Y + bounds.Height / 2);
        Thread.Sleep(300);

        AutomationElement item = ViewportUiHarness.WaitFor(() =>
        {
            var found = ViewportUiHarness.Find(root, itemAutomationId);
            return found is not null && !found.Current.BoundingRectangle.IsEmpty
                ? found : null;
        }, itemAutomationId);
        var itemBounds = item.Current.BoundingRectangle;
        ViewportUiHarness.RealClickAt(
            ViewportUiHarness.Handle(root),
            itemBounds.X + itemBounds.Width / 2, itemBounds.Y + itemBounds.Height / 2);
        Thread.Sleep(600);
    }

    private static void SelectBottomTab(AutomationElement root, string name)    {
        var tab = ViewportUiHarness.Descendants(root, ControlType.TabItem)
            .FirstOrDefault(t => t.Current.Name == name);
        if (tab is null) return;
        ((SelectionItemPattern)tab.GetCurrentPattern(
            SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(250);
    }

    /// <summary>把真实光标停在视口中心（制造 hover 瞬态），随后移开。</summary>
    private static void HoverViewport(AutomationElement root)
    {
        AutomationElement? image = ViewportUiHarness.Find(root, "ViewportImage");
        if (image is null) return;
        try
        {
            var bounds = image.Current.BoundingRectangle;
            ViewportUiHarness.RealHoverAt(
                bounds.X + bounds.Width / 2, bounds.Y + bounds.Height / 2);
            Thread.Sleep(200);
        }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
        }
    }
}
