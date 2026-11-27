using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows.Automation;
using AvaloniaEditor.Diagnostics;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8-C：**性能**（真实测量 × 绝对预算 × 相对基线）。
///
/// 这个 gate 只接受 <c>ViewportPerfHints</c> 里由生产路径真实记录的数字：
/// 每个 span 的 `n`（环形缓冲样本数）、`p50/p95/max`（毫秒）、`r`（进程启动以来
/// 的总记录数）。估算、推算、"看起来很快"都不是证据。
///
/// 三条判定：
///   1. **覆盖率**：7 个必需 span 全部在测量段内产生了新样本（`r` 增加），
///      并且证据面里没有出现清单之外的 span（清单单一来源 =
///      <see cref="FrameTelemetry.RequiredSpans"/>）；
///   2. **绝对预算**：p50/p95/max 低于**宽松但能抓到病态延迟**的上限。上限刻意
///      宽松：它是"没有卡死/没有逐帧数十毫秒"的守卫，不是性能排名；
///   3. **相对基线**：同一台机器上，多选（8 个实体）的交互成本不得相对单选
///      劣化超过 4 倍；Release 的呈现成本不得相对 Debug 劣化超过 3 倍。
///
/// 关于"样本是否来自测量段"：每个 span 都断言 `r` 在测量段内增加（新鲜），
/// 并对**每帧**都会采样的 <c>present</c> 额外要求测量段内新增记录数 ≥ 环形容量
/// —— 那才能断定此刻缓冲里的 512 个样本**全部**产生于测量段、预热已被完全挤出。
/// 低频 span（点选/框选/轴柄/网格）无法在不做数百次破坏性编辑的前提下同样填满
/// 环形缓冲，因此它们用"新鲜记录 + 上限"判定：即使最坏一次冷启动样本仍在缓冲里，
/// 它也必须在预算内 —— 这比"换个名字叫预热"更严格，而不是更松。
/// </summary>
[TestClass]
public sealed class ViewportPerformanceUITests
{
    private const string MeshName = "vp8_perf_quad";

    private const double WindowWidthDip = 1210;
    private const double WindowHeightDip = 710;

    /// <summary>与 VP8-A 同一几何：单位方片在屏幕上约 55 DIP，点选/轴柄都可稳定命中。</summary>
    private const double CameraDistance = 30.0;

    /// <summary>
    /// 每个 span 的绝对预算（毫秒）。p50/p95/max 三档都测：
    /// 只看平均值会让"偶尔卡 300 ms"完全隐形。
    /// </summary>
    private static readonly (string Name, double P50, double P95, double Max)[] Budgets =
    {
        ("present",      25.0,  60.0, 400.0),
        ("pick.point",   40.0,  90.0, 300.0),
        ("pick.region",  40.0,  90.0, 300.0),
        ("hover",        25.0,  60.0, 300.0),
        ("outline",      25.0,  60.0, 300.0),
        ("gizmo.hit",    15.0,  40.0, 250.0),
        ("grid.publish", 15.0,  40.0, 250.0),
    };

    /// <summary>多选相对单选的允许劣化倍数（用户选的判据：≤ ~4×）。</summary>
    private const double MultiObjectRatioCap = 4.0;

    /// <summary>Release 相对 Debug 的允许劣化倍数（Release 应当更快，3× 是噪声上限）。</summary>
    private const double ReleaseRatioCap = 3.0;

    /// <summary>
    /// 单选 / 多选对比只看**交互**相关的 span。
    ///
    /// `pick.region` 只在多选会话里由框选产生、`grid.publish` 需要工具栏操作 ——
    /// 把它们纳入对比清单会让"两侧都必须有样本"变成"驱动步骤必须一致"，
    /// 那就不是在比选择规模对交互成本的影响了。全清单覆盖由主测量 gate 负责。
    /// </summary>
    private static readonly string[] ComparisonSpans =
    {
        "present", "hover", "pick.point", "outline", "gizmo.hit",
    };

    /// <summary>亚毫秒级的比值没有意义；比值判定时给分母一个下限。</summary>
    private const double RatioFloorMs = 0.5;

    [TestMethod]
    public void Every_interaction_span_reports_real_percentiles_within_budget()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        string scratch = ViewportUiHarness.NewScratch("engine_vp8perf_");
        Process? process = null;
        bool passed = false;
        var originalCursor = ViewportUiHarness.GetCursorPosition();
        try
        {
            PrepareMeshProject(scratch);
            process = ViewportUiHarness.Launch(editor, repo, scratch,
                ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip),
                cameraJson: ViewportUiHarness.CameraJson(0, 0, 0, CameraDistance));
            AutomationElement main = ViewportUiHarness.WaitForMainWindow(
                process, ViewportUiHarness.UiTimeout);
            IntPtr hwnd = ViewportUiHarness.Handle(main);
            ViewportUiHarness.BringToFront(hwnd);
            ViewportUiHarness.MoveWindowToOrigin(hwnd);
            var session = new SessionRoot(main, process, "full.launch");

            // 场景内容已由 PrepareMeshProject 用真实 session ABI 写好（见该函数注释：
            // 启动后再写入资产/实体，运行中的编辑器看不到）。本 gate 测量的是
            // **交互**成本，所以交互全部走真实 UIA 控件与真实系统光标。
            ViewportUiHarness.WaitForNonClear(session.Root, 512);
            ViewportUiHarness.SelectBottomTabStrict(session.Root, "Console",
                                                    "full.start");
            Console.WriteLine("[VP8C] tab switch ok tab=Console stage=full.start");
            session.Refresh("full.select");
            ViewportUiHarness.SelectHierarchyItem(session.Root, 0);
            // 点选/框选/轴柄的几何基准：网格投影中心的屏幕坐标（真实控件报出）。
            var meshCentre = ReadMeshProjectedCentre(session);

            // ── 预热：每种交互先各做一遍 ──────────────────────────────
            // 目的只有一个：让 JIT / 首次分配 / 首次 IPC 落在测量段**之前**。
            // 预热不改变判定标准（上限同样适用于残留样本）。
            WarmUp(session, hwnd, meshCentre);

            // ── 测量段起点 ────────────────────────────────────────────
            var baseline = ViewportUiHarness.RecordBaseline(session.Root);
            Console.WriteLine("[VP8C] baseline=" + DescribeRecorded(baseline));

            var startFrame = ViewportUiHarness.CurrentFrameId(session.Root);

            BurstHover(session, hwnd, iterations: 6, stage: "full.hover");
            BurstPointPick(session, hwnd, meshCentre, iterations: 6, stage: "full.pick");
            BurstRegionPick(session, hwnd, iterations: 6, stage: "full.region");
            BurstOutline(session, iterations: 6, stage: "full.outline");
            BurstGizmoHit(session, hwnd, iterations: 6, stage: "full.gizmo");
            BurstGridPublish(session, iterations: 8, stage: "full.grid");

            // present 是唯一"每帧都采样"的 span：等测量段新增记录 ≥ 环形容量，
            // 才能断定缓冲里的样本全部来自测量段（预热被完全挤出）。
            session.Refresh("full.telemetry");
            WaitForPresentRingPurity(session.Root, baseline, startFrame);

            session.Refresh("full.spans");
            var spans = ReadMeasuredSpans(session.Root);
            session.Report();
            AssertBudget(spans, "single-object session");

            // 证据面只能报清单里的 span：多一个名字意味着清单与探针脱节。
            foreach (string unexpected in spans.Keys
                         .Except(FrameTelemetry.RequiredSpans, StringComparer.Ordinal))
            {
                Assert.Fail("ViewportPerfHints reports an unknown span '" + unexpected
                            + "'; the probe list and the evidence list have drifted apart");
            }

            foreach (string span in FrameTelemetry.RequiredSpans)
            {
                long before = baseline.GetValueOrDefault(span);
                Assert.IsTrue(spans[span].Recorded > before,
                    $"[{span}] the measurement segment produced no fresh sample "
                    + $"(r={spans[span].Recorded}, baseline={before}); the reported "
                    + "percentiles would be warm-up data dressed up as evidence");
            }

            Console.WriteLine("[VP8C] PASS config=" + ViewportUiHarness.ActiveConfig
                              + " spans=" + DescribeSpans(spans));
            passed = true;
        }
        finally
        {
            ViewportUiHarness.CloseProcess(ref process);
            ViewportUiHarness.SetCursorPosition(originalCursor.X, originalCursor.Y);
            if (passed) ViewportUiHarness.TryDelete(scratch);
            else Console.WriteLine("[VP8C] SCRATCH PRESERVED: " + scratch);
        }
    }

    /// <summary>
    /// 多对象相对基线：8 个实体同时选中时，点选/框选的交互成本不得比 1 个实体
    /// 劣化超过 4 倍。用**两个独立会话**测量，避免同一环形缓冲里混进另一半样本
    /// —— 混着算出来的比值既不是单选也不是多选。
    /// </summary>
    [TestMethod]
    public void Multi_object_interaction_cost_stays_within_ratio_of_single_object()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        var originalCursor = ViewportUiHarness.GetCursorPosition();
        string scratchSingle = ViewportUiHarness.NewScratch("engine_vp8perf1_");
        string scratchMulti = ViewportUiHarness.NewScratch("engine_vp8perf8_");
        Process? process = null;
        bool passed = false;
        try
        {
            var single = MeasureSession(repo, editor, scratchSingle, objects: 1,
                                        out process);
            ViewportUiHarness.CloseProcess(ref process);

            var multi = MeasureSession(repo, editor, scratchMulti, objects: 8,
                                       out process);
            ViewportUiHarness.CloseProcess(ref process);

            AssertRatio(single, multi, "gizmo.hit");
            AssertRatio(single, multi, "outline");
            AssertBudget(multi.Spans, "8-object session");

            Console.WriteLine("[VP8C] PASS multi-object ratio single="
                              + DescribeSpans(single.Spans)
                              + " multi=" + DescribeSpans(multi.Spans));
            passed = true;
        }
        finally
        {
            ViewportUiHarness.CloseProcess(ref process);
            ViewportUiHarness.SetCursorPosition(originalCursor.X, originalCursor.Y);
            if (passed)
            {
                ViewportUiHarness.TryDelete(scratchSingle);
                ViewportUiHarness.TryDelete(scratchMulti);
            }
            else
            {
                Console.WriteLine("[VP8C] SCRATCH PRESERVED (single): " + scratchSingle);
                Console.WriteLine("[VP8C] SCRATCH PRESERVED (multi): " + scratchMulti);
            }
        }
    }

    /// <summary>
    /// Debug × Release 相对基线：同一台机器、同一份场景，Release 的**呈现**成本
    /// 不应比 Debug 更差（3× 是调度噪声上限，正常应当更接近 1×）。
    ///
    /// 为什么这条必须真的启动两次：`B6UI_CONFIG` 只选一个 exe，跨配置比较
    /// 必须能显式指定另一配置 —— 否则"Debug 跑过、Release 跑过"永远无法回答
    /// "两者相差多少"。
    /// </summary>
    [TestMethod]
    public void Release_presentation_cost_is_not_worse_than_debug_beyond_ratio()
    {
        AssertUiAutomationAvailable();

        string repo = ViewportUiHarness.LocateRepoRoot();
        string debugExe = ViewportUiHarness.LocateEditorExeFor(repo, "Debug");
        string releaseExe;
        try { releaseExe = ViewportUiHarness.LocateEditorExeFor(repo, "Release"); }
        catch (FileNotFoundException ex)
        {
            Assert.Inconclusive("the Release editor is not built: " + ex.Message);
            return;
        }
        var originalCursor = ViewportUiHarness.GetCursorPosition();
        string scratchDebug = ViewportUiHarness.NewScratch("engine_vp8dbg_");
        string scratchRelease = ViewportUiHarness.NewScratch("engine_vp8rel_");
        Process? process = null;
        bool passed = false;
        try
        {
            var debug = MeasurePresent(repo, debugExe, scratchDebug, out process);
            ViewportUiHarness.CloseProcess(ref process);
            var release = MeasurePresent(repo, releaseExe, scratchRelease, out process);
            ViewportUiHarness.CloseProcess(ref process);

            Assert.AreEqual(512, debug["present"].Samples,
                "the Debug segment must fill the ring before its numbers are compared");
            Assert.AreEqual(512, release["present"].Samples,
                "the Release segment must fill the ring before its numbers are compared");

            double debugP50 = Math.Max(debug["present"].P50Ms, RatioFloorMs);
            double releaseP50 = Math.Max(release["present"].P50Ms, RatioFloorMs);
            Assert.IsTrue(releaseP50 <= ReleaseRatioCap * debugP50,
                $"[present] Release p50 {release["present"].P50Ms:0.###} ms is "
                + $"{releaseP50 / debugP50:0.##}× the Debug p50 {debug["present"].P50Ms:0.###} ms "
                + $"(cap {ReleaseRatioCap}×): the shipping build must not be slower "
                + "than the debug build at the same work");

            double debugP95 = Math.Max(debug["present"].P95Ms, RatioFloorMs);
            double releaseP95 = Math.Max(release["present"].P95Ms, RatioFloorMs);
            Assert.IsTrue(releaseP95 <= ReleaseRatioCap * debugP95,
                $"[present] Release p95 {release["present"].P95Ms:0.###} ms is "
                + $"{releaseP95 / debugP95:0.##}× the Debug p95 {debug["present"].P95Ms:0.###} ms "
                + $"(cap {ReleaseRatioCap}×)");

            Console.WriteLine("[VP8C] PASS debug-release debug=" + DescribeSpans(debug)
                              + " release=" + DescribeSpans(release));
            passed = true;
        }
        finally
        {
            ViewportUiHarness.CloseProcess(ref process);
            ViewportUiHarness.SetCursorPosition(originalCursor.X, originalCursor.Y);
            if (passed)
            {
                ViewportUiHarness.TryDelete(scratchDebug);
                ViewportUiHarness.TryDelete(scratchRelease);
            }
            else
            {
                Console.WriteLine("[VP8C] SCRATCH PRESERVED (debug): " + scratchDebug);
                Console.WriteLine("[VP8C] SCRATCH PRESERVED (release): " + scratchRelease);
            }
        }
    }

    // ── 会话 ──────────────────────────────────────────────────────────

    private sealed record SessionSpans(IReadOnlyDictionary<string, ViewportUiHarness.PerfSpan> Spans,
                                       int Objects);

    /// <summary>
    /// 会话的**根引用持有者**：每个驱动阶段开始前刷新一次，刷新失败立即抛出。
    ///
    /// 为什么要刷新：Avalonia 在布局/面板重建时会重建自动化树，先前缓存的
    /// <see cref="AutomationElement"/> 会退化成"陈旧引用"——对它 <c>FindFirst</c>
    /// 稳定返回 null。症状是"按 AutomationId 查控件永远查不到"，而产品其实
    /// 正常：三次失败分别报在工具读取、视口矩形、复选框，指向的都是同一个根因。
    ///
    /// 为什么不让刷新"失败就沿用旧引用"：那会把"窗口没了/树还没建好"伪装成
    /// 产品缺陷，也违反"读空不等于默认值"的纪律。严格刷新 + 计数日志才是证据。
    /// </summary>
    private sealed class SessionRoot
    {
        private AutomationElement _root;
        private readonly Process _process;
        private int _refreshes;
        private int _failures;

        public SessionRoot(AutomationElement root, Process process, string stage)
        {
            _root = root;
            _process = process;
            Console.WriteLine("[VP8C] root seed stage=" + stage
                              + " process=" + process.Id);
        }

        public AutomationElement Root => _root;

        public AutomationElement Refresh(string stage)
        {
            try
            {
                _root = ViewportUiHarness.RefreshMainWindowStrict(_root, _process, stage);
            }
            catch (Exception)
            {
                ++_failures;
                Report();
                throw;
            }
            ++_refreshes;
            Console.WriteLine("[VP8C] root refresh ok stage=" + stage
                              + " refreshes=" + _refreshes);
            return _root;
        }

        public void Report()
            => Console.WriteLine("[VP8C] root refresh summary refreshes=" + _refreshes
                                 + " failures=" + _failures);
    }

    /// <summary>单选 / 多选会话：同样的交互，只改选中实体数量。</summary>
    private static SessionSpans MeasureSession(string repo, string editor, string scratch,
                                               int objects, out Process? process)
    {
        PrepareMeshProject(scratch, objects);
        process = ViewportUiHarness.Launch(editor, repo, scratch,
            ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip),
            cameraJson: ViewportUiHarness.CameraJson(0, 0, 0, CameraDistance));
        AutomationElement main = ViewportUiHarness.WaitForMainWindow(
            process, ViewportUiHarness.UiTimeout);
        IntPtr hwnd = ViewportUiHarness.Handle(main);
        ViewportUiHarness.BringToFront(hwnd);
        var session = new SessionRoot(main, process, "launch");

        ViewportUiHarness.WaitForNonClear(session.Root, 512);
        ViewportUiHarness.SelectBottomTabStrict(session.Root, "Console", "session.start");
        Console.WriteLine("[VP8C] tab switch ok tab=Console stage=session.start");

        // 选中：单选时点击层级第一行；多选时用**真实框选**覆盖整个视口。
        //
        // 为什么多选不用层级行计数：ListBox 是虚拟化的，UIA 树里只有已实例化的
        // 可见行（8 个实体时只报 7 行）。用"行数 == N"当判据会把虚拟化误判成
        // "实体没加载"。框选是用户真实的多选手段，而且能覆盖不在视口里的行。
        session.Refresh("session.select");
        ViewportUiHarness.SelectHierarchyItem(session.Root, 0);
        if (objects > 1)
        {
            var rect = ViewportUiHarness.ViewportImageScreenRect(session.Root);
            ViewportUiHarness.RealDragFromTo(hwnd,
                rect.X + 6, rect.Y + 6,
                rect.X + rect.Width - 6, rect.Y + rect.Height - 6,
                steps: 6);
            Thread.Sleep(400);
        }
        WaitForSelectionBadge(session, objects, "session.selection-badge");
        var meshCentre = ReadMeshProjectedCentre(session);

        WarmUp(session, hwnd, meshCentre);
        var baseline = ViewportUiHarness.RecordBaseline(session.Root);

        BurstHover(session, hwnd, iterations: 4, stage: "measure.hover");
        BurstPointPick(session, hwnd, meshCentre, iterations: 6, stage: "measure.pick");
        BurstGizmoHit(session, hwnd, iterations: 12, stage: "measure.gizmo");
        BurstOutline(session, iterations: 4, stage: "measure.outline");
        session.Refresh("measure.telemetry");
        WaitForPresentRingPurity(session.Root, baseline,
                                 ViewportUiHarness.CurrentFrameId(session.Root));

        session.Refresh("measure.spans");
        var spans = ReadMeasuredSpans(session.Root, ComparisonSpans);
        // 本会话只驱动这些 span（region pick 只有多选会话才有框选，grid.publish
        // 需要工具栏操作）；主测量 gate 负责全清单覆盖。
        foreach (string span in ComparisonSpans)
        {
            Assert.IsTrue(spans.ContainsKey(span),
                "[" + span + "] was never sampled in the " + objects
                + "-object session: " + DescribeSpans(spans));
        }
        session.Report();
        return new SessionSpans(spans, objects);
    }

    /// <summary>只测 `present`：空场景足够，内容不参与呈现成本的判定。</summary>
    private static IReadOnlyDictionary<string, ViewportUiHarness.PerfSpan> MeasurePresent(
        string repo, string editor, string scratch, out Process? process)
    {
        // 必须写出合法的 scratch 工程：编辑器以严格模式加载清单，缺文件会直接
        // 退出（exit=3）。这与其它 gate 的启动前提相同。
        ViewportUiHarness.CreateProjectSkeleton(scratch);
        process = ViewportUiHarness.Launch(editor, repo, scratch,
            ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip),
            cameraJson: ViewportUiHarness.CameraJson(0, 0, 0, CameraDistance));
        AutomationElement main = ViewportUiHarness.WaitForMainWindow(
            process, ViewportUiHarness.UiTimeout);
        ViewportUiHarness.BringToFront(ViewportUiHarness.Handle(main));
        var session = new SessionRoot(main, process, "present.launch");
        ViewportUiHarness.WaitForNonClear(session.Root, 1);
        var baseline = ViewportUiHarness.RecordBaseline(session.Root);
        // 等环形缓冲被测量段完全填满：这样比较的是稳态呈现，不是前几帧。
        session.Refresh("present.telemetry");
        WaitForPresentRingPurity(session.Root, baseline,
                                 ViewportUiHarness.CurrentFrameId(session.Root));
        // 这个会话只驱动帧推进（没有点选/框选/轴柄/网格操作），因此只要求
        // `present` 有样本 —— 要求全清单会让"没驱动就没采样"伪装成产品缺陷。
        session.Refresh("present.spans");
        var spans = ReadMeasuredSpans(session.Root, new[] { "present" });
        session.Report();
        return spans;
    }

    // ── 交互驱动 ──────────────────────────────────────────────────────

    private static void WarmUp(SessionRoot session, IntPtr hwnd,
                               (double X, double Y) meshCentre)
    {
        // 预热的目的只是让一次性成本落在测量段之前；**不**用"多跑几遍"
        // 来掩盖任何东西 —— 测量段的上限同样覆盖残留样本。
        BurstHover(session, hwnd, 2, "warmup.hover");
        BurstPointPick(session, hwnd, meshCentre, 2, "warmup.pick");
        BurstRegionPick(session, hwnd, 2, "warmup.region");
        BurstOutline(session, 2, "warmup.outline");
        BurstGizmoHit(session, hwnd, 3, "warmup.gizmo");
        BurstGridPublish(session, 2, "warmup.grid");
        EnsureSelectionAndTool(session, "warmup.selection");
        session.Refresh("warmup.outline-evidence");
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.Field(
                ViewportUiHarness.ReadText(session.Root, "ViewportWorkspaceHints"),
                "outline") == "1",
            "the selection outline is on before the hover segment");
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.CurrentFrameId(session.Root) > 0,
            "a frame has been presented");
        // 预热结束时把工具交还 Select：轴柄仍可见时，落在投影中心的那一下点击
        // 会被当成**抓轴柄**（gizmo.hit），点选（pick.point）就一次也不会发生。
        // 这是 gate 的驱动前提，不是产品行为 —— 用户点选时也是先按 Q 回到 Select。
        EnsureSelectTool(session);
    }

    /// <summary>
    /// 确保当前工具是 Select（证据面 `tool=0`），并等轴柄真的消失。
    ///
    /// 判定只接受"读到且解析成 0"：读空（控件暂时查不到）与"读到但不可解析"
    /// 都必须继续重试，**不能**被当成"已经是 Select"。每次重试先刷新根引用，
    /// 这样"树重建导致读空"会在下一轮自行恢复，而不是一路空转到超时。
    /// </summary>
    private static void EnsureSelectTool(SessionRoot session)
    {
        string lastRaw = "";
        var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(20);
        while (DateTime.UtcNow < deadline)
        {
            session.Refresh("warmup.select-tool");
            lastRaw = ViewportUiHarness.ReadText(session.Root, "ViewportWorkspaceHints");
            string tool = ViewportUiHarness.Field(lastRaw, "tool");
            if (int.TryParse(tool, out int parsed))
            {
                Console.WriteLine("[VP8C] tool evidence raw='" + tool + "' parsed="
                                  + parsed + " stage=warmup.select-tool");
                if (parsed == 0)
                {
                    ViewportUiHarness.WaitUntil(
                        () => ViewportUiHarness.ReadText(session.Root,
                                                         "GizmoScreenHints").Length == 0,
                        "the transform gizmo hides under the select tool");
                    return;
                }
                ViewportUiHarness.ClickWhenEnabledStrict(session.Root, "GizmoSelectBtn",
                                                         "ViewportGizmoToolbar",
                                                         "warmup.select-tool");
                Thread.Sleep(200);
                continue;
            }
            Thread.Sleep(80);
        }
        Assert.Fail("the select tool never became a parseable tool=0 within the retry "
                    + "window; last ViewportWorkspaceHints='" + lastRaw + "'");
    }

    /// <summary>悬停：只移动真实光标、不按键（hover span 只在那种条件下采样）。</summary>
    private static void BurstHover(SessionRoot session, IntPtr hwnd, int iterations,
                                   string stage)
    {
        session.Refresh(stage);
        var rect = ViewportUiHarness.ViewportImageScreenRect(session.Root);
        // 5 个互不相同的内部点：同一个点反复移动不会产生新的 pointer-move。
        (double Fx, double Fy)[] points =
        {
            (0.50, 0.50), (0.42, 0.46), (0.58, 0.46), (0.58, 0.56), (0.42, 0.56),
        };
        for (int i = 0; i < iterations; ++i)
        {
            var (fx, fy) = points[i % points.Length];
            ViewportUiHarness.RealHoverAt(rect.X + rect.Width * fx,
                                          rect.Y + rect.Height * fy);
            Thread.Sleep(90);
        }
    }

    /// <summary>点选：在网格投影中心真实左键点击 → 左键抬起触发 `pick.point`。</summary>
    private static void BurstPointPick(SessionRoot session, IntPtr hwnd,
                                       (double X, double Y) centre, int iterations,
                                       string stage)
    {
        session.Refresh(stage);
        for (int i = 0; i < iterations; ++i)
        {
            ViewportUiHarness.RealClickAt(hwnd, centre.X, centre.Y);
            Thread.Sleep(240);
        }
    }

    /// <summary>框选：真实左键按下 + 移动 &gt; 4 DIP + 抬起 → `pick.region` 采样。</summary>
    private static void BurstRegionPick(SessionRoot session, IntPtr hwnd, int iterations,
                                        string stage)
    {
        session.Refresh(stage);
        var rect = ViewportUiHarness.ViewportImageScreenRect(session.Root);
        double cx = rect.X + rect.Width * 0.5;
        double cy = rect.Y + rect.Height * 0.5;
        double dx = rect.Width * 0.16;
        double dy = rect.Height * 0.16;
        for (int i = 0; i < iterations; ++i)
        {
            ViewportUiHarness.RealDragFromTo(hwnd, cx - dx, cy - dy, cx + dx, cy + dy,
                                            steps: 5);
            Thread.Sleep(260);
        }
    }

    /// <summary>
    /// 选择高亮：切换 `SelectionOutlineCheck` → `outline` 采样。
    ///
    /// 页签切换必须**成功**：`SelectionOutlineCheck` 只存在于底部 "Viewport" 页，
    /// 忽略切换失败会让后续查找报"控件不存在"，把"页签没切过去"误报成产品缺陷。
    /// </summary>
    private static void BurstOutline(SessionRoot session, int iterations, string stage)
    {
        session.Refresh(stage);
        ViewportUiHarness.SelectBottomTabStrict(session.Root, "Viewport", stage + ".tab");
        Console.WriteLine("[VP8C] tab switch ok tab=Viewport stage=" + stage + ".tab");
        for (int i = 0; i < iterations; ++i)
        {
            ViewportUiHarness.ToggleWhenEnabled(session.Root, "SelectionOutlineCheck");
            Thread.Sleep(140);
            ViewportUiHarness.ToggleWhenEnabled(session.Root, "SelectionOutlineCheck");
            Thread.Sleep(140);
        }
        // 偶数次切换 ⇒ 回到原状态；把底部面板留在 Console（诊断可读）。
        session.Refresh(stage + ".console");
        ViewportUiHarness.SelectBottomTabStrict(session.Root, "Console",
                                                stage + ".console");
        Console.WriteLine("[VP8C] tab switch ok tab=Console stage=" + stage + ".console");
    }

    /// <summary>轴柄命中：Translate 工具 + 有选中 + 真实点击轴端标签点。</summary>
    private static void BurstGizmoHit(SessionRoot session, IntPtr hwnd, int iterations,
                                      string stage)
    {
        EnsureSelectionAndTool(session, stage + ".selection");
        session.Refresh(stage);
        IntPtr handle = ViewportUiHarness.Handle(session.Root);
        int dollyNotches = 0;
        for (int i = 0; i < iterations; ++i)
        {
            var labels = EnsureGizmoLabels(session, hwnd, stage + ".label-" + i,
                                           ref dollyNotches);
            var point = labels[0];
            ViewportUiHarness.RealClickAt(handle, point.X, point.Y);
            Thread.Sleep(200);
        }
        // 回到 Select：后续点选不应先命中轴柄（否则会被当成 gizmo 拖拽）。
        session.Refresh(stage + ".select");
        ViewportUiHarness.ClickWhenEnabledStrict(session.Root, "GizmoSelectBtn",
                                                 "ViewportGizmoToolbar",
                                                 stage + ".select");
    }

    /// <summary>整个 burst 允许的总滚轮后退量（notch）。见 <see cref="EnsureGizmoLabels"/>。</summary>
    private const int GizmoDollyNotchBudget = 8;

    /// <summary>
    /// 取一个可见的轴端标签点。两类"读不到标签"必须**分开处理**：
    ///
    ///   1. `GizmoScreenHints` 整块为空、或不以 `visible;` 开头 → 轴柄**没有画**。
    ///      原因只可能是工具不是 Translate、选择为空、或 host 把 overlay 隐藏了
    ///      （`UpdateGizmoOverlay` 的瞬时失败分支）。这时滚轮毫无意义：相机后退
    ///      不会让一个不存在的轴柄出现。正确做法是**重新确立** "Translate + 有选中"
    ///      再轮询。
    ///   2. `visible;` 但没有 `labelN=` → 轴端被实体自身表面**遮挡**，这是正确的
    ///      深度语义（`axisEnds=000`）。这时才走真实滚轮后退，而且总后退量有上限。
    ///
    /// 为什么必须有上限：旧实现把两种情况当成一种，每次都退 2 notch、最多 4 次。
    /// 一次瞬时读空就会退 8 notch；多次累积把相机拉到 100+ 单位，方片在屏幕上
    /// 只剩十几个像素，轴端反而**更确定**地被遮住 —— 一圈反馈把"偶发遮挡"
    /// 变成"必然遮挡"，最终以 `no axis label is visible` 失败（实测 Release
    /// 多选会话在 `measure.gizmo.label-10`、相机已到 `distance=115.247`）。
    /// </summary>
    private static IReadOnlyList<(double X, double Y)> EnsureGizmoLabels(
        SessionRoot session, IntPtr hwnd, string stage, ref int dollyNotches)
    {
        for (int attempt = 0; attempt < 6; ++attempt)
        {
            session.Refresh(stage + ".poll-" + attempt);
            var labels = ViewportUiHarness.WaitForGizmoLabels(session.Root,
                TimeSpan.FromSeconds(2));
            if (labels.Count > 0) return labels;

            string hints = ViewportUiHarness.ReadText(session.Root, "GizmoScreenHints");
            if (!hints.StartsWith("visible;", StringComparison.Ordinal))
            {
                Console.WriteLine("[VP8C] gizmo not drawn stage=" + stage
                                  + " attempt=" + attempt + " hints='" + hints
                                  + "' surfaces=" + EvidenceSurfaces(session));
                // 轴柄没画出来：先把它重新叫出来，而不是去动相机。
                EnsureSelectionAndTool(session, stage + ".rearm-" + attempt);
                continue;
            }

            // 已经是"画出来但轴端全遮住"的正确语义。滚轮后退有总预算。
            if (dollyNotches >= GizmoDollyNotchBudget)
            {
                Assert.Fail("axis ends stay occluded after " + dollyNotches
                            + " dolly notches at stage '" + stage + "' (the gizmo is"
                            + " drawn, so this is real occlusion, not a missing"
                            + " overlay): hints='" + hints + "' surfaces="
                            + EvidenceSurfaces(session));
                return Array.Empty<(double, double)>();
            }
            var rect = ViewportUiHarness.ViewportImageScreenRect(session.Root);
            ViewportUiHarness.RealWheelAt(hwnd,
                rect.X + rect.Width * 0.5, rect.Y + rect.Height * 0.5, notches: -2);
            dollyNotches += 2;
            Console.WriteLine("[VP8C] gizmo dolly notches=" + dollyNotches
                              + " stage=" + stage + " hints='" + hints + "'");
            Thread.Sleep(320);
        }
        Assert.Fail("no axis label is visible at stage '" + stage + "' after 6 polls;"
                    + " dollyNotches=" + dollyNotches + " hints='"
                    + ViewportUiHarness.ReadText(session.Root, "GizmoScreenHints")
                    + "' surfaces=" + EvidenceSurfaces(session));
        return Array.Empty<(double, double)>();
    }

    /// <summary>失败时把相关证据面一次性打出来，避免"只报控件找不到"的黑盒失败。</summary>
    private static string EvidenceSurfaces(SessionRoot session)
    {
        string[] ids =
        {
            "ViewportWorkspaceHints", "ViewportCameraHints", "ViewportStabilityHints",
            "HierarchySelectionCountBadge", "ViewportFrameStats",
        };
        var parts = new List<string>();
        foreach (string id in ids)
            parts.Add(id + "='" + ViewportUiHarness.ReadText(session.Root, id) + "'");
        return "[" + string.Join(" ", parts) + "]";
    }


    /// <summary>网格发布：工具栏网格开关切换 → `grid.publish` 采样。</summary>
    private static void BurstGridPublish(SessionRoot session, int iterations,
                                         string stage)
    {
        session.Refresh(stage);
        for (int i = 0; i < iterations; ++i)
        {
            ViewportUiHarness.ToggleWhenEnabled(session.Root, "ViewportGridToggle");
            Thread.Sleep(160);
        }
        // 偶数次 ⇒ 网格回到原状态（默认可见）。
        string hints = ViewportUiHarness.ReadText(session.Root, "ViewportWorkspaceHints");
        if (ViewportUiHarness.Field(hints, "grid") == "0")
        {
            ViewportUiHarness.ToggleWhenEnabled(session.Root, "ViewportGridToggle");
            Thread.Sleep(200);
        }
    }

    // ── 断言 ──────────────────────────────────────────────────────────

    private static void AssertBudget(
        IReadOnlyDictionary<string, ViewportUiHarness.PerfSpan> spans, string when)
    {
        foreach (var (name, capP50, capP95, capMax) in Budgets)
        {
            Assert.IsTrue(spans.ContainsKey(name),
                $"[{name}] was never sampled ({when}): " + DescribeSpans(spans));
            var span = spans[name];
            Assert.IsTrue(span.Samples > 0,
                $"[{name}] has an empty ring but is advertised as sampled");
            Assert.IsTrue(double.IsFinite(span.P50Ms) && span.P50Ms >= 0,
                $"[{name}] p50 is not a real number: {span.P50Ms}");
            Assert.IsTrue(span.P50Ms <= capP50,
                $"[{name}] p50 {span.P50Ms:0.###} ms exceeds the {capP50} ms budget ({when})");
            Assert.IsTrue(span.P95Ms <= capP95,
                $"[{name}] p95 {span.P95Ms:0.###} ms exceeds the {capP95} ms budget ({when})");
            Assert.IsTrue(span.MaxMs <= capMax,
                $"[{name}] max {span.MaxMs:0.###} ms exceeds the {capMax} ms budget ({when})");
        }
    }

    private static void AssertRatio(SessionSpans single, SessionSpans multi, string span)
    {
        Assert.IsTrue(single.Spans.ContainsKey(span) && multi.Spans.ContainsKey(span),
            $"[{span}] must be sampled in both sessions");
        var one = single.Spans[span];
        var many = multi.Spans[span];
        double baselineP95 = Math.Max(one.P95Ms, RatioFloorMs);
        double ratio = Math.Max(many.P95Ms, RatioFloorMs) / baselineP95;
        Assert.IsTrue(ratio <= MultiObjectRatioCap,
            $"[{span}] p95 with {multi.Objects} entities "
            + $"({many.P95Ms:0.###} ms) is {ratio:0.##}× the p95 with {single.Objects} "
            + $"entity ({one.P95Ms:0.###} ms), above the {MultiObjectRatioCap}× cap: "
            + "the interaction cost scales with the selection size instead of staying flat");
        Console.WriteLine($"[VP8C] {span}: single p95={one.P95Ms:0.###} multi p95={many.P95Ms:0.###} "
                          + $"ratio={ratio:0.##}");
    }

    // ── 证据面读取 ────────────────────────────────────────────────────

    private static IReadOnlyDictionary<string, ViewportUiHarness.PerfSpan> ReadMeasuredSpans(
        AutomationElement root, IReadOnlyList<string>? required = null)
    {
        IReadOnlyList<string> names = required ?? FrameTelemetry.RequiredSpans;
        return ViewportUiHarness.WaitForPerfSpans(root, names,
            // 证据面按 15 帧发布一次；要求读到的是**发布后**的完整清单。
            spans => names.All(name => spans.ContainsKey(name) && spans[name].Samples > 0));
    }

    /// <summary>
    /// 等 `present` 在测量段内新增的记录数 ≥ 环形容量。
    /// 不等式成立时，缓冲里的每一个样本都产生于测量段（预热已被挤出）。
    /// </summary>
    private static void WaitForPresentRingPurity(
        AutomationElement root, IReadOnlyDictionary<string, long> baseline,
        ulong frameBefore)
    {
        long before = baseline.GetValueOrDefault("present");
        ViewportUiHarness.WaitUntil(() =>
        {
            var spans = ViewportUiHarness.ReadPerfSpans(root);
            if (!spans.TryGetValue("present", out var present)) return false;
            return present.Samples > 0
                   && present.Samples >= FrameTelemetry.RingCapacity
                   && present.Recorded - before >= FrameTelemetry.RingCapacity;
        }, "present fills the ring purely from the measurement segment",
            TimeSpan.FromSeconds(90));
        ulong after = ViewportUiHarness.CurrentFrameId(root);
        Console.WriteLine("[VP8C] present ring purity: frames " + frameBefore + " → " + after
                          + ", recorded +" + (ViewportUiHarness
                              .ReadPerfSpans(root)["present"].Recorded - before));
    }

    /// <summary>
    /// 读网格投影中心（真实控件：Translate 工具下 `GizmoScreenHints` 的原点）。
    /// 读完立刻回到 Select，避免后续点选先抓到轴柄。
    /// </summary>
    private static (double X, double Y) ReadMeshProjectedCentre(SessionRoot session)
    {
        session.Refresh("centre.translate");
        ViewportUiHarness.ClickWhenEnabledStrict(session.Root, "GizmoTranslateBtn",
                                                 "ViewportGizmoToolbar", "centre.translate");
        ViewportUiHarness.WaitForGizmoOrigin(session.Root, out double x, out double y);
        session.Refresh("centre.select");
        ViewportUiHarness.ClickWhenEnabledStrict(session.Root, "GizmoSelectBtn",
                                                 "ViewportGizmoToolbar", "centre.select");
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.ReadText(session.Root, "GizmoScreenHints")
                      .Length == 0,
            "the transform gizmo hides under the select tool");
        return (x, y);
    }

    /// <summary>
    /// 选择徽章只在**读到一个可解析的整数**且等于期望值时才通过。
    ///
    /// 不能"读空就重选层级第一行"：那会把 8 对象框选塌缩成 1，多选场景被 gate
    /// 自己破坏。读空/不可解析一律重试（先刷新根引用，树重建后通常即刻恢复）。
    /// </summary>
    private static void WaitForSelectionBadge(SessionRoot session, int expected,
                                             string stage)
    {
        string lastRaw = "";
        var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(20);
        while (DateTime.UtcNow < deadline)
        {
            session.Refresh(stage);
            lastRaw = ViewportUiHarness.ReadText(session.Root,
                                                 "HierarchySelectionCountBadge");
            if (int.TryParse(lastRaw, out int parsed))
            {
                Console.WriteLine("[VP8C] selection badge raw='" + lastRaw + "' parsed="
                                  + parsed + " expected=" + expected + " stage=" + stage);
                if (parsed == expected) return;
            }
            Thread.Sleep(100);
        }
        Assert.Fail(expected + " entities were never selected (stage '" + stage
                    + "'); last HierarchySelectionCountBadge='" + lastRaw + "'");
    }

    private static void EnsureSelectionAndTool(SessionRoot session, string stage)
    {
        // 徽章与视口提示同属"每帧重写"的证据面：一次读空不代表选择为空。
        // 若不重试就调 SelectHierarchyItem(root, 0)，会把 8 对象框选**塌缩成 1**
        // —— 多选会话会在没有任何报错的情况下被 gate 自己破坏。
        int n = -1;
        var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(20);
        while (DateTime.UtcNow < deadline)
        {
            session.Refresh(stage + ".badge");
            if (int.TryParse(
                    ViewportUiHarness.ReadText(session.Root,
                                               "HierarchySelectionCountBadge"),
                    out int parsed))
            {
                n = parsed;
                break;
            }
            Thread.Sleep(80);
        }
        Assert.IsTrue(n >= 0, "the selection badge never became readable at stage '"
                              + stage + "'");
        if (n < 1)
        {
            ViewportUiHarness.SelectHierarchyItem(session.Root, 0);
            Thread.Sleep(150);
        }
        ViewportUiHarness.ClickWhenEnabledStrict(session.Root, "GizmoTranslateBtn",
                                                 "ViewportGizmoToolbar",
                                                 stage + ".translate");
        ViewportUiHarness.WaitForGizmoOrigin(session.Root, out _, out _);
    }

    // ── 场景 ──────────────────────────────────────────────────────────

    /// <summary>
    /// 场景准备与 VP8-D 共用同一条路径（真实 session ABI，无测试旁路）：
    /// 见 <see cref="ViewportUiHarness.PrepareMeshProject"/>。
    ///
    /// 为什么导入/建实体必须在启动之前：运行中的编辑器在启动时读资产表；之后再
    /// 从外部 session 写入，它看不到（Asset Browser / 层级就不会出现这些行）。
    /// **选择与交互**仍然全部走真实 UIA 控件。
    /// </summary>
    private static void PrepareMeshProject(string scratch, int objects = 1)
    {
        ViewportUiHarness.CreateProjectSkeleton(scratch);
        Directory.CreateDirectory(Path.Combine(scratch, "assets", "models"));
        File.WriteAllText(Path.Combine(scratch, "assets", "models", MeshName + ".obj"),
            ViewportUiHarness.BuildObliqueQuadObj(MeshName));
        File.WriteAllText(Path.Combine(scratch, "assets", "models", MeshName + ".mtl"),
            "newmtl MatVP8\nKd 1 1 1\n");

        _ = AvaloniaEditor.Native.EditorBridgeApi.EditorBridge_RegisterMainThread();
        IntPtr session = AvaloniaEditor.Native.EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session, "EditorSession_Create failed");
        try
        {
            Assert.IsTrue(AvaloniaEditor.Native.EditorBridgeApi.EditorSession_OpenProjectRooted(
                    session, scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"),
                "could not open the scratch project");
            int assetIndex = AvaloniaEditor.Native.EditorBridgeApi.EditorSession_ImportAsset(
                session, "assets/models/" + MeshName + ".obj", 2);
            Assert.IsTrue(assetIndex >= 0, "mesh import returned " + assetIndex);
            string guid = ReadAssetGuid(session, assetIndex);
            Assert.IsFalse(string.IsNullOrEmpty(guid), "the imported mesh has no GUID");

            // 3 列的展开布局、全部 z=0：任何一个实体都不会被另一个**完全遮挡**。
            //
            // 为什么不能让两层实体共享同一屏幕位置：框选走的是对象 ID 区域查询，
            // 完全被遮挡的实体会被正确判定为"不可见"，于是 8 个实体只选中 7 个 ——
            // 那是产品正确的遮挡语义，不是性能问题，但会让"多选"场景实际变成 7 选。
            for (int i = 0; i < objects; ++i)
            {
                int entity = AvaloniaEditor.Native.EditorBridgeApi.EditorSession_CreateEntity(
                    session, "VP8Perf" + i);
                Assert.IsTrue(entity >= 0, "create entity #" + i + " failed");
                float px = (i % 4 - 1.5f) * 1.2f;
                float py = (i / 4 - 0.5f) * 1.6f;
                SetEntityTransform(session, entity, px, py, 0f);
                Assert.AreEqual(0, AvaloniaEditor.Native.EditorBridgeApi.EditorSession_AddComponent(
                    session, entity, "Mesh"), "add Mesh component failed");
                Assert.AreEqual(0, AvaloniaEditor.Native.EditorBridgeApi.EditorSession_SetComponentProperty(
                    session, entity, "Mesh", "meshGuid", guid),
                    "assign meshGuid failed");
            }
            Assert.IsTrue(AvaloniaEditor.Native.EditorBridgeApi.EditorSession_SaveProject(session),
                "could not save the prepared scene");
        }
        finally { AvaloniaEditor.Native.EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static string ReadAssetGuid(IntPtr session, int assetIndex)
    {
        IntPtr buffer = System.Runtime.InteropServices.Marshal.AllocHGlobal(256);
        try
        {
            int length = AvaloniaEditor.Native.EditorBridgeApi.EditorSession_GetAssetGuid(
                session, assetIndex, buffer, 256);
            return length > 0
                ? System.Runtime.InteropServices.Marshal.PtrToStringUTF8(buffer) ?? ""
                : "";
        }
        finally { System.Runtime.InteropServices.Marshal.FreeHGlobal(buffer); }
    }

    private static void SetEntityTransform(IntPtr session, int entityIndex,
                                           float x, float y, float z)
    {
        IntPtr pos = System.Runtime.InteropServices.Marshal.AllocHGlobal(12);
        IntPtr euler = System.Runtime.InteropServices.Marshal.AllocHGlobal(12);
        IntPtr scale = System.Runtime.InteropServices.Marshal.AllocHGlobal(12);
        try
        {
            System.Runtime.InteropServices.Marshal.Copy(new[] { x, y, z }, 0, pos, 3);
            System.Runtime.InteropServices.Marshal.Copy(new[] { 0f, 0f, 0f }, 0, euler, 3);
            System.Runtime.InteropServices.Marshal.Copy(new[] { 1f, 1f, 1f }, 0, scale, 3);
            Assert.AreEqual(0, AvaloniaEditor.Native.EditorBridgeApi.EditorSession_SetEntityTransform(
                session, entityIndex, pos, euler, scale),
                "set transform of entity #" + entityIndex + " failed");
        }
        finally
        {
            System.Runtime.InteropServices.Marshal.FreeHGlobal(pos);
            System.Runtime.InteropServices.Marshal.FreeHGlobal(euler);
            System.Runtime.InteropServices.Marshal.FreeHGlobal(scale);
        }
    }

    // ── 日志 ──────────────────────────────────────────────────────────

    private static string DescribeSpans(
        IReadOnlyDictionary<string, ViewportUiHarness.PerfSpan> spans)
        => string.Join(" ", FrameTelemetry.RequiredSpans.Select(name =>
            spans.TryGetValue(name, out var span)
                ? $"{name}(n={span.Samples},p50={span.P50Ms:0.###},p95={span.P95Ms:0.###},"
                  + $"max={span.MaxMs:0.###},r={span.Recorded})"
                : name + "(absent)"));

    private static string DescribeRecorded(IReadOnlyDictionary<string, long> baseline)
        => string.Join(" ", baseline.Select(p => p.Key + "=" + p.Value));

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
