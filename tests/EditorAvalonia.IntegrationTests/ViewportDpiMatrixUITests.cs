using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows.Automation;
using AvaloniaEditor.Native;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8-A：**DPI 矩阵**（真实系统缩放 × 真实鼠标命中）。
///
/// 这个 gate 不接受"窗口截图看起来没问题"作为证据。它要求三件可读的事实：
///   1. 呈现几何：<c>ViewportDpiHints</c> 报的 px / dip / bmpDpi 与**真实窗口缩放**
///      自洽（`px == dip × scale`，`bmpDpi == 96 × scale`，`exact=1`）；
///   2. 不裁剪：图像在 DIP 坐标里的自然尺寸不超出承载面（`overflow ≤ 0`）；
///   3. 命中：把鼠标**真的**发到 `GizmoScreenHints` 给出的屏幕坐标上，投影网格在
///      DIP 坐标里的命中边界必须**跨缩放不变**。
///
/// 第 3 条是关键。VP8 之前的缺陷是"bitmap 固定 96 DPI + 用像素当 DIP 映射"：
/// 图像在 150% 下被裁掉三分之一，而 pick 又把 DIP 直接当像素用。修好之后，
/// 同一个 DIP 点在任何缩放下都必须命中同一个东西 —— 这个不变量与截图无关，
/// 也无法被"只改呈现不改映射"的半修复骗过去。
///
/// 恢复：本 gate 会真的改系统缩放，`finally` 里恢复原始档位并回读确认。
/// </summary>
[TestClass]
public sealed class ViewportDpiMatrixUITests
{
    private const string TargetMesh = "vp8_dpi_quad";

    /// <summary>
    /// 初始 DIP 窗口尺寸：略高于 Standard 门槛（1200×700），这样
    ///   - 布局在**每一档**都是 Standard ⇒ Hierarchy 与 Inspector 同时可见，
    ///     gate 才能读到 `PosX`/`PosY`（紧凑态会隐藏 Inspector）；
    ///   - 视口 DIP 尺寸跨缩放完全相同（不依赖窗口被重新缩放），命中边界才是真不变量；
    ///   - 200% 下窗口物理 2420×1420 仍在 2560×1600 屏的工作区内；
    ///   - 200% 下视口物理约 1200×640，远低于 1920×1080 呈现上限。
    ///
    /// 后续**不再**改窗口尺寸：DPI 变化时 OS/Avalonia 经 WM_DPICHANGED 保持
    /// DIP 尺寸，"DIP 布局不变、framebuffer 变了"正是 VP8-A 要证明的东西。
    /// </summary>
    private const double WindowWidthDip = 1210;
    private const double WindowHeightDip = 710;

    /// <summary>
    /// 相机距离：决定网格在屏幕上的 **DIP 尺寸**。30 ⇒ 单位方片投影约 55 DIP，
    /// 命中边界约 30-45 DIP。这个尺度很关键：错误映射（把 DIP 当像素）在 125%
    /// 就会漂移 ≈9 DIP，明显超过 6 DIP 的容差；而正常取整噪声只有 ≈1 DIP。
    /// </summary>
    private const double CameraDistance = 30.0;

    /// <summary>命中边界跨缩放的允许漂移（DIP）。取 6：远大于取整噪声，远小于 1.25× 的漂移。</summary>
    private const double BoundaryDriftToleranceDip = 6.0;

    [TestMethod]
    public void Dpi_matrix_keeps_frame_geometry_and_pick_boundary_scale_invariant()
    {
        try { _ = AutomationElement.RootElement; }
        catch (Exception ex)
        {
            Assert.Inconclusive("UI Automation is unavailable (interactive desktop required): "
                                + ex.Message);
        }

        DisplayScalingControl.EnsureDpiAware();
        int? originalRel = DisplayScalingControl.ReadCurrentRelative();
        if (originalRel is null)
        {
            Assert.Inconclusive("display configuration has no active path; "
                                + "a real DPI switch is impossible here");
        }
        if (!DisplayScalingControl.TryCaptureOriginal("gate start"))
            Assert.Inconclusive("could not read the original DPI ladder index");

        string repo = ViewportUiHarness.LocateRepoRoot();
        string editor = ViewportUiHarness.LocateEditorExe(repo);
        string scratch = ViewportUiHarness.NewScratch("engine_vp8dpi_");
        Process? process = null;
        AutomationElement? main = null;
        IntPtr hwnd = IntPtr.Zero;
        bool passed = false;
        double restoredScale = 0.0;
        int originalRelative = originalRel.Value;
        // 这个 gate 用**真实系统光标**点击：结束时必须把光标放回用户原来的位置，
        // 否则一次测试就会把鼠标挪到窗口上（那是副作用，不是证据）。
        var originalCursor = ViewportUiHarness.GetCursorPosition();
        try
        {
            ViewportUiHarness.CreateProjectSkeleton(scratch);
            Directory.CreateDirectory(Path.Combine(scratch, "assets", "models"));
            File.WriteAllText(Path.Combine(scratch, "assets", "models", TargetMesh + ".obj"),
                BuildQuadObj());
            File.WriteAllText(Path.Combine(scratch, "assets", "models", TargetMesh + ".mtl"),
                "newmtl MatVP8\nKd 1 1 1\n");

            // 导入必须发生在**启动之前**：运行中的编辑器在启动时读资产表，
            // 之后再从外部 session 导入不会被它看到（asset row 就不会出现）。
            ImportQuadMesh(scratch, TargetMesh);

            process = ViewportUiHarness.Launch(editor, repo, scratch,
                ViewportUiHarness.LayoutJson(WindowWidthDip, WindowHeightDip),
                cameraJson: ViewportUiHarness.CameraJson(0, 0, 0, CameraDistance));
            main = ViewportUiHarness.WaitForMainWindow(process, ViewportUiHarness.UiTimeout);
            hwnd = ViewportUiHarness.Handle(main);
            ViewportUiHarness.BringToFront(hwnd);

            AddQuadToScene(main);
            WaitForNonClear(main, 512);

            // 把底部面板切到 Console：失败时 gate 必须能读到编辑器自己的
            // "pick skipped / PICK NO HIT" 判定，而不是只报一句"没命中"。
            // 该面板不参与视口几何，切换不影响待测行为。
            SelectBottomTab(main, "Console");

            // 选中刚加入的网格（位置 0,0）。它同时是轴心与投影中心。
            Assert.IsTrue(SelectRowWithPosition(main, "0.0", "0.0"),
                          "select the quad mesh at the world origin");

            double referenceBoundaryDip = double.NaN;
            ulong previousFrame = 0;
            foreach (var step in DisplayScalingControl.Ladder)
            {
                double scale = ApplyStep(hwnd, step.Relative, step.Label);
                Console.WriteLine($"[VP8A] step {step.Label}: window scale={scale:0.##} "
                                  + $"physical={WindowWidthDip * scale:0}x"
                                  + $"{WindowHeightDip * scale:0}");

                previousFrame = CurrentFrameId(main);
                // **不改窗口尺寸**：DPI 变化时 OS/Avalonia 通过 WM_DPICHANGED 按新
                // 物理比例保持 DIP 尺寸，所以"窗口 DIP 布局没变、framebuffer 变了"
                // 正是要证明的不变量。这里只把窗口拉回屏幕左上角，避免同一 DIP 位置
                // 在高缩放下被推出可视区（真实鼠标必须落在真实控件上）。
                ViewportUiHarness.MoveWindowToOrigin(hwnd);
                Thread.Sleep(300);

                string dpiHints = WaitForDpiHints(main, scale, previousFrame);
                AssertFrameGeometry(dpiHints, scale, step.Label);
                AssertLayoutStaysUsable(main, step.Label);
                Console.WriteLine($"[VP8A] {step.Label} hints: {dpiHints}");

                double boundaryDip = MeasureHitBoundaryDip(main, hwnd, scale, step.Label);
                if (double.IsNaN(referenceBoundaryDip))
                {
                    referenceBoundaryDip = boundaryDip;
                    Console.WriteLine($"[VP8A] reference hit boundary = "
                                      + $"{referenceBoundaryDip:0.##} dip at {step.Label}");
                }
                else
                {
                    // 投影几何在 DIP 里是**不变量**：网格在世界空间没动、FOV 没动、
                    // 视口 DIP 尺寸没动 ⇒ 命中边界必须回到同一个 DIP 位置。
                    // 允许 6 DIP 的宽容（像素取整 + 鼠标整数化），远小于错误映射的漂移。
                    double drift = Math.Abs(boundaryDip - referenceBoundaryDip);
                    Console.WriteLine($"[VP8A] hit boundary {boundaryDip:0.##} dip "
                                      + $"(drift {drift:0.##} dip vs reference)");
                    Assert.IsTrue(drift <= BoundaryDriftToleranceDip,
                        $"[{step.Label}] the pick boundary drifted {drift:0.##} dip "
                        + $"(got {boundaryDip:0.##}, reference {referenceBoundaryDip:0.##}); "
                        + "the pointer-to-frame mapping is not scale invariant "
                        + "(classic symptom: DIP treated as framebuffer pixels)");
                }

                // 缩放后必须是**新**帧、且真的画了东西（surface 重建的证据）。
                Assert.IsTrue(CurrentFrameId(main) > previousFrame,
                    $"[{step.Label}] the surface was not recreated: frame id did not advance "
                    + $"after the DPI change (was {previousFrame})");
                WaitForNonClear(main, 512);
            }

            Console.WriteLine("[VP8A] PASS scratch=" + scratch
                              + " config=" + ViewportUiHarness.ActiveConfig);
            passed = true;
        }
        finally
        {
            if (hwnd != IntPtr.Zero)
            {
                try { restoredScale = DisplayScalingControl.Restore(hwnd); }
                catch (Exception ex)
                {
                    Console.WriteLine("[VP8A] DPI RESTORE FAILED: " + ex.Message
                                      + " — restore manually in 设置 > 系统 > 显示 > 缩放");
                }
            }
            ViewportUiHarness.CloseProcess(ref process);
            ViewportUiHarness.SetCursorPosition(originalCursor.X, originalCursor.Y);
            if (passed)
            {
                // 恢复必须是**真的**：回读到的缩放应当回到原始档位。
                double expected = DisplayScalingControl.ExpectedScaleFor(originalRelative);
                Assert.AreEqual(expected, restoredScale, 0.02,
                    "the system DPI must be restored after the matrix; "
                    + "if this fails, set 设置 > 显示 > 缩放 back manually");
                ViewportUiHarness.TryDelete(scratch);
            }
            else
            {
                Console.WriteLine("[VP8A] SCRATCH PRESERVED: " + scratch);
            }
        }
    }

    private static double ApplyStep(IntPtr hwnd, int relative, string label)
    {
        double expected = DisplayScalingControl.ExpectedScaleFor(relative);
        double scale;
        try
        {
            scale = DisplayScalingControl.Apply(hwnd, relative, TimeSpan.FromSeconds(10));
        }
        catch (Exception ex)
        {
            Assert.Fail($"[{label}] the OS refused the DPI step (rel={relative}): {ex.Message}. "
                        + "VP8-A requires the real 100/125/150/175/200 ladder.");
            return 0.0;
        }
        Assert.AreEqual(expected, scale, 0.02,
            $"the machine must really switch to {label} (rel={relative}); "
            + $"read back {scale:0.##}. If this fails the step is unsupported here.");
        return scale;
    }

    /// <summary>`ViewportFrameStats` = `frame=N nonClear=N WxH`。</summary>
    private static ulong CurrentFrameId(AutomationElement root)
    {
        string stats = ViewportUiHarness.ReadText(root, "ViewportFrameStats");
        string[] parts = stats.Split(' ');
        if (parts.Length == 0) return 0;
        string first = parts[0];
        return first.StartsWith("frame=", StringComparison.Ordinal)
               && ulong.TryParse(first["frame=".Length..], out ulong value) ? value : 0;
    }

    /// <summary>
    /// 等到证据面**收敛**到新缩放，而不是等到某一帧恰好带上了新比例。
    ///
    /// 关键：DPI 变化时 `PublishViewportDpiHints` 会先用**旧 receipt** 重发一次
    /// （scale 已是新值、px 还是旧值）。如果只等 scale 字段，就会断言到这张
    /// 过渡证据上 —— 那是把"时序"当成"缺陷"。所以这里同时要求：
    ///   scale == 真实窗口缩放、frame 是**新**帧、且 px == dip × scale。
    /// </summary>
    private static string WaitForDpiHints(AutomationElement root, double expectedScale,
                                          ulong frameBefore)
    {
        string hints = "";
        string last = "";
        try
        {
            ViewportUiHarness.WaitUntil(() =>
            {
                last = ViewportUiHarness.ReadText(root, "ViewportDpiHints");
                if (!last.Contains("scale=", StringComparison.Ordinal)) return false;
                double reported = ViewportUiHarness.Number(last, "scale");
                if (Math.Abs(reported - expectedScale) > 0.02) return false;
                double dpi = ViewportUiHarness.Number(last, "dpi");
                if (Math.Abs(dpi - expectedScale) > 0.02) return false;
                string frameField = ViewportUiHarness.Field(last, "frame");
                if (!ulong.TryParse(frameField, out ulong frame)) return false;
                if (frame <= frameBefore) return false;
                var (pxW, _) = ViewportUiHarness.Pair(last, "px");
                var (dipW, _) = ViewportUiHarness.Pair(last, "dip");
                return !double.IsNaN(pxW) && !double.IsNaN(dipW)
                       && Math.Abs(pxW - dipW * expectedScale) <= 2.0;
            }, "ViewportDpiHints settles on the new scale");
            hints = last;
        }
        catch (TimeoutException ex)
        {
            Assert.Fail(ex.Message + " (last hints: " + (last == "" ? "<empty>" : last) + ")");
        }
        return hints;
    }

    private static void AssertFrameGeometry(string hints, double scale, string label)
    {
        var (pxW, pxH) = ViewportUiHarness.Pair(hints, "px");
        var (dipW, dipH) = ViewportUiHarness.Pair(hints, "dip");
        var (bmpW, bmpH) = ViewportUiHarness.Pair(hints, "bmpDpi");
        var (overW, overH) = ViewportUiHarness.Pair(hints, "overflow");

        Assert.IsFalse(double.IsNaN(pxW) || double.IsNaN(dipW) || double.IsNaN(bmpW),
            $"[{label}] incomplete DPI hints: {hints}");
        Assert.IsTrue(pxW > 0 && pxH > 0, $"[{label}] no frame pixels: {hints}");

        // 1) framebuffer 是物理像素：dip × scale。
        Assert.AreEqual(dipW * scale, pxW, 2.0,
            $"[{label}] frame width must be dip × scale: {hints}");
        Assert.AreEqual(dipH * scale, pxH, 2.0,
            $"[{label}] frame height must be dip × scale: {hints}");

        // 2) bitmap 的 DPI 必须随缩放走（否则自然尺寸 ≠ DIP 尺寸 ⇒ 裁剪或放大）。
        Assert.AreEqual(96.0 * scale, bmpW, 0.6,
            $"[{label}] the displayed bitmap must declare 96×scale dpi: {hints}");
        Assert.AreEqual(96.0 * scale, bmpH, 0.6,
            $"[{label}] the displayed bitmap must declare 96×scale dpi: {hints}");

        // 3) 1 DIP ↔ 1 像素比（在 DIP 坐标里是逐像素精确的）。
        Assert.AreEqual(1.0, ViewportUiHarness.Number(hints, "exact"), 0.001,
            $"[{label}] presentation must be DIP-exact: {hints}");

        // 4) 不裁剪：图像的自然 DIP 尺寸不得超过承载面。
        Assert.IsTrue(overW <= 1.5 && overH <= 1.5,
            $"[{label}] the frame overflows its surface by {overW:0.##}×{overH:0.##} dip "
            + $"(that is clipping, not scaling): {hints}");

        // 5) 控件与承载面自洽（防止"改了 DIP 尺寸却没改控件"）。
        var (ctrlW, ctrlH) = ViewportUiHarness.Pair(hints, "ctrl");
        var (borderW, borderH) = ViewportUiHarness.Pair(hints, "border");
        Assert.IsTrue(borderW + 0.5 >= ctrlW && borderH + 0.5 >= ctrlH,
            $"[{label}] the image must fit inside its surface: {hints}");
    }

    /// <summary>
    /// 缩放后布局仍可用：紧凑态下溢出入口必须仍然可点，工具栏不得消失、
    /// 面板切换入口不得被 DPI 撑出可视区。这是 DPI × 响应式布局的交叉面。
    /// </summary>
    private static void AssertLayoutStaysUsable(AutomationElement root, string label)
    {
        string badge = ViewportUiHarness.ReadText(root, "LayoutModeBadge");
        Assert.IsFalse(string.IsNullOrEmpty(badge),
            $"[{label}] layout mode badge is empty");
        Assert.IsNotNull(ViewportUiHarness.Find(root, "GizmoTranslateBtn"),
            $"[{label}] the translate entry must be reachable at every DPI: " + badge);
        Assert.IsNotNull(ViewportUiHarness.Find(root, "ViewportGridToggle"),
            $"[{label}] the grid toggle must be reachable at every DPI: " + badge);
        Assert.IsNotNull(ViewportUiHarness.Find(root, "ViewportOverlaysBtn"),
            $"[{label}] the overlay overflow entry must exist at every DPI: " + badge);
        if (badge.Contains("Compact", StringComparison.Ordinal))
        {
            Assert.IsTrue(ViewportUiHarness.Find(root, "ViewportOverlaysBtn")!
                          .Current.IsEnabled,
                $"[{label}] the compact overlay entry must stay usable: " + badge);
            Assert.IsNotNull(ViewportUiHarness.Find(root, "CompactHierarchyBtn"),
                $"[{label}] compact panel selector missing: " + badge);
            Assert.IsNotNull(ViewportUiHarness.Find(root, "CompactAssetsBtn"),
                $"[{label}] compact asset entry missing: " + badge);
        }
    }

    /// <summary>
    /// 真实鼠标命中边界（DIP，沿屏幕 +X 方向从投影中心量起）。
    ///
    /// 做法：点一下 → 用**产品自己的选择反馈**（状态栏计数）判命中。
    /// 先倍增找到"已经脱靶"的上界，再二分。没有命中就重新选中网格，
    /// 保证下一次点击仍然是在同一个几何前提下发生的。
    /// </summary>
    private static double MeasureHitBoundaryDip(AutomationElement root, IntPtr hwnd,
                                                double scale, string label)
    {
        (double X, double Y) origin = GizmoOriginScreen(root);
        Assert.IsFalse(double.IsNaN(origin.X) || double.IsNaN(origin.Y),
            $"[{label}] the gizmo origin must be readable from the real control");

        EnsureSelected(root);
        Assert.IsTrue(Probe(root, hwnd, origin.X, origin.Y),
            $"[{label}] clicking the projected entity centre must hit the mesh "
            + $"at screen ({origin.X:0.#},{origin.Y:0.#}, scale={scale:0.##}). "
            + "Pick hints: " + PickHints(root)
            + " | Editor console: " + ConsoleTail(root));
        Console.WriteLine($"[VP8A] {label} centre hit at screen "
                          + $"({origin.X:0.#},{origin.Y:0.#}) "
                          + $"= dip ({origin.X / scale:0.#},{origin.Y / scale:0.#})");

        double upper = 16.0;
        while (upper <= 400.0)
        {
            if (!Probe(root, hwnd, origin.X + upper * scale, origin.Y)) break;
            upper *= 2.0;
        }
        if (upper > 400.0)
            Assert.Fail($"[{label}] no miss was found within 400 dip; "
                        + "the pick region is implausibly large (or the mesh fills the viewport)");

        double lower = upper * 0.5;
        for (int i = 0; i < 5; ++i)
        {
            double middle = (lower + upper) * 0.5;
            if (Probe(root, hwnd, origin.X + middle * scale, origin.Y)) lower = middle;
            else upper = middle;
        }
        return (lower + upper) * 0.5;
    }

    /// <summary>读 pick 证据面（只用于失败诊断与轨迹追踪）。</summary>
    private static string PickHints(AutomationElement root)
        => ViewportUiHarness.Find(root, "ViewportPickHints") is null
            ? "<no pick hints surface>"
            : ViewportUiHarness.ReadText(root, "ViewportPickHints");

    /// <summary>
    /// 发一次真实点击，并判定**这一次点击**是否命中了网格。
    ///
    /// 判据必须是"本次点击登记为点选请求 **并且** 选择计数 >= 1"，不能只读计数：
    /// 计数是上一轮命中的**保留**状态，指针落在显示帧之外时产品正确地不改选择，
    /// 旧计数会让 gate 把"没命中"读成"命中" —— 实测 150 % 档位上因此把命中边界
    /// 读成 170 dip（100 % 参考值 42.5 dip，真实漂移应为 1 dip）。
    /// </summary>
    private static bool Probe(AutomationElement root, IntPtr hwnd,
                              double screenX, double screenY)
    {
        // VP8-A 用**真实系统光标 + 真实输入栈**点击，而不是 SendMessage(WM_MOUSEMOVE)：
        // 后者的 lParam 坐标空间由接收方 DPI 感知实现决定，缩放一变就可能被
        // 解释成另一个点 —— 那会把"gate 自己发错坐标"误判成产品缺陷。
        bool registered = ViewportUiHarness.RealClickAsPointPick(
            root, hwnd, screenX, screenY, out _);
        Thread.Sleep(150);
        string count = ViewportUiHarness.ReadText(root, "HierarchySelectionCountBadge");
        bool hit = registered && int.TryParse(count, out int n) && n >= 1;
        if (!hit) EnsureSelected(root);
        return hit;
    }

    private static void EnsureSelected(AutomationElement root)
    {
        string count = ViewportUiHarness.ReadText(root, "HierarchySelectionCountBadge");
        if (int.TryParse(count, out int n) && n == 1) return;
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.HierarchyItems(root).Count > 0,
            "hierarchy rows");
        ViewportUiHarness.SelectHierarchyItem(root, 0);
        Thread.Sleep(150);
    }

    /// <summary>
    /// 从**真实控件**取投影中心的屏幕坐标（Gizmo 轴心 → `PointToScreen`）。
    /// 先切到 Translate（gizmo 才可见），读完立刻切回 Select（避免点击时抓到轴柄）。
    /// </summary>
    private static (double X, double Y) GizmoOriginScreen(AutomationElement root)
    {
        ViewportUiHarness.ClickWhenEnabled(root, "GizmoTranslateBtn");
        string hints = "";
        ViewportUiHarness.WaitUntil(() =>
        {
            hints = ViewportUiHarness.ReadText(root, "GizmoScreenHints");
            return hints.StartsWith("visible;", StringComparison.Ordinal);
        }, "gizmo screen hints");
        string[] parts = hints.Split(';');
        double x = double.Parse(parts[1], System.Globalization.CultureInfo.InvariantCulture);
        double y = double.Parse(parts[2], System.Globalization.CultureInfo.InvariantCulture);
        // Select 工具下没有 gizmo：后续点击是纯 pick（不会抓轴柄开始拖拽）。
        var selectButton = ViewportUiHarness.Find(root, "GizmoSelectBtn");
        Assert.IsNotNull(selectButton, "GizmoSelectBtn is missing");
        ((InvokePattern)selectButton!.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(200);
        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.ReadText(root, "GizmoScreenHints")
                      .Length == 0,
            "transform gizmo hides under the select tool");
        return (x, y);
    }

    /// <summary>把底部 TabControl 切到指定页（只用于让 Console 诊断面可见）。</summary>
    private static void SelectBottomTab(AutomationElement root, string name)
    {
        var tab = ViewportUiHarness.Descendants(root, ControlType.TabItem)
            .FirstOrDefault(t => t.Current.Name == name);
        if (tab is null) return;
        ((SelectionItemPattern)tab.GetCurrentPattern(
            SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(250);
    }

    /// <summary>读编辑器控制台最后几条（只用于失败诊断，不参与判定）。</summary>
    private static string ConsoleTail(AutomationElement root)
    {
        try
        {
            var list = ViewportUiHarness.Find(root, "ConsoleList");
            if (list is null) return "<console not visible>";
            var lines = ViewportUiHarness
                .Descendants(list, ControlType.ListItem)
                .Select(i => i.Current.Name)
                .ToList();
            if (lines.Count == 0) return "<empty>";
            // 控制台视图可能最新在上，也可能最新在下：两头都带上，不猜顺序。
            string head = string.Join(" || ", lines.Take(10));
            string tail = lines.Count > 10 ? string.Join(" || ", lines.TakeLast(10)) : "";
            return "count=" + lines.Count + " head=[" + head + "]"
                   + (tail.Length > 0 ? " tail=[" + tail + "]" : "");
        }
        catch (Exception ex) { return "<console read failed: " + ex.Message + ">"; }
    }

    private static void WaitForNonClear(AutomationElement root, int minimum)
    {
        ViewportUiHarness.WaitUntil(() =>
        {
            string stats = ViewportUiHarness.ReadText(root, "ViewportFrameStats");
            int index = stats.IndexOf("nonClear=", StringComparison.Ordinal);
            if (index < 0) return false;
            string value = stats[(index + "nonClear=".Length)..];
            int end = value.IndexOf(' ');
            if (end >= 0) value = value[..end];
            return int.TryParse(value, out int pixels) && pixels >= minimum;
        }, $"viewport nonClear >= {minimum}");
    }

    private static bool SelectRowWithPosition(AutomationElement root,
                                              string posX, string posY)
    {
        var rows = ViewportUiHarness.HierarchyItems(root);
        for (int i = 0; i < rows.Count; ++i)
        {
            ViewportUiHarness.SelectHierarchyItem(root, i);
            Thread.Sleep(150);
            if (ViewportUiHarness.ReadText(root, "PosX") == posX &&
                ViewportUiHarness.ReadText(root, "PosY") == posY)
                return true;
        }
        return false;
    }

    /// <summary>
    /// 通过真实 Asset Browser 流程把网格放进场景（没有测试旁路）。
    /// 紧凑布局下 MainTabs 只在 Assets/Console 页可见，所以先切到 Assets 面板，
    /// 加完再切回 Hierarchy（后续要用 hierarchy 行做选择）。
    /// </summary>
    private static void AddQuadToScene(AutomationElement root)
    {
        string badge = ViewportUiHarness.ReadText(root, "LayoutModeBadge");
        bool compact = badge.Contains("Compact", StringComparison.Ordinal);
        if (compact)
        {
            ViewportUiHarness.ClickWhenEnabled(root, "CompactAssetsBtn", settleMs: 500);
        }
        else
        {
            var tab = ViewportUiHarness.Descendants(root, ControlType.TabItem)
                .FirstOrDefault(t => t.Current.Name == "Asset Browser");
            Assert.IsNotNull(tab, "Asset Browser tab not found");
            ((SelectionItemPattern)tab.GetCurrentPattern(
                SelectionItemPattern.Pattern)).Select();
            Thread.Sleep(300);
        }

        AutomationElement list = ViewportUiHarness.WaitFor(
            () => ViewportUiHarness.Find(root, "AssetList"), "AssetList");
        ViewportUiHarness.WaitUntil(() => ViewportUiHarness
            .Descendants(list, ControlType.ListItem)
            .Any(i => i.Current.Name.Contains(".mesh", StringComparison.OrdinalIgnoreCase)),
            "mesh asset row");
        var item = ViewportUiHarness
            .Descendants(list, ControlType.ListItem)
            .First(i => i.Current.Name.Contains(".mesh", StringComparison.OrdinalIgnoreCase));
        ((SelectionItemPattern)item.GetCurrentPattern(
            SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(300);
        ViewportUiHarness.ClickWhenEnabled(root, "AddMeshToSceneBtn");

        // 先切回 Hierarchy 面板再读层级：紧凑态下 Assets 面板可见时
        // HierarchyList 不在可视树里（UIA 找不到它，不是"没有实体"）。
        if (compact)
        {
            ViewportUiHarness.ClickWhenEnabled(root, "CompactHierarchyBtn", settleMs: 500);
        }

        ViewportUiHarness.WaitUntil(
            () => ViewportUiHarness.HierarchyItems(root).Count >= 1,
            "mesh appears in the hierarchy");
    }

    /// <summary>导入网格走真实 session ABI（与既有 gate 同一路径，不新增旁路）。</summary>
    private static void ImportQuadMesh(string scratch, string name)
    {
        Assert.AreEqual(1, EditorBridgeApi.EditorBridge_RegisterMainThread());
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        Assert.AreNotEqual(IntPtr.Zero, session);
        try
        {
            Assert.IsTrue(EditorBridgeApi.EditorSession_OpenProjectRooted(session,
                scratch, "assets/gp01/manifest.json", "assets/gp01/Main.scene"));
            int index = EditorBridgeApi.EditorSession_ImportAsset(session,
                "assets/models/" + name + ".obj", 2);
            Assert.IsTrue(index >= 0, "mesh import returned " + index);
            Assert.IsTrue(EditorBridgeApi.EditorSession_SaveProject(session));
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static string BuildQuadObj()
    {
        // 与 VP4/VP6 gate 同一个斜置单位方片：屏幕上可见、且不是正面朝向，
        // 这样"命中边界"对映射误差敏感（正面四边形会把错误掩盖成"还是命中了"）。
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
        return "mtllib " + TargetMesh + ".mtl\nusemtl MatVP8\n" + sb;
    }
}
