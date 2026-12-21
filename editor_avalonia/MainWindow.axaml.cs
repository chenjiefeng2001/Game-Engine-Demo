using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using Avalonia.VisualTree;
using AvaloniaEditor.Diagnostics;
using AvaloniaEditor.Layout;
using AvaloniaEditor.Native;
using AvaloniaEditor.Services;
using AvaloniaEditor.ViewModels;
using AvaloniaEditor.Viewport;

namespace AvaloniaEditor;

public partial class MainWindow : Window
{
    private readonly EditorHostService _host;
    public MainViewModel Vm { get; }

    public MainWindow() : this(RequireInjectedHost())
    {
    }

    // ── Phase 7: Viewport texture display ──
    private WriteableBitmap? _viewportBitmap;
    private DispatcherTimer? _viewportTimer;
    private ViewportFramePresenter? _viewportPresenter;
    private bool _pendingCameraRestore;
    private bool _marqueeCandidate;
    private bool _marqueeActive;
    private bool _marqueeAdditive;
    private bool _marqueeToggle;
    private Avalonia.Point _marqueeStartImage;
    private Avalonia.Point _marqueeStartBorder;
    private Avalonia.Point _marqueeCurrentBorder;
    private Avalonia.Point _marqueeCurrentImage;
    private bool _syncingHierarchySelection;
    private Avalonia.Point _orientationXEnd;

    /// <summary>
    /// VP8-C：诊断面发布节流（15 帧 ≈ 0.5 s）。探针不得成为被测负载的一部分。
    /// </summary>
    private int _perfHintFrameCounter;
    private const int PerfHintPublishEveryFrames = 15;

    /// <summary>VP8-D：稳定性证据面的独立节流计数（同一频率，独立计数器便于关窗后重新计数）。</summary>
    private int _stabilityHintFrameCounter;
    private Avalonia.Point _orientationYEnd;
    private Avalonia.Point _orientationZEnd;

    // ── Slice E：viewport 尺寸协商（View 侧）──
    //
    // 契约（E-C6a）：capacity = 1，**last-wins** —— 连续变化只保留最新目标尺寸，
    // 不排队、不逐次重建。View 侧合并一次，native 侧再合并一次。
    private bool _viewportBaselineCaptured;
    private int _viewportBaselineWidth;
    private int _viewportBaselineHeight;
    private int _viewportTargetWidth;
    private int _viewportTargetHeight;
    private bool _viewportResizePosted;

    // SizeChanged 反馈防护：帧尺寸变化会连带改变控件布局，这种变化**不是**用户 resize，
    // 必须忽略，否则会把刚发布的帧尺寸重新登记成控件裁剪后的尺寸（反馈回路）。
    private ulong _lastSeenDisplayedFrameId;
    private double _lastControlWidth;
    private Avalonia.Point _lastPointerPos;
    private HierarchyNodeVm? _hierarchyDragCandidate;
    private Avalonia.Point _hierarchyDragStart;
    private bool _hierarchyDragArmed;
    private double _lastControlHeight;
    private bool _hasLastControlSize;

    private ResponsiveLayoutMode _layoutMode = ResponsiveLayoutMode.Standard;
    private enum CompactPanel { Hierarchy, Inspector, Assets, Console }
    private TopLevel? _scalingSource;
    private PixelPoint? _persistedPosition;
    private CompactPanel _compactPanel = CompactPanel.Hierarchy;
    private bool _layoutInitialized;
    private double _preferredHierarchyWidth = 240;
    private double _preferredInspectorWidth = 280;
    private double _preferredBottomHeight = 220;
    private sealed record GizmoTarget(
        ulong EntityId,
        ViewportWorldTransform Parent,
        ViewportWorldTransform World,
        float[] LocalTransform);

    private readonly List<GizmoTarget> _gizmoTargets = new();
    private bool _gizmoDragging;
    private GizmoHandleKind _gizmoHandle = GizmoHandleKind.None;
    private int _gizmoAxisA = -1;
    private int _gizmoAxisB = -1;
    private ViewportTool _gizmoTool;
    private ulong _gizmoEntityId;
    private System.Numerics.Vector3 _gizmoWorldAxis;
    private System.Numerics.Vector3 _gizmoWorldAxisB;
    private System.Numerics.Vector3 _gizmoPivot;
    private System.Numerics.Vector3 _gizmoCameraRight;
    private System.Numerics.Vector3 _gizmoCameraUp;
    private System.Numerics.Vector3 _gizmoCameraForward;
    private Avalonia.Point _gizmoDragStart;
    private System.Numerics.Vector2 _gizmoAxisDir;
    private System.Numerics.Vector2 _gizmoAxisDirB;
    private System.Numerics.Vector2 _gizmoPivotScreen;
    private double _gizmoStartRadius;
    private double _gizmoStartAngle;
    private float[]? _gizmoDepthScratch;
    private bool _gizmoDepthFetched;
    private bool _gizmoUpdateFailureLogged;

    /// <summary>已派发的 viewport 尺寸请求次数（gate 证据用）。</summary>
    internal int ViewportResizeDispatchCount { get; private set; }

    /// <summary>被 native 拒绝的 viewport 尺寸请求次数（gate 证据用）。</summary>
    internal int ViewportResizeRejectedCount { get; private set; }

    /// <summary>最近一次派发的目标尺寸（gate 证据用）。</summary>
    internal (int width, int height)? LastRequestedViewportSize { get; private set; }

    /// <summary>当前显示帧的回执（gate 证据用；null = 还没有显示过任何帧）。</summary>
    internal ViewportDisplayReceipt? LastDisplayedFrame => _viewportPresenter?.LastDisplayed;

    /// <summary>
    /// 初始布局尺寸（基线，**不**派发给 native）。null = 还没有完成第一次有效布局。
    /// </summary>
    internal (int width, int height)? ViewportBaselineSize
        => _viewportBaselineCaptured ? (_viewportBaselineWidth, _viewportBaselineHeight) : null;

    public MainWindow(EditorHostService host)
    {
        _host = host ?? throw new ArgumentNullException(nameof(host));
        Vm = new MainViewModel(_host);

        // ── VP8-B：工作区偏好必须在控件与数据绑定建立**之前**写进状态 ──
        // 绑定在 DataContext 赋值时读取当前值；之后再改 Viewport（不触发
        // PropertyChanged）会让复选框显示默认值、而实际状态是已保存值 ——
        // 那就是"看起来还原了、其实没有"的假持久化。
        ApplyPersistedWorkspaceState();

        InitializeComponent();
        ViewportBorder.SizeChanged += (_, _) => ReportViewportSize();
        HierarchyList.AddHandler(Avalonia.Input.InputElement.PointerPressedEvent, OnHierarchyPointerPressed, Avalonia.Interactivity.RoutingStrategies.Tunnel, handledEventsToo: true);
        HierarchyList.AddHandler(Avalonia.Input.InputElement.PointerMovedEvent, OnHierarchyPointerMoved, Avalonia.Interactivity.RoutingStrategies.Tunnel, handledEventsToo: true);
        HierarchyList.AddHandler(Avalonia.Input.InputElement.PointerReleasedEvent, OnHierarchyPointerReleased, Avalonia.Interactivity.RoutingStrategies.Tunnel, handledEventsToo: true);
        // VP7-1：Hierarchy 自己的快捷键必须在 ListBox 的类处理器之前生效。
        // ListBox.OnKeyDown 对 Enter 会执行 Clear()+Select(index)（把多选压成单选），
        // 因此这里用 Tunnel 路由，先一步把命令交给共享选择，再标记 Handled。
        HierarchyList.AddHandler(
            Avalonia.Input.InputElement.KeyDownEvent, OnHierarchyKeyDown,
            Avalonia.Interactivity.RoutingStrategies.Tunnel);
        HierarchyList.DoubleTapped += OnHierarchyDoubleTapped;
        DataContext = Vm;
        Vm.DerivedStateChanged += SyncStatusBar;
        Vm.PropertyChanged += OnVmPropertyChanged;
        Vm.HierarchyAnchorChanged += OnHierarchyAnchorChanged;
        Vm.HierarchyProjectionChanged += SyncHierarchySelectionFromVm;
        KeyDown += OnWindowKeyDown;
        var persistedCamera = ViewportCameraStateStore.Load();
        if (persistedCamera is { } cameraState)
        {
            Vm.Viewport.Camera = cameraState;
            _pendingCameraRestore = true;
        }
        var persistedLayout = LayoutStateStore.Load();
        Width = persistedLayout.Width;
        Height = persistedLayout.Height;
        if (persistedLayout.Maximized) WindowState = WindowState.Maximized;
        _preferredHierarchyWidth = persistedLayout.HierarchyWidth;
        _preferredInspectorWidth = persistedLayout.InspectorWidth;
        _preferredBottomHeight = persistedLayout.BottomHeight;
        _compactPanel = persistedLayout.CompactPanel switch
        {
            "Inspector" => CompactPanel.Inspector,
            "Assets" => CompactPanel.Assets,
            "Console" => CompactPanel.Console,
            _ => CompactPanel.Hierarchy
        };
        // VP8-B：窗口位置只在两个坐标都持久化过时才恢复。缺失时交给操作系统，
        // 不把窗口强行拽到 (0,0)。位置在 Opened 里写回（此刻 TopLevel 尚未就绪）。
        _persistedPosition = persistedLayout.X is { } px && persistedLayout.Y is { } py
            ? new PixelPoint((int)Math.Round(px), (int)Math.Round(py))
            : (PixelPoint?)null;
        SizeChanged += OnResponsiveSizeChanged;
        Opened += (_, _) =>
        {
            // VP8-B：位置必须在 Opened 里写回 —— 构造期 Position 会被 SizeToContent/
            // 窗口管理器覆盖。
            if (_persistedPosition is { } position && WindowState != WindowState.Maximized)
                Position = position;
            ApplyResponsiveLayout(force: true);
            // VP8-A：DPI 变化不是普通的 SizeChanged。Avalonia 只在 TopLevel 上发
            // ScalingChanged；这里显式接上，保证换缩放后（1）viewport 重新协商
            // 物理尺寸、（2）presenter 用新 DPI 重建 bitmap、（3）证据面刷新。
            // 不接这条线就只能在"下一次恰好有别的 resize"时偶然恢复。
            var topLevel = TopLevel.GetTopLevel(this);
            if (topLevel is not null)
            {
                _scalingSource = topLevel;
                topLevel.ScalingChanged += OnTopLevelScalingChanged;
            }
        };
        Closing += (_, _) =>
        {
            CapturePreferredPanelSizes();
            ViewportCameraStateStore.Save(Vm.Viewport.Camera);
            // VP8-B：工作区偏好（gizmo/网格/吸附/显示开关）落盘。
            // 相机单独一份文件：它的写入频率/生命周期与工作区偏好不同。
            Vm.SavePersistedWorkspaceState();
            LayoutStateStore.Save(new LayoutState(
                Width, Height, WindowState == WindowState.Maximized,
                _preferredHierarchyWidth, _preferredInspectorWidth,
                _preferredBottomHeight, _compactPanel.ToString(),
                // VP8-B：位置按**恢复后**的实际值持久化。最大化时不写位置，
                // 否则下次取消最大化会跳到一个用户没选过的坐标。
                WindowState == WindowState.Maximized ? null : Position.X,
                WindowState == WindowState.Maximized ? null : Position.Y));
        };
        Vm.LogToConsole("shell ready (P2 Editor Core)");

        // Commit B：pending edit 的执行回执。构造期只订阅一次，OnClosed 对称取消；
        // 事件由 pump 在 UI 线程同步触发（不是 native runtime 线程）。
        _host.PendingEditCompleted += OnPendingEditCompleted;

        // ── Phase 7: Viewport texture update timer ──
        // A7-C03：legacy viewport timer 只在 LegacySession backend 下存在。
        // EngineHost 模式由 EditorHostService 持有唯一 pump；UI 只消费 FrameAdvanced，
        // 不得再建立自己的 pump 定时器（否则会出现双 pump / 双倍模拟速度）。
        if (_host.SupportsViewport)
        {
            _viewportTimer = new DispatcherTimer
            {
                Interval = TimeSpan.FromMilliseconds(33) // ~30 FPS
            };
            _viewportTimer.Tick += OnViewportTimerTick;
            _viewportTimer.Start();
        }
        else
        {
            // ── HRC-3 P2 UI Proof (production) ──
            // 单一驱动边界：EditorHostService.BeginRuntime 的定时器是**唯一** pump owner。
            // 这里只订阅它发布的帧：pump 一帧 → FrameAdvanced → 消费并呈现。
            // 本窗口没有任何周期性 RuntimeTick 调用。
            _viewportPresenter = new ViewportFramePresenter
            {
                ViewportImage = this.FindControl<Image>("ViewportImage"),
                ViewportPlaceholder = this.FindControl<TextBlock>("ViewportPlaceholder"),
            };
            _host.FrameAdvanced += OnFrameAdvanced;
        Deactivated += (_, _) =>
        {
            _host.ReleaseCameraInput();
            CancelGizmoDrag();
        };

            // ── Slice E：viewport 尺寸变化 → Dispatch(SET_VIEWPORT_SIZE) ──
            // 这条接线在 E 之前**完全不存在**（审计 A1：SizeChanged 命中 0），
            // 所以控件缩放根本到不了 native，帧尺寸被钉死在 800×600。
            // 这里只做"登记"：真正的重建发生在 native 的下一帧 current-context 窗口内。
            if (_viewportPresenter.ViewportImage is { } viewportImage)
            {
                // Surface size is the single resize authority; frame size is only diagnostics.
            }
        }

        if (Environment.CommandLine.Contains("--selftest"))
            Opened += (_, _) =>
            {
                int code = Phase0SelfTest.Run(_host);
                Log($"selftest exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--gate1"))
            Opened += (_, _) =>
            {
                int code = Phase1Gate.Run(Vm, Log);
                Log($"gate1 exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--gate2"))
            Opened += (_, _) =>
            {
                int code = Phase2Gate.Run(Vm, Log);
                Log($"gate2 exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--gate3a"))
            Opened += (_, _) =>
            {
                int code = Phase3Gate.Run(Vm, Log);
                Log($"gate3a exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--gate3b"))
            Opened += (_, _) =>
            {
                int code = Phase3Gate.RunInspector(Vm, Log);
                Log($"gate3b exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--gate3c"))
            Opened += (_, _) =>
            {
                int code = Phase3Gate.RunAssetBrowser(Vm, Log);
                Log($"gate3c exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--gate3d"))
            Opened += (_, _) =>
            {
                int code = Phase3Gate.RunScriptEditor(Vm, Log);
                Log($"gate3d exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--gate3g"))
            Opened += (_, _) =>
            {
                int code = Phase3Gate.RunProduction(Vm, Log);
                Log($"gate3g exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--hrc1"))
            Opened += (_, _) =>
            {
                int code = Hrc1Gate.Run(_host, Vm, Log);
                Log($"hrc1 exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--hrc2"))
            Opened += async (_, _) =>
            {
                int code = await Hrc2Gate.RunAsync(_host, Vm, Log);
                Log($"hrc2 exit={code}");
                Environment.Exit(code);
            };

        // 阶段 A/A1：生产 UI 路径证据（关闭 F-1）。所有动作都经真实 XAML 事件驱动。
        if (Environment.CommandLine.Contains("--prodpath"))
            Opened += async (_, _) =>
            {
                int code = await ProductionPathGate.RunAsync(this, _host, Vm, Log);
                Log($"prodpath exit={code}");
                Environment.Exit(code);
            };

        // T-1 Managed UI Acceptance A：RigidBody Inspector + 保存/重开/Play/Stop。
        if (Environment.CommandLine.Contains("--t1ui"))
            Opened += async (_, _) =>
            {
                int code = await T1ManagedAcceptanceGate.RunAsync(this, _host, Vm, Log);
                Log($"t1ui exit={code}");
                Environment.Exit(code);
            };

        // RF-4 后续（#141）：只打开 scratch 工程的 host harness，供独立 UIA 测试
        // 通过真实 Import 按钮 + Windows 文件选择器驱动导入。成功时保持窗口运行；
        // 不提供任何导入旁路，也不改变生产导入路径。
        if (Environment.CommandLine.Contains(M1ImportHostBootstrap.Flag))
        {
            var m1Root = M1ImportHostBootstrap.FindRoot(Environment.GetCommandLineArgs());
            Opened += (_, _) =>
            {
                int code = M1ImportHostBootstrap.Run(this, Vm, Log, m1Root);
                if (code != 0)
                {
                    Log($"m1import-host exit={code}");
                    Environment.Exit(code);
                }
            };
        }

        // UI-H2 P2：空态、Console 密度与 Gizmo 图标门禁。
        if (Environment.CommandLine.Contains("--uih2p2"))
            Opened += async (_, _) =>
            {
                int code = await UiH2P2Gate.RunAsync(this, _host, Vm, Log);
                Log($"uih2p2 exit={code}");
                Environment.Exit(code);
            };

        // UI-H2 P1-C：全局 Dark 基线与表面统一门禁。
        if (Environment.CommandLine.Contains("--uih2p1c"))
            Opened += async (_, _) =>
            {
                int code = await UiH2P1CGate.RunAsync(this, _host, Vm, Log);
                Log($"uih2p1c exit={code}");
                Environment.Exit(code);
            };

        // UI-H2 P1-B：工具栏分组与状态统一门禁。
        if (Environment.CommandLine.Contains("--uih2p1b"))
            Opened += async (_, _) =>
            {
                int code = await UiH2P1BGate.RunAsync(this, _host, Vm, Log);
                Log($"uih2p1b exit={code}");
                Environment.Exit(code);
            };

        // UI-H2 P1-A：自适应布局与 Viewport 居中门禁。
        if (Environment.CommandLine.Contains("--uih2p1a"))
            Opened += async (_, _) =>
            {
                int code = await UiH2P1AGate.RunAsync(this, _host, Vm, Log);
                Log($"uih2p1a exit={code}");
                Environment.Exit(code);
            };

        // UI-H2-A：P0 布局/可读性/Inspector 可达性门禁。
        if (Environment.CommandLine.Contains("--uih2a"))
            Opened += async (_, _) =>
            {
                int code = await UiH2AGate.RunAsync(this, _host, Vm, Log);
                Log($"uih2a exit={code}");
                Environment.Exit(code);
            };

        // T-6-A：Console 真实窗口门禁（D-5 状态表、容量、清空、过滤、边界行）。
        if (Environment.CommandLine.Contains("--t6console"))
            Opened += async (_, _) =>
            {
                int code = await T6ConsoleGate.RunAsync(this, _host, Vm, Log);
                Log($"t6console exit={code}");
                Environment.Exit(code);
            };

        // T-6-A：UIA 测试宿主，只打开 scratch 工程；过滤/清空必须由真实控件驱动。
        if (Environment.CommandLine.Contains(T6ConsoleHostBootstrap.Flag))
        {
            var t6Root = T6ConsoleHostBootstrap.FindRoot(Environment.GetCommandLineArgs());
            Opened += (_, _) =>
            {
                int code = T6ConsoleHostBootstrap.Run(this, Vm, Log, t6Root);
                if (code != 0)
                {
                    Log($"t6ui-host exit={code}");
                    Environment.Exit(code);
                }
            };
        }

        // 阶段 A/A2：F-2 bootstrap trigger contract 证据。
        // 场景由进程启动时已存在的 EDITOR_BRIDGE_FAIL_* 注入决定（每个注入需独立进程）。
        if (Environment.CommandLine.Contains("--boot"))
            Opened += async (_, _) =>
            {
                int code = await BootstrapTriggerGate.RunAsync(this, _host, Vm, Log);
                Log($"boot exit={code}");
                Environment.Exit(code);
            };

        // 阶段 A/A3：UI-state contract 证据（D1 open 状态 / D2 选择意图 / D3 create 回执）。
        // 场景由 backend（--uistatelegacy）与 EDITOR_BRIDGE_FAIL_* 注入共同决定。
        if (Environment.CommandLine.Contains("--uistate"))
            Opened += async (_, _) =>
            {
                int code = await UiStateGate.RunAsync(this, _host, Vm, Log);
                Log($"uistate exit={code}");
                Environment.Exit(code);
            };

        // HRC-3 P2：managed fetch 镜像契约证据（M1~M7）。**不**触碰 WriteableBitmap/ViewportImage。
        if (Environment.CommandLine.Contains("--p2frame"))
            Opened += (_, _) =>
            {
                int code = P2ManagedFrameGate.Run(_host, Log);
                Log($"p2frame exit={code}");
                Environment.Exit(code);
            };

        // HRC-3 D3：managed pick request/result 镜像契约证据（M1~M7 + M8-B）。
        // **不**新增 pump：gate 复用 MainWindow 已建立的唯一 pump owner 与既有 RuntimeTick 入口。
        // M8-A（artifact SHA256 前置）由 tools/run_d3_managed_gate.ps1 把关；未过则本 gate 根本不启动。
        if (Environment.CommandLine.Contains("--d3managed"))
            Opened += (_, _) =>
            {
                int code = D3ManagedPickGate.Run(_host, Log);
                Log($"d3managed exit={code}");
                Environment.Exit(code);
            };


        // HRC-3 P2 UI Proof（U1~U8）：atomic native frame -> managed frame -> production ViewportImage。
        // gate 用 RuntimeTick 逐帧取证；它是显式测试泵，不是产品 UI 的第二驱动源。
        if (Environment.CommandLine.Contains("--p2ui"))
            Opened += (_, _) =>
            {
                int code = P2UiProofGate.Run(this, _host, Log);
                Log($"p2ui exit={code}");
                Environment.Exit(code);
            };

        // Commit A 回归：唯一 pump owner。通过真实 Open 按钮启动 runtime，然后在
        // 固定时间窗口内比较 pump 次数与帧数，并断言频率没有翻倍（第二驱动源）。
        if (Environment.CommandLine.Contains("--pumpowner"))
            Opened += async (_, _) =>
            {
                int code = await PumpOwnershipGate.RunAsync(this, _host, Vm, Log);
                Log($"pumpowner exit={code}");
                Environment.Exit(code);
            };

        // Commit B 回归：accepted ≠ executed 的异步回执（成功 / native 失败 / 关闭解绑）。
        if (Environment.CommandLine.Contains("--pendingedit"))
            Opened += async (_, _) =>
            {
                int code = await PendingEditFeedbackGate.RunAsync(this, _host, Vm, Log);
                Log($"pendingedit exit={code}");
                Environment.Exit(code);
            };

        // Slice D 回归：生产 viewport pick（点击 -> canonical 像素 -> PICK -> 帧内结果）。
        //
        // [!] flag 名不得与既有 flag 构成前缀关系：`--prodpathpick` 含 `--prodpath`，
        // 会让 `--prodpath` 的 handler 也被注册（实测两个 gate 同时跑并互相打断）。
        // 因此用 `--prodpick`。
        if (Environment.CommandLine.Contains("--prodpick"))
            Opened += async (_, _) =>
            {
                int code = await ProductionPickGate.RunAsync(this, _host, Vm, Log);
                Log($"prodpick exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--viewportsize"))
            Opened += async (_, _) =>
            {
                int code = await ViewportSizeGate.RunAsync(this, _host, Vm, Log);
                Log($"viewportsize exit={code}");
                Environment.Exit(code);
            };

        if (Environment.CommandLine.Contains("--viewportrobustness"))
            Opened += async (_, _) =>
            {
                int code = await ViewportRobustnessGate.RunAsync(this, _host, Vm, Log);
                Log($"viewportrobustness exit={code}");
                Environment.Exit(code);
            };

        // Commit C 回归：选择通知与状态栏同步（模型对 ≠ 控件对）。
        if (Environment.CommandLine.Contains("--selstatus"))
            Opened += async (_, _) =>
            {
                int code = await SelectionStatusGate.RunAsync(this, _host, Vm, Log);
                Log($"selstatus exit={code}");
                Environment.Exit(code);
            };
    }

    private void SyncStatusBar()
    {
        // 幂等：由 StatusText 的 PropertyChanged 驱动，同时保留显式调用点（handler 末尾）。
        var sb = this.FindControl<TextBlock>("StatusBar");
        if (sb is not null && sb.Text != Vm.StatusText) sb.Text = Vm.StatusText;
    }

    private void OnOpenProject(object? sender, RoutedEventArgs e)
    {
        GuardedUiAction("OnOpenProject", () =>
        {
            var root = FindRepoRoot();
            if (root is null) { Vm.LogToConsole("repo root not found"); return; }
            // M1-A：工程根显式传给 native（manifest/scene 为工程相对路径），
            // 打开链路不再依赖进程 CWD。
            // 这里的 SetCurrentDirectory 只服务**诊断 gate** 的 legacy
            // `host.OpenProject`（其语义以 CWD 为 legacy root）；
            // 生产打开与导入都以显式工程根为准，不读取 CWD。
            Directory.SetCurrentDirectory(root.FullName);
            Vm.OpenProjectRooted(root.FullName,
                                 "assets/gp01/manifest.json",
                                 "assets/gp01/Main.scene");
            // Phase 7-B: Enable engine EditorCamera external input mode
            if (_host.SupportsViewport) _host.SetCameraExternalInput(true);
            SyncStatusBar();
        });
    }

    /// <summary>
    /// A2/F2-05：View 边界的最后一道网 —— host 侧的显式失败绝不允许以异常形式
    /// 逃进 XAML 反射派发（旧行为：bootstrap 失败被包成 TargetInvocationException，
    /// status/stage 诊断全丢）。只拦 host 契约内的失败类型，
    /// 真实编程错误仍然抛出（不静默吞异常）。
    /// </summary>
    private void GuardedUiAction(string operation, Action body)
    {
        try
        {
            body();
        }
        catch (Exception ex) when (ex is HostOperationException
                                       or HostRuntimeNotReadyException
                                       or HostRuntimeUnavailableException
                                       or ObjectDisposedException)
        {
            Vm.ReportHostFailure(operation, ex);
        }
    }

    private void OnSaveProject(object? sender, RoutedEventArgs e)
    {
        Vm.SaveProject();
        SyncStatusBar();
    }

    private void OnClearConsole(object? sender, RoutedEventArgs e)
        => Vm.ClearConsole();

    private void OnCreateEntity(object? sender, RoutedEventArgs e)
    {
        GuardedUiAction("OnCreateEntity", () =>
        {
            // A3/D3：走 VM 的唯一 create 入口，拿结构化 receipt。
            // MainWindow 不再直接调 _host.CreateEntity（"handler 没崩"不等于"语义正确"）。
            // A3/D2：自动选中由 VM 内部的选择意图在刷新时解析，handler 不再自己选一次。
            Vm.CreateEntity(null);
            SyncStatusBar();
        });
    }

    private void OnRendererPathChanged(object? sender, Avalonia.Controls.SelectionChangedEventArgs e)
    {
        GuardedUiAction("OnRendererPathChanged", () =>
        {
            if (sender is Avalonia.Controls.ComboBox cb && cb.SelectedItem is Avalonia.Controls.ComboBoxItem item)
            {
                var tag = item.Tag?.ToString();
                bool useRenderGraph = tag == "1";
                Vm.SetRendererPath(useRenderGraph);
                SyncRendererPathStatus();
            }
        });
    }

    /// <summary>
    /// VP7-4：相机状态诊断面。Frame Selected 的效果必须能从真实编辑器读出，
    /// 而不是让测试相信 ViewModel；这里只发布已提交到 host 的相机快照。
    /// </summary>
    private void SyncViewportCameraHints()
    {
        if (ViewportCameraHints is null) return;
        var camera = Vm.Viewport.Camera;
        ViewportCameraHints.Text = System.FormattableString.Invariant(
            $"projection={ProjectionCode(camera)};focus={camera.FocusX},{camera.FocusY},{camera.FocusZ};distance={camera.Distance};yaw={camera.Yaw};pitch={camera.Pitch}");

        static int ProjectionCode(ViewportCameraState camera)
            => camera.Projection == ViewportProjection.Orthographic ? 1 : 0;

    }

    private void SyncRendererPathStatus()
    {
        if (RendererPathStatus is not null && Vm is not null)
        {
            RendererPathStatus.Text = Vm.UseRenderGraph ? "RenderGraph" : "Direct";
        }
    }

    private void OnApplyTransform(object? sender, RoutedEventArgs e)
    {
        Vm.ApplyInspectorPosition();
    }

    /// P3-A：View 仅汇报用户点选；选择状态真相在 VM（AV-004 单一事实源）。
    /// 过滤把选中项藏掉时 ListBox 会临时失选，但不得回写 null 覆盖 VM 选择。
    private void OnHierarchyAnchorChanged(ulong sceneId)
    {
        Dispatcher.UIThread.Post(() =>
        {
            foreach (var item in HierarchyList.Items)
            {
                if (item is HierarchyNodeVm node && node.SceneId == sceneId)
                {
                    _scrolledHierarchySceneId = sceneId;
                    HierarchyList.ScrollIntoView(node);
                    break;
                }
            }
        }, DispatcherPriority.Background);
    }
    private void OnWindowKeyDown(object? sender, KeyEventArgs e)
    {
        // VP7-1：文本输入控件持有焦点时，编辑命令一律不触发。
        if (IsTextEntryFocused()) return;

        bool control = e.KeyModifiers.HasFlag(KeyModifiers.Control);
        bool shift = e.KeyModifiers.HasFlag(KeyModifiers.Shift);

        if (control && e.Key == Key.A)
        {
            Vm.SelectAllHierarchy();
            SyncHierarchySelectionFromVm();
            e.Handled = true;
            return;
        }
        if (control && e.Key == Key.Z)
        {
            if (shift) Vm.RedoScene(); else Vm.UndoScene();
            SyncStatusBar();
            e.Handled = true;
            return;
        }
        if (control && e.Key == Key.Y)
        {
            Vm.RedoScene();
            SyncStatusBar();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.Delete && !control)
        {
            Vm.DeleteSelected();
            SyncHierarchySelectionFromVm();
            SyncStatusBar();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.F2 && !control)
        {
            FocusRenameBox();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.F && !control && !e.KeyModifiers.HasFlag(KeyModifiers.Alt))
        {
            if (shift) OnFrameAll(null, new RoutedEventArgs());
            else OnFrameSelected(null, new RoutedEventArgs());
            e.Handled = true;
        }
    }

    /// <summary>
    /// VP7-1：Delete / Ctrl+Z / Ctrl+Y / F / F2 不得抢走文本输入。
    /// 只要焦点在 TextBox（含脚本编辑器）上就放行给控件本身。
    /// </summary>
    private bool IsTextEntryFocused()
    {
        var focused = TopLevel.GetTopLevel(this)?.FocusManager?.GetFocusedElement() as Control;
        for (var control = focused; control is not null; control = control.Parent as Control)
        {
            if (control is TextBox) return true;
        }
        return false;
    }

    private void FocusRenameBox()
    {
        if (RenameBox is null) return;
        if (Vm.SelectedEntity is not null) Vm.RenameInput = Vm.SelectedEntity.Name;
        RenameBox.Focus();
        RenameBox.SelectAll();
    }
    private void OnHierarchyKeyDown(object? sender, KeyEventArgs e)
    {
        if (e.KeyModifiers.HasFlag(KeyModifiers.Control) && e.Key == Key.A)
        {
            Vm.SelectAllHierarchy();
            SyncHierarchySelectionFromVm();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.Escape)
        {
            HierarchyList.SelectedItems?.Clear();
            Vm.ClearHierarchySelection();
            e.Handled = true;
            return;
        }
        // VP7-1/VP7-4：Enter 激活（Frame Selected），F2 进入就地改名。
        if (e.Key == Key.Enter && !e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            OnFrameSelected(null, new RoutedEventArgs());
            e.Handled = true;
            return;
        }
        if (e.Key == Key.F2 && !e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            FocusRenameBox();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.Delete && !e.KeyModifiers.HasFlag(KeyModifiers.Control))
        {
            Vm.DeleteSelected();
            SyncHierarchySelectionFromVm();
            SyncStatusBar();
            e.Handled = true;
            return;
        }
        if (e.Key == Key.Up || e.Key == Key.Down)
        {
            var rows = Vm.HierarchyRows;
            int index = rows.IndexOf(Vm.SelectedHierarchyNode);
            int next = index + (e.Key == Key.Down ? 1 : -1);
            if (next >= 0 && next < rows.Count)
            {
                var target = rows[next];
                if (e.KeyModifiers.HasFlag(KeyModifiers.Shift))
                    Vm.SelectHierarchyRangeTo(target.SceneId);
                else
                    Vm.UpdateHierarchySelection(new[] { target }, target);
                SyncHierarchySelectionFromVm();
                e.Handled = true;
            }
            return;
        }
        if (e.Key == Key.Left || e.Key == Key.Right)
        {
            if (HierarchyList.SelectedItem is HierarchyNodeVm node && node.HasChildren)
            {
                Vm.ToggleHierarchyNode(node);
                e.Handled = true;
            }
        }
    }
    private void OnHierarchyDoubleTapped(object? sender,
                                        Avalonia.Input.TappedEventArgs e)
    {
        // VP7-4：双击行 = 激活（Frame Selected），不改变选择集。
        if (FindHierarchyNode(e.Source) is null) return;
        OnFrameSelected(null, new RoutedEventArgs());
        e.Handled = true;
    }

    private void OnHierarchySelectionChanged(object? sender, SelectionChangedEventArgs e)
    {
        if (_syncingHierarchySelection) return;
        var nodes = (HierarchyList.SelectedItems ?? new System.Collections.ArrayList())
            .OfType<HierarchyNodeVm>()
            .ToList();
        var primary = HierarchyList.SelectedItem as HierarchyNodeVm;
        Vm.UpdateHierarchySelection(nodes, primary);
    }
    private void OnToggleHierarchyNode(object? sender, RoutedEventArgs e)
    {
        if (sender is Avalonia.Controls.Button button &&
            button.DataContext is HierarchyNodeVm node)
            Vm.ToggleHierarchyNode(node);
    }

    private void OnCreateChild(object? sender, RoutedEventArgs e)
    {
        Vm.CreateChildEntity();
    }
    private void OnHierarchyOutdent(object? sender, RoutedEventArgs e)
    {
        Vm.ReparentSelectedToRoot();
    }

    private void OnDuplicateEntity(object? sender, RoutedEventArgs e)
        => Vm.DuplicateSelectedEntity(includeSubtree: false);

    private void OnDuplicateSubtree(object? sender, RoutedEventArgs e)
        => Vm.DuplicateSelectedEntity(includeSubtree: true);

    private void OnCreatePrefab(object? sender, RoutedEventArgs e)
        => Vm.CreatePrefabFromSelectedEntity();

    private void OnInstantiatePrefab(object? sender, RoutedEventArgs e)
        => Vm.InstantiateSelectedPrefab();

    private void OnRevertPrefabOverride(object? sender, RoutedEventArgs e)
        => Vm.RevertSelectedPrefabOverride();

    private void OnRevertPrefabInstance(object? sender, RoutedEventArgs e)
        => Vm.RevertSelectedPrefabInstance();

    private void OnApplyPrefabOverrides(object? sender, RoutedEventArgs e)
        => Vm.ApplySelectedPrefabOverrides();

    private void OnPreviewReconciliation(object? sender, RoutedEventArgs e)
        => Vm.PreviewPrefabReconciliation();

    private void OnApplyReconciliation(object? sender, RoutedEventArgs e)
        => Vm.ApplyPrefabReconciliation();

    private void OnTakeSourceConflict(object? sender, RoutedEventArgs e)
        => Vm.ResolveSelectedPrefabConflict("take_source");

    private void OnKeepLocalConflict(object? sender, RoutedEventArgs e)
        => Vm.ResolveSelectedPrefabConflict("keep_local");

    private void OnManualEditConflict(object? sender, RoutedEventArgs e)
        => Vm.ResolveSelectedPrefabConflict("manual_edit");

    private void OnHierarchyPointerPressed(object? sender,
                                           Avalonia.Input.PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(HierarchyList).Properties.IsLeftButtonPressed) return;
        _hierarchyDragCandidate = FindHierarchyNode(e.Source);
        _hierarchyDragStart = e.GetPosition(HierarchyList);
        _hierarchyDragArmed = false;
    }

    private void OnHierarchyPointerMoved(object? sender,
                                         Avalonia.Input.PointerEventArgs e)
    {
        if (_hierarchyDragCandidate is null || _hierarchyDragArmed) return;
        if (!e.GetCurrentPoint(HierarchyList).Properties.IsLeftButtonPressed) return;
        var p = e.GetPosition(HierarchyList);
        double dx = p.X - _hierarchyDragStart.X;
        double dy = p.Y - _hierarchyDragStart.Y;
        if (dx * dx + dy * dy < 36.0) return;
        _hierarchyDragArmed = true;
        e.Pointer.Capture(HierarchyList);
    }

    private void OnHierarchyPointerReleased(object? sender,
                                           Avalonia.Input.PointerReleasedEventArgs e)
    {
        var source = _hierarchyDragCandidate;
        bool armed = _hierarchyDragArmed;
        _hierarchyDragCandidate = null;
        _hierarchyDragArmed = false;
        if (!armed || source is null) return;
        e.Pointer.Capture(null);
        var target = FindHierarchyNode(e.Source);
        if (target is not null && target.SceneId != source.SceneId)
            Vm.ReparentNode(source, target);
        e.Handled = true;
    }

    private static HierarchyNodeVm? FindHierarchyNode(object? source)
    {
        Control? control = source as Control;
        while (control is not null)
        {
            if (control.DataContext is HierarchyNodeVm node) return node;
            control = control.Parent as Control;
        }
        return null;
    }

    private void OnRenameEntity(object? sender, RoutedEventArgs e)
    {
        if (string.IsNullOrWhiteSpace(Vm.RenameInput))
        {
            // 未输入时预填当前选中名，便于就地改名
            if (Vm.SelectedEntity is not null) Vm.RenameInput = Vm.SelectedEntity.Name;
            return;
        }
        Vm.RenameSelected(Vm.RenameInput);
        Vm.RenameInput = "";
    }

    private void OnHierarchyCtxCreateChild(object? sender, RoutedEventArgs e)
        => Vm.CreateChildEntity();

    private void OnHierarchyCtxDuplicateTree(object? sender, RoutedEventArgs e)
        => Vm.DuplicateSelectedEntity(includeSubtree: true);

    private void OnHierarchyCtxMoveUp(object? sender, RoutedEventArgs e)
        => Vm.MoveSelectedSibling(-1);

    private void OnHierarchyCtxMoveDown(object? sender, RoutedEventArgs e)
        => Vm.MoveSelectedSibling(1);

    private void OnHierarchyCtxFirst(object? sender, RoutedEventArgs e)
        => Vm.SetSelectedSiblingEdge(first: true);

    private void OnHierarchyCtxLast(object? sender, RoutedEventArgs e)
        => Vm.SetSelectedSiblingEdge(first: false);

    private void OnHierarchyCtxDelete(object? sender, RoutedEventArgs e)
        => Vm.DeleteSelected();

    private void OnHierarchyCtxCreatePrefab(object? sender, RoutedEventArgs e)
        => Vm.CreatePrefabFromSelectedEntity();

    private void OnHierarchyCtxApplyOverrides(object? sender, RoutedEventArgs e)
        => Vm.ApplySelectedPrefabOverrides();

    private void OnHierarchyCtxRevertInstance(object? sender, RoutedEventArgs e)
        => Vm.RevertSelectedPrefabInstance();
    private void OnDeleteEntity(object? sender, RoutedEventArgs e)
    {
        Vm.DeleteSelected();
        SyncStatusBar();
    }

    private void OnAssignSprite(object? sender, RoutedEventArgs e)
    {
        Vm.AssignSpriteToSelected();
    }

    private void OnAddMeshToScene(object? sender, RoutedEventArgs e)
    {
        Vm.AddSelectedMeshToScene();
    }

    private void OnUndoScene(object? sender, RoutedEventArgs e)
    {
        Vm.UndoScene();
    }

    private void OnRedoScene(object? sender, RoutedEventArgs e)
    {
        Vm.RedoScene();
    }

    private void OnSaveMaterial(object? sender, RoutedEventArgs e)
    {
        Vm.SaveMaterial();
    }

    private void OnShowDependencies(object? sender, RoutedEventArgs e)
    {
        Vm.ShowSelectedAssetDependencies();
    }

    private void OnReimportSource(object? sender, RoutedEventArgs e)
    {
        Vm.ReimportSelectedMesh(discardLocalEdits: false);
    }

    private void OnReimportDiscardEdits(object? sender, RoutedEventArgs e)
    {
        Vm.ReimportSelectedMesh(discardLocalEdits: true);
    }

    // P3-C C4：双击分派 —— .lua → Script Editor；Texture → 预览信息；其他 → 明确不支持
    private void OnAssetDoubleTapped(object? sender, Avalonia.Input.TappedEventArgs e)
    {
        if (Vm.SelectedAsset is null) return;
        var asset = Vm.SelectedAsset;
        if (asset.TypeName == "Script")
        {
            if (Vm.OpenScript(asset.Index))
            {
                _currentOpenScriptIndex = asset.Index;
                MainTabs.SelectedIndex = 2;   // Script Editor tab
            }
        }
        else if (asset.TypeName == "Texture")
        {
            Vm.LogToConsole($"texture selected: {asset.Path} (GUID {asset.Guid})");
        }
        else
        {
            Vm.LogToConsole($"{asset.Path}: this type is not directly editable");
        }
    }

    private async void OnImportAsset(object? sender, RoutedEventArgs e)
    {
        if (!Vm.IsOpen) { Vm.LogToConsole("import ignored: no project"); return; }
        // M1-E：目标目录、拷贝、冲突、GUID 与 revision 提交统一由 native 导入服务处理；
        // UI 只提交源文件路径（绝对路径），不再自行拼接/拷贝到工程目录。
        var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Import asset",
            AllowMultiple = false,
            FileTypeFilter = new[]
            {
                new FilePickerFileType("Texture or Script")
                {
                    Patterns = new[] { "*.png", "*.jpg", "*.lua" }
                },
                FilePickerFileTypes.All
            }
        });
        if (files.Count == 0) return;
        var src = files[0].Path.LocalPath;
        string ext = System.IO.Path.GetExtension(src).ToLowerInvariant();
        int type = ext == ".lua" ? 1 : 0;
        Vm.ImportAssetFromPath(src, type);
    }

    private void OnRenameAsset(object? sender, RoutedEventArgs e)
    {
        if (Vm.SelectedAsset is null) { Vm.LogToConsole("rename asset ignored: no selection"); return; }
        if (string.IsNullOrWhiteSpace(Vm.RenameInput))
        {
            if (Vm.SelectedAsset is not null) Vm.RenameInput = Vm.AssetRenameBaseName;
            return;
        }
        Vm.RenameAssetFromVm(Vm.SelectedAsset.Index, Vm.RenameInput.Trim());
        Vm.RenameInput = "";
    }

    private void OnAssignScript(object? sender, RoutedEventArgs e)
    {
        Vm.AssignScriptToSelected();
    }

    // ── F1 (Component Contract)：Camera Inspector ──
    private void OnAddCamera(object? sender, RoutedEventArgs e) => Vm.AddCameraToSelected();
    private void OnRemoveCamera(object? sender, RoutedEventArgs e) => Vm.RemoveCameraFromSelected();
    private void OnApplyCamera(object? sender, RoutedEventArgs e) => Vm.ApplyCamera();

    // ── T-1-E (RigidBody Inspector) ──
    private void OnAddRigidBody(object? sender, RoutedEventArgs e) => Vm.AddRigidBodyToSelected();
    private void OnRemoveRigidBody(object? sender, RoutedEventArgs e) => Vm.RemoveRigidBodyFromSelected();
    private void OnApplyRigidBody(object? sender, RoutedEventArgs e) => Vm.ApplyRigidBody();

    private void OnSaveScript(object? sender, RoutedEventArgs e)
    {
        Vm.SaveScript();
    }

    // ── P3-D Runtime：Play / Reload / Stop ──
    private void OnPlay(object? sender, RoutedEventArgs e)
    {
        if (Vm.IsRunning) { Vm.StopPlaying(); return; }
        // Play 当前打开脚本（assetIndex>=0）；未打开则跑项目 director（<0）
        Vm.PlayScript(Vm.ScriptTitle == "(no script)" ? -1 : _currentOpenScriptIndex);
        SyncPlayButton();
    }

    private void OnReloadScript(object? sender, RoutedEventArgs e)
    {
        Vm.ReloadActiveScript();
    }

    private void OnStop(object? sender, RoutedEventArgs e)
    {
        Vm.StopPlaying();
        SyncPlayButton();
    }

    private void SyncPlayButton()
    {
        var btn = this.FindControl<Button>("PlayBtn");
        if (btn is not null) btn.Content = Vm.IsRunning ? "Stop" : "Play";
    }

    /// 当前打开脚本的资产索引（供 Play 直接运行编辑中的脚本）
    private int _currentOpenScriptIndex = -1;

    private void OnScriptTextChanged(object? sender, RoutedEventArgs e)
    {
        // 仅当已有打开的脚本且尚未标记时置脏（避免初始化/装载时的误标记）
        Vm.MarkScriptEdited();
    }

    private async void OnCloseProject(object? sender, RoutedEventArgs e)
    {
        if (Vm.IsDirty)
        {
            // P2-E：未保存编辑 → 提示（无 Undo/Redo，per DF08 非 P0）
            bool ok = await ConfirmDialog.ConfirmAsync(this,
                "Unsaved changes", "Project has unsaved changes. Close anyway?");
            if (!ok) return;
        }
        Vm.ResetSession();
        SyncStatusBar();
    }

    /// <summary>
    /// VP8-A：把"真实呈现几何"发布到诊断面。
    ///
    /// 全部字段都取自**真实控件**与**真实 receipt**：
    ///   - <c>dpi</c> = 当前 TopLevel 的 RenderScaling（Avalonia 实际在用）；
    ///   - <c>px</c> = 该帧在 presentation framebuffer 里的真实像素；
    ///   - <c>bmpDpi</c> = 控件上那块 bitmap 的 Dpi（应与 96×dpi 一致）；
    ///   - <c>dip</c> = 该帧在控件坐标里应该占的 DIP；
    ///   - <c>ctrl</c> / <c>border</c> = 控件与承载面的真实布局尺寸；
    ///   - <c>clipped</c> = DIP 尺寸是否超出承载面（>0 即被裁掉，回归判据）。
    ///
    /// gate 不接受"仅窗口截图"作为 DPI 证据：它必须能读到这里的数字。
    /// </summary>
    private void PublishViewportDpiHints(ViewportDisplayReceipt? receipt)
    {
        if (ViewportDpiHints is null) return;
        if (receipt is null)
        {
            ViewportDpiHints.Text = "";
            return;
        }
        var image = ViewportImage;
        double renderScaling = ViewportFramePresenter.ResolveRenderScaling(image);
        var bitmapDpi = (image?.Source as WriteableBitmap)?.Dpi;
        double dipW = receipt.DisplayWidthDip;
        double dipH = receipt.DisplayHeightDip;
        double ctrlW = image?.Bounds.Width ?? 0;
        double ctrlH = image?.Bounds.Height ?? 0;
        double borderW = ViewportBorder?.Bounds.Width ?? 0;
        double borderH = ViewportBorder?.Bounds.Height ?? 0;
        double overflowW = dipW - borderW;
        double overflowH = dipH - borderH;
        var culture = System.Globalization.CultureInfo.InvariantCulture;

        ViewportDpiHints.Text = string.Format(culture,
            "dpi={0:0.##};scale={1:0.##};px={2}x{3};dip={4:0.###}x{5:0.###};"
            + "bmpDpi={6:0.##}x{7:0.##};ctrl={8:0.###}x{9:0.###};"
            + "border={10:0.###}x{11:0.###};exact={12};"
            + "overflow={13:0.###}x{14:0.###};frame={15}",
            renderScaling,
            receipt.Scale,
            receipt.Width, receipt.Height,
            dipW, dipH,
            bitmapDpi?.X ?? 0, bitmapDpi?.Y ?? 0,
            ctrlW, ctrlH,
            borderW, borderH,
            receipt.IsDipExact ? 1 : 0,
            overflowW, overflowH,
            receipt.DisplayedFrameId);
    }

    /// <summary>
    /// VP8-D：长跑稳定性证据面。**全部字段都是真实计数**，没有估算：
    ///
    ///   - <c>frame</c> = 已呈现帧 id（与 `ViewportFrameStats` 同源，presenter 保证严格递增）；
    ///   - <c>surf</c> = 当前已呈现帧的**物理像素尺寸**（真正来自帧 packet 的呈现尺寸）；
    ///   - <c>native</c> / <c>tick</c> = native 累计 pump 帧数与 tick 数；
    ///   - <c>pump</c> / <c>pfail</c> = pump 调用/失败次数（成功帧 = pump - pfail）；
    ///   - <c>gen</c> = managed open 代次（每次 Open 与 Close 都递增，用于代次守卫）；
    ///   - <c>probe</c> / <c>probeSize</c> / <c>rbOk</c> = native 每帧自检用的离屏探针 FBO
    ///     的 GL name / 尺寸 / 最近一次 readback 是否通过（**不是**呈现 surface 的 name：
    ///     呈现 surface 的身份在进程外不可见，改用 <c>surf</c> + 真实 pick 命中来证明）；
    ///   - <c>alloc</c> = frame fetch 缓冲**分配次数**（复用不变量，应恒为 1）；
    ///   - <c>glfw</c> = GLFW users/init/terminate（CloseProject 不重建 GL 的直接证据）；
    ///   - <c>late</c> / <c>acc</c> = 被代次守卫丢弃/接受的事件数；
    ///   - <c>edit</c> / <c>efail</c> / <c>ectx</c> = pending edit 受理/执行/失败与 context-current；
    ///   - <c>emg</c> / <c>tdown</c> = emergency teardown 请求/完成（任一为 1 即长跑失败）；
    ///   - <c>resize</c> = viewport 尺寸派发次数 / 被拒次数。
    ///
    /// 与其它证据面一样是**只读诊断**：没有任何字段参与运行时决策，也不写回产品状态。
    /// </summary>
    private void PublishViewportStabilityHints(ViewportDisplayReceipt? receipt)
    {
        if (ViewportStabilityHints is null) return;
        if (_host.Backend != HostBackend.EngineHost)
        {
            ViewportStabilityHints.Text = "";
            return;
        }
        var proof = _host.RuntimeProofState;
        var (users, initCount, terminateCount) = _host.GlfwLifetime;
        var (editAccepted, editExecuted, editFailed) = _host.PendingEditCounts;
        var teardown = _host.TeardownState;
        var culture = System.Globalization.CultureInfo.InvariantCulture;
        ViewportStabilityHints.Text = string.Format(culture,
            "frame={0};native={1};tick={2};pump={3};pfail={4};gen={5};"
            + "probe={6};probeSize={7}x{8};rbOk={9};alloc={10};"
            + "glfw={11}/{12}/{13};late={14};acc={15};"
            + "edit={16}/{17}/{18};ectx={19};emg={20};tdown={21};"
            + "resize={22}/{23};surf={24}x{25};ents={26}",
            receipt?.DisplayedFrameId ?? 0,
            proof?.Frames ?? 0,
            proof?.Ticks ?? 0,
            _host.PumpInvocations,
            _host.PumpFailures,
            _host.OpenCycleCount,
            proof?.FboId ?? 0,
            proof?.FboWidth ?? 0,
            proof?.FboHeight ?? 0,
            proof?.ReadbackVerified == true ? 1 : 0,
            _host.FrameBufferAllocations,
            users, initCount, terminateCount,
            _host.DroppedLateEventCount,
            _host.AcceptedEventCount,
            editAccepted, editExecuted, editFailed,
            _host.LastPendingEditExecutedWithContextCurrent ? 1 : 0,
            teardown.emergencyRequested || teardown.emergencyCompleted ? 1 : 0,
            teardown.graphicsTeardownAttempted && !teardown.graphicsTeardownSucceeded ? 1 : 0,
            ViewportResizeDispatchCount, ViewportResizeRejectedCount,
            receipt?.Width ?? 0, receipt?.Height ?? 0,
            _host.GetTotalEntityCount());
    }

    /// <summary>
    /// VP8-A：pick 结果证据面。
    ///
    /// gate 需要区分三种失败，它们的**修法完全不同**：
    ///   - `no-frame` / `no-geometry` / `geometry-mismatch`：呈现侧几何不可用；
    ///   - `outside-frame` / `invalid-coordinate`：指针坐标本身越界（映射/输入问题）；
    ///   - `mapped`：映射成功，请求已交给 native —— 若仍未命中，问题在 pick 结果侧
    ///     （stale / 被拒 / native 未解析），不在 DIP↔像素映射。
    ///
    /// 字段全部来自**真实 receipt 与真实控件**：<c>pt</c> 是收到的控件坐标（DIP），
    /// <c>dip</c>/<c>px</c>/<c>scale</c> 是当时那块 bitmap 的事实，<c>rect</c> 是
    /// 算出的显示矩形，<c>mapped</c> 是 mapper 输出的 canonical 像素坐标。
    /// </summary>
    private void PublishViewportPickHints(string outcome,
                                          double pointerX, double pointerY,
                                          PickPoint? mapped,
                                          ViewportDisplayReceipt? displayed,
                                          DisplayRect? rect)
    {
        if (ViewportPickHints is null) return;
        var culture = System.Globalization.CultureInfo.InvariantCulture;
        double scale = displayed?.Scale ?? 0.0;
        int pxW = displayed?.Width ?? 0;
        int pxH = displayed?.Height ?? 0;
        double dipW = displayed?.DisplayWidthDip ?? 0.0;
        double dipH = displayed?.DisplayHeightDip ?? 0.0;
        ulong frame = displayed?.DisplayedFrameId ?? 0;

        // 反向换算：应用**认为**这个指针在屏幕上的哪个位置。
        // 与 gate 发出的真实屏幕坐标一比，就能把"映射错了"和"鼠标消息落偏了"
        // 彻底分开 —— 这两者的修法完全不同。
        var image = ViewportImage;
        double effectiveScale = scale > 0.0
            ? scale
            : ViewportFramePresenter.ResolveRenderScaling(image);
        string imageOrigin = "-";
        string pointerScreen = "-";
        if (image is not null)
        {
            var origin = image.PointToScreen(new Avalonia.Point(0.0, 0.0));
            imageOrigin = string.Format(culture, "{0},{1}", origin.X, origin.Y);
            pointerScreen = string.Format(culture, "{0:0.##},{1:0.##}",
                origin.X + pointerX * effectiveScale,
                origin.Y + pointerY * effectiveScale);
        }

        ViewportPickHints.Text = string.Format(culture,
            "outcome={0};pt={1:0.##},{2:0.##};ptScr={3};img={4};"
            + "dip={5:0.###}x{6:0.###};px={7}x{8};scale={9:0.##};frame={10};"
            + "rect={11};mapped={12}",
            outcome,
            pointerX, pointerY,
            pointerScreen,
            imageOrigin,
            dipW, dipH,
            pxW, pxH,
            effectiveScale,
            frame,
            rect.HasValue ? rect.Value.ToString() : "-",
            mapped.HasValue ? mapped.Value.ToString() : "-");
    }

    /// <summary>
    /// VP8-B：启动时把工作区偏好写进状态。缺失/损坏/未知版本 ⇒ 保持默认。
    /// 返回是否真的应用了已保存配置（gate 证据用）。
    /// </summary>
    private bool ApplyPersistedWorkspaceState()
    {
        var persisted = ViewportWorkspaceStateStore.Load();
        if (persisted is null) return false;
        Vm.ApplyPersistedWorkspaceState(persisted);
        return true;
    }

    private void OnVmPropertyChanged(object? sender, System.ComponentModel.PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(MainViewModel.IsDirty))
            SyncDirtyBadge();
        if (e.PropertyName == nameof(MainViewModel.IsRunning))
            SyncPlayButton();
        // Commit C3：状态栏是 StatusText 的投影。之前只有 handler 末尾手动调
        // SyncStatusBar()，于是**没有 handler** 的路径（native 事件驱动的集合刷新、
        // pump 故障上报）模型已改、控件未改。改为按通知同步后，两条路径统一。
        if (e.PropertyName == nameof(MainViewModel.StatusText))
            SyncStatusBar();
        if (e.PropertyName is nameof(MainViewModel.ViewportGameView)
            or nameof(MainViewModel.ViewportTransformGizmo)
            or nameof(MainViewModel.ViewportCameraGizmo)
            or nameof(MainViewModel.ViewportSelectionOutline))
            ApplyViewportDisplayState();
        if (e.PropertyName is nameof(MainViewModel.GizmoSpace)
            or nameof(MainViewModel.GizmoSpaceLocal))
            UpdateGizmoOverlay();
    }

    private void ApplyViewportDisplayState()
    {
        bool gameView = Vm.ViewportGameView;
        if (ViewportGizmoToolbar is not null)
            ViewportGizmoToolbar.IsVisible = !gameView;
        if (CameraGizmoToggle is not null)
            CameraGizmoToggle.Opacity =
                Vm.Viewport.Display.CameraGizmo ? 1.0 : 0.55;
        if (ViewportFrameStats is not null)
            ViewportFrameStats.Opacity = gameView ? 0.0 : 0.65;
        if (MarqueeCanvas is not null)
            MarqueeCanvas.IsVisible = !gameView;
        if (OrientationCanvas is not null)
            OrientationCanvas.IsVisible =
                !gameView && Vm.Viewport.Display.CameraGizmo;
        if (gameView)
            HideGizmoOverlay();
        else
            UpdateGizmoOverlay();
        UpdateOrientationGizmo();
        if (gameView || !Vm.Viewport.Display.SelectionOutline)
        {
            _host.CameraHoverPosition(0f, 0f, false);
            HideMarquee();
        }
        if (ViewportChromeHints is not null)
            ViewportChromeHints.Text =
                $"toolbar={(!gameView ? 1 : 0)};game={(gameView ? 1 : 0)};"
                + $"cameraGizmo={(Vm.Viewport.Display.CameraGizmo ? 1 : 0)}";
    }

    private void SyncDirtyBadge()
    {
        var badge = this.FindControl<TextBlock>("DirtyBadge");
        if (badge is not null) badge.IsVisible = Vm.IsDirty;
    }

    // ── Phase 7: Viewport texture update ──
    private void OnViewportTimerTick(object? sender, EventArgs e)
    {
        if (!Vm.IsOpen) return;

        // Phase 7-B: Tick the engine viewport (flushes camera input + triggers render)
        _host.ViewportTick(0.033f);

        var (w, h, pixels) = _host.GetViewportPixels();
        if (w <= 0 || h <= 0 || pixels is null) return;

        var image = this.FindControl<Image>("ViewportImage");
        var placeholder = this.FindControl<TextBlock>("ViewportPlaceholder");
        if (image is null) return;

        // Recreate bitmap if size changed
        if (_viewportBitmap is null || _viewportBitmap.PixelSize.Width != w || _viewportBitmap.PixelSize.Height != h)
        {
            _viewportBitmap = new WriteableBitmap(
                new PixelSize(w, h),
                new Vector(96, 96),
                PixelFormat.Rgba8888,
                AlphaFormat.Unpremul);
            image.Source = _viewportBitmap;
            if (placeholder is not null) placeholder.IsVisible = false;
        }

        // Write pixels to bitmap (flip vertically for OpenGL)
        using (var fb = _viewportBitmap.Lock())
        {
            // Copy RGBA8 pixels, flipping Y for OpenGL coordinate system
            for (int y = 0; y < h; y++)
            {
                int srcRow = (h - 1 - y);
                int srcOffset = srcRow * w * 4;
                int dstOffset = y * fb.RowBytes;
                Marshal.Copy(pixels, srcOffset, fb.Address + dstOffset, w * 4);
            }
        }

        // Force image repaint
        image.InvalidateVisual();
    }

    /// <summary>
    /// A7-C03 accepted ≠ executed：GL 依赖 edit 在 pump 帧内完成后才回报真实结果。
    /// 只有 executed=true 才允许 UI 呈现“完成”；失败进入 ScriptError / Console，
    /// 并由这里把最新状态同步到状态栏。
    /// </summary>
    private void OnPendingEditCompleted(bool executed, string diagnostic)
    {
        if (!Dispatcher.UIThread.CheckAccess())
        {
            // 事件契约是 UI 线程；越界时不得跨线程改控件。
            Vm.LogToConsole("PENDING EDIT EVENT OFF UI THREAD (A7-C04 violation)");
            return;
        }

        Vm.CompletePendingEdit(executed, diagnostic);
        SyncStatusBar();
    }

    internal static void Log(string line)
    {
        Console.WriteLine(line);
        try
        {
            var path = Path.Combine(AppContext.BaseDirectory, "..", "..", "..", "..",
                "editor_avalonia", "selftest.log");
            File.AppendAllText(Path.GetFullPath(path),
                $"{DateTime.Now:HH:mm:ss.fff} {line}{Environment.NewLine}");
        }
        catch { }
    }

    /// 从可执行目录向上定位仓库根（含 assets/gp01 的最近祖先）
    internal static DirectoryInfo? FindRepoRoot()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        for (; dir is not null; dir = dir.Parent)
            if (File.Exists(Path.Combine(dir.FullName, "assets", "gp01", "manifest.json")))
                return dir;
        return null;
    }

    // ── Viewport（Phase 7）输入转发 ──

    private bool _viewportUnavailableLogged;

    /// <summary>
    /// Slice D **D-C3**：viewport 输入所有权。
    ///
    /// 旧行为：`!SupportsViewport` 就恒返回 false —— EngineHost（production）后端上
    /// **所有** viewport 输入在第一行就被拦截，pick 路径从未可达（D-A1）。
    ///
    /// 新行为：
    ///   - **鼠标**（点击/移动/滚轮）两种后端都接受：它是 viewport 的固有交互，
    ///     与 legacy camera 无关；
    ///   - **键盘**仅当 viewport 真的持有键盘焦点时才转发（D-C3）—— 否则会抢掉
    ///     文本框/脚本编辑器的按键；
    ///   - legacy 专属能力（`ViewportTick` / `SetCameraExternalInput` / gizmo 等）
    ///     仍只在 legacy 后端可用，EngineHost 上仍会被 `LegacyOnly` 显式拒绝。
    /// </summary>
    private void OnFrameSelected(object? sender, RoutedEventArgs e)
    {
        if (!Vm.FrameViewportSelected())
            Vm.LogToConsole("frame selected ignored: no selected entity");
    }

    private void OnFrameAll(object? sender, RoutedEventArgs e)
    {
        if (!Vm.FrameViewportAll())
            Vm.LogToConsole("frame all ignored: scene has no entities");
    }

    private void OnPerspectiveView(object? sender, RoutedEventArgs e)
        => Vm.ViewportProjection = 0;

    private void OnOrthographicView(object? sender, RoutedEventArgs e)
        => Vm.ViewportProjection = 1;

    private void OnStandardView(object? sender, RoutedEventArgs e)
    {
        if (sender is not MenuItem { Tag: string tag } ||
            !Enum.TryParse<ViewportStandardView>(tag, out var view))
            return;
        Vm.ApplyViewportStandardView(view);
    }
    private bool AcceptViewportPointer() => true;

    /// <summary>D-C3：键盘只在 viewport 持有焦点时消费。</summary>
    private bool AcceptViewportKeyboard()
    {
        if (ViewportBorder is null) return false;
        if (ViewportBorder.IsKeyboardFocusWithin) return true;
        if (!_viewportKeyboardBlockedLogged)
        {
            _viewportKeyboardBlockedLogged = true;
            Vm.LogToConsole("viewport keyboard ignored: the viewport does not hold keyboard focus");
        }
        return false;
    }

    private bool _viewportKeyboardBlockedLogged;

    /// <summary>
    /// legacy 专属 viewport 能力（camera / gizmo / legacy tick）的门禁。
    /// 与输入所有权分开：输入是 UI 事实，能力是 backend 事实。
    /// </summary>
    private bool AcceptLegacyViewportCapability()
    {
        if (_host.SupportsViewport) return true;
        if (_viewportUnavailableLogged) return false;
        _viewportUnavailableLogged = true;
        Vm.LogToConsole(
            "legacy viewport capability (camera/gizmo/tick) is unavailable on the EngineHost backend");
        return false;
    }

    /// 鼠标按钮 → ABI 按钮编号。释放事件上 Properties 的 Is*Pressed 恒为 false，
    /// 必须用 InitialPressMouseButton 判定刚释放的按钮，故显式映射、不能强转。
    private static int ToAbiButton(MouseButton b) => b switch
    {
        MouseButton.Left => 0,
        MouseButton.Right => 1,
        MouseButton.Middle => 2,
        _ => -1,
    };

    private void OnViewportPointerPressed(object? sender, Avalonia.Input.PointerPressedEventArgs e)
    {
        if (!AcceptViewportPointer()) return;

        // D-C3：点击 viewport 即取得键盘焦点（否则 KeyDown 永远不会被派发到这里）。
        ViewportBorder?.Focus();

        if (_host.Backend == HostBackend.EngineHost)
        {
            var props = e.GetCurrentPoint(ViewportBorder).Properties;
            if (props.IsLeftButtonPressed &&
                TryBeginGizmoDrag(e.GetPosition(ViewportBorder)))
            {
                e.Pointer.Capture(ViewportBorder);
                e.Handled = true;
                return;
            }
            bool alt = e.KeyModifiers.HasFlag(KeyModifiers.Alt);
            bool ctrl = e.KeyModifiers.HasFlag(KeyModifiers.Control);
            bool shift = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
            if (props.IsLeftButtonPressed && !alt &&
                !props.IsRightButtonPressed && !props.IsMiddleButtonPressed)
            {
                _marqueeCandidate = true;
                _marqueeActive = false;
                _marqueeAdditive = ctrl || shift;
                _marqueeToggle = ctrl;
                _marqueeStartImage = e.GetPosition(ViewportImage);
                _marqueeCurrentImage = _marqueeStartImage;
                _marqueeStartBorder = e.GetPosition(ViewportBorder);
                _marqueeCurrentBorder = _marqueeStartBorder;
            }
            else
            {
                _marqueeCandidate = false;
                _marqueeActive = false;
            }
            _host.SetCameraModifiers(alt, shift);
            if (props.IsLeftButtonPressed) _host.CameraButton(0, true);
            if (props.IsRightButtonPressed) _host.CameraButton(1, true);
            if (props.IsMiddleButtonPressed) _host.CameraButton(2, true);
            e.Pointer.Capture(ViewportBorder);
            _lastPointerPos = e.GetPosition(ViewportBorder);
            e.Handled = true;
            return;
        }
        if (e.GetCurrentPoint(ViewportBorder).Properties.IsRightButtonPressed)
            _rightMouseDown = true;

        // D-A2 修正：legacy 的鼠标转发用 viewport 局部坐标（legacy 自己的契约），
        // 与 pick 的 canonical 像素坐标**是两件事**，不得混用。
        if (AcceptLegacyViewportCapability())
        {
            var props = e.GetCurrentPoint(ViewportBorder).Properties;
            int button = props.IsLeftButtonPressed ? 0 :
                         props.IsRightButtonPressed ? 1 :
                         props.IsMiddleButtonPressed ? 2 : -1;
            if (button >= 0)
            {
                Vm.ViewportMouseButton(button, pressed: true);
                e.Handled = true;
            }
        }

        // 左键点击 → production pick（request → 下一帧 → fetch；**不**在这里改选中）。
        var properties = e.GetCurrentPoint(ViewportBorder).Properties;
        if (properties.IsLeftButtonPressed)
        {
            RequestPickAt(e);
            e.Handled = true;
        }
    }

    /// <summary>
    /// Slice E：viewport 控件的布局尺寸变化 ⇒ 登记新的目标尺寸。
    ///
    /// 三条冻结规则：
    ///   1. **初始布局是基线，不派发**：ABI 的默认尺寸是 800×600，
    ///      "project 打开后、尚未收到 SET_VIEWPORT_SIZE 时的尺寸"就是默认尺寸。
    ///      第一次布局只是把控件摆好，不是用户的 resize 请求 ——
    ///      如果把它也派发出去，既有 P1/P2 的 800×600 证据面就会被改写。
    ///   2. **capacity = 1 / last-wins**：同一 UI turn 内的多次变化只保留最后一个
    ///      目标尺寸（这里用一次 Post 合并；native 侧同样再合并一次）。
    ///   3. **只登记，不重建**：真正的 FBO 重建发生在 native 的下一帧
    ///      current-context 窗口内（E-C6a/E-C6e）。
    /// </summary>
    private void OnResponsiveSizeChanged(object? sender, SizeChangedEventArgs e)
        => ApplyResponsiveLayout(force: false);

    private double LayoutWidthDip => ClientSize.Width > 0 ? ClientSize.Width : Bounds.Width;
    private double LayoutHeightDip => ClientSize.Height > 0 ? ClientSize.Height : Bounds.Height;

    private void ApplyResponsiveLayout(bool force)
    {
        if (!_layoutInitialized && !force) return;
        var mode = ResponsiveLayoutPolicy.Evaluate(LayoutWidthDip, LayoutHeightDip);
        if (!force && _layoutInitialized && mode == _layoutMode) return;

        if (_layoutInitialized)
            CapturePreferredPanelSizes();

        _layoutMode = mode;
        _layoutInitialized = true;
        var metrics = ResponsiveLayoutPolicy.Metrics(
            mode, _preferredHierarchyWidth, _preferredInspectorWidth,
            _preferredBottomHeight);

        MainGrid.ColumnDefinitions[0].MinWidth = ResponsiveLayoutPolicy.MinimumHierarchyWidth;
        MainGrid.ColumnDefinitions[0].MaxWidth = ResponsiveLayoutPolicy.MaximumHierarchyWidth;
        MainGrid.ColumnDefinitions[2].MinWidth =
            mode == ResponsiveLayoutMode.Compact ? 360 : ResponsiveLayoutPolicy.MinimumViewportWidth;
        MainGrid.ColumnDefinitions[2].MaxWidth = double.PositiveInfinity;
        MainGrid.ColumnDefinitions[4].MinWidth =
            mode == ResponsiveLayoutMode.Compact ? 0 : ResponsiveLayoutPolicy.MinimumInspectorWidth;
        MainGrid.ColumnDefinitions[4].MaxWidth =
            mode == ResponsiveLayoutMode.Compact ? 0 : ResponsiveLayoutPolicy.MaximumInspectorWidth;

        MainGrid.RowDefinitions[2].MinHeight =
            mode == ResponsiveLayoutMode.Compact ? 0 : ResponsiveLayoutPolicy.MinimumBottomHeight;
        MainGrid.RowDefinitions[2].MaxHeight =
            mode == ResponsiveLayoutMode.Compact ? 0 : ResponsiveLayoutPolicy.MaximumBottomHeight;

        if (mode == ResponsiveLayoutMode.Compact)
        {
            CompactPanelSelector.IsVisible = true;
            ApplyCompactPanelState();
        }
        else
        {
            CompactPanelSelector.IsVisible = false;
            RestoreExpandedPanels();
            ApplyColumnWidth(metrics.HierarchyWidth, metrics.InspectorWidth);
            MainGrid.RowDefinitions[2].Height = new GridLength(metrics.BottomHeight);
            MainGrid.RowDefinitions[1].Height = new GridLength(8);
            ConsoleSplitter.IsVisible = true;
            HierarchySplitter.IsVisible = true;
            InspectorSplitter.IsVisible = true;
            MainTabs.IsVisible = true;
            LayoutModeBadge.Text = "Layout: " + mode;
        }
    }

    private void CapturePreferredPanelSizes()
    {
        if (_layoutMode == ResponsiveLayoutMode.Compact &&
            (_compactPanel == CompactPanel.Assets || _compactPanel == CompactPanel.Console))
            return;
        if (MainGrid.ColumnDefinitions[0].ActualWidth > 0)
            _preferredHierarchyWidth = MainGrid.ColumnDefinitions[0].ActualWidth;
        if (MainGrid.ColumnDefinitions[4].ActualWidth > 0)
            _preferredInspectorWidth = MainGrid.ColumnDefinitions[4].ActualWidth;
        if (MainGrid.RowDefinitions[2].ActualHeight > 0)
            _preferredBottomHeight = MainGrid.RowDefinitions[2].ActualHeight;
    }

    private void ApplyColumnWidth(double hierarchy, double inspector)
    {
        MainGrid.ColumnDefinitions[0].Width = new GridLength(hierarchy);
        MainGrid.ColumnDefinitions[1].Width = new GridLength(8);
        MainGrid.ColumnDefinitions[3].Width = new GridLength(8);
        MainGrid.ColumnDefinitions[4].Width = new GridLength(inspector);
    }

    private void RestoreExpandedPanels()
    {
        Grid.SetColumn(InspectorPanel, 4);
        Grid.SetRow(InspectorPanel, 0);
        Grid.SetRowSpan(InspectorPanel, 1);
        HierarchyPanel.IsVisible = true;
        InspectorPanel.IsVisible = true;
        Grid.SetColumn(HierarchyPanel, 0);
        Grid.SetRow(HierarchyPanel, 0);
        Grid.SetRowSpan(HierarchyPanel, 3);
        Grid.SetColumn(MainTabs, 2);
        Grid.SetColumnSpan(MainTabs, 3);
        Grid.SetRow(MainTabs, 2);
    }

    private void ApplyCompactPanelState()
    {
        var sideVisible = _compactPanel == CompactPanel.Hierarchy ||
                          _compactPanel == CompactPanel.Inspector;
        HierarchyPanel.IsVisible = _compactPanel == CompactPanel.Hierarchy;
        InspectorPanel.IsVisible = _compactPanel == CompactPanel.Inspector;
        if (_compactPanel == CompactPanel.Inspector)
        {
            Grid.SetColumn(InspectorPanel, 0);
            Grid.SetRow(InspectorPanel, 0);
            Grid.SetRowSpan(InspectorPanel, 3);
        }
        else
        {
            Grid.SetColumn(InspectorPanel, 4);
            Grid.SetRow(InspectorPanel, 0);
            Grid.SetRowSpan(InspectorPanel, 1);
        }

        MainTabs.IsVisible = !sideVisible;
        if (_compactPanel == CompactPanel.Assets)
            MainTabs.SelectedIndex = 1;
        else if (_compactPanel == CompactPanel.Console)
            MainTabs.SelectedIndex = 0;
        Grid.SetColumn(MainTabs, 2);
        Grid.SetColumnSpan(MainTabs, 3);
        Grid.SetRow(MainTabs, 2);

        MainGrid.ColumnDefinitions[0].Width = new GridLength(sideVisible ? 220 : 0);
        MainGrid.ColumnDefinitions[1].Width = new GridLength(sideVisible ? 8 : 0);
        MainGrid.ColumnDefinitions[2].Width = new GridLength(1, GridUnitType.Star);
        MainGrid.ColumnDefinitions[3].Width = new GridLength(0);
        MainGrid.ColumnDefinitions[4].Width = new GridLength(0);
        MainGrid.RowDefinitions[1].Height = new GridLength(0);
        MainGrid.RowDefinitions[2].MinHeight = sideVisible ? 0 : ResponsiveLayoutPolicy.MinimumBottomHeight;
        MainGrid.RowDefinitions[2].MaxHeight = sideVisible ? 0 : ResponsiveLayoutPolicy.MaximumBottomHeight;
        MainGrid.RowDefinitions[2].Height = new GridLength(sideVisible ? 0 : 160);
        HierarchySplitter.IsVisible = _compactPanel == CompactPanel.Hierarchy;
        InspectorSplitter.IsVisible = false;
        ConsoleSplitter.IsVisible = !sideVisible;
        LayoutModeBadge.Text = "Layout: Compact / " + _compactPanel;
    }

    private void OnCompactHierarchy(object? sender, RoutedEventArgs e)
    {
        _compactPanel = CompactPanel.Hierarchy;
        if (_layoutMode == ResponsiveLayoutMode.Compact) ApplyCompactPanelState();
    }

    private void OnCompactInspector(object? sender, RoutedEventArgs e)
    {
        _compactPanel = CompactPanel.Inspector;
        if (_layoutMode == ResponsiveLayoutMode.Compact) ApplyCompactPanelState();
    }

    private void OnCompactAssets(object? sender, RoutedEventArgs e)
    {
        _compactPanel = CompactPanel.Assets;
        if (_layoutMode == ResponsiveLayoutMode.Compact) ApplyCompactPanelState();
    }

    private void OnCompactConsole(object? sender, RoutedEventArgs e)
    {
        _compactPanel = CompactPanel.Console;
        if (_layoutMode == ResponsiveLayoutMode.Compact) ApplyCompactPanelState();
    }

    /// 视口尺寸变化 → 通知引擎重建视口（charter Gate 7-A「窗口 resize 时
    /// FBO 自动重建」）。刻意以 lambda 订阅而非 XAML SizeChanged="..."，
    /// 避免手写事件参数类型名。
    private void ReportViewportSize()
    {
        if (_host.Backend != HostBackend.EngineHost || ViewportBorder is null) return;
        DispatchViewportPhysicalSize();
    }

    /// <summary>
    /// VP8-A：按**当前真实 RenderScaling** 协商 viewport 物理尺寸。
    /// 这是唯一一处把 DIP 布局尺寸翻译成 framebuffer 像素的地方。
    /// </summary>
    private void DispatchViewportPhysicalSize()
    {
        if (_host.Backend != HostBackend.EngineHost || ViewportBorder is null) return;
        var bounds = ViewportBorder.Bounds;
        if (bounds.Width <= 0 || bounds.Height <= 0) return;
        double scaling = ViewportFramePresenter.ResolveRenderScaling(ViewportBorder);
        QueueViewportResize((int)Math.Round(bounds.Width * scaling),
                            (int)Math.Round(bounds.Height * scaling));
    }

    /// <summary>
    /// VP8-A：TopLevel 的 RenderScaling 变了（用户在系统设置里换了缩放，或窗口被
    /// 拖到不同 DPI 的显示器）。这**不是** SizeChanged：DIP 布局尺寸可能一个像素
    /// 都没变，但 framebuffer 必须按新比例重建。
    ///
    /// 三件事必须显式做，缺一件都会留下"帧还是旧的物理尺寸"或"bitmap 还是旧 DPI"：
    ///   1. viewport 物理尺寸重新协商（DIP × 新 scaling）；
    ///   2. presenter 在下一次 Present 时按新 DPI 重建 bitmap（它自己比对 DPI）；
    ///   3. 证据面刷新（gate 读的是这里的数字，不是截图）。
    /// </summary>
    private void OnTopLevelScalingChanged(object? sender, EventArgs e)
    {
        DispatchViewportPhysicalSize();
        if (_viewportPresenter?.LastDisplayed is { } displayed)
            PublishViewportDpiHints(displayed);
    }

    private void QueueViewportResize(int width, int height)
    {
        if (width <= 0 || height <= 0) return;
        _viewportTargetWidth = width;
        _viewportTargetHeight = height;
        if (_viewportResizePosted) return;
        _viewportResizePosted = true;
        Dispatcher.UIThread.Post(() =>
        {
            _viewportResizePosted = false;
            RequestViewportResize(_viewportTargetWidth, _viewportTargetHeight);
        }, DispatcherPriority.Background);
    }

    private void OnViewportImageSizeChanged(object? sender, SizeChangedEventArgs e)
    {
        if (_host.Backend != HostBackend.EngineHost) return;   // legacy 是禁止路径

        var bounds = ViewportImage?.Bounds ?? default;
        double scaling = 1.0;
        if (ViewportImage is not null)
        {
            var topLevel = TopLevel.GetTopLevel(ViewportImage);
            if (topLevel is not null) scaling = topLevel.RenderScaling;
        }
        if (scaling <= 0) scaling = 1.0;
        int width = (int)Math.Round(bounds.Width * scaling);
        int height = (int)Math.Round(bounds.Height * scaling);
        if (width <= 0 || height <= 0) return;   // 还没布局好：不登记

        // 帧尺寸变化连带的布局变化：忽略，避免反馈回路。
        var displayed = _viewportPresenter?.LastDisplayed;
        if (displayed is not null && displayed.DisplayedFrameId != _lastSeenDisplayedFrameId)
        {
            _lastSeenDisplayedFrameId = displayed.DisplayedFrameId;
            _lastControlWidth = bounds.Width;
            _lastControlHeight = bounds.Height;
            _hasLastControlSize = true;
            // 首次有效布局仍作为基线记录；帧变化本身不派发。
            if (!_viewportBaselineCaptured)
            {
                _viewportBaselineCaptured = true;
                _viewportBaselineWidth = width;
                _viewportBaselineHeight = height;
                _viewportTargetWidth = width;
                _viewportTargetHeight = height;
            }
            return;
        }
        if (_hasLastControlSize
            && Math.Abs(bounds.Width - _lastControlWidth) < 0.5
            && Math.Abs(bounds.Height - _lastControlHeight) < 0.5)
        {
            return;   // 控件尺寸未变：不重复派发
        }

        if (!_viewportBaselineCaptured)
        {
            // 基线 = 第一次有效布局（不派发，见规则 1）。
            _viewportBaselineCaptured = true;
            _viewportBaselineWidth = width;
            _viewportBaselineHeight = height;
            _viewportTargetWidth = width;
            _viewportTargetHeight = height;
            return;
        }
        if (width == _viewportTargetWidth && height == _viewportTargetHeight) return;

        _viewportTargetWidth = width;
        _viewportTargetHeight = height;
        _lastControlWidth = bounds.Width;
        _lastControlHeight = bounds.Height;
        _hasLastControlSize = true;

        if (_viewportResizePosted) return;   // 已排一个合并任务：目标尺寸已被覆盖
        _viewportResizePosted = true;
        Dispatcher.UIThread.Post(() =>
        {
            _viewportResizePosted = false;
            RequestViewportResize(_viewportTargetWidth, _viewportTargetHeight);
        }, DispatcherPriority.Background);
    }

    /// <summary>
    /// 把目标尺寸派发给 native（只登记；重建由 native 在下一帧完成）。
    /// 非法尺寸在这里就被挡掉（零尺寸 / 超限尺寸），native 侧同样会拒绝 ——
    /// 两道闸是**同一套规则**的两次执行，不是两套规则。
    /// </summary>
    internal bool RequestViewportResize(int width, int height)
    {
        if (_host.Backend != HostBackend.EngineHost) return false;
        if (width <= 0 || height <= 0)
        {
            ViewportResizeRejectedCount++;
            return false;
        }
        if (width > EditorBridgeApi.EngineHostPresentationMaxWidth
            || height > EditorBridgeApi.EngineHostPresentationMaxHeight)
        {
            ViewportResizeRejectedCount++;
            Vm.LogToConsole(
                $"viewport resize skipped: {width}x{height} exceeds the maximum presentation size "
                + $"({EditorBridgeApi.EngineHostPresentationMaxWidth}x"
                + $"{EditorBridgeApi.EngineHostPresentationMaxHeight})");
            return false;
        }

        LastRequestedViewportSize = (width, height);
        ViewportResizeDispatchCount++;
        if (!_host.SetViewportSize(width, height))
        {
            ViewportResizeRejectedCount++;
            Vm.LogToConsole(
                $"viewport resize rejected by the host: {width}x{height} "
                + "(the current presentation size is unchanged)");
            return false;
        }
        return true;
    }

    /// <summary>
    /// Slice D **D-C1 / D-C2**：把一次点击映射成 canonical 像素并提交 pick 请求。
    ///
    /// 三条硬约束（都在这里集中，不散落到 handler）：
    ///   1. **不传 NDC**：映射只经 <see cref="ViewportPickMapper"/>；
    ///   2. **几何前提不成立就拒绝**（`GeometryMismatch`），不猜 offset/scale；
    ///   3. **越界显式拒绝**（`OutsideFrame`），不 clamp 成边缘假命中。
    /// </summary>
    private void RequestPickAt(Avalonia.Input.PointerEventArgs e,
        bool additive = false, bool toggle = false)
    {
        var image = ViewportImage;
        if (image is null)
        {
            Vm.LogToConsole("pick ignored: production ViewportImage is not bound");
            return;
        }

        // 坐标以 **ViewportImage** 为参照：Stretch=None + Left/Top 对齐下，
        // 帧 1:1 绘制在控件原点，因此"相对控件的点"就是"相对帧的像素"。
        var pos = e.GetPosition(image);
        RequestPickAtPoint(pos.X, pos.Y, additive, toggle);
    }

    /// <summary>
    /// Slice D 的生产 pick 入口（handler 与 gate 共用同一入口，gate 不另开旁路）。
    /// <paramref name="pointerX"/>/<paramref name="pointerY"/> 是**相对 ViewportImage**
    /// 的坐标 —— 与 `e.GetPosition(ViewportImage)` 完全同源。
    /// 返回 true 表示请求已被 native 受理（**不代表**命中）。
    ///
    /// Slice E（E-C3/E-C4）：映射输入不再是"编译期常量 800×600"，而是
    ///   - **当前显示帧的真实尺寸**（来自该帧的 packet header）；
    ///   - **实际显示矩形**（由 View 计算：图像在控件坐标系里被绘制的那块区域）。
    /// mapper 只做算术（floor + 半开区间 + 越界拒绝），**不猜呈现模式**。
    /// </summary>
    private bool TryMapViewportPoint(double pointerX, double pointerY,
                                     out float x, out float y)
    {
        x = 0f;
        y = 0f;
        var image = ViewportImage;
        var displayed = _viewportPresenter?.LastDisplayed;
        if (image is null || displayed is null) return false;
        if (!ViewportDisplayGeometry.TryCompute(
                image.Bounds, DisplayedDipSize(displayed),
                image.Stretch, out var displayedRect))
            return false;
        var status = ViewportPickMapper.TryMap(
            pointerX, pointerY,
            displayedRect.X, displayedRect.Y,
            displayedRect.Width, displayedRect.Height,
            displayed.Width, displayed.Height,
            out var point);
        if (status != PickMapStatus.Ok) return false;
        x = point.X;
        y = point.Y;
        return true;
    }

    /// <summary>
    /// VP8-A：把已显示帧的**像素尺寸**翻译成它在控件坐标系里的**DIP 尺寸**。
    ///
    /// `Stretch=None` 的显示矩形是"图像的自然尺寸"，而自然尺寸由 bitmap Dpi 决定
    /// （<see cref="ViewportFramePresenter"/> 把 Dpi 设成 96×scale）。因此 DIP 尺寸
    /// = 像素尺寸 / scale，**不是**像素尺寸本身。
    ///
    /// 这张 receipt 是唯一来源：pick / marquee / gizmo 深度都不允许各自再推一遍。
    /// </summary>
    private static Size DisplayedDipSize(ViewportDisplayReceipt displayed)
        => new(displayed.DisplayWidthDip, displayed.DisplayHeightDip);

    internal bool RequestPickAtPoint(double pointerX, double pointerY,
        bool additive = false, bool toggle = false)
    {
        var image = ViewportImage;
        if (image is null)
        {
            Vm.LogToConsole("pick ignored: production ViewportImage is not bound");
            return false;
        }

        // 帧尺寸必须来自**当前显示的那一帧**（packet header），不是常量，也不是控件尺寸。
        var displayed = _viewportPresenter?.LastDisplayed;
        if (displayed is null)
        {
            Vm.LogToConsole("pick skipped: no presentation frame has been displayed yet");
            PublishViewportPickHints("no-frame", pointerX, pointerY, null,
                                     displayed, null);
            return false;
        }
        int frameWidth = displayed.Width;
        int frameHeight = displayed.Height;

        // VP8-A：DIP 尺寸由 receipt 给出（像素 / scale）。
        var displayedDip = DisplayedDipSize(displayed);

        // 显示矩形：View 负责算（E-C3/E-C4）。Stretch=None（生产）⇒ 自然尺寸，
        // 控件更窄时是**裁剪**而不是缩放（比例仍是 1）。
        if (!ViewportDisplayGeometry.TryCompute(
                image.Bounds,
                displayedDip,
                image.Stretch,
                out var displayedRect))
        {
            Vm.LogToConsole(
                "pick skipped: the displayed geometry is not usable "
                + $"(stretch={image.Stretch}, laid-out {image.Bounds.Width:0.#}x{image.Bounds.Height:0.#}, "
                + $"frame {frameWidth}x{frameHeight}px / {displayedDip.Width:0.#}x{displayedDip.Height:0.#} dip); "
                + "refusing to guess an offset/scale (E-C3)");
            PublishViewportPickHints("no-geometry", pointerX, pointerY, null,
                                     displayed, displayedRect);
            return false;
        }

        // 一致性守卫：控件上的位图必须就是当前显示帧，且它的 DPI 必须与 receipt 的
        // scale 一致（否则"自然尺寸 = DIP 尺寸"这个前提不成立，映射会整体偏移）。
        var source = image.Source as WriteableBitmap;
        if (source is null
            || source.PixelSize.Width != frameWidth
            || source.PixelSize.Height != frameHeight)
        {
            Vm.LogToConsole(
                "pick skipped: the displayed bitmap is not the current presentation frame size "
                + $"(source={image.Source?.GetType().Name}, "
                + $"{source?.PixelSize.Width}x{source?.PixelSize.Height} "
                + $"vs frame {frameWidth}x{frameHeight}); refusing to map (E-C3)");
            return false;
        }
        if (Math.Abs(source.Dpi.X - 96.0 * displayed.Scale) > 0.5)
        {
            Vm.LogToConsole(
                "pick skipped: the displayed bitmap DPI does not match the presented scale "
                + $"(bitmap dpi={source.Dpi.X:0.#}, receipt scale={displayed.Scale:0.##}); "
                + "refusing to map (VP8-A)");
            return false;
        }

        var status = ViewportPickMapper.TryMap(
            pointerX, pointerY,
            displayedRect.X, displayedRect.Y,
            displayedRect.Width, displayedRect.Height,
            frameWidth, frameHeight,
            out var point);

        switch (status)
        {
            case PickMapStatus.GeometryMismatch:
                Vm.LogToConsole(
                    "pick skipped: the display geometry is not usable "
                    + $"(control {image.Bounds.Width:0.#}x{image.Bounds.Height:0.#}, "
                    + $"displayed {displayedRect}, frame {frameWidth}x{frameHeight}); "
                    + "refusing to guess an offset/scale (E-C3)");
                PublishViewportPickHints("geometry-mismatch", pointerX, pointerY,
                                         null, displayed, displayedRect);
                return false;
            case PickMapStatus.OutsideFrame:
                Vm.LogToConsole(
                    $"pick skipped: ({pointerX:0.##},{pointerY:0.##}) is outside the rendered frame "
                    + "(rejected, never clamped)");
                PublishViewportPickHints("outside-frame", pointerX, pointerY,
                                         null, displayed, displayedRect);
                return false;
            case PickMapStatus.InvalidCoordinate:
                Vm.LogToConsole("pick skipped: non-finite pointer coordinate");
                PublishViewportPickHints("invalid-coordinate", pointerX, pointerY,
                                         null, displayed, displayedRect);
                return false;
        }

        PublishViewportPickHints("mapped", pointerX, pointerY, point,
                                 displayed, displayedRect);
        return Vm.RequestViewportPick(point.X, point.Y, additive, toggle);
    }

    private void UpdateMarqueeRectangle()
    {
        if (MarqueeRectangle is null) return;
        double x = Math.Min(_marqueeStartBorder.X, _marqueeCurrentBorder.X);
        double y = Math.Min(_marqueeStartBorder.Y, _marqueeCurrentBorder.Y);
        double width = Math.Abs(_marqueeCurrentBorder.X - _marqueeStartBorder.X);
        double height = Math.Abs(_marqueeCurrentBorder.Y - _marqueeStartBorder.Y);
        Canvas.SetLeft(MarqueeRectangle, x);
        Canvas.SetTop(MarqueeRectangle, y);
        MarqueeRectangle.Width = width;
        MarqueeRectangle.Height = height;
        MarqueeRectangle.IsVisible = true;
    }

    private void HideMarquee()
    {
        if (MarqueeRectangle is not null) MarqueeRectangle.IsVisible = false;
    }

    private void FinishMarqueeSelection(Avalonia.Input.PointerEventArgs e)
    {
        var image = ViewportImage;
        var displayed = _viewportPresenter?.LastDisplayed;
        if (image is null || displayed is null) return;
        if (!ViewportDisplayGeometry.TryCompute(
                image.Bounds,
                DisplayedDipSize(displayed),
                image.Stretch,
                out var displayedRect))
        {
            Vm.LogToConsole("marquee ignored: displayed geometry is not usable");
            return;
        }

        // VP8-A：DIP → 帧像素的比例是"帧像素宽 / 显示矩形宽"，不是"电位宽"。
        double scaleX = displayed.Width / Math.Max(1.0, displayedRect.Width);
        double scaleY = displayed.Height / Math.Max(1.0, displayedRect.Height);
        double LocalX(double x) => Math.Clamp(
            (x - displayedRect.X) * scaleX, 0.0, displayed.Width);
        double LocalY(double y) => Math.Clamp(
            (y - displayedRect.Y) * scaleY, 0.0, displayed.Height);
        float minX = (float)LocalX(Math.Min(_marqueeStartImage.X, _marqueeCurrentImage.X));
        float maxX = (float)LocalX(Math.Max(_marqueeStartImage.X, _marqueeCurrentImage.X));
        float minY = (float)LocalY(Math.Min(_marqueeStartImage.Y, _marqueeCurrentImage.Y));
        float maxY = (float)LocalY(Math.Max(_marqueeStartImage.Y, _marqueeCurrentImage.Y));
        if (maxX <= minX || maxY <= minY) return;
        if (!Vm.RequestViewportRegionPick(minX, minY, maxX, maxY,
                                          _marqueeAdditive, _marqueeToggle))
        {
            Vm.LogToConsole("MARQUEE: region pick was not accepted");
        }
    }

    private void SyncHierarchySelectionFromVm()
    {
        SyncHierarchySelectionFromVmCore();
        // 行集合刚被重建时，ItemsSource 的容器可能还没生成；后台再对齐**一次**。
        //
        // 注意：补投递的方法体**不能**是本方法。之前 lambda 里先清标志再调回本方法，
        // 于是每次补投递都会再排一次自己 —— 变成永不停止的后台循环，每轮都
        // Clear+Patch 选择项并 ScrollIntoView。全选（多行）时表现为层级列表持续
        // 上下抖动，同时把一次选择变更放大成整帧的选中/滚动风暴。
        if (_hierarchySyncPosted) return;
        _hierarchySyncPosted = true;
        Dispatcher.UIThread.Post(() =>
        {
            _hierarchySyncPosted = false;
            // 补投递这一轮允许再滚一次：行集合刚重建时容器可能还没生成，
            // 第一轮 ScrollIntoView 会落空。这是**有限**的一次重试，
            // 不是"每轮都滚"的循环。
            _scrolledHierarchySceneId = 0;
            SyncHierarchySelectionFromVmCore();
        }, DispatcherPriority.Background);
    }

    /// <summary>按共享选择集重写控件可视选择；**不**自行重投递（见上）。</summary>
    private void SyncHierarchySelectionFromVmCore()
    {
        if (HierarchyList is null || _syncingHierarchySelection) return;
        _syncingHierarchySelection = true;
        try
        {
            var selected = HierarchyList.SelectedItems;
            if (selected is not null)
            {
                selected.Clear();
                var rows = new List<HierarchyNodeVm>();
                HierarchyNodeVm? primaryRow = null;
                var primaryTarget = Vm.SelectedHierarchyNode;
                foreach (var item in HierarchyList.Items)
                {
                    if (item is not HierarchyNodeVm node) continue;
                    if (!Vm.SelectedSceneEntityIds.Contains(node.SceneId)) continue;
                    rows.Add(node);
                    // VP7-3：Primary 必须最后写入。SelectedItem 的 setter 会先
                    // Clear 再 Select（多选会被压成 1 行），而 SelectedIndex /
                    // Anchor 跟随最后一次选择，所以"主项最后 Add"同时满足两件事。
                    if (ReferenceEquals(node, primaryTarget))
                    {
                        primaryRow = node;
                        continue;
                    }
                    selected.Add(node);
                }
                if (primaryRow is not null) selected.Add(primaryRow);
                else if (rows.Count > 0) selected.Add(rows[^1]);
            }
            // 只在主项**变化**时滚动。每次同步都 ScrollIntoView 会让全选（8 行）
            // 在"主项"与"最后添加项"之间来回跳；滚动本身不是选择语义。
            if (Vm.SelectedHierarchyNode is { } primary)
            {
                if (_scrolledHierarchySceneId != primary.SceneId)
                {
                    _scrolledHierarchySceneId = primary.SceneId;
                    HierarchyList.ScrollIntoView(primary);
                }
            }
            else
            {
                // 清空选择后允许下一次重新滚动到同一行。
                _scrolledHierarchySceneId = 0;
            }
        }
        finally
        {
            _syncingHierarchySelection = false;
        }
    }

    private bool _hierarchySyncPosted;
    private ulong _scrolledHierarchySceneId;
    private void OnViewportPointerReleased(object? sender, Avalonia.Input.PointerReleasedEventArgs e)
    {
        if (!AcceptViewportPointer()) return;
        if (_host.Backend == HostBackend.EngineHost)
        {
            var pt = e.GetCurrentPoint(ViewportBorder);
            if (pt.Properties.PointerUpdateKind == Avalonia.Input.PointerUpdateKind.LeftButtonReleased)
            {
                if (_gizmoDragging)
                {
                    e.Pointer.Capture(null);
                    CommitGizmoDrag();
                    e.Handled = true;
                    return;
                }
                if (_marqueeActive)
                {
                    FinishMarqueeSelection(e);
                    _marqueeCandidate = false;
                    _marqueeActive = false;
                    HideMarquee();
                    e.Pointer.Capture(null);
                    e.Handled = true;
                    return;
                }
                if (_marqueeCandidate)
                    RequestPickAt(e, _marqueeAdditive, _marqueeToggle);
                _marqueeCandidate = false;
                _marqueeActive = false;
                _host.CameraButton(0, false);
            }            if (pt.Properties.PointerUpdateKind == Avalonia.Input.PointerUpdateKind.RightButtonReleased)
                _host.CameraButton(1, false);
            if (pt.Properties.PointerUpdateKind == Avalonia.Input.PointerUpdateKind.MiddleButtonReleased)
                _host.CameraButton(2, false);
            if (!pt.Properties.IsLeftButtonPressed &&
                !pt.Properties.IsRightButtonPressed &&
                !pt.Properties.IsMiddleButtonPressed)
                e.Pointer.Capture(null);
            e.Handled = true;
            return;
        }
        if (!AcceptLegacyViewportCapability()) return;
        // 释放时 Properties 的 Is*Pressed 已全为 false，必须用 InitialPressMouseButton
        // —— 否则按钮永不收到释放事件，_rightMouseDown 永久为真、相机卡飞行态。
        int button = ToAbiButton(e.InitialPressMouseButton);
        if (button >= 0)
        {
            Vm.ViewportMouseButton(button, pressed: false);
            e.Handled = true;
        }
        if (e.InitialPressMouseButton == MouseButton.Right) _rightMouseDown = false;
    }

    private void OnViewportPointerMoved(object? sender, Avalonia.Input.PointerEventArgs e)
    {
        if (!AcceptViewportPointer()) return;
        if (_host.Backend == HostBackend.EngineHost)
        {
            var p = e.GetPosition(ViewportBorder);
            if (_gizmoDragging)
            {
                _host.CameraHoverPosition(0f, 0f, false);
                UpdateGizmoDrag(p);
                e.Handled = true;
                return;
            }
            bool alt = e.KeyModifiers.HasFlag(KeyModifiers.Alt);
            if (alt) _marqueeCandidate = false;
            var point = e.GetCurrentPoint(ViewportBorder);
            bool hoverAllowed = !Vm.ViewportGameView &&
                                Vm.Viewport.Display.SelectionOutline;
            if (_marqueeActive || alt || !hoverAllowed ||
                point.Properties.IsLeftButtonPressed ||
                point.Properties.IsRightButtonPressed ||
                point.Properties.IsMiddleButtonPressed)
            {
                _host.CameraHoverPosition(0f, 0f, false);
            }
            else if (TryMapViewportPoint(e.GetPosition(ViewportImage).X,
                                         e.GetPosition(ViewportImage).Y,
                                         out float hoverX, out float hoverY))
            {
                using (FrameTelemetry.Measure("hover"))
                    _host.CameraHoverPosition(hoverX, hoverY, true);
            }
            else
            {
                _host.CameraHoverPosition(0f, 0f, false);
            }
            if (_marqueeCandidate && !Vm.ViewportGameView &&
                point.Properties.IsLeftButtonPressed &&
                !point.Properties.IsRightButtonPressed &&
                !point.Properties.IsMiddleButtonPressed && !alt)
            {
                var imagePoint = e.GetPosition(ViewportImage);
                if (!_marqueeActive)
                {
                    double ix = imagePoint.X - _marqueeStartImage.X;
                    double iy = imagePoint.Y - _marqueeStartImage.Y;
                    if (ix * ix + iy * iy >= 16.0) _marqueeActive = true;
                }
                if (_marqueeActive)
                {
                    _marqueeCurrentImage = imagePoint;
                    _marqueeCurrentBorder = p;
                    UpdateMarqueeRectangle();
                    _lastPointerPos = p;
                    e.Handled = true;
                    return;
                }
            }
            var dx = (float)(p.X - _lastPointerPos.X);
            var dy = (float)(p.Y - _lastPointerPos.Y);
            _lastPointerPos = p;
            _host.SetCameraModifiers(alt,
                                    e.KeyModifiers.HasFlag(KeyModifiers.Shift));
            _host.CameraPointerMoved(dx, dy);
            e.Handled = true;
            return;
        }
        if (!AcceptLegacyViewportCapability()) return;
        var pos = e.GetPosition(ViewportBorder);
        Vm.ViewportMouseMove((float)pos.X, (float)pos.Y);
        e.Handled = true;
    }

    private void OnViewportPointerLeave(object? sender, Avalonia.Input.PointerEventArgs e)
    {
        if (!AcceptViewportPointer()) return;
        if (_host.Backend == HostBackend.EngineHost)
            _host.CameraHoverPosition(0f, 0f, false);
    }

    private void OnViewportPointerWheelChanged(object? sender, Avalonia.Input.PointerWheelEventArgs e)
    {
        if (!AcceptViewportPointer()) return;
        if (_host.Backend == HostBackend.EngineHost)
        {
            _host.CameraWheel((float)e.Delta.Y);
            e.Handled = true;
            return;
        }
        if (!AcceptLegacyViewportCapability()) return;
        float delta = (float)e.Delta.Y;
        Vm.ViewportScroll(delta);
        e.Handled = true;
    }

    // ── Gizmo 工具快捷键（Q/W/E/R）──
    //
    // 语义对齐 ImGui 宿主（ViewportPanel.cpp:392-401）：
    //   Q → Select, W → Translate, E → Rotate, R → Scale
    // 且**整个块被 !isFlying 包住** —— 右键飞行中按 W 会同时移动相机并切工具，
    // 这正是 GP1-DX 审计 OBS-T1 记录的冲突，两端必须一致。
    //
    // 刻意比 ImGui 多一层：按住 Ctrl/Alt/Meta/Shift 时不触发。ImGui 侧没有这层
    // 判断，而 Ctrl+W / Alt+E 是常见组合。这是有意偏离，不影响工具语义。
    //
    // 两端汇入同一命令入口：最终都经 EditorSession_SetGizmoMode 到引擎，
    // 所以工具状态本身不存在两份。
    private const int GizmoModeSelect = 0;
    private const int GizmoModeTranslate = 1;
    private const int GizmoModeRotate = 2;
    private const int GizmoModeScale = 3;

    /// 右键是否按下（飞行态）。Q/W/E/R 在飞行中被禁用。
    private bool _rightMouseDown;

    /// 焦点是否落在文本输入控件上。
    ///
    /// 不直接写 `is PasswordBox`：CI 上以 CS0246 证伪过 —— 在
    /// Avalonia 11.2.7 的 Avalonia.Controls 下没有这个类型名（密码框由
    /// TextBox.PasswordChar 实现）。而 TextBox 与 PasswordBox 的共同基类是
    /// TextBoxBase，所以沿基类链匹配既覆盖两者，又不会因为类型搬家或改名而
    /// 编译不过。本地无法 restore NuGet，这种写法是唯一不必等 CI 就能确定的。
    private static bool IsTextEntryElement(IInputElement? focused)
    {
        for (Type? t = focused?.GetType(); t is not null && t != typeof(object); t = t.BaseType)
        {
            var n = t.Name;
            if (n is "TextBoxBase" or "PasswordBox") return true;
        }
        return focused is TextBox;
    }

    private bool IsTextInputFocused()
    {
        var focused = TopLevel.GetTopLevel(this)?.FocusManager?.GetFocusedElement();
        return IsTextEntryElement(focused);
    }

    private bool TryApplyToolShortcut(Key key, KeyModifiers modifiers)
    {
        // 与 ImGui 的 !isFlying 同义：飞行中不响应工具切换。
        if (_rightMouseDown) return false;
        // 修饰键组合不当作工具切换（见上方说明）。
        if (modifiers != KeyModifiers.None) return false;

        int mode;
        switch (key)
        {
            case Key.Q: mode = GizmoModeSelect; break;
            case Key.W: mode = GizmoModeTranslate; break;
            case Key.E: mode = GizmoModeRotate; break;
            case Key.R: mode = GizmoModeScale; break;
            default: return false;
        }
        Vm.GizmoMode = mode;
        return true;
    }

    private void OnViewportKeyDown(object? sender, Avalonia.Input.KeyEventArgs e)
    {
        if (_gizmoDragging && e.Key == Avalonia.Input.Key.Escape)
        {
            CancelGizmoDrag();
            e.Handled = true;
            return;
        }
        if (!AcceptViewportKeyboard()) return;
        // 文本输入优先于工具快捷键（焦点在输入框时打字不得切工具），
        // 与 ImGui 宿主的 !isFlying 语义一致（守卫在 TryApplyToolShortcut 内）。
        if (IsTextInputFocused()) return;
        if (TryApplyToolShortcut(e.Key, e.KeyModifiers))
        {
            e.Handled = true;
            return;
        }
        if (_host.Backend == HostBackend.EngineHost)
        {
            bool shift = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
            bool alt = e.KeyModifiers.HasFlag(KeyModifiers.Alt);
            bool control = e.KeyModifiers.HasFlag(KeyModifiers.Control);
            if (e.Key == Key.F && !alt && !control)
            {
                if (shift) OnFrameAll(null, new RoutedEventArgs());
                else OnFrameSelected(null, new RoutedEventArgs());
                e.Handled = true;
                return;
            }
            if (e.Key == Key.Home && !alt && !control)
            {
                OnFrameAll(null, new RoutedEventArgs());
                e.Handled = true;
                return;
            }
            if (e.Key == Key.P && !alt && !control)
            {
                Vm.ToggleViewportProjection();
                e.Handled = true;
                return;
            }
            _host.SetCameraModifiers(alt, shift);
            _host.CameraKey(e.Key, true);
            e.Handled = true;
            return;
        }
        if (!AcceptLegacyViewportCapability()) return;
        Vm.ViewportKeyDown((int)e.Key);
        e.Handled = true;
    }
    private void OnViewportKeyUp(object? sender, Avalonia.Input.KeyEventArgs e)
    {
        if (!AcceptViewportKeyboard()) return;
        if (_host.Backend == HostBackend.EngineHost)
        {
            if (e.Key is Key.F or Key.Home or Key.P) return;
            _host.SetCameraModifiers(e.KeyModifiers.HasFlag(KeyModifiers.Alt),
                                    e.KeyModifiers.HasFlag(KeyModifiers.Shift));
            _host.CameraKey(e.Key, false);
            e.Handled = true;
            return;
        }
        if (!AcceptLegacyViewportCapability()) return;
        Vm.ViewportKeyUp((int)e.Key);
        e.Handled = true;
    }
    private void OnGizmoSelect(object? sender, RoutedEventArgs e)
    {
        Vm.GizmoMode = 0;
        UpdateGizmoOverlay();
    }

    private void OnGizmoTranslate(object? sender, RoutedEventArgs e)
    {
        Vm.GizmoMode = 1;
        UpdateGizmoOverlay();
    }

    private void OnGizmoRotate(object? sender, RoutedEventArgs e)
    {
        Vm.GizmoMode = 2;
        UpdateGizmoOverlay();
    }

    private void OnGizmoScale(object? sender, RoutedEventArgs e)
    {
        Vm.GizmoMode = 3;
        UpdateGizmoOverlay();
    }

    // GizmoSpace 现由工具栏 ToggleButton 经 GizmoSpaceLocal 双向绑定驱动；
    // 叠加层刷新统一走 OnVmPropertyChanged（见 GizmoSpace 分支）。

    private void OnToggleGizmoPivot(object? sender, RoutedEventArgs e)
    {
        Vm.GizmoPivotAtPivotMode = !Vm.GizmoPivotAtPivotMode;
        UpdateGizmoOverlay();
    }

    private void OnToggleCameraGizmoOverlay(object? sender, RoutedEventArgs e)
    {
        Vm.ViewportCameraGizmo = !Vm.ViewportCameraGizmo;
        ApplyViewportDisplayState();
    }

    protected override void OnClosed(EventArgs e)
    {
        _viewportTimer?.Stop();
        _viewportTimer = null;
        if (_scalingSource is not null)
        {
            _scalingSource.ScalingChanged -= OnTopLevelScalingChanged;
            _scalingSource = null;
        }
        _host.FrameAdvanced -= OnFrameAdvanced;
        _viewportPresenter = null;
        _host.PendingEditCompleted -= OnPendingEditCompleted;
        Vm.Dispose();
        base.OnClosed(e);
    }

    private void UpdateGizmoOverlay()
    {
        if (GizmoCanvas is null) return;
        if (GizmoSpaceBtn is not null)
            GizmoSpaceBtn.Content = Vm.GizmoSpace == 1 ? "L" : "W";
        if (GizmoPivotBtn is not null)
            GizmoPivotBtn.Content = Vm.Viewport.PivotMode == ViewportPivotMode.Center
                ? "C" : "P";
        if (_host.Backend != HostBackend.EngineHost || Vm.GizmoMode == 0 ||
            !Vm.HasSelection || !Vm.Viewport.Display.TransformGizmo ||
            Vm.ViewportGameView || ViewportImage is null ||
            ViewportImage.Bounds.Width < 2 || ViewportImage.Bounds.Height < 2)
        {
            HideGizmoOverlay();
            return;
        }
        try
        {
            if (!TryBuildGizmoContext(out var layout, out _, out _, out _))
            {
                HideGizmoOverlay();
                return;
            }
            GizmoOverlay?.SetLayout(layout, Vm.Viewport.Tool);
            GizmoCanvas.IsVisible = GizmoOverlay?.IsVisible == true;
            var axes = layout.Axes;
            var o = ViewportBorder.PointToScreen(ToPoint(axes.Origin));
            var x = ViewportBorder.PointToScreen(ToPoint(axes.X));
            var ringHints = new System.Text.StringBuilder();
            var axisEndHints = new System.Text.StringBuilder();
            for (int axis = 0; axis < 3; ++axis)
            {
                bool axisEndVisible = layout.IsAxisEndVisible(axis);
                axisEndHints.Append(axisEndVisible ? '1' : '0');
                if (axisEndVisible)
                {
                    var label = ViewportBorder.PointToScreen(
                        ToPoint(layout.Labels[axis]));
                    ringHints.Append($";label{axis}={label.X},{label.Y}");
                }
                if (layout.RingSamplePoints[axis].Length == 0 ||
                    !layout.IsRingSampleVisible(axis, 0))
                    continue;
                var ring = ViewportBorder.PointToScreen(
                    ToPoint(layout.RingSamplePoints[axis][0]));
                ringHints.Append($";ring{axis}={ring.X},{ring.Y}");
            }
            for (int plane = 0; plane < 3; ++plane)
            {
                if (!layout.IsPlaneHandleVisible(plane)) continue;
                var center = ViewportBorder.PointToScreen(
                    ToPoint(layout.PlaneSamplePoints[plane][0]));
                ringHints.Append($";plane{plane}={center.X},{center.Y}");
            }
            GizmoScreenHints.Text =
                $"visible;{o.X};{o.Y};{x.X};{x.Y};" +
                $"id={Vm.PrimarySelectedSceneEntityId};" +
                $"space={Vm.GizmoSpace};tool={Vm.GizmoMode};" +
                $"pivot={(Vm.Viewport.PivotMode == ViewportPivotMode.Pivot ? 1 : 0)}" +
                $";depth={(_gizmoDepthFetched ? 1 : 0)}" +
                $";axisEnds={axisEndHints}" +
                ringHints.ToString();
        }
        catch (Exception ex) when (ex is HostOperationException
                                       or HostRuntimeNotReadyException
                                       or HostRuntimeUnavailableException)
        {
            HideGizmoOverlay();
        }
    }

    private void HideGizmoOverlay()
    {
        if (GizmoCanvas is not null) GizmoCanvas.IsVisible = false;
        GizmoOverlay?.Clear();
        if (GizmoScreenHints is not null) GizmoScreenHints.Text = "";
    }

    private static Avalonia.Point ToPoint(System.Numerics.Vector2 point)
        => new(point.X, point.Y);

    private void UpdateOrientationGizmo()
    {
        if (OrientationCanvas is null) return;
        OrientationCanvas.IsVisible =
            !Vm.ViewportGameView && Vm.Viewport.Display.CameraGizmo;
        if (!OrientationCanvas.IsVisible)
        {
            if (OrientationGizmoHints is not null)
                OrientationGizmoHints.Text = "";
            return;
        }
        if (OrientationGizmoHints is not null)
            OrientationGizmoHints.Text = "visible";
        var camera = Vm.Viewport.Camera;
        const float degreesToRadians = MathF.PI / 180.0f;
        float yaw = camera.Yaw * degreesToRadians;
        float pitch = camera.Pitch * degreesToRadians;
        float fx = MathF.Cos(pitch) * MathF.Cos(yaw);
        float fy = MathF.Sin(pitch);
        float fz = MathF.Cos(pitch) * MathF.Sin(yaw);
        float rightX = -fz, rightY = 0.0f, rightZ = fx;
        float rightLength = MathF.Sqrt(rightX * rightX + rightZ * rightZ);
        if (rightLength < 0.0001f)
        {
            rightX = 1.0f; rightY = 0.0f; rightZ = 0.0f;
        }
        else
        {
            rightX /= rightLength;
            rightZ /= rightLength;
        }
        float upX = rightY * fz - rightZ * fy;
        float upY = rightZ * fx - rightX * fz;
        float upZ = rightX * fy - rightY * fx;
        _orientationXEnd = DrawOrientationAxis(OrientationXLine, 1, 0, 0,
            rightX, rightY, rightZ, upX, upY, upZ);
        _orientationYEnd = DrawOrientationAxis(OrientationYLine, 0, 1, 0,
            rightX, rightY, rightZ, upX, upY, upZ);
        _orientationZEnd = DrawOrientationAxis(OrientationZLine, 0, 0, 1,
            rightX, rightY, rightZ, upX, upY, upZ);
    }

    private static Avalonia.Point DrawOrientationAxis(Avalonia.Controls.Shapes.Line line,
        float axisX, float axisY, float axisZ,
        float rightX, float rightY, float rightZ,
        float upX, float upY, float upZ)
    {
        const double center = 34.0;
        const double length = 22.0;
        double sx = axisX * rightX + axisY * rightY + axisZ * rightZ;
        double sy = -(axisX * upX + axisY * upY + axisZ * upZ);
        var end = new Avalonia.Point(center + sx * length, center + sy * length);
        line.StartPoint = new Avalonia.Point(center, center);
        line.EndPoint = end;
        return end;
    }

    private void OnOrientationGizmoPressed(object? sender,
        Avalonia.Input.PointerPressedEventArgs e)
    {
        var p = e.GetPosition(OrientationCanvas);
        if (Distance(p, _orientationXEnd) < 14) SelectOrientationView("Right");
        else if (Distance(p, _orientationYEnd) < 14) SelectOrientationView("Top");
        else if (Distance(p, _orientationZEnd) < 14) SelectOrientationView("Front");
        else SelectOrientationView("Isometric");
        e.Handled = true;
    }

    private static double Distance(Avalonia.Point a, Avalonia.Point b)
    {
        double dx = a.X - b.X;
        double dy = a.Y - b.Y;
        return Math.Sqrt(dx * dx + dy * dy);
    }

    private void SelectOrientationView(string viewName)
    {
        if (!Enum.TryParse<ViewportStandardView>(viewName, out var view)) return;
        Vm.ApplyViewportStandardView(view);
    }
    private ulong ResolvePrimarySceneEntityId()
    {
        ulong entityId = Vm.PrimarySelectedSceneEntityId;
        if (entityId == 0) entityId = Vm.SelectedEntity?.SceneId ?? 0;
        return entityId;
    }

    private bool TryBuildGizmoContext(
        out GizmoHandleLayout layout,
        out ViewportWorldTransform primary,
        out List<GizmoTarget> targets,
        out System.Numerics.Vector3 pivot)
    {
        layout = null!;
        primary = ViewportWorldTransform.Identity;
        targets = new List<GizmoTarget>();
        pivot = System.Numerics.Vector3.Zero;
        if (ViewportImage is null ||
            ViewportImage.Bounds.Width < 2 || ViewportImage.Bounds.Height < 2 ||
            !Vm.HasSelection) return false;
        ulong entityId = ResolvePrimarySceneEntityId();
        if (entityId == 0) return false;
        if (!Vm.TryGetEntityTransformContext(entityId, out _, out primary, out _))
            return false;
        foreach (ulong selectedId in Vm.TopLevelSelectedSceneEntityIds())
        {
            if (!Vm.TryGetEntityTransformContext(selectedId, out var local,
                                                 out var world, out var parent))
                continue;
            targets.Add(new GizmoTarget(selectedId, parent, world, local));
        }
        if (targets.Count == 0) return false;
        var worlds = new List<ViewportWorldTransform>(targets.Count);
        foreach (var target in targets) worlds.Add(target.World);
        pivot = ViewportGizmoMath.AggregatePivot(
            Vm.Viewport.PivotMode, primary, worlds);
        var m = _host.GetEditorViewProjection();
        if (!GizmoHandleLayout.TryBuild(
                m, pivot, primary.Rotation,
                Vm.Viewport.CoordinateSpace, Vm.Viewport.Tool,
                ViewportImage.Bounds.Width, ViewportImage.Bounds.Height,
                out layout))
            return false;
        var imageOrigin = ViewportImage.TranslatePoint(
            new Avalonia.Point(0, 0), ViewportBorder);
        if (imageOrigin is null) return false;
        var offset = new System.Numerics.Vector2(
            (float)imageOrigin.Value.X, (float)imageOrigin.Value.Y);
        layout = layout.Translated(offset);
        ApplyGizmoDepthOcclusion(layout, m, pivot, offset);
        return true;
    }

    private void ApplyGizmoDepthOcclusion(GizmoHandleLayout layout,
                                          float[] viewProjection,
                                          System.Numerics.Vector3 pivot,
                                          System.Numerics.Vector2 imageOffset)
    {
        _gizmoDepthFetched = false;
        if (!layout.TryGetScreenBounds(out var min, out var max)) return;

        // VP8-A：gizmo 几何在 **DIP** 坐标里（Avalonia 覆盖层），深度缓冲在 **帧像素**里。
        // 两者之间的换算必须显式做，否则 150%/200% 下采样区域只覆盖左上角一小块，
        // 遮挡判定会退化成"随机可见"。
        var displayed = _viewportPresenter?.LastDisplayed;
        if (displayed is null || !(displayed.Scale > 0.0)) return;
        double scale = displayed.Scale;
        int frameWidth = displayed.Width;
        int frameHeight = displayed.Height;

        int left = Math.Max(0, (int)Math.Floor((min.X - imageOffset.X) * scale) - 16);
        int top = Math.Max(0, (int)Math.Floor((min.Y - imageOffset.Y) * scale) - 16);
        int right = Math.Min(frameWidth,
            (int)Math.Ceiling((max.X - imageOffset.X) * scale) + 16);
        int bottom = Math.Min(frameHeight,
            (int)Math.Ceiling((max.Y - imageOffset.Y) * scale) + 16);
        int width = right - left;
        int height = bottom - top;
        if (width <= 0 || height <= 0 || width > 512 || height > 512) return;
        if (_gizmoDepthScratch is null ||
            _gizmoDepthScratch.Length < width * height)
            _gizmoDepthScratch = new float[width * height];
        if (!_host.TryFetchViewportDepthRegion(
                left, top, width, height, _gizmoDepthScratch))
            return;
        if (!ViewportGizmoMath.TryGetNormalizedDepth(
                viewProjection, pivot, out double pivotDepth))
            return;
        _gizmoDepthFetched = true;
        float? DepthAt(System.Numerics.Vector2 point)
        {
            int px = (int)Math.Floor((point.X - imageOffset.X) * scale) - left;
            int py = (int)Math.Floor((point.Y - imageOffset.Y) * scale) - top;
            if (px < 0 || py < 0 || px >= width || py >= height) return null;
            return _gizmoDepthScratch[py * width + px];
        }
        layout.ApplyDepthOcclusion(DepthAt, pivotDepth, 0.0008);

    }

    private void ResolveGizmoCameraBasis()
    {
        var camera = Vm.Viewport.Camera;
        const float degreesToRadians = MathF.PI / 180.0f;
        float yaw = camera.Yaw * degreesToRadians;
        float pitch = camera.Pitch * degreesToRadians;
        float fx = MathF.Cos(pitch) * MathF.Cos(yaw);
        float fy = MathF.Sin(pitch);
        float fz = MathF.Cos(pitch) * MathF.Sin(yaw);
        float rightX = -fz;
        float rightZ = fx;
        var right = new System.Numerics.Vector3(rightX, 0.0f, rightZ);
        if (right.LengthSquared() < 0.0001f) right = System.Numerics.Vector3.UnitX;
        right = System.Numerics.Vector3.Normalize(right);
        var forward = System.Numerics.Vector3.Normalize(
            new System.Numerics.Vector3(fx, fy, fz));
        var up = System.Numerics.Vector3.Cross(right, forward);
        _gizmoCameraRight = right;
        _gizmoCameraUp = up;
        _gizmoCameraForward = forward;
    }

    private bool TryBeginGizmoDrag(Avalonia.Point p)
    {
        if (Vm.GizmoMode == 0 || !Vm.HasSelection) return false;
        if (!TryBuildGizmoContext(out var layout, out _, out var targets,
                                  out var pivot))
            return false;
        var pointer = new System.Numerics.Vector2((float)p.X, (float)p.Y);
        GizmoHandleHit? hit;
        using (FrameTelemetry.Measure("gizmo.hit"))
            hit = layout.HitTest(pointer, Vm.Viewport.Tool,
                                 ViewportGizmoMath.HitThresholdPixels);
        if (hit is null) return false;
        ulong entityId = ResolvePrimarySceneEntityId();
        if (entityId == 0) return false;
        if (!_host.BeginSceneEdit(
                $"gizmo {Vm.Viewport.Tool} {hit.Value.Kind}"))
        {
            Vm.LogToConsole("gizmo ignored: " + _host.GetLastError());
            return false;
        }
        _gizmoDragging = true;
        _gizmoTool = Vm.Viewport.Tool;
        _gizmoHandle = hit.Value.Kind;
        _gizmoAxisA = hit.Value.AxisA;
        _gizmoAxisB = hit.Value.AxisB;
        _gizmoEntityId = entityId;
        _gizmoWorldAxis = hit.Value.WorldAxisA;
        _gizmoWorldAxisB = hit.Value.WorldAxisB;
        _gizmoAxisDir = hit.Value.ScreenDirectionA;
        _gizmoAxisDirB = hit.Value.ScreenDirectionB;
        _gizmoPivot = pivot;
        _gizmoPivotScreen = layout.Axes.Origin;
        ResolveGizmoCameraBasis();
        if (_gizmoHandle == GizmoHandleKind.Center &&
            _gizmoTool == ViewportTool.Rotate)
            _gizmoWorldAxis = _gizmoCameraForward;
        _gizmoStartAngle = Math.Atan2(
            pointer.Y - _gizmoPivotScreen.Y,
            pointer.X - _gizmoPivotScreen.X);
        _gizmoStartRadius = (pointer - _gizmoPivotScreen).Length();
        _gizmoTargets.Clear();
        _gizmoTargets.AddRange(targets);
        _gizmoDragStart = p;
        _gizmoUpdateFailureLogged = false;
        Vm.ViewportInteraction.GizmoDragActive = true;
        Vm.ViewportInteraction.ActiveGizmoEntityId = entityId;
        return true;
    }

    private void UpdateGizmoDrag(Avalonia.Point p)
    {
        if (!_gizmoDragging || _gizmoTargets.Count == 0) return;
        var pointer = new System.Numerics.Vector2((float)p.X, (float)p.Y);
        var delta = new System.Numerics.Vector2(
            (float)(p.X - _gizmoDragStart.X),
            (float)(p.Y - _gizmoDragStart.Y));
        System.Numerics.Vector3 worldDelta = System.Numerics.Vector3.Zero;
        double degrees = 0.0;
        double factor = 1.0;
        if (_gizmoTool == ViewportTool.Translate)
        {
            if (_gizmoHandle == GizmoHandleKind.Plane &&
                ViewportGizmoMath.TrySolvePlaneDrag(
                    delta, _gizmoAxisDir, _gizmoAxisDirB,
                    out double unitsA, out double unitsB))
            {
                worldDelta = _gizmoWorldAxis * (float)unitsA +
                             _gizmoWorldAxisB * (float)unitsB;
            }
            else if (_gizmoHandle == GizmoHandleKind.Center)
            {
                worldDelta = _gizmoCameraRight * (delta.X /
                    (float)ViewportGizmoMath.TranslatePixelsPerUnit) +
                    _gizmoCameraUp * (-delta.Y /
                    (float)ViewportGizmoMath.TranslatePixelsPerUnit);
            }
            else
            {
                double units = ViewportGizmoMath.TranslateUnits(
                    delta, _gizmoAxisDir);
                worldDelta = _gizmoWorldAxis * (float)units;
            }
        }
        else if (_gizmoTool == ViewportTool.Rotate)
        {
            double angle = Math.Atan2(
                pointer.Y - _gizmoPivotScreen.Y,
                pointer.X - _gizmoPivotScreen.X);
            double angleDelta = angle - _gizmoStartAngle;
            while (angleDelta > Math.PI) angleDelta -= Math.PI * 2.0;
            while (angleDelta < -Math.PI) angleDelta += Math.PI * 2.0;
            degrees = angleDelta * 180.0 / Math.PI;
        }
        else if (_gizmoTool == ViewportTool.Scale)
        {
            if (_gizmoHandle == GizmoHandleKind.Center)
            {
                double radius = (pointer - _gizmoPivotScreen).Length();
                factor = Math.Max(ViewportGizmoMath.MinimumScaleFactor,
                    1.0 + (radius - _gizmoStartRadius) /
                          ViewportGizmoMath.ScalePixelsPerFactor);
            }
            else if (_gizmoHandle == GizmoHandleKind.Plane)
            {
                var bisector = System.Numerics.Vector2.Normalize(
                    _gizmoAxisDir + _gizmoAxisDirB);
                if (!float.IsFinite(bisector.X)) bisector = _gizmoAxisDir;
                factor = ViewportGizmoMath.ScaleFactor(delta, bisector);
            }
            else
            {
                factor = ViewportGizmoMath.ScaleFactor(delta, _gizmoAxisDir);
            }
        }

        var gridSnap = Vm.Viewport.GridSnap;
        if (_gizmoTool == ViewportTool.Translate && gridSnap.TranslateSnap)
        {
            worldDelta = _gizmoHandle switch
            {
                GizmoHandleKind.Plane => ViewportGizmoMath.SnapPlaneDelta(
                    _gizmoPivot, worldDelta, _gizmoWorldAxis,
                    _gizmoWorldAxisB, gridSnap.TranslateStep),
                GizmoHandleKind.Center => ViewportGizmoMath.SnapWorldDelta(
                    _gizmoPivot, worldDelta, gridSnap.TranslateStep),
                _ => ViewportGizmoMath.SnapAxisDelta(
                    _gizmoPivot, worldDelta, _gizmoWorldAxis,
                    gridSnap.TranslateStep)
            };
        }
        else if (_gizmoTool == ViewportTool.Rotate && gridSnap.RotateSnap)
        {
            degrees = ViewportGizmoMath.SnapDegrees(
                degrees, gridSnap.RotateStepDegrees);
        }
        else if (_gizmoTool == ViewportTool.Scale && gridSnap.ScaleSnap)
        {
            factor = ViewportGizmoMath.SnapScaleFactor(
                factor, gridSnap.ScaleStep);
        }

        bool anyApplied = false;
        foreach (var target in _gizmoTargets)
        {
            float[] transform = _gizmoTool switch
            {
                ViewportTool.Translate => ViewportGizmoMath.ApplyTranslateVector(
                    target.Parent, target.LocalTransform, worldDelta),
                ViewportTool.Rotate => ViewportGizmoMath.ApplyWorldRotationAroundPivot(
                    target.Parent, target.LocalTransform, target.World,
                    _gizmoPivot, _gizmoWorldAxis, degrees),
                ViewportTool.Scale when _gizmoHandle == GizmoHandleKind.Center =>
                    ViewportGizmoMath.ApplyWorldUniformScaleAroundPivot(
                        target.Parent, target.LocalTransform, target.World,
                        _gizmoPivot, factor),
                ViewportTool.Scale when _gizmoHandle == GizmoHandleKind.Plane =>
                    ViewportGizmoMath.ApplyWorldPlaneScaleAroundPivot(
                        target.Parent, target.LocalTransform, target.World,
                        _gizmoPivot, _gizmoWorldAxis, _gizmoWorldAxisB,
                        (GizmoAxis)_gizmoAxisA, (GizmoAxis)_gizmoAxisB, factor),
                ViewportTool.Scale => ViewportGizmoMath.ApplyWorldScaleAroundPivot(
                    target.Parent, target.LocalTransform, target.World,
                    _gizmoPivot, _gizmoWorldAxis, (GizmoAxis)_gizmoAxisA,
                    factor),
                _ => (float[])target.LocalTransform.Clone()
            };
            if (_host.SetEntityTransformById(target.EntityId, transform))
                anyApplied = true;
            else if (!_gizmoUpdateFailureLogged)
            {
                _gizmoUpdateFailureLogged = true;
                Vm.LogToConsole("gizmo update ignored: " + _host.GetLastError());
            }
        }
        if (anyApplied) Vm.RefreshSelectedTransform();
    }

    private void CommitGizmoDrag()
    {
        if (!_gizmoDragging) return;
        _gizmoDragging = false;
        ClearGizmoInteraction();
        _host.CommitSceneEdit();
        Vm.RefreshSelectedTransform();
        Vm.RefreshAfterGizmoCommit();
        UpdateGizmoOverlay();
    }

    private void CancelGizmoDrag()
    {
        if (!_gizmoDragging) return;
        _gizmoDragging = false;
        ClearGizmoInteraction();
        _host.CancelSceneEdit();
        Vm.RefreshSelectedTransform();
        Vm.RefreshAfterGizmoCommit();
        UpdateGizmoOverlay();
    }

    private void ClearGizmoInteraction()
    {
        Vm.ViewportInteraction.GizmoDragActive = false;
        Vm.ViewportInteraction.ActiveGizmoEntityId = 0;
        _gizmoHandle = GizmoHandleKind.None;
        _gizmoAxisA = -1;
        _gizmoAxisB = -1;
        _gizmoEntityId = 0;
        _gizmoWorldAxis = System.Numerics.Vector3.Zero;
        _gizmoWorldAxisB = System.Numerics.Vector3.Zero;
        _gizmoPivot = System.Numerics.Vector3.Zero;
        _gizmoTargets.Clear();
        _gizmoAxisDir = default;
        _gizmoAxisDirB = default;
        _gizmoTool = ViewportTool.Select;
        _gizmoStartRadius = 0.0;
        _gizmoStartAngle = 0.0;
    }

    /// <summary>
    /// HRC-3 P2 UI：production 帧消费。service 的唯一 pump 发布 FrameAdvanced 后，
    /// UI 只取回并呈现该帧，**不重跑** RuntimeTick（那会是第二个 pump）。
    /// 没有新帧时 presenter 完全短路，控件保留上一帧位图，不送空帧。
    /// </summary>
    private void OnFrameAdvanced()
    {
        if (_viewportPresenter is null || !Vm.IsOpen) return;
        try
        {
            using (FrameTelemetry.Measure("present"))
                _viewportPresenter.PresentLatestFrame(_host);
            // 左下角叠加信息：复用 presenter 的 LastDisplayed（已拒绝乱序回退帧，
            // 故 FrameId 必然是真实呈现的那一帧）。
            if (_viewportPresenter.LastDisplayed is { } shown)
                Vm.UpdateViewportStatus(shown.DisplayedFrameId, shown.Width,
                                        shown.Height, shown.NonClearPixels);
            bool restoredCameraSubmitted = false;
            if (_pendingCameraRestore && Vm.SubmitViewportCameraToHost())
            {
                _pendingCameraRestore = false;
                restoredCameraSubmitted = true;
            }
            if (!restoredCameraSubmitted) Vm.SyncViewportCameraFromHost();
            SyncViewportCameraHints();
            var receipt = _viewportPresenter.LastDisplayed;
            if (receipt is not null)
            {
                ViewportFrameStats.Text =
                    $"frame={receipt.DisplayedFrameId} nonClear={receipt.NonClearPixels} " +
                    $"{receipt.Width}x{receipt.Height}";
            }
            Vm.RefreshMeshRuntimeStatus();

            // Slice D **D-C4**：pick 结果与帧走**同一个**唯一 pump 发布点 ——
            // 不新建定时器、不在 UI 里轮询、不阻塞。
            // 传入当前已呈现帧，使 stale 结果可被显式区分（D3-C4）。
            if (Vm.TryConsumeViewportPick(_viewportPresenter.DisplayedFrameId))
                SyncHierarchySelectionFromVm();
            UpdateGizmoOverlay();
            UpdateOrientationGizmo();

            // VP8-C：把**真实**采样结果发布到诊断面。只在有样本时发布（不伪造 0），
            // 且这不是产品状态：没有任何计时值参与运行时决策。
            //
            // 为什么降低发布频率：Describe 每次要为 7 个 span 各复制 512 个样本并排序。
            // 30 fps 下持续这样做，等于让**测量面**给被它测量的进程增加可观的额外负载，
            // 那会让"测出来的数字"包含探针自身的成本。每 15 帧发布一次（≈0.5 s）既足够
            // 让 gate 读到新鲜结果，又把探针开销从每帧降到每半秒一次。
            if (ViewportPerfHints is not null &&
                (++_perfHintFrameCounter % PerfHintPublishEveryFrames == 0))
                ViewportPerfHints.Text =
                    FrameTelemetry.Describe(FrameTelemetry.RequiredSpans);

            // VP8-A：呈现几何证据面。全部取自**真实控件与真实 receipt**，
            // 不读编译期常量、不读进程 DPI。
            PublishViewportDpiHints(receipt);

            // VP8-D：长跑稳定性证据面。与性能面同一节流（每 15 帧 ≈ 0.5 s），
            // 这样探针本身的成本可以被忽略，而 gate 仍能读到新鲜计数。
            if (ViewportStabilityHints is not null &&
                (++_stabilityHintFrameCounter % PerfHintPublishEveryFrames == 0))
                PublishViewportStabilityHints(receipt);
        }
        catch (Exception ex) when (ex is HostOperationException
                                       or HostRuntimeNotReadyException
                                       or HostRuntimeUnavailableException)
        {
            // 呈现失败必须可见，且不能让异常逃出 DispatcherTimer tick。
            Vm.ReportHostFailure("present frame", ex);
        }
    }

    private static EditorHostService RequireInjectedHost()
        => throw new InvalidOperationException("MainWindow requires the composition host");
}
