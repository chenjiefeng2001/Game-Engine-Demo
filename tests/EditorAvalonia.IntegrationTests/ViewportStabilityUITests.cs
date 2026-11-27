using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Windows.Automation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8-D：**性能 / 持久化 / DPI 验收中的长跑稳定性**。
///
/// 这个 gate 回答的问题不是"某一帧渲染得好不好"，而是"连续做用户会做的事
/// （改窗口尺寸、切渲染路径、新建/删除/撤销/重做、关工程再开）之后，
/// 资源是否仍然有界、帧是否仍在推进、进程是否还能正常退出"。
///
/// 两条判定分别覆盖两类失效：
///   1. **资源有界**：GPU 专用显存 / 工作集 / 句柄 / 线程在重复同样的周期后
///      不得持续增长；缓冲复用不变量（frame fetch 只分配一次）必须一直成立。
///   2. **生命周期干净**：关闭工程不得重建 GL（GLFW init/terminate 计数不变）、
///      不得丢帧推进能力，重新打开后必须恢复渲染；最终关窗退出码必须为 0。
///
/// 证据来源全部是**真实计数**：
///   - 产品证据面 `ViewportStabilityHints`（pump / alloc / glfw / gen / edit /
///     呈现尺寸 / resize 派发与拒绝 / 实体总数）；
///   - 产品证据面 `ViewportFrameStats`（已呈现帧 id 与真实帧尺寸）；
///   - 操作系统计数器 `ProcessResourceProbe`（PDH 的
///     `\GPU Process Memory(pid_…)\Local Usage` + 进程工作集/句柄/线程）。
///
/// 没有任何字段是估算："看起来没涨"不是证据，采样值和阈值都写在这里。
/// </summary>
[TestClass]
public sealed class ViewportStabilityUITests
{
    private const double WindowWidthDip = 1210;
    private const double WindowHeightDip = 710;

    /// <summary>
    /// 变尺寸用的两个**绝对**外层尺寸（物理像素），交替使用。
    ///
    /// 为什么是绝对值而不是"当前 ± N"：相对振幅会随周期漂移，最终要么跑出屏幕、
    /// 要么滑进 Compact 布局带（<1200×700 DIP → 隐藏 Inspector 与底部 Tabs）。
    /// 那是布局策略的另一条分支，混进来就不再是"同一个视口"。
    /// 两个尺寸的**客户区**都在 Standard 带内（外层 1260×745 ⇒ 客户 ~1244×706）。
    /// </summary>
    private static readonly (int Width, int Height)[] ResizeLadder =
    {
        (1260, 745),
        (1340, 800),
    };

    /// <summary>与 VP8-A/C 同一几何（单位方片约 55 DIP，非 clear 像素充足）。</summary>
    private const double CameraDistance = 30.0;

    /// <summary>重复周期数：足够让"每周期泄漏一点"累积成可测的斜率。</summary>
    private const int ChurnCycles = 8;

    /// <summary>
    /// GPU 专用显存增长上限。刻意宽松：呈现目标每周期都会重建，驱动侧的
    /// 延迟回收本来就会有百 KB 级抖动；这里要抓的是"每周期泄漏若干 MB"那种
    /// 无界增长，不是抖动量级。
    /// </summary>
    private const long GpuGrowthCapBytes = 96L * 1024 * 1024;

    /// <summary>进程工作集增长上限（含 GC 堆与驱动映射）。</summary>
    private const long WorkingSetGrowthCapBytes = 220L * 1024 * 1024;

    private const int HandleGrowthCap = 120;
    private const int ThreadGrowthCap = 8;

    /// <summary>视口里必须真的画了东西（mesh 场景的保守下限）。</summary>
    private const int MinNonClearPixels = 64;

    [TestMethod]
    public void Repeated_resize_renderer_and_edit_churn_keeps_resources_bounded()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        string scratch = ViewportUiHarness.NewScratch("engine_vp8stab_");
        Process? process = null;
        bool passed = false;
        var originalCursor = ViewportUiHarness.GetCursorPosition();
        try
        {
            // 4 个方片：层级里有内容 → 新建/删除/撤销/重做才有作用对象。
            ViewportUiHarness.PrepareMeshProject(scratch, objects: 4);
            process = ViewportUiHarness.Launch(editor, repo, scratch,
                ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip),
                cameraJson: ViewportUiHarness.CameraJson(0, 0, 0, CameraDistance));
            AutomationElement main = ViewportUiHarness.WaitForMainWindow(
                process, ViewportUiHarness.UiTimeout);
            IntPtr hwnd = ViewportUiHarness.Handle(main);
            ViewportUiHarness.BringToFront(hwnd);
            ViewportUiHarness.MoveWindowToOrigin(hwnd);

            // 基线：帧已经在推进、surface 真的出像素、证据面已发布过至少一次。
            ViewportUiHarness.WaitForNonClear(main, MinNonClearPixels);
            var baseline = WaitForStability(main,
                h => h.Frame > 0 && h.SurfaceWidth > 0 && h.EntityCount > 0,
                "the stability hints publish a presented frame");
            AssertBaselineCoherent(baseline, "at start-up");

            // 预热一轮：让首次 resize / 首次 renderer 切换 / 首次编辑的
            // 一次性成本落在测量段之外（不改变判定标准）。
            Churn(main, hwnd, cycle: -1);

            var samples = new List<ProcessResourceProbe.Snapshot>();
            ulong lastFrame = ViewportUiHarness.CurrentFrameId(main);
            for (int cycle = 0; cycle < ChurnCycles; ++cycle)
            {
                Churn(main, hwnd, cycle);

                // 每个周期都必须让帧继续推进 —— 一次"看起来没崩"但不再出帧的
                // 失败在这里就会暴露。
                ulong now = WaitFrameAdvance(main, lastFrame,
                    "cycle " + cycle + " keeps presenting frames");
                Assert.IsTrue(now > lastFrame,
                    "frame id must strictly advance across cycle " + cycle);
                lastFrame = now;
                ViewportUiHarness.WaitForNonClear(main, MinNonClearPixels);

                samples.Add(ProcessResourceProbe.Capture(process, settleMs: 120));
                Console.WriteLine("[VP8D] cycle " + cycle + ": " + samples[^1]);
            }

            var final = WaitForStability(main, h => h.Frame >= lastFrame,
                "the stability hints catch up with the last cycle");
            AssertChurnInvariants(final, samples, "after " + ChurnCycles + " cycles");

            Console.WriteLine("[VP8D] churn PASS scratch=" + scratch
                              + " config=" + ViewportUiHarness.ActiveConfig
                              + " cycles=" + ChurnCycles
                              + " last=" + final);
            passed = true;
        }
        finally
        {
            ViewportUiHarness.SetCursorPosition(originalCursor.X, originalCursor.Y);
            ViewportUiHarness.CloseProcess(ref process);
            if (passed) ViewportUiHarness.TryDelete(scratch);
            else Console.WriteLine("[VP8D] SCRATCH PRESERVED: " + scratch);
        }
    }

    [TestMethod]
    public void Close_and_reopen_cycles_keep_glfw_lifetime_and_restore_rendering()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        string scratch = ViewportUiHarness.NewScratch("engine_vp8cycle_");
        Process? process = null;
        bool passed = false;
        try
        {
            ViewportUiHarness.PrepareMeshProject(scratch, objects: 2);
            process = ViewportUiHarness.Launch(editor, repo, scratch,
                ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip),
                cameraJson: ViewportUiHarness.CameraJson(0, 0, 0, CameraDistance));
            AutomationElement main = ViewportUiHarness.WaitForMainWindow(
                process, ViewportUiHarness.UiTimeout);
            IntPtr hwnd = ViewportUiHarness.Handle(main);
            ViewportUiHarness.BringToFront(hwnd);
            ViewportUiHarness.MoveWindowToOrigin(hwnd);

            ViewportUiHarness.WaitForNonClear(main, MinNonClearPixels);
            var start = WaitForStability(main,
                h => h.Frame > 0 && h.SurfaceWidth > 0 && h.EntityCount > 0,
                "the stability hints publish a presented frame");
            AssertBaselineCoherent(start, "before the close/reopen cycles");
            Assert.IsTrue(start.ProbeId > 0,
                "the native runtime probe target must have a real GL name: " + start);

            // 关工程会拒绝未保存的编辑（Async void 确认框会让 gate 卡死）——用户也是先保存。
            ViewportUiHarness.ClickWhenEnabled(main, "SaveProjectBtn");
            Assert.AreEqual(0, WaitForStability(main, h => h.Frame > start.Frame,
                "the saved project keeps presenting").PumpFailures,
                "saving must not break the pump");

            var previous = start;
            for (int cycle = 0; cycle < 2; ++cycle)
            {
                // ── 关闭工程：真实菜单（File → _Close）──────────────────
                //
                // 注意：`stoppedFrame` 必须在**点击完成之后**取，不能在点击之前取。
                // `ClickMenuItem` 走真实鼠标（打开菜单、点条目），整个序列约 0.9 s，
                // pump 在这段时间里本来就应该继续出帧。先记帧号再点击，会把
                // "点击期间的正常推进"误判成"关闭之后还在出帧"。
                ViewportUiHarness.ClickMenuItem(main, "File", "FileCloseItem");

                // 关工程会重建窗口的自动化树：先前缓存的 AutomationElement 会变成
                // 陈旧引用（FindFirst 稳定返回 null，看起来像"按钮消失"）。
                // 这不是产品缺陷，是 UIA 引用的生命周期问题 —— 重新取回同一个
                // HWND 的主窗口元素再继续。
                main = ViewportUiHarness.RefreshMainWindow(main, process);
                hwnd = ViewportUiHarness.Handle(main);

                // 关闭后 pump 必须停下：证据面只在 OnFrameAdvanced 里刷新，
                // "停在这里 1.2 s 仍在推进"意味着 pump 没被关掉 —— 那会让
                // Close 之后的进程继续跑 runtime，正是长跑失败。
                ulong stopped = WaitFrameStopped(main, "the pump stops after closing");
                Thread.Sleep(1200);
                Assert.AreEqual(stopped, ViewportUiHarness.CurrentFrameId(main),
                    "closing the project must stop presenting new frames (cycle "
                    + cycle + ")");
                Assert.AreEqual("0",
                    ViewportUiHarness.ReadText(main, "HierarchySelectionCountBadge"),
                    "closing the project must clear the selection (cycle " + cycle + ")");
                Assert.AreEqual(0, HierarchyRowCount(main),
                    "closing the project must clear the hierarchy projection (cycle "
                    + cycle + ")");

                // ── 重新打开工程：真实工具栏 Open 按钮 ──────────────────
                // 说明：工具栏 Open 走**产品自身的** FindRepoRoot（从 exe 目录向上找
                // assets/gp01/manifest.json），因此这里重开的是仓库自带的工程，
                // 不是 scratch。gate 只读取、不编辑、不保存，所以不会写任何仓库文件。
                ViewportUiHarness.ClickWhenEnabled(main, "OpenProjectBtn");
                ViewportUiHarness.WaitUntil(
                    () => ViewportUiHarness.CurrentFrameId(main) > stopped,
                    "frames resume after reopening the project (cycle " + cycle + ")",
                    TimeSpan.FromSeconds(60));
                ViewportUiHarness.WaitForNonClear(main, MinNonClearPixels);
                ViewportUiHarness.WaitUntil(
                    () => ViewportUiHarness.HierarchyItems(main).Count >= 1,
                    "the reopened project shows its entities (cycle " + cycle + ")");

                var after = WaitForStability(main,
                    h => h.Frame > stopped && h.SurfaceWidth > 0 && h.EntityCount > 0,
                    "the stability hints republish after reopening (cycle " + cycle + ")");

                // 代次：Close 一次 (+1)、Open 提交一次 (+1)，因此一个完整周期恰好 +2。
                //
                // 为什么不能"关完读一次、开完再读一次"：证据面只在 `OnFrameAdvanced`
                // 里刷新，关工程后 pump 停下 → 证据面**不再更新**（这正是上面
                // `WaitFrameStopped` 断言的东西）。所以关工程那一次 +1 无法在这个
                // 面上单独读到，能看到的是"重新打开后总共 +2"。
                // `h.Frame > stopped` 保证读到的确实是重开之后发布的新值，
                // 而不是关闭前残留的文本。
                Assert.AreEqual(previous.Generation + 2, after.Generation,
                    "one close + reopen cycle must advance the managed generation by "
                    + "exactly 2 (close + committed open) — cycle " + cycle
                    + ": " + previous + " → " + after);

                // 关闭工程**不得**重建 GL：GLFW users 恒定，init/terminate 不增长。
                Assert.AreEqual(previous.GlfwUsers, after.GlfwUsers,
                    "closing the project must not change the GLFW user count (cycle "
                    + cycle + ")");
                Assert.AreEqual(previous.GlfwInit, after.GlfwInit,
                    "closing the project must not re-initialize GLFW (cycle " + cycle
                    + "): init went " + previous.GlfwInit + " → " + after.GlfwInit);
                Assert.AreEqual(previous.GlfwTerminate, after.GlfwTerminate,
                    "closing the project must not terminate GLFW (cycle " + cycle
                    + "): terminate went " + previous.GlfwTerminate + " → "
                    + after.GlfwTerminate);

                // 关闭/打开不销毁 runtime 资源：探针目标的 GL name 必须还是那一个。
                Assert.AreEqual(previous.ProbeId, after.ProbeId,
                    "reopening must reuse the runtime probe target instead of "
                    + "recreating it (cycle " + cycle + ")");

                // 缓冲复用不变量必须跨周期成立（每个通道只分配一次）。
                Assert.AreEqual(1, after.BufferAllocations,
                    "the frame fetch buffer must be allocated exactly once for the "
                    + "process lifetime (cycle " + cycle + "): " + after);
                Assert.AreEqual(0, after.PumpFailures,
                    "no pump may fail across a close/reopen cycle (cycle " + cycle
                    + "): " + after);
                Assert.IsFalse(after.Emergency,
                    "no emergency teardown may be requested (cycle " + cycle + "): " + after);
                Assert.IsFalse(after.TeardownFailed,
                    "graphics teardown must succeed (cycle " + cycle + "): " + after);

                Console.WriteLine("[VP8D] close/reopen cycle " + cycle + ": " + after);
                previous = after;
            }

            // ── 干净退出：关窗后进程退出码必须为 0 ──────────────────────
            int exitCode = CloseWindowAndReadExitCode(ref process);
            Assert.AreEqual(0, exitCode,
                "the editor must shut down cleanly (exit code 0), got " + exitCode
                + "; final evidence " + previous);

            Console.WriteLine("[VP8D] lifecycle PASS scratch=" + scratch
                              + " config=" + ViewportUiHarness.ActiveConfig
                              + " final=" + previous);
            passed = true;
        }
        finally
        {
            if (process is not null) ViewportUiHarness.CloseProcess(ref process);
            if (passed) ViewportUiHarness.TryDelete(scratch);
            else Console.WriteLine("[VP8D] SCRATCH PRESERVED: " + scratch);
        }
    }

    // ── 周期内容 ──────────────────────────────────────────────────────

    /// <summary>
    /// 一轮"用户会做的事"：改窗口尺寸 → 切渲染路径 → 新建/删除 → 撤销/重做。
    /// <paramref name="cycle"/> = -1 表示预热（不参与断言，但走完全相同的路径）。
    /// </summary>
    private static void Churn(AutomationElement main, IntPtr hwnd, int cycle)
    {
        ResizeAndVerifyRender(main, hwnd, cycle);
        ToggleRendererPathAndVerify(main, cycle);
        EditAndUndoRedo(main);
    }

    /// <summary>
    /// 改变窗口物理尺寸并验证"呈现 surface 真的跟着换了、而且有内容"。
    ///
    /// 断言的是**呈现帧的真实像素尺寸**（`surf`，来自帧 packet 的 receipt）
    /// 与控件当前物理尺寸一致 —— 只看"帧 id 还在涨"无法区分"surface 换过"
    /// 和"旧 bitmap 被拉伸显示"。
    /// </summary>
    private static void ResizeAndVerifyRender(AutomationElement main, IntPtr hwnd,
                                              int cycle)
    {
        var (width, height) = ResizeLadder[
            (cycle < 0 ? 0 : cycle) % ResizeLadder.Length];

        ViewportUiHarness.ResizeWindow(hwnd, width, height);

        // 布局 → 登记 → native 下一帧重建 → 呈现：全部异步，用真实证据面等收敛。
        ViewportUiHarness.WaitUntil(() =>
        {
            var rect = ViewportUiHarness.ViewportImageScreenRect(main);
            var hints = ViewportUiHarness.ReadStabilityHints(main);
            if (hints.SurfaceWidth == 0 || rect.Width <= 0) return false;
            return Math.Abs(hints.SurfaceWidth - rect.Width) <= 4
                   && Math.Abs(hints.SurfaceHeight - rect.Height) <= 4;
        }, "the presented surface follows the viewport size (" + width + "x" + height + ")",
            TimeSpan.FromSeconds(30));

        // 变尺寸不得切到 Compact：Compact 会隐藏 Inspector 与底部 Tabs，
        // 那是布局策略的另一条分支，混进来就不再是"同一个视口"。
        Assert.AreNotEqual("Layout: Compact / Hierarchy",
            ViewportUiHarness.ReadText(main, "LayoutModeBadge"),
            "the churn must stay inside the Standard layout band (" + width + "x"
            + height + ")");

        ViewportUiHarness.WaitForNonClear(main, MinNonClearPixels);
    }

    /// <summary>在 Direct ↔ RenderGraph 之间真实切换一次，并验证仍然出帧。</summary>
    private static void ToggleRendererPathAndVerify(AutomationElement main, int cycle)
    {
        AutomationElement selector = ViewportUiHarness.WaitFor(
            () => ViewportUiHarness.Find(main, "ViewportRendererPathSelector"),
            "ViewportRendererPathSelector");
        int target = cycle % 2 == 0 ? 1 : 0;   // 偶数周期 → RenderGraph，奇数 → Direct
        string expected = target == 1 ? "RenderGraph" : "Direct";
        ViewportUiHarness.SelectComboBoxItem(selector, target);

        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.ReadText(main, "RendererPathStatus") == expected,
            "the renderer path selector reports " + expected + " (cycle " + cycle + ")");
        ViewportUiHarness.WaitForNonClear(main, MinNonClearPixels);
    }

    /// <summary>
    /// 真实按钮驱动一次 新建 → 删除 → 撤销 → 重做。
    ///
    /// 实体数读的是**产品自己的计数**（`ViewportStabilityHints` 的 `ents`，
    /// 来自 `GetTotalEntityCount`），不是 `HierarchyList` 的 UIA 项：ListBox 是
    /// 虚拟化的，条目被裁剪/未实例化时项数会少，拿它当"创建成功"的判据会
    /// 把虚拟化误报成产品缺陷。
    /// </summary>
    private static void EditAndUndoRedo(AutomationElement main)
    {
        var before = WaitForStability(main, h => h.EntityCount > 0,
            "the entity count is published before the edit");
        int baseline = before.EntityCount;

        ViewportUiHarness.ClickWhenEnabled(main, "ToolbarCreateEntityBtn");
        WaitForEntityCount(main, baseline + 1, "the toolbar creates exactly one entity");

        ViewportUiHarness.ClickWhenEnabled(main, "DeleteEntityBtn");
        WaitForEntityCount(main, baseline, "delete removes the entity that was created");

        ViewportUiHarness.ClickWhenEnabled(main, "UndoSceneBtn");
        WaitForEntityCount(main, baseline + 1, "undo restores the deleted entity");

        ViewportUiHarness.ClickWhenEnabled(main, "RedoSceneBtn");
        WaitForEntityCount(main, baseline, "redo deletes the entity again");
    }

    // ── 证据面读取 ────────────────────────────────────────────────────

    /// <summary>
    /// 层级里实际存在的行数（**关工程后必须为 0**）。
    /// 与 `HierarchyItems` 的区别：这里不等待"至少有 1 行"，因此可以表达"清空"。
    /// </summary>
    private static int HierarchyRowCount(AutomationElement root)
    {
        var list = ViewportUiHarness.Find(root, "HierarchyList");
        return list is null ? 0
            : ViewportUiHarness.Descendants(list, ControlType.ListItem).Count();
    }

    /// <summary>等到证据面满足条件（每 15 帧发布一次，必须轮询而不是读一次）。</summary>
    private static ViewportUiHarness.StabilityHints WaitForStability(
        AutomationElement root, Func<ViewportUiHarness.StabilityHints, bool> predicate,
        string what, TimeSpan? timeout = null)
    {
        var deadline = DateTime.UtcNow + (timeout ?? TimeSpan.FromSeconds(45));
        var last = default(ViewportUiHarness.StabilityHints);
        while (DateTime.UtcNow < deadline)
        {
            last = ViewportUiHarness.ReadStabilityHints(root);
            if (predicate(last)) return last;
            Thread.Sleep(120);
        }
        throw new TimeoutException("timeout waiting for " + what
            + "; last stability hints: '" + last + "'");
    }

    private static void WaitForEntityCount(AutomationElement root, int expected,
                                           string what, TimeSpan? timeout = null)
        => WaitForStability(root, h => h.EntityCount == expected, what, timeout);

    private static ulong WaitFrameAdvance(AutomationElement root, ulong since, string what,
                                          TimeSpan? timeout = null)
    {
        ulong frame = since;
        ViewportUiHarness.WaitUntil(() =>
        {
            frame = ViewportUiHarness.CurrentFrameId(root);
            return frame > since;
        }, what, timeout ?? TimeSpan.FromSeconds(45));
        return frame;
    }

    /// <summary>
    /// 等到帧号**不再推进**，返回最后观察到的帧号。
    ///
    /// 关工程是异步的：菜单点击本身要走真实鼠标（打开菜单 + 点条目），
    /// pump 在这段时间里仍然正常出帧。所以"停止"只能用观测表达：
    /// 连续若干次轮询帧号都不变，才算停下来了。
    /// </summary>
    private static ulong WaitFrameStopped(AutomationElement root, string what,
                                          TimeSpan? timeout = null)
    {
        var deadline = DateTime.UtcNow + (timeout ?? TimeSpan.FromSeconds(30));
        ulong last = ViewportUiHarness.CurrentFrameId(root);
        int stableStreak = 0;
        while (DateTime.UtcNow < deadline)
        {
            Thread.Sleep(150);
            ulong now = ViewportUiHarness.CurrentFrameId(root);
            stableStreak = now == last ? stableStreak + 1 : 0;
            last = now;
            if (stableStreak >= 6) return last;   // ≈0.9 s 完全没有新帧
        }
        throw new TimeoutException("timeout waiting for " + what
            + "; the frame id is still advancing (last " + last + ")");
    }

    // ── 断言 ──────────────────────────────────────────────────────────

    /// <summary>基线自洽：证据面确实是产品在出帧，而不是默认值。</summary>
    private static void AssertBaselineCoherent(ViewportUiHarness.StabilityHints hints,
                                               string when)
    {
        Assert.IsTrue(hints.Frame > 0, "the presented frame id must be real (" + when + "): " + hints);
        Assert.IsTrue(hints.Native > 0, "native frame count must be real (" + when + "): " + hints);
        Assert.IsTrue(hints.Pump > 0, "the pump must have run (" + when + "): " + hints);
        Assert.AreEqual(1, hints.BufferAllocations,
            "frame fetch buffer reuse must hold from the first frame (" + when + "): " + hints);
        Assert.AreEqual(0, hints.PumpFailures,
            "no pump may fail (" + when + "): " + hints);
        Assert.IsTrue(hints.GlfwUsers > 0,
            "the GLFW user count must be real (" + when + "): " + hints);
        Assert.AreEqual(1, hints.GlfwInit,
            "GLFW must be initialized exactly once for the process (" + when + "): " + hints);
        Assert.IsTrue(hints.SurfaceWidth > 0 && hints.SurfaceHeight > 0,
            "the presented surface must have real pixels (" + when + "): " + hints);
        Assert.IsTrue(hints.EntityCount > 0,
            "the scene must really contain entities (" + when + "): " + hints);
    }

    /// <summary>
    /// 长跑不变量：资源增长有界 + 计数自洽 + 呈现几何仍然正确。
    /// </summary>
    private static void AssertChurnInvariants(
        ViewportUiHarness.StabilityHints hints,
        IReadOnlyList<ProcessResourceProbe.Snapshot> samples,
        string when)
    {
        Assert.IsTrue(samples.Count >= 2, "at least two resource samples are required");
        var first = samples[0];
        var last = samples[^1];

        // GPU：必须是真实测得的显存，不是"缺省当 0"。
        Assert.IsTrue(first.HasGpu,
            "the GPU memory counter must be readable for this process (PDH "
            + "'\\GPU Process Memory(pid_…)\\Local Usage'); first sample: " + first);
        Assert.IsTrue(last.HasGpu, "the GPU memory counter must stay readable: " + last);

        long gpuGrowth = last.GpuLocalUsageBytes!.Value - first.GpuLocalUsageBytes!.Value;
        Assert.IsTrue(gpuGrowth <= GpuGrowthCapBytes,
            "GPU dedicated memory grew by " + gpuGrowth + " bytes across " + ChurnCycles
            + " identical cycles (cap " + GpuGrowthCapBytes + "): " + first
            + " → " + last);

        long wsGrowth = last.WorkingSetBytes - first.WorkingSetBytes;
        Assert.IsTrue(wsGrowth <= WorkingSetGrowthCapBytes,
            "the working set grew by " + wsGrowth + " bytes across " + ChurnCycles
            + " identical cycles (cap " + WorkingSetGrowthCapBytes + "): " + first
            + " → " + last);

        Assert.IsTrue(first.HandleCount > 0 && last.HandleCount > 0,
            "handle counts must be real: " + first + " → " + last);
        int handleGrowth = last.HandleCount - first.HandleCount;
        Assert.IsTrue(handleGrowth <= HandleGrowthCap,
            "the handle count grew by " + handleGrowth + " across " + ChurnCycles
            + " identical cycles (cap " + HandleGrowthCap + "): " + first + " → " + last);

        Assert.IsTrue(first.ThreadCount > 0 && last.ThreadCount > 0,
            "thread counts must be real: " + first + " → " + last);
        int threadGrowth = last.ThreadCount - first.ThreadCount;
        Assert.IsTrue(threadGrowth <= ThreadGrowthCap,
            "the thread count grew by " + threadGrowth + " across " + ChurnCycles
            + " identical cycles (cap " + ThreadGrowthCap + "): " + first + " → " + last);

        // 计数自洽：本周期的场景编辑确实被提交过。
        //
        // 注意 **不要** 用 `edit=a/e/f` 当作"发生过场景编辑"的证据：那三个计数器
        // 只统计**延迟到帧内执行**的图形相关 op（pick / assign-sprite / frame
        // fetch），`BeginSceneEdit` / `CommitSceneEdit` / `Create` / `Delete` 都是
        // 同步执行的场景编辑，永远不进那个队列（实测每个周期都是 0/0/0）。
        // 真正的证据是实体总数的 4 → 5 → 4 → 5 → 4 迁移（`EditAndUndoRedo`
        // 里逐个断言过），以及这里派发事件的增长。
        Assert.AreEqual(0, hints.EditFailed,
            "no deferred edit may fail (" + when + "): " + hints);
        Assert.IsTrue(hints.AcceptedEvents >= ChurnCycles * 2,
            "each cycle must dispatch real scene edits (" + when + "): " + hints);

        // resize 只允许成功路径（被拒 = 尺寸协商失败，用户会看到卡住的视口）。
        Assert.AreEqual(0, hints.ResizeRejected,
            "every viewport resize must be accepted (" + when + "): " + hints);
        Assert.IsTrue(hints.ResizeDispatch >= ChurnCycles,
            "each cycle must dispatch at least one viewport resize (" + when + "): "
            + hints);

        Assert.AreEqual(1, hints.BufferAllocations,
            "the frame fetch buffer must never be reallocated (" + when + "): " + hints);
        Assert.AreEqual(0, hints.PumpFailures, "no pump may fail (" + when + "): " + hints);
        Assert.IsFalse(hints.Emergency,
            "no emergency teardown may be requested (" + when + "): " + hints);
        Assert.IsFalse(hints.TeardownFailed,
            "graphics teardown must succeed (" + when + "): " + hints);
        Assert.AreEqual(1, hints.GlfwInit,
            "GLFW must not be re-initialized by churn (" + when + "): " + hints);
        Assert.IsTrue(hints.SurfaceWidth > 0 && hints.SurfaceHeight > 0,
            "the presented surface must still have real pixels (" + when + "): " + hints);
    }

    // ── 退出码 ────────────────────────────────────────────────────────

    /// <summary>
    /// 正常关窗并读退出码。"超时强杀"返回 <c>-1</c>：那条路径本身就是失败证据，
    /// 不能当成"退出了"。
    /// </summary>
    private static int CloseWindowAndReadExitCode(ref Process? process)
    {
        if (process is null) return -1;
        var running = process;
        try { running.CloseMainWindow(); } catch { return -1; }
        if (!running.WaitForExit(20000)) return -1;
        int code;
        try { code = running.ExitCode; } catch { return -1; }
        running.Dispose();
        process = null;
        return code;
    }

    private static void AssertUiAutomationAvailable()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): "
                                + ex.Message);
        }
    }
}
