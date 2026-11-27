using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Automation;
using AvaloniaEditor.Native;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8 的**共享 UI 驾驶层**：真实进程、真实窗口、真实鼠标消息。
///
/// 为什么单独抽出来：VP8-A/B/C/D 四个 gate 都要"启动真编辑器、找到真控件、
/// 发真鼠标消息"。四份拷贝会慢慢漂移（一份改了 sleep、另一份额外的 show），
/// 于是同一现象在四个 gate 里给出不同结论。唯一的驾驶层 + 每个 gate 只声明
/// 自己的断言，才能让"通过"是可比的。
///
/// 边界：本文件**只**做驾驶。不产生任何产品状态、不调用宿主私有入口、
/// 不替编辑器做决定（比如不注入选择、不预置相机以外的字段）。
/// </summary>
internal static class ViewportUiHarness
{
    public const string HostTitleFragment = "M1IMPORT-HOST";

    public static readonly TimeSpan UiTimeout = TimeSpan.FromSeconds(60);

    /// <summary>
    /// 启动真编辑器。三个状态文件全部落在 scratch 里：
    /// 相机 / 布局 / 工作区偏好互不共享，且不污染用户真实配置。
    ///
    /// <paramref name="seedStateFiles"/> = false 用于**重启**：这时
    /// `viewport_camera.json` / 布局文件是上一轮**产品自己**写下的，
    /// 再写一遍就等于把要验证的持久化内容覆盖掉（相机永远回到种子值，
    /// "重启后相机还在"就变成了假通过）。
    /// </summary>
    public static Process Launch(string editorExe, string repoRoot, string scratch,
                                 string layoutJson,
                                 IReadOnlyDictionary<string, string>? extraEnv = null,
                                 string? cameraJson = null,
                                 bool seedStateFiles = true)
    {
        var psi = new ProcessStartInfo(editorExe)
        {
            UseShellExecute = false,
            WorkingDirectory = repoRoot,
        };
        string layoutPath = Path.Combine(scratch, "layout-state.json");
        string cameraPath = Path.Combine(scratch, "viewport_camera.json");
        psi.Environment["AVALONIA_LAYOUT_STATE_PATH"] = layoutPath;
        psi.Environment["AVALONIA_VIEWPORT_CAMERA_PATH"] = cameraPath;
        psi.Environment["AVALONIA_VIEWPORT_WORKSPACE_PATH"] =
            Path.Combine(scratch, "viewport_workspace.json");
        if (extraEnv is not null)
            foreach (var pair in extraEnv) psi.Environment[pair.Key] = pair.Value;

        // 首发启动才写：上一轮关闭时编辑器自己会改写这些文件，
        // 复用"上一轮尺寸/相机"正是重启场景要验证的东西。
        if (seedStateFiles)
        {
            File.WriteAllText(layoutPath, layoutJson);
            File.WriteAllText(cameraPath,
                cameraJson ?? CameraJson(0, 0, 0, 10.0));
        }

        psi.ArgumentList.Add("--m1import-host");
        psi.ArgumentList.Add(scratch);
        return Process.Start(psi)
               ?? throw new InvalidOperationException("AvaloniaEditor did not start");
    }

    public static string LayoutJson(double width, double height)
        => "{\"Width\":" + width.ToString(System.Globalization.CultureInfo.InvariantCulture) +
           ",\"Height\":" + height.ToString(System.Globalization.CultureInfo.InvariantCulture) +
           ",\"Maximized\":false,\"HierarchyWidth\":240,\"InspectorWidth\":320," +
           "\"BottomHeight\":220,\"CompactPanel\":\"Hierarchy\"}";

    /// <summary>
    /// 写相机初始状态（真实持久化格式）。gate 用固定 yaw/pitch 让投影几何在
    /// 所有 DPI 档位上完全一致 —— 否则"跨缩放不变"就变成"跨相机不变"。
    /// </summary>
    public static string CameraJson(double focusX, double focusY, double focusZ,
                                    double distance)
    {
        var c = System.Globalization.CultureInfo.InvariantCulture;
        return string.Format(c,
            "{{\"Projection\":0,\"FocusX\":{0},\"FocusY\":{1},\"FocusZ\":{2}," +
            "\"Yaw\":45,\"Pitch\":-30,\"Distance\":{3},\"FovDegrees\":60," +
            "\"OrthoSize\":5,\"NearPlane\":0.1,\"FarPlane\":1000}}",
            focusX, focusY, focusZ, distance);
    }

    public static void CreateProjectSkeleton(string scratch)
    {
        Directory.CreateDirectory(Path.Combine(scratch, "assets", "gp01"));
        File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "manifest.json"),
            "{\"version\":1,\"assets\":[]}");
        File.WriteAllText(Path.Combine(scratch, "assets", "gp01", "Main.scene"),
            "{\"format\":\"engine.scene\",\"version\":1,\"entities\":[]}");
    }

    public static string NewScratch(string prefix)
    {
        string path = Path.Combine(Path.GetTempPath(),
            prefix + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(path);
        return path;
    }

    public static AutomationElement WaitForMainWindow(Process process, TimeSpan timeout)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            if (process.HasExited)
                throw new InvalidOperationException("AvaloniaEditor exited, exit=" +
                                                    process.ExitCode);
            foreach (AutomationElement window in TopLevelWindows())
            {
                try
                {
                    if (window.Current.ProcessId == process.Id &&
                        window.Current.Name.Contains(HostTitleFragment,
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

    public static IEnumerable<AutomationElement> TopLevelWindows()
    {
        var condition = new PropertyCondition(
            AutomationElement.ControlTypeProperty, ControlType.Window);
        var windows = AutomationElement.RootElement.FindAll(TreeScope.Children, condition);
        foreach (AutomationElement window in windows) yield return window;
    }

    /// <summary>
    /// 重新取回**同一个进程**的主窗口元素。
    ///
    /// 为什么需要它：Avalonia 关工程时会重建窗口的自动化树（视图模型整体
    /// `ResetSession` + 面板重建），先前缓存的 <see cref="AutomationElement"/>
    /// 会变成"陈旧引用" —— 对它做 <c>FindFirst</c> 会稳定返回 <c>null</c>，
    /// 于是 gate 会误报"按钮不见了"。用新的顶层窗口引用继续操作即可；
    /// 这不是产品缺陷，是 UIA 引用的生命周期问题。
    ///
    /// 找不到时返回原引用，让调用方继续（而不是抛异常把真实失败掩盖掉）。
    /// </summary>
    public static AutomationElement RefreshMainWindow(AutomationElement current,
                                                      Process process)
    {
        foreach (AutomationElement window in TopLevelWindows())
        {
            try
            {
                if (window.Current.ProcessId == process.Id &&
                    window.Current.Name.Contains(HostTitleFragment,
                                                 StringComparison.Ordinal))
                    return window;
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
            {
            }
        }
        return current;
    }

    /// <summary>
    /// **严格版**根引用刷新：找不到同一个进程的主窗口就抛出，**绝不**退回陈旧引用。
    ///
    /// 为什么需要它：<see cref="RefreshMainWindow"/> 在找不到时返回入参，调用方会
    /// 继续拿着一个可能导致 `FindFirst` 恒返回 null 的旧元素 —— 于是"窗口还在、
    /// 控件读不到"被记成了产品缺陷。性能 gate 驱动力最强（滚轮拉远、12 次轴柄点
    /// 击），最需要"刷新失败 = 立即失败"。
    ///
    /// 异常信息里带阶段名与进程号，便于把一次失败定位到具体驱动阶段。
    /// </summary>
    public static AutomationElement RefreshMainWindowStrict(AutomationElement current,
                                                            Process process,
                                                            string stage)
    {
        var seen = new List<string>();
        foreach (AutomationElement window in TopLevelWindows())
        {
            try
            {
                seen.Add(window.Current.ProcessId + ":" + window.Current.Name);
                if (window.Current.ProcessId == process.Id &&
                    window.Current.Name.Contains(HostTitleFragment,
                                                 StringComparison.Ordinal))
                    return window;
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
            {
            }
        }
        throw new InvalidOperationException(
            "UIA root refresh failed at stage '" + stage + "': process " + process.Id
            + " has no top-level '" + HostTitleFragment + "' window. Visible top-level "
            + "windows=[" + string.Join(" | ", seen) + "]");
    }

    public static void CloseProcess(ref Process? process)
    {
        if (process is null) return;
        try
        {
            if (!process.HasExited)
            {
                process.CloseMainWindow();
                if (!process.WaitForExit(10000)) process.Kill(entireProcessTree: true);
            }
        }
        catch { try { process.Kill(entireProcessTree: true); } catch { } }
        finally { process.Dispose(); process = null; }
    }

    public static void TryDelete(string path)
    {
        try { if (Directory.Exists(path)) Directory.Delete(path, true); } catch { }
    }

    // ── 控件查找 ──────────────────────────────────────────────────────

    public static AutomationElement? Find(AutomationElement root, string automationId)
    {
        try
        {
            return root.FindFirst(TreeScope.Descendants,
                new PropertyCondition(AutomationElement.AutomationIdProperty,
                                      automationId));
        }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
            return null;
        }
    }

    public static AutomationElement WaitFor(Func<AutomationElement?> probe,
                                            string what, TimeSpan? timeout = null)
    {
        var deadline = DateTime.UtcNow + (timeout ?? UiTimeout);
        while (DateTime.UtcNow < deadline)
        {
            var element = probe();
            if (element is not null) return element;
            Thread.Sleep(100);
        }
        throw new TimeoutException("timeout waiting for " + what);
    }

    public static void WaitUntil(Func<bool> condition, string what,
                                 TimeSpan? timeout = null)
    {
        var deadline = DateTime.UtcNow + (timeout ?? UiTimeout);
        while (DateTime.UtcNow < deadline)
        {
            if (condition()) return;
            Thread.Sleep(100);
        }
        throw new TimeoutException("timeout waiting for " + what);
    }

    /// <summary>
    /// 读证据面文本。TextBlock 没有 ValuePattern，退回到 Name（Avalonia 的
    /// TextBlock peer 把 Text 映射成 Name）。
    /// </summary>
    public static string ReadText(AutomationElement root, string automationId)
    {
        var element = Find(root, automationId);
        if (element is null) return "";
        try
        {
            if (element.TryGetCurrentPattern(ValuePattern.Pattern, out var value))
                return ((ValuePattern)value).Current.Value ?? "";
        }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
        }
        try { return element.Current.Name ?? ""; }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
            return "";
        }
    }

    public static AutomationElement ClickWhenEnabled(AutomationElement root,
                                                     string automationId,
                                                     int settleMs = 300)
    {
        AutomationElement element = WaitFor(() =>
        {
            var e = Find(root, automationId);
            return e is not null && e.Current.IsEnabled ? e : null;
        }, automationId + " enabled");
        ((InvokePattern)element.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(settleMs);
        return element;
    }

    public static void ToggleWhenEnabled(AutomationElement root, string automationId)
    {
        AutomationElement element = WaitFor(() =>
        {
            var e = Find(root, automationId);
            return e is not null && e.Current.IsEnabled ? e : null;
        }, automationId + " enabled");
        if (element.TryGetCurrentPattern(TogglePattern.Pattern, out var toggle))
            ((TogglePattern)toggle).Toggle();
        else
            ((InvokePattern)element.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(300);
    }

    /// <summary>
    /// 点一个工具栏按钮，并在**失败时**把该工具栏里所有按钮的真实 UIA 状态打出来。
    ///
    /// 为什么不用 <see cref="ClickWhenEnabled"/>：它超时只报"X enabled"，
    /// 无法区分"控件不在树里"（陈旧引用 / 面板被隐藏）与"控件在树里但被禁用"。
    /// 这两种原因的修法完全不同，所以失败时必须带上现场。
    /// </summary>
    public static void ClickWhenEnabledStrict(AutomationElement root,
                                              string automationId,
                                              string toolbarAutomationId,
                                              string stage,
                                              int settleMs = 300)
    {
        AutomationElement? target = null;
        var deadline = DateTime.UtcNow + UiTimeout;
        while (DateTime.UtcNow < deadline)
        {
            target = Find(root, automationId);
            if (target is not null && target.Current.IsEnabled) break;
            target = null;
            Thread.Sleep(100);
        }
        if (target is null)
            throw new InvalidOperationException(
                "toolbar button '" + automationId + "' never became clickable at stage '"
                + stage + "'; toolbar '" + toolbarAutomationId + "' state: "
                + DescribeToolbar(root, toolbarAutomationId));
        ((InvokePattern)target.GetCurrentPattern(InvokePattern.Pattern)).Invoke();
        Thread.Sleep(settleMs);
    }

    /// <summary>把一个工具栏里每个按钮的可观测状态拼成一行（失败诊断用）。</summary>
    public static string DescribeToolbar(AutomationElement root, string toolbarAutomationId)
    {
        AutomationElement? toolbar = Find(root, toolbarAutomationId);
        if (toolbar is null)
            return "toolbar itself is not in the UIA tree";
        var parts = new List<string>();
        foreach (AutomationElement element in Descendants(toolbar, ControlType.Button))
        {
            try
            {
                var b = element.Current.BoundingRectangle;
                parts.Add((element.Current.AutomationId.Length == 0
                               ? "(no id)" : element.Current.AutomationId)
                          + "[enabled=" + element.Current.IsEnabled
                          + ",offscreen=" + element.Current.IsOffscreen
                          + ",rect=" + (b.IsEmpty
                              ? "empty"
                              : (int)b.X + "," + (int)b.Y + "," + (int)b.Width + ","
                                + (int)b.Height) + "]");
            }
            catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
            {
                parts.Add("(element became unavailable)");
            }
        }
        return parts.Count == 0 ? "toolbar has no button descendants"
                                : string.Join(" ", parts);
    }

    public static IReadOnlyList<AutomationElement> HierarchyItems(AutomationElement root)
    {
        AutomationElement list = WaitFor(() => Find(root, "HierarchyList"),
            "HierarchyList");
        WaitUntil(() => Descendants(list, ControlType.ListItem).Any(),
            "hierarchy items");
        return Descendants(list, ControlType.ListItem).ToList();
    }

    public static void SelectHierarchyItem(AutomationElement root, int index)
    {
        var item = HierarchyItems(root)[index];
        ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern))
            .Select();
        Thread.Sleep(300);
    }

    /// <summary>
    /// 层级每一行显示出来的**实体名**（与 <see cref="HierarchyItems"/> 同序）。
    ///
    /// 为什么需要名字：行**索引**不是实体标识。撤销会把实体表重建，行的先后顺序
    /// 因此会变（实测同一份场景里 (8,8) 那个实体先在 row1、几步之后变成 row0），
    /// 于是"row0 的位移"这种断言会把两个实体比错。名字是产品自己显示出来的
    /// 数据，跨重建稳定。
    /// </summary>
    public static IReadOnlyList<string> HierarchyRowNames(AutomationElement root)
    {
        var names = new List<string>();
        foreach (var item in HierarchyItems(root))
        {
            string name = "";
            foreach (var text in Descendants(item, ControlType.Text))
            {
                string candidate = (text.Current.Name ?? "").Trim();
                if (candidate.Length == 0) continue;
                name = candidate;
                break;
            }
            names.Add(name);
        }
        return names;
    }

    /// <summary>按实体名找到层级行号；找不到返回 -1。</summary>
    public static int HierarchyIndexOfName(AutomationElement root, string entityName)
    {
        var names = HierarchyRowNames(root);
        for (int i = 0; i < names.Count; ++i)
            if (names[i] == entityName) return i;
        return -1;
    }

    public static IEnumerable<AutomationElement> Descendants(AutomationElement root,
                                                             ControlType type)
    {
        var condition = new PropertyCondition(
            AutomationElement.ControlTypeProperty, type);
        AutomationElementCollection found;
        try { found = root.FindAll(TreeScope.Descendants, condition); }
        catch (Exception ex) when (ex is ElementNotAvailableException or COMException)
        {
            yield break;
        }
        foreach (AutomationElement element in found) yield return element;
    }

    // ── 窗口与鼠标 ────────────────────────────────────────────────────

    public const int SwRestore = 9;
    public const uint SwpNoSize = 0x0001;
    public const uint SwpNoMove = 0x0002;
    public const uint SwpNoZOrder = 0x0004;
    public const uint SwpNoActivate = 0x0010;

    public static IntPtr Handle(AutomationElement window)
        => new(window.Current.NativeWindowHandle);

    public static void BringToFront(IntPtr hwnd)
    {
        ShowWindow(hwnd, SwRestore);
        _ = SetForegroundWindow(hwnd);
        Thread.Sleep(300);
    }

    /// <summary>
    /// 把窗口挪到屏幕左上角 (0,0)，不改尺寸。
    /// DPI 提高后同一个 DIP 位置对应更大的物理坐标；窗口若留在原处，视口下半部分
    /// 会被推出屏幕，真实鼠标就不再落在这块可视区上。
    /// </summary>
    public static void MoveWindowToOrigin(IntPtr hwnd)
    {
        SetWindowPos(hwnd, IntPtr.Zero, 0, 0, 0, 0,
                     SwpNoSize | SwpNoZOrder | SwpNoActivate);
    }

    /// <summary>
    /// 调整窗口物理像素尺寸并把它放到屏幕左上角 (0,0)。
    /// 注意：DPI 变化时**不要**用这个来"保持 DIP 尺寸" —— 操作系统与 Avalonia
    /// 在 WM_DPICHANGED 上已经把窗口缩放到新的 DIP↔物理比例，强行改物理像素
    /// 会把 DIP 布局尺寸也改掉（那正是 VP8-A 要证明不变量的东西）。
    /// </summary>
    public static void ResizeWindow(IntPtr hwnd, int widthPixels, int heightPixels)
    {
        SetWindowPos(hwnd, IntPtr.Zero, 0, 0, widthPixels, heightPixels,
                     SwpNoZOrder | SwpNoActivate);
    }

    public const uint WmMouseMove = 0x0200;
    public const uint WmLeftButtonDown = 0x0201;
    public const uint WmLeftButtonUp = 0x0202;

    /// <summary>
    /// 把**屏幕物理像素**换成本窗口的**客户区物理像素**。
    ///
    /// 做法：先把**本线程**切到 PER_MONITOR_AWARE_V2，再取窗口客户区原点的
    /// **物理**屏幕坐标做差。不使用 `ScreenToClient`：它对 DPI 不感知的调用线程
    /// 返回的是**虚拟化**坐标（会被 96/dpi 缩过一次），于是 125% 下点击整体
    /// 外扩 1.25 倍 —— gate 会把"自己发错了坐标"误判成产品缺陷。
    /// </summary>
    private static NativePoint ScreenToClientPhysical(IntPtr hwnd, double screenX,
                                                      double screenY)
    {
        var previous = SetThreadDpiAwarenessContext(DpiAwarenessPerMonitorV2);
        try
        {
            var origin = new NativePoint { X = 0, Y = 0 };
            ClientToScreen(hwnd, ref origin);
            return new NativePoint
            {
                X = (int)Math.Round(screenX) - origin.X,
                Y = (int)Math.Round(screenY) - origin.Y,
            };
        }
        finally
        {
            if (previous != IntPtr.Zero) SetThreadDpiAwarenessContext(previous);
        }
    }

    /// <summary>发一条真实鼠标消息。坐标是**屏幕物理像素**（与 PointToScreen 同源）。</summary>
    public static void SendMouse(IntPtr hwnd, uint message, double screenX,
                                 double screenY, bool leftDown)
    {
        var point = ScreenToClientPhysical(hwnd, screenX, screenY);
        IntPtr lParam = (IntPtr)((point.Y << 16) | (point.X & 0xFFFF));
        SendMessage(hwnd, message, (IntPtr)(leftDown ? 1 : 0), lParam);
    }

    public static void ClickAt(IntPtr hwnd, double screenX, double screenY)
    {
        SendMouse(hwnd, WmMouseMove, screenX, screenY, false);
        Thread.Sleep(60);
        SendMouse(hwnd, WmLeftButtonDown, screenX, screenY, true);
        Thread.Sleep(60);
        SendMouse(hwnd, WmLeftButtonUp, screenX, screenY, false);
    }

    /// <summary>
    /// **真实**鼠标点击：把系统光标移到目标位置，再由操作系统的输入栈发出按键。
    ///
    /// 为什么 VP8-A 必须用它：`SendMessage(WM_MOUSEMOVE)` 的 lParam 坐标空间
    /// 取决于接收方的 DPI 感知实现，一旦这条路径在缩放下的解释与真实输入不同，
    /// gate 就会把"自己发错坐标"当成产品缺陷（反之亦然）。真实光标走的是系统
    /// 输入路径，坐标空间没有任何歧义 —— 用户在 125% 下点到这里，就是这条路径。
    ///
    /// 注意：`SetCursorPos` / `mouse_event` 对 **DPI 不感知的调用线程**是虚拟化的
    /// （会把传入坐标按 96/dpi 再缩一次）。所以这里必须先把本线程切到
    /// PER_MONITOR_AWARE_V2，否则 125% 下点击会整体外扩 1.25 倍 —— 同样是
    /// "gate 自己发错坐标"，而不是产品缺陷。
    /// </summary>
    public static void RealClickAt(IntPtr hwnd, double screenX, double screenY)
    {
        _ = SetForegroundWindow(hwnd);
        Thread.Sleep(80);
        WithPhysicalCursorContext(() =>
        {
            SetCursorPos((int)Math.Round(screenX), (int)Math.Round(screenY));
            Thread.Sleep(120);
            MouseEvent(MouseEventLeftDown, 0, 0, 0, UIntPtr.Zero);
            Thread.Sleep(70);
            MouseEvent(MouseEventLeftUp, 0, 0, 0, UIntPtr.Zero);
        });
    }

    /// <summary>真实输入栈里的三种按键（与用户按下的那个物理按钮一一对应）。</summary>
    public enum RealButton { Left, Right, Middle }

    /// <summary>
    /// **真实**鼠标拖拽（按下 → 插值移动 → 抬起），全程真实系统光标。
    ///
    /// 用于 marquee（区域 pick）：overlay 只有在"左键按下 + 移动超过 16 DIP"之后
    /// 才会进入 region 模式，所以这里必须真的移动，不能只发 down/up。
    /// </summary>
    public static void RealDragFromTo(IntPtr hwnd, double x0, double y0,
                                      double x1, double y1, int steps = 4)
        => RealDragWithButton(hwnd, x0, y0, x1, y1, RealButton.Left, steps);

    /// <summary>
    /// 指定按钮的真实拖拽。右键拖拽走相机 orbit/fly，中键拖拽走 pan ——
    /// 这两个都必须用**真实按钮**，不能退化成 WM_* 消息：产品的相机输入
    /// 只认 pointer 事件里的按键状态。
    /// </summary>
    public static void RealDragWithButton(IntPtr hwnd, double x0, double y0,
                                          double x1, double y1,
                                          RealButton button, int steps = 4)
    {
        (uint down, uint up) = button switch
        {
            RealButton.Right => (MouseEventRightDown, MouseEventRightUp),
            RealButton.Middle => (MouseEventMiddleDown, MouseEventMiddleUp),
            _ => (MouseEventLeftDown, MouseEventLeftUp),
        };
        _ = SetForegroundWindow(hwnd);
        Thread.Sleep(60);
        WithPhysicalCursorContext(() =>
        {
            SetCursorPos((int)Math.Round(x0), (int)Math.Round(y0));
            Thread.Sleep(90);
            MouseEvent(down, 0, 0, 0, UIntPtr.Zero);
            Thread.Sleep(60);
            for (int i = 1; i <= steps; ++i)
            {
                double t = (double)i / steps;
                SetCursorPos((int)Math.Round(x0 + (x1 - x0) * t),
                             (int)Math.Round(y0 + (y1 - y0) * t));
                Thread.Sleep(45);
            }
            MouseEvent(up, 0, 0, 0, UIntPtr.Zero);
        });
    }

    /// <summary>
    /// **真实**中键拖拽（pan）。单列一个入口，是因为 pan 的断言读的是
    /// focus 点而不是 yaw/pitch —— 用错按钮会得到"相机没动"的假失败。
    /// </summary>
    public static void RealPanFromTo(IntPtr hwnd, double x0, double y0,
                                     double x1, double y1, int steps = 4)
        => RealDragWithButton(hwnd, x0, y0, x1, y1, RealButton.Middle, steps);

    /// <summary>
    /// **真实**滚轮。`mouse_event(MOUSEEVENTF_WHEEL)` 走的和用户滚轮完全相同的
    /// 系统输入路径；`WM_MOUSEWHEEL` 的 lParam 编码（屏幕坐标 + 高字位 delta）
    /// 手写很容易把"gate 发错"变成"产品没收缩"。
    /// </summary>
    public static void RealWheelAt(IntPtr hwnd, double screenX, double screenY,
                                   int notches)
    {
        _ = SetForegroundWindow(hwnd);
        Thread.Sleep(80);
        WithPhysicalCursorContext(() =>
        {
            SetCursorPos((int)Math.Round(screenX), (int)Math.Round(screenY));
            Thread.Sleep(120);
            // 1 notch = WHEEL_DELTA(120)。负值 = 向后滚（相机拉远）。
            MouseEvent(MouseEventWheel, 0, 0,
                       unchecked((uint)(notches * 120)), UIntPtr.Zero);
            Thread.Sleep(160);
        });
    }

    /// <summary>
    /// **真实**取消一次拖拽：按下 → 移动 → 按 Escape → 抬起。
    ///
    /// Escape 必须在这条路径上发：产品的取消逻辑在 viewport 的 KeyDown 里，
    /// 而 viewport 的键盘焦点正是真实点击给它的。只按一次 Escape 就抬起，
    /// 断言的是"取消后的场景值"（不是"按键被消化了"）。
    /// </summary>
    public static void RealCancelDrag(IntPtr hwnd, double x0, double y0,
                                      double x1, double y1, int steps = 3)
    {
        _ = SetForegroundWindow(hwnd);
        Thread.Sleep(60);
        WithPhysicalCursorContext(() =>
        {
            SetCursorPos((int)Math.Round(x0), (int)Math.Round(y0));
            Thread.Sleep(90);
            MouseEvent(MouseEventLeftDown, 0, 0, 0, UIntPtr.Zero);
            Thread.Sleep(60);
            for (int i = 1; i <= steps; ++i)
            {
                double t = (double)i / steps;
                SetCursorPos((int)Math.Round(x0 + (x1 - x0) * t),
                             (int)Math.Round(y0 + (y1 - y0) * t));
                Thread.Sleep(45);
            }
            Thread.Sleep(80);
            keybd_event(VkEscape, 0, 0, UIntPtr.Zero);
            Thread.Sleep(40);
            keybd_event(VkEscape, 0, KeyEventKeyUp, UIntPtr.Zero);
            Thread.Sleep(120);
            MouseEvent(MouseEventLeftUp, 0, 0, 0, UIntPtr.Zero);
        });
    }

    /// <summary>
    /// **真实**按键（可选 Shift / Ctrl 修饰）。所有编辑/取景快捷键都必须走
    /// 系统输入栈：`OnWindowKeyDown` 与 `OnViewportKeyDown` 是两条真实路径，
    /// 直接调用路由事件会把"焦点/输入在哪"这个前提整个跳过。
    /// </summary>
    public static void PressKey(IntPtr hwnd, byte virtualKey,
                                bool shift = false, bool control = false)
    {
        _ = SetForegroundWindow(hwnd);
        Thread.Sleep(120);
        if (control) keybd_event(VkControl, 0, 0, UIntPtr.Zero);
        if (shift) keybd_event(VkShift, 0, 0, UIntPtr.Zero);
        Thread.Sleep(50);
        keybd_event(virtualKey, 0, 0, UIntPtr.Zero);
        Thread.Sleep(50);
        keybd_event(virtualKey, 0, KeyEventKeyUp, UIntPtr.Zero);
        if (shift) keybd_event(VkShift, 0, KeyEventKeyUp, UIntPtr.Zero);
        if (control) keybd_event(VkControl, 0, KeyEventKeyUp, UIntPtr.Zero);
        Thread.Sleep(250);
    }

    /// <summary>
    /// 这次点击是否被产品登记成一次**点选**请求。两个条件必须同时成立：
    ///
    ///   (a) `outcome=mapped` —— 请求真的被提交了。指针落在显示帧之外、几何不合法
    ///       时产品只发布拒绝原因，**不**提交请求（也正确地不改选择）。
    ///   (b) `ptScr` 与本 gate 发出的真实屏幕点一致 —— 这条证据属于**这一次**点击，
    ///       而不是证据面上残留的上一次结果。
    ///
    /// 为什么必须这样判：`ViewportPickHints` 是一块**保留**文本，读一次"有 outcome"
    /// 只能证明"历史上有过一次 pick"。把残留的 `mapped` 当成"这一次点中了"，
    /// 就会在连续点击时把上一次的选中计数读成本次命中 —— 实测 VP8-A 在 150 %
    /// 档位上因此把命中边界读成 170 dip（参考值 42.5 dip）。
    /// </summary>
    public static bool IsPointPickRegisteredAt(string hints, double screenX,
                                              double screenY, double tolerance = 2.0)
        => Field(hints, "outcome") == "mapped"
           && IsPointerRecordedAt(hints, screenX, screenY, tolerance);

    /// <summary>
    /// 证据面记录的指针屏幕坐标是否就是 gate 发出的那一个点（属于**这一次**点击，
    /// 而不是上一次残留的结果）。
    /// </summary>
    public static bool IsPointerRecordedAt(string hints, double screenX,
                                           double screenY, double tolerance = 2.0)
    {
        string field = Field(hints, "ptScr");
        string[] parts = field.Split(',');
        if (parts.Length != 2) return false;
        var c = System.Globalization.CultureInfo.InvariantCulture;
        if (!double.TryParse(parts[0], NumberStyles.Float, c, out double x) ||
            !double.TryParse(parts[1], NumberStyles.Float, c, out double y))
            return false;
        return Math.Abs(x - screenX) <= tolerance && Math.Abs(y - screenY) <= tolerance;
    }

    /// <summary>
    /// 真实点击一次，并等到**这一次**点击被登记为点选请求、且结果已被消费。
    ///
    /// 为什么允许重试：产品在一个在途请求未取回时会正确拒绝新请求
    /// （`pick ignored: request ... is still awaiting its frame result`）。
    /// gate 遇到那种情况像用户一样再点一次，而不是把"busy"读成"没命中"。
    ///
    /// 返回 <c>false</c> 表示产品明确没有提交请求（例如指针落在显示帧之外）。
    /// 此时选择**不该**变化，调用方必须据此判"未命中"，不能读旧的计数。
    /// </summary>
    public static bool RealClickAsPointPick(AutomationElement root, IntPtr hwnd,
                                            double screenX, double screenY,
                                            out string hints, int attempts = 3)
    {
        hints = "";
        for (int attempt = 0; attempt < attempts; ++attempt)
        {
            ulong frameAtClick = CurrentFrameId(root);
            RealClickAt(hwnd, screenX, screenY);
            var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(4);
            while (DateTime.UtcNow < deadline)
            {
                string text = ReadText(root, "ViewportPickHints");
                // `frame` 是产品在**请求时**使用的那一帧（mapper 的输入）。
                // 与点击前的帧号比较，可以把"同一个点上连点两次"这种
                // 证据面文本完全相同的情况也区分开。
                if (ulong.TryParse(Field(text, "frame"), out ulong requestFrame)
                    && requestFrame >= frameAtClick
                    && IsPointPickRegisteredAt(text, screenX, screenY))
                {
                    hints = text;
                    WaitForPickConsumed(root, frameAtClick);
                    return true;
                }
                if (Field(text, "outcome") is "outside-frame" or "no-frame"
                        or "no-geometry" or "geometry-mismatch"
                        or "invalid-coordinate"
                    && IsPointerRecordedAt(text, screenX, screenY)
                    && (!ulong.TryParse(Field(text, "frame"), out ulong rejectedFrame)
                        || rejectedFrame >= frameAtClick))
                    return false;
                Thread.Sleep(80);
            }
        }
        return false;
    }

    /// <summary>
    /// 等 pick 结果真的被消费：`TryConsumeViewportPick` 只在**呈现帧**的 pump 里
    /// 执行，所以"点击时的帧号之后至少两帧"是它一定已经跑过的最小判据。
    /// </summary>
    public static void WaitForPickConsumed(AutomationElement root, ulong frameAtClick,
                                           TimeSpan? timeout = null)
        => WaitUntil(() => CurrentFrameId(root) > frameAtClick + 1,
            "the pick result is consumed on a later presented frame", timeout);

    /// <summary>**真实**鼠标悬停（只移动系统光标，不按键）。</summary>
    public static void RealHoverAt(double screenX, double screenY)
    {
        WithPhysicalCursorContext(() =>
        {
            SetCursorPos((int)Math.Round(screenX), (int)Math.Round(screenY));
            Thread.Sleep(120);
        });
    }

    /// <summary>保存/恢复用户真实光标位置，gate 结束时不把鼠标丢在窗口上。</summary>
    public static NativePoint GetCursorPosition()
    {
        var previous = SetThreadDpiAwarenessContext(DpiAwarenessPerMonitorV2);
        try
        {
            _ = GetCursorPos(out var point);
            return point;
        }
        finally
        {
            if (previous != IntPtr.Zero) SetThreadDpiAwarenessContext(previous);
        }
    }

    public static void SetCursorPosition(int x, int y)
    {
        var previous = SetThreadDpiAwarenessContext(DpiAwarenessPerMonitorV2);
        try { _ = SetCursorPos(x, y); }
        finally
        {
            if (previous != IntPtr.Zero) SetThreadDpiAwarenessContext(previous);
        }
    }

    private static void WithPhysicalCursorContext(Action action)
    {
        var previous = SetThreadDpiAwarenessContext(DpiAwarenessPerMonitorV2);
        try { action(); }
        finally
        {
            if (previous != IntPtr.Zero) SetThreadDpiAwarenessContext(previous);
        }
    }

    private const uint MouseEventLeftDown = 0x0002;
    private const uint MouseEventLeftUp = 0x0004;
    private const uint MouseEventRightDown = 0x0008;
    private const uint MouseEventRightUp = 0x0010;
    private const uint MouseEventMiddleDown = 0x0020;
    private const uint MouseEventMiddleUp = 0x0040;
    private const uint MouseEventWheel = 0x0800;

    // ── 真实键盘（VP9 的编辑/取景快捷键证据）──────────────────────────
    public const byte VkEscape = 0x1B;
    public const byte VkDelete = 0x2E;
    public const byte VkHome = 0x24;
    public const byte VkEnter = 0x0D;
    public const byte VkF = 0x46;
    public const byte VkP = 0x50;
    public const byte VkA = 0x41;
    public const byte VkY = 0x59;
    public const byte VkZ = 0x5A;
    private const byte VkShift = 0x10;
    private const byte VkControl = 0x11;
    private const uint KeyEventKeyUp = 0x0002;

    [DllImport("user32.dll")]
    private static extern void keybd_event(byte key, byte scan, uint flags,
                                           UIntPtr extraInfo);

    [DllImport("user32.dll")]
    private static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")]
    private static extern bool GetCursorPos(out NativePoint point);
    [DllImport("user32.dll", EntryPoint = "mouse_event")]
    private static extern void MouseEvent(uint flags, uint dx, uint dy,
                                          uint data, UIntPtr extraInfo);

    public static void HoverAt(IntPtr hwnd, double screenX, double screenY)
    {
        SendMouse(hwnd, WmMouseMove, screenX, screenY, false);
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct NativePoint { public int X; public int Y; }

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(IntPtr handle, int command);
    [DllImport("user32.dll")]
    private static extern bool SetForegroundWindow(IntPtr handle);
    [DllImport("user32.dll")]
    private static extern bool SetWindowPos(IntPtr hwnd, IntPtr insertAfter,
                                            int x, int y, int cx, int cy,
                                            uint flags);
    [DllImport("user32.dll")]
    private static extern bool ScreenToClient(IntPtr hwnd, ref NativePoint point);
    [DllImport("user32.dll")]
    private static extern bool ClientToScreen(IntPtr hwnd, ref NativePoint point);
    [DllImport("user32.dll")]
    private static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")]
    private static extern IntPtr SendMessage(IntPtr hwnd, uint message,
                                             IntPtr wParam, IntPtr lParam);

    /// <summary>DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2（Win10 1803+）。</summary>
    private static readonly IntPtr DpiAwarenessPerMonitorV2 = new(-4);

    // ── 仓储路径 ─────────────────────────────────────────────────────

    public static string LocateRepoRoot()
    {
        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        for (; dir is not null; dir = dir.Parent)
            if (File.Exists(Path.Combine(dir.FullName,
                    "editor_avalonia", "AvaloniaEditor.csproj")))
                return dir.FullName;
        throw new InvalidOperationException("repo root not found");
    }

    /// <summary>`B6UI_CONFIG=Debug|Release` 选择被测 exe（与既有 gate 同一约定）。</summary>
    public static string LocateEditorExe(string repo)
    {
        string config = Environment.GetEnvironmentVariable("B6UI_CONFIG") ?? "Debug";
        string candidate = Path.Combine(repo, "editor_avalonia", "bin", config,
            "net9.0", "AvaloniaEditor.exe");
        if (File.Exists(candidate)) return candidate;
        throw new FileNotFoundException("AvaloniaEditor.exe not found", candidate);
    }

    public static string ActiveConfig
        => Environment.GetEnvironmentVariable("B6UI_CONFIG") ?? "Debug";

    /// <summary>
    /// 指定配置的编辑器 exe（VP8-C/D 需要"同一台机器上 Debug 与 Release 各跑一次"，
    /// 所以不能只靠 B6UI_CONFIG，必须能显式指定另一配置）。
    /// </summary>
    public static string LocateEditorExeFor(string repo, string config)
    {
        string candidate = Path.Combine(repo, "editor_avalonia", "bin", config,
            "net9.0", "AvaloniaEditor.exe");
        if (File.Exists(candidate)) return candidate;
        throw new FileNotFoundException(
            "AvaloniaEditor.exe not found for configuration '" + config + "'", candidate);
    }

    // ── 证据面解析 ────────────────────────────────────────────────────

    /// <summary>`k=v;k=v` 形式的证据面取字段。缺字段返回 ""（调用方据此失败）。</summary>
    public static string Field(string hints, string name)
    {
        string prefix = name + "=";
        var part = (hints ?? "").Split(';').FirstOrDefault(p =>
            p.StartsWith(prefix, StringComparison.Ordinal));
        return part is null ? "" : part[prefix.Length..];
    }

    public static double Number(string hints, string name, double fallback = double.NaN)
    {
        string field = Field(hints, name);
        if (double.TryParse(field, System.Globalization.NumberStyles.Float,
                            System.Globalization.CultureInfo.InvariantCulture,
                            out double value))
            return value;
        return fallback;
    }

    /// <summary>`v=WxH` 形式取两个数。</summary>
    public static (double Width, double Height) Pair(string hints, string name)
    {
        string field = Field(hints, name);
        if (string.IsNullOrEmpty(field)) return (double.NaN, double.NaN);
        string[] parts = field.Split('x');
        if (parts.Length != 2) return (double.NaN, double.NaN);
        return (Number("v=" + parts[0], "v"), Number("v=" + parts[1], "v"));
    }

    /// <summary>`k=x,y` 形式取屏幕点。</summary>
    public static (double X, double Y) ScreenPoint(string hints, string name)
    {
        string field = Field(hints, name);
        if (string.IsNullOrEmpty(field)) return (double.NaN, double.NaN);
        string[] parts = field.Split(',');
        if (parts.Length != 2) return (double.NaN, double.NaN);
        return (Number("v=" + parts[0], "v"), Number("v=" + parts[1], "v"));
    }

    // ── 视口内容驾驶（VP8-C/D 共用；全部走真实控件与真实 ABI）───────────

    /// <summary>`ViewportFrameStats` = `frame=N nonClear=N WxH` → frame id。</summary>
    public static ulong CurrentFrameId(AutomationElement root)
    {
        string stats = ReadText(root, "ViewportFrameStats");
        string[] parts = stats.Split(' ');
        if (parts.Length == 0) return 0;
        string first = parts[0];
        return first.StartsWith("frame=", StringComparison.Ordinal)
               && ulong.TryParse(first["frame=".Length..], out ulong value) ? value : 0;
    }

    /// <summary>等视口真的画了东西（非 clear 像素达到下限）。</summary>
    public static void WaitForNonClear(AutomationElement root, int minimum)
    {
        WaitUntil(() =>
        {
            string stats = ReadText(root, "ViewportFrameStats");
            int index = stats.IndexOf("nonClear=", StringComparison.Ordinal);
            if (index < 0) return false;
            string value = stats[(index + "nonClear=".Length)..];
            int end = value.IndexOf(' ');
            if (end >= 0) value = value[..end];
            return int.TryParse(value, out int pixels) && pixels >= minimum;
        }, $"viewport nonClear >= {minimum}");
    }

    /// <summary>把底部 TabControl 切到指定页（Console / Asset Browser / Viewport …）。</summary>
    public static bool SelectBottomTab(AutomationElement root, string name)
    {
        var tab = Descendants(root, ControlType.TabItem)
            .FirstOrDefault(t => t.Current.Name == name);
        if (tab is null) return false;
        ((SelectionItemPattern)tab.GetCurrentPattern(
            SelectionItemPattern.Pattern)).Select();
        Thread.Sleep(250);
        return true;
    }

    /// <summary>
    /// **严格版**页签切换：找不到页签、或选中后没有真的变成选中，都抛出。
    ///
    /// 为什么不能沿用返回 bool 的版本：忽略 <c>false</c> 之后，后续按 AutomationId
    /// 找的控件（`SelectionOutlineCheck` 等只存在于该页签里）必然找不到，于是
    /// "页签没切过去"会被报成"控件不存在"——那是一条假证据。异常里带页签名与
    /// 当前已有的页签名，便于区分"页签没了"和"选中没生效"。
    /// </summary>
    public static void SelectBottomTabStrict(AutomationElement root, string name,
                                             string stage)
    {
        var names = Descendants(root, ControlType.TabItem)
            .Select(t => t.Current.Name).ToList();
        var tab = Descendants(root, ControlType.TabItem)
            .FirstOrDefault(t => t.Current.Name == name);
        if (tab is null)
            throw new InvalidOperationException(
                "bottom tab '" + name + "' is not in the UIA tree at stage '" + stage
                + "'; available tabs=[" + string.Join("|", names) + "]");
        ((SelectionItemPattern)tab.GetCurrentPattern(
            SelectionItemPattern.Pattern)).Select();
        var deadline = DateTime.UtcNow + TimeSpan.FromSeconds(10);
        while (DateTime.UtcNow < deadline)
        {
            var pattern = (SelectionItemPattern)tab.GetCurrentPattern(
                SelectionItemPattern.Pattern);
            if (pattern.Current.IsSelected) return;
            Thread.Sleep(80);
        }
        throw new InvalidOperationException(
            "bottom tab '" + name + "' did not become selected at stage '" + stage
            + "'; available tabs=[" + string.Join("|", names) + "]");
    }

    /// <summary>Compact 布局下切面板；Standard/Wide 下是 no-op。</summary>
    public static void EnsureAssetsPanel(AutomationElement root)
    {
        if (ReadText(root, "LayoutModeBadge").Contains("Compact", StringComparison.Ordinal))
        {
            ClickWhenEnabled(root, "CompactAssetsBtn", settleMs: 500);
            return;
        }
        SelectBottomTab(root, "Asset Browser");
    }

    public static void EnsureHierarchyPanel(AutomationElement root)
    {
        if (ReadText(root, "LayoutModeBadge").Contains("Compact", StringComparison.Ordinal))
            ClickWhenEnabled(root, "CompactHierarchyBtn", settleMs: 500);
    }

    /// <summary>
    /// 通过**真实 Asset Browser 流程**把一个网格放进场景（没有测试旁路）。
    /// 返回后层级里至少多了一行。
    /// </summary>
    public static void AddFirstMeshToScene(AutomationElement root)
    {
        int before = SafeHierarchyCount(root);
        EnsureAssetsPanel(root);
        AutomationElement list = WaitFor(() => Find(root, "AssetList"), "AssetList");
        WaitUntil(() => Descendants(list, ControlType.ListItem)
                .Any(i => i.Current.Name.Contains(".mesh", StringComparison.OrdinalIgnoreCase)),
            "mesh asset row");
        var item = Descendants(list, ControlType.ListItem)
            .First(i => i.Current.Name.Contains(".mesh", StringComparison.OrdinalIgnoreCase));
        SelectAssetRow(root, item);
        ClickWhenEnabled(root, "AddMeshToSceneBtn");
        EnsureHierarchyPanel(root);
        WaitUntil(() => SafeHierarchyCount(root) > before,
            "the added mesh appears in the hierarchy");
    }

    /// <summary>
    /// 选中资产行，并**确认产品真的接受了这个选择**（`Add Mesh to Scene` 变为可用）。
    ///
    /// 为什么不能只 Select 一次：添加网格之后，编辑器的待定选择意图会把焦点转到
    /// 新实体，资产选择被清掉；而 UIA 的 ListBox 行仍报告"已选中"，于是同一行
    /// 的第二次 `Select()` 是**无变化**操作 —— 看起来点了，产品状态没变，按钮
    /// 保持禁用。gate 会把"驱动方式无效"误判成"产品拒绝添加第二个网格"。
    ///
    /// 做法：先显式取消选中（若支持），再 Select；不满足则重复。仍不满足时用
    /// 真实鼠标点这一行 —— 用户在同样状态下也是这么做的。
    /// </summary>
    private static void SelectAssetRow(AutomationElement root, AutomationElement item)
    {
        var buttonProbe = () =>
        {
            var button = Find(root, "AddMeshToSceneBtn");
            return button is not null && button.Current.IsEnabled;
        };

        for (int attempt = 0; attempt < 3; ++attempt)
        {
            try
            {
                ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern))
                    .RemoveFromSelection();
            }
            catch (Exception ex) when (ex is InvalidOperationException or COMException
                                       or ElementNotAvailableException)
            {
                // 单选的 ListBox 可能不支持 RemoveFromSelection；下面的 Select 仍然有效。
            }
            Thread.Sleep(120);
            try
            {
                ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern))
                    .Select();
            }
            catch (Exception ex) when (ex is InvalidOperationException or COMException
                                       or ElementNotAvailableException)
            {
            }
            for (int i = 0; i < 20; ++i)
            {
                if (buttonProbe()) return;
                Thread.Sleep(100);
            }
        }

        var bounds = item.Current.BoundingRectangle;
        if (!bounds.IsEmpty)
        {
            RealClickAt(Handle(root), bounds.X + bounds.Width / 2,
                        bounds.Y + bounds.Height / 2);
            for (int i = 0; i < 20; ++i)
            {
                if (buttonProbe()) return;
                Thread.Sleep(100);
            }
        }

        throw new TimeoutException(
            "the asset row could not be selected through the real Asset Browser flow "
            + "(Add Mesh to Scene stayed disabled)");
    }

    private static int SafeHierarchyCount(AutomationElement root)
    {
        var list = Find(root, "HierarchyList");
        if (list is null) return 0;
        return Descendants(list, ControlType.ListItem).Count();
    }

    /// <summary>
    /// 用真实 session ABI 导入一个网格（与既有 gate 同一路径，不新增旁路）。
    /// 调用方负责先写好 `.obj` / `.mtl` —— 编辑器启动时才读资产表，所以导入必须
    /// 发生在**启动之前**。
    /// </summary>
    public static void ImportMeshAsset(string scratch, string relativeObjPath)
    {
        _ = EditorBridgeApi.EditorBridge_RegisterMainThread();
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        if (session == IntPtr.Zero)
            throw new InvalidOperationException("EditorSession_Create failed");
        try
        {
            if (!EditorBridgeApi.EditorSession_OpenProjectRooted(session, scratch,
                    "assets/gp01/manifest.json", "assets/gp01/Main.scene"))
                throw new InvalidOperationException("could not open the scratch project");
            int index = EditorBridgeApi.EditorSession_ImportAsset(session, relativeObjPath, 2);
            if (index < 0) throw new InvalidOperationException("mesh import returned " + index);
            if (!EditorBridgeApi.EditorSession_SaveProject(session))
                throw new InvalidOperationException("could not save the imported mesh");
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    /// <summary>
    /// 一个**斜置**单位方片（与 VP4/VP6/VP8-A gate 同一形状）：屏幕上可见，
    /// 且不是正面朝向 —— 正面四边形会把投影/命中误差掩盖成"仍然正确"。
    /// </summary>
    public static string BuildObliqueQuadObj(string mtlName)
    {
        var right = new[] { -0.70710678, 0.0, 0.70710678 };
        var up = new[] { 0.35355339, 0.86602540, 0.35355339 };
        var normal = new[] { -0.61237244, 0.5, -0.61237244 };
        var sb = new System.Text.StringBuilder();
        foreach (var (u, v) in new[] { (-4.0, -4.0), (4.0, -4.0), (4.0, 4.0), (-4.0, 4.0) })
        {
            sb.AppendLine(FormattableString.Invariant(
                $"v {right[0] * u + up[0] * v} {right[1] * u + up[1] * v} {right[2] * u + up[2] * v}"));
        }
        foreach (var (u, v) in new[] { (0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0) })
            sb.AppendLine(FormattableString.Invariant($"vt {u} {v}"));
        for (int i = 0; i < 4; ++i)
            sb.AppendLine(FormattableString.Invariant($"vn {normal[0]} {normal[1]} {normal[2]}"));
        sb.AppendLine("f 1/1/1 2/2/2 3/3/3");
        sb.AppendLine("f 1/1/1 3/3/3 4/4/4");
        return "mtllib " + mtlName + ".mtl\nusemtl MatVP8\n" + sb;
    }

    /// <summary>
    /// 从 `GizmoScreenHints` 取投影中心的**屏幕物理像素**。
    ///
    /// 注意：调用方必须自己保证当前工具下 gizmo 可见（Translate/Rotate/Scale），
    /// 因为 Select 工具下产品故意不显示 gizmo。
    /// </summary>
    public static bool TryGizmoOriginScreen(AutomationElement root,
                                            out double x, out double y)
    {
        x = double.NaN;
        y = double.NaN;
        string hints = ReadText(root, "GizmoScreenHints");
        if (!hints.StartsWith("visible;", StringComparison.Ordinal)) return false;
        string[] parts = hints.Split(';');
        if (parts.Length < 4) return false;
        try
        {
            var c = System.Globalization.CultureInfo.InvariantCulture;
            x = double.Parse(parts[1], c);
            y = double.Parse(parts[2], c);
            return true;
        }
        catch (FormatException) { return false; }
    }

    public static void WaitForGizmoOrigin(AutomationElement root,
                                          out double x, out double y)
    {
        double px = double.NaN, py = double.NaN;
        WaitUntil(() => TryGizmoOriginScreen(root, out px, out py),
            "GizmoScreenHints reports a visible gizmo");
        x = px;
        y = py;
    }

    /// <summary>视口中心在屏幕上的位置（取真实控件 bounds）。</summary>
    public static (double X, double Y) ViewportCentreScreen(AutomationElement root)
    {
        AutomationElement? image = Find(root, "ViewportImage");
        if (image is null)
            throw new TimeoutException("ViewportImage is not in the UIA tree");
        var bounds = image.Current.BoundingRectangle;
        if (bounds.IsEmpty)
            throw new TimeoutException("ViewportImage has no screen area");
        return (bounds.X + bounds.Width / 2, bounds.Y + bounds.Height / 2);
    }

    /// <summary>视口图像在屏幕上的真实矩形（物理像素）。</summary>
    public static (double X, double Y, double Width, double Height) ViewportImageScreenRect(
        AutomationElement root)
    {
        AutomationElement? image = Find(root, "ViewportImage");
        if (image is null)
            throw new TimeoutException("ViewportImage is not in the UIA tree");
        var bounds = image.Current.BoundingRectangle;
        if (bounds.IsEmpty)
            throw new TimeoutException("ViewportImage has no screen area");
        return (bounds.X, bounds.Y, bounds.Width, bounds.Height);
    }

    // ── UI-R：多分辨率布局带 ──────────────────────────────────────────

    /// <summary>一个布局带里**同一个视口**的实测状态。</summary>
    public readonly record struct LayoutBandSample(
        string Band, string BadgeBand, int NonClear, bool Exact,
        bool SurfaceMatchesViewport, int SurfaceWidth, int SurfaceHeight,
        double ViewportWidth, double ViewportHeight, string Detail);

    /// <summary>
    /// 用**真实窗口尺寸**把编辑器推到每个布局带，逐个读产品自己的证据面。
    ///
    /// UI-R 要证明的是"响应式布局不影响视口"，所以判据全部来自产品：
    /// `LayoutModeBadge`（当前带）、`ViewportFrameStats`（真实渲染像素）、
    /// `ViewportDpiHints`（`exact` / `overflow`）、`ViewportStabilityHints`
    /// （已呈现 surface 尺寸）。缩放在这里固定为 100 %：DPI 矩阵是 VP8-A
    /// 的独立证据，此处只验证**布局带**切换。
    /// </summary>
    public static IReadOnlyList<LayoutBandSample> CheckLayoutBands(
        AutomationElement root, Process process, IntPtr hwnd,
        IReadOnlyList<(string Band, int Width, int Height, int MinNonClear)> bands)
    {
        var samples = new List<LayoutBandSample>();
        foreach (var band in bands)
        {
            ResizeWindow(hwnd, band.Width, band.Height);
            MoveWindowToOrigin(hwnd);
            Thread.Sleep(500);

            AutomationElement current = RefreshMainWindow(root, process) ?? root;
            WaitUntil(() =>
            {
                string badge = ReadText(current, "LayoutModeBadge");
                if (badge.Contains(band.Band, StringComparison.Ordinal)) return true;
                current = RefreshMainWindow(current, process) ?? current;
                return false;
            }, "the window reaches the " + band.Band + " layout band ("
               + band.Width + "x" + band.Height + ")");

            WaitUntil(() =>
            {
                var stats = ReadText(current, "ViewportFrameStats");
                return stats.Contains("frame=", StringComparison.Ordinal)
                       && stats.Contains("nonClear=", StringComparison.Ordinal);
            }, "the " + band.Band + " layout band presents a frame");

            // surface 必须跟着视口矩形重建：判据是产品报的 surface 尺寸与
            // UIA 给出的 ViewportImage 屏幕矩形一致（±4 px 抗取整）。
            WaitUntil(() =>
            {
                var stats = ReadText(current, "ViewportFrameStats");
                var stability = ReadStabilityHints(current);
                var rect = ViewportImageScreenRect(current);
                if (stability.SurfaceWidth == 0 || rect.Width <= 0) return false;
                return Math.Abs(stability.SurfaceWidth - rect.Width) <= 4
                       && Math.Abs(stability.SurfaceHeight - rect.Height) <= 4;
            }, "the " + band.Band + " band rebuilds its surface to the viewport size");

            WaitForNonClear(current, band.MinNonClear);

            var frameStats = ReadText(current, "ViewportFrameStats");
            var dpi = ReadText(current, "ViewportDpiHints");
            var stabilityNow = ReadStabilityHints(current);
            var viewportRect = ViewportImageScreenRect(current);
            int nonClear = ReadNonClearPixels(frameStats);
            var (overflowW, overflowH) = Pair(dpi, "overflow");
            string detail = "band=" + band.Band
                            + " badge=" + ReadText(current, "LayoutModeBadge")
                            + " stats=" + frameStats
                            + " dpi=" + dpi
                            + " surf=" + stabilityNow.SurfaceWidth + "x"
                            + stabilityNow.SurfaceHeight
                            + " rect=" + viewportRect.X + "," + viewportRect.Y + " "
                            + viewportRect.Width + "x" + viewportRect.Height;
            samples.Add(new LayoutBandSample(
                band.Band,
                BadgeBand(ReadText(current, "LayoutModeBadge")),
                nonClear,
                Math.Abs(Number(dpi, "exact") - 1.0) <= 0.001,
                stabilityNow.SurfaceWidth > 0
                && Math.Abs(stabilityNow.SurfaceWidth - viewportRect.Width) <= 4
                && Math.Abs(stabilityNow.SurfaceHeight - viewportRect.Height) <= 4,
                (int)stabilityNow.SurfaceWidth, (int)stabilityNow.SurfaceHeight,
                viewportRect.Width, viewportRect.Height,
                detail + " overflow=" + overflowW + "x" + overflowH));
            root = current;
        }
        return samples;
    }

    private static string BadgeBand(string badge)
    {
        // "Layout: Wide" / "Layout: Compact / Hierarchy" / "Layout: Standard"
        if (badge.Contains("Compact", StringComparison.Ordinal)) return "Compact";
        if (badge.Contains("Wide", StringComparison.Ordinal)) return "Wide";
        if (badge.Contains("Standard", StringComparison.Ordinal)) return "Standard";
        return "";
    }

    private static int ReadNonClearPixels(string frameStats)
    {
        int index = frameStats.IndexOf("nonClear=", StringComparison.Ordinal);
        if (index < 0) return -1;
        string value = frameStats[(index + "nonClear=".Length)..];
        int end = value.IndexOf(' ');
        if (end >= 0) value = value[..end];
        return int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture,
                            out int pixels) ? pixels : -1;
    }

    // ── VP9：真实屏幕像素证据 ──────────────────────────────────────────

    /// <summary>
    /// 视口控件的**真实屏幕像素**快照（BGRA 顺序，与 GDI+ 32bppArgb 一致）。
    ///
    /// 为什么 VP9 需要它：`ViewportFrameStats` 的 `nonClear` 只统计
    /// "和 clear 色不同的像素"。选择描边是**换色**（本来就非 clear 的像素
    /// 变成橙色），gizmo 是 Avalonia 覆盖层（完全不在 native FBO 里），
    /// 两者都**不会**改变 `nonClear`。所以"描边是否真的画出来了"只能用
    /// 真实像素差来证明，而不是拼一个更好看的计数。
    /// </summary>
    public readonly record struct ViewportPixels(int Width, int Height, byte[] Bgra)
    {
        public override string ToString() => $"{Width}x{Height}";
    }

    /// <summary>
    /// 抓取 ViewportImage 覆盖的屏幕区域。
    ///
    /// 坐标必须和真实输入同源：抓取处也在 `PER_MONITOR_AWARE_V2` 下执行，
    /// 否则 DPI 放大时 UIA 给的物理矩形与 GDI 逻辑坐标会错位，
    /// 抓到的就不是视口本身。
    /// </summary>
    public static ViewportPixels CaptureViewportPixels(AutomationElement root)
    {
        var rect = ViewportImageScreenRect(root);
        int x = (int)Math.Round(rect.X), y = (int)Math.Round(rect.Y);
        int w = (int)Math.Round(rect.Width), h = (int)Math.Round(rect.Height);
        if (w <= 0 || h <= 0)
            throw new TimeoutException("ViewportImage has no positive screen size");

        ViewportPixels? captured = null;
        WithPhysicalCursorContext(() =>
        {
            using var bitmap = new Bitmap(w, h);
            using (var graphics = Graphics.FromImage(bitmap))
                graphics.CopyFromScreen(x, y, 0, 0, new Size(w, h));
            var data = bitmap.LockBits(new Rectangle(0, 0, w, h),
                ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            try
            {
                var bytes = new byte[w * h * 4];
                for (int row = 0; row < h; ++row)
                    Marshal.Copy(data.Scan0 + row * data.Stride,
                                 bytes, row * w * 4, w * 4);
                captured = new ViewportPixels(w, h, bytes);
            }
            finally { bitmap.UnlockBits(data); }
        });
        return captured ?? throw new InvalidOperationException("screen capture failed");
    }

    /// <summary>
    /// 两张视口快照里"真的变了"的像素数。
    ///
    /// <paramref name="skipLeft"/> / <paramref name="skipTop"/> 用来排除
    /// 左上角那块**每帧都在变**的诊断文本（`ViewportFrameStats`）。
    /// 不排除它的话，任何两次抓取都会有几十个像素差，
    /// "没有变化"就再也证明不了。
    /// </summary>
    public static int ChangedPixels(ViewportPixels before, ViewportPixels after,
                                    int skipLeft = 200, int skipTop = 24)
    {
        if (before.Width != after.Width || before.Height != after.Height)
            throw new InvalidOperationException(
                $"viewport size changed between captures: {before} -> {after}");
        int changed = 0;
        for (int y = skipTop; y < before.Height; ++y)
        {
            int row = y * before.Width * 4;
            for (int x = skipLeft; x < before.Width; ++x)
            {
                int i = row + x * 4;
                if (before.Bgra[i] != after.Bgra[i] ||
                    before.Bgra[i + 1] != after.Bgra[i + 1] ||
                    before.Bgra[i + 2] != after.Bgra[i + 2])
                    ++changed;
            }
        }
        return changed;
    }

    /// <summary>
    /// 等视口真的画出（或抹掉）<paramref name="minimumChanged"/> 个像素。
    ///
    /// 为什么要轮询而不是"切完开关 sleep 后抓一张"：屏幕抓取抓到的是
    /// **当前正在呈现的那一帧**，而切换开关到新帧上屏之间隔着一次 pump。
    /// 单次抓取可能正好落在旧帧上，于是"没有变化"被误读成"没画出来"。
    /// </summary>
    public static ViewportPixels WaitForChangedPixels(
        AutomationElement root, ViewportPixels baseline, int minimumChanged,
        string what, TimeSpan? timeout = null)
    {
        ViewportPixels current = baseline;
        int changed = 0;
        WaitUntil(() =>
        {
            current = CaptureViewportPixels(root);
            changed = ChangedPixels(baseline, current);
            return changed >= minimumChanged;
        }, what + " (last changed=" + changed + ")", timeout);
        return current;
    }

    /// <summary>
    /// 把系统光标挪到视口**之外**。
    ///
    /// 悬停高亮与选择高亮用的是**同一个** shader 通道，光标压在实体上时
    /// 两者叠加，像素差就无法归因到"选择描边"。停到视口左侧的空白处，
    /// 产品自己会报告 `hover` 消失，随后抓到的才是纯粹的选择结果。
    /// </summary>
    public static void ParkCursorOutsideViewport(AutomationElement root)
    {
        var rect = ViewportImageScreenRect(root);
        double x = rect.X - 40;
        if (x < 4) x = rect.X + rect.Width + 40;
        RealHoverAt(x, rect.Y + rect.Height * 0.5);
        Thread.Sleep(400);
    }

    // ── VP8-C：遥测证据面解析 ──────────────────────────────────────────

    /// <summary>
    /// 一个 span 的**真实**测量结果（`ViewportPerfHints` 里的一条）。
    /// <paramref name="Recorded"/> 是进程启动以来的总记录数：gate 用它证明
    /// 环形缓冲里的样本**全部**来自测量段，而不是混着预热。
    /// </summary>
    public readonly record struct PerfSpan(
        string Name, int Samples, double P50Ms, double P95Ms, double MaxMs,
        long Recorded);

    /// <summary>
    /// 解析 `span n=.. p50=.. p95=.. max=.. r=..` 用 `|` 串联的证据面。
    ///
    /// 用专用解析而不是 <see cref="Field"/>：字段分隔符在这里是空格，不是 `;`，
    /// 复用错了解析器会把"解析失败"伪装成"没有样本"。
    /// </summary>
    public static IReadOnlyDictionary<string, PerfSpan> ReadPerfSpans(
        AutomationElement root)
    {
        string hints = ReadText(root, "ViewportPerfHints");
        var map = new Dictionary<string, PerfSpan>(StringComparer.Ordinal);
        foreach (string segment in hints.Split('|', StringSplitOptions.RemoveEmptyEntries))
        {
            var tokens = segment.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            if (tokens.Length < 5) continue;
            string name = tokens[0];
            var values = new Dictionary<string, string>(StringComparer.Ordinal);
            for (int i = 1; i < tokens.Length; ++i)
            {
                int eq = tokens[i].IndexOf('=');
                if (eq <= 0) continue;
                values[tokens[i][..eq]] = tokens[i][(eq + 1)..];
            }
            var c = System.Globalization.CultureInfo.InvariantCulture;
            if (!values.TryGetValue("n", out string? ns) ||
                !int.TryParse(ns, out int samples))
                continue;
            if (!values.TryGetValue("r", out string? rs) ||
                !long.TryParse(rs, out long recorded))
                continue;
            if (!double.TryParse(values.GetValueOrDefault("p50"), System.Globalization.NumberStyles.Float, c, out double p50) ||
                !double.TryParse(values.GetValueOrDefault("p95"), NumberStyles.Float, c, out double p95) ||
                !double.TryParse(values.GetValueOrDefault("max"), NumberStyles.Float, c, out double max))
                continue;
            map[name] = new PerfSpan(name, samples, p50, p95, max, recorded);
        }
        return map;
    }

    /// <summary>
    /// 等到证据面**收敛**：所需 span 全部出现，且（可选）额外条件成立。
    ///
    /// 失败时把最后一次读到的原始文本带上 —— 否则"超时"只能说明等待太久，
    /// 无法区分"没采到"和"采到了但没发布"。
    /// </summary>
    public static IReadOnlyDictionary<string, PerfSpan> WaitForPerfSpans(
        AutomationElement root,
        IReadOnlyList<string> required,
        Func<IReadOnlyDictionary<string, PerfSpan>, bool>? extra = null,
        TimeSpan? timeout = null)
    {
        var deadline = DateTime.UtcNow + (timeout ?? TimeSpan.FromSeconds(45));
        IReadOnlyDictionary<string, PerfSpan> last =
            new Dictionary<string, PerfSpan>(StringComparer.Ordinal);
        while (DateTime.UtcNow < deadline)
        {
            last = ReadPerfSpans(root);
            bool complete = required.All(name => last.ContainsKey(name));
            if (complete && (extra is null || extra(last))) return last;
            Thread.Sleep(150);
        }
        string[] missing = required.Where(name => !last.ContainsKey(name)).ToArray();
        throw new TimeoutException(
            "timeout waiting for telemetry spans; missing=[" + string.Join(",", missing) + "] "
            + "unsettled=[" + string.Join(",", required.Except(missing)) + "] "
            + "raw hints: " + ReadText(root, "ViewportPerfHints"));
    }

    /// <summary>
    /// "环形缓冲里的样本全部来自测量段"的判定条件。
    ///
    /// 环形缓冲只保留最后 n 个样本；若测量段内新增的记录数 ≥ n，那么缓冲里
    /// 这 n 个样本**每一个**都产生于测量段 —— 预热样本已被完全挤出。
    /// 只看 `n` 或只看"有值"都无法区分"新样本"与"旧样本还在"。
    /// </summary>
    public static bool AllSamplesFromSegment(
        IReadOnlyDictionary<string, PerfSpan> spans,
        IReadOnlyDictionary<string, long> baseline,
        IEnumerable<string> names)
        => names.All(name =>
        {
            if (!spans.TryGetValue(name, out var span)) return false;
            long before = baseline.TryGetValue(name, out long value) ? value : 0;
            return span.Samples > 0 && span.Recorded - before >= span.Samples;
        });

    /// <summary>当前每个 span 的 `r`（总记录数）作为测量段基线。</summary>
    public static IReadOnlyDictionary<string, long> RecordBaseline(
        AutomationElement root)
    {
        var map = new Dictionary<string, long>(StringComparer.Ordinal);
        foreach (var pair in ReadPerfSpans(root)) map[pair.Key] = pair.Value.Recorded;
        return map;
    }

    /// <summary>层级行加入选择（真实 UIA AddToSelection，与多选 gizmo gate 同一路径）。</summary>
    public static void AddHierarchyItemToSelection(AutomationElement root, int index)
    {
        var item = HierarchyItems(root)[index];
        ((SelectionItemPattern)item.GetCurrentPattern(SelectionItemPattern.Pattern))
            .AddToSelection();
        Thread.Sleep(120);
    }

    /// <summary>按实体名把层级行加入选择（行号会随撤销/重建漂移，名字不会）。</summary>
    public static void AddHierarchyEntityToSelection(AutomationElement root,
                                                    string entityName)
    {
        int index = HierarchyIndexOfName(root, entityName);
        if (index < 0)
            throw new InvalidOperationException("hierarchy has no row named '" + entityName
                + "'; rows: " + string.Join("|", HierarchyRowNames(root)));
        AddHierarchyItemToSelection(root, index);
    }

    /// <summary>`GizmoScreenHints` 里所有 `labelN=x,y`（真实屏幕像素）。</summary>
    public static IReadOnlyList<(double X, double Y)> GizmoLabelScreenPoints(
        AutomationElement root)
    {
        var points = new List<(double, double)>();
        string hints = ReadText(root, "GizmoScreenHints");
        if (!hints.StartsWith("visible;", StringComparison.Ordinal)) return points;
        var c = System.Globalization.CultureInfo.InvariantCulture;
        foreach (string part in hints.Split(';'))
        {
            if (!part.StartsWith("label", StringComparison.Ordinal)) continue;
            int eq = part.IndexOf('=');
            if (eq <= 0) continue;
            string[] pair = part[(eq + 1)..].Split(',');
            if (pair.Length != 2) continue;
            try
            {
                points.Add((double.Parse(pair[0], c), double.Parse(pair[1], c)));
            }
            catch (FormatException) { }
        }
        return points;
    }

    /// <summary>
    /// 等 `GizmoScreenHints` 报出至少一个轴标签，再返回这些点。
    ///
    /// 为什么不能"读一次就断言"：证据面每帧由 <c>UpdateGizmoOverlay</c> 重写，
    /// 而它在一个 host 操作瞬时失败（RuntimeNotReady / NotAvailable）时会调用
    /// `HideGizmoOverlay()` 把文本清空 —— 下一帧再写回来。高负载下（Release 多选
    /// 会话里尤其明显）"清空的那一帧"正好落在读取上，就会把一个**瞬时**状态
    /// 误报成"轴柄不见了"。等一下再读与 `WaitForGizmoOrigin` 是同一套约定：
    /// 断言的是"产品报出了轴柄"，不是"任一瞬间的文本快照"。
    /// </summary>
    public static IReadOnlyList<(double X, double Y)> WaitForGizmoLabels(
        AutomationElement root, TimeSpan? timeout = null)
    {
        var deadline = DateTime.UtcNow + (timeout ?? TimeSpan.FromSeconds(30));
        IReadOnlyList<(double, double)> last = Array.Empty<(double, double)>();
        while (DateTime.UtcNow < deadline)
        {
            last = GizmoLabelScreenPoints(root);
            if (last.Count > 0) return last;
            Thread.Sleep(80);
        }
        return last;
    }

    // ── 菜单 / 下拉框（VP8-B/D 共用；两者都必须走真实输入路径）────────────

    /// <summary>
    /// 展开顶级菜单后点其中一项（真实鼠标，两步）。
    ///
    /// 折叠菜单的子项不在可视化 UIA 树里（Avalonia 只在展开时创建子项 peer），
    /// 所以"直接按 AutomationId 找"必然超时。顶级菜单也不暴露 ExpandCollapse
    /// pattern，因此展开同样必须用真实点击 —— 这与用户操作完全一致。
    /// </summary>
    public static void ClickMenuItem(AutomationElement root, string menuTitle,
                                     string itemAutomationId)
    {
        AutomationElement menu = WaitFor(() =>
        {
            var found = Descendants(root, ControlType.MenuItem)
                .FirstOrDefault(e => e.Current.Name.Replace("_", "").Trim() == menuTitle);
            return found is not null && !found.Current.BoundingRectangle.IsEmpty
                ? found : null;
        }, "the " + menuTitle + " menu");
        var bounds = menu.Current.BoundingRectangle;
        RealClickAt(Handle(root),
                    bounds.X + bounds.Width / 2, bounds.Y + bounds.Height / 2);
        Thread.Sleep(300);

        AutomationElement item = WaitFor(() =>
        {
            var found = Find(root, itemAutomationId);
            return found is not null && !found.Current.BoundingRectangle.IsEmpty
                ? found : null;
        }, itemAutomationId);
        var itemBounds = item.Current.BoundingRectangle;
        RealClickAt(Handle(root),
                    itemBounds.X + itemBounds.Width / 2,
                    itemBounds.Y + itemBounds.Height / 2);
        Thread.Sleep(600);
    }

    /// <summary>
    /// 选择 ComboBox 的第 index 项（ExpandCollapse + SelectionItem）。
    /// 只用 UIA pattern，不需要坐标 —— 下拉弹层是独立的顶层弹窗，
    /// 用真实鼠标点它反而要把"弹层在哪个屏幕位置"也编码进 gate。
    /// </summary>
    public static void SelectComboBoxItem(AutomationElement comboBox, int index)
    {
        if (!comboBox.TryGetCurrentPattern(ExpandCollapsePattern.Pattern, out var expand))
            throw new InvalidOperationException(
                "the ComboBox does not expose ExpandCollapsePattern");
        ((ExpandCollapsePattern)expand).Expand();
        Thread.Sleep(200);
        var items = comboBox.FindAll(TreeScope.Descendants,
            new PropertyCondition(AutomationElement.ControlTypeProperty,
                                  ControlType.ListItem));
        if (index >= items.Count)
            throw new InvalidOperationException(
                "ComboBox has only " + items.Count + " item(s)");
        var item = items[index];
        if (!item.TryGetCurrentPattern(SelectionItemPattern.Pattern, out var select))
            throw new InvalidOperationException(
                "the ComboBox item does not expose SelectionItemPattern");
        ((SelectionItemPattern)select).Select();
        Thread.Sleep(150);
        ((ExpandCollapsePattern)expand).Collapse();
        Thread.Sleep(250);
    }

    // ── 场景准备（真实 session ABI，无测试旁路）──────────────────────────

    public const string DefaultMeshName = "vp8_perf_quad";

    /// <summary>
    /// 写出 scratch 工程 + 斜置方片，并在**启动之前**用真实 session ABI 把场景内容
    /// 准备好（VP8-C/D 共用）。
    ///
    /// 为什么必须在启动之前：运行中的编辑器在启动时读资产表；之后再从外部 session
    /// 写入，它看不到（Asset Browser / 层级就不会出现这些行）。
    ///
    /// 为什么多对象场景**不**用连点 "Add Mesh to Scene"：那条 UI 路径每次都会把
    /// 待定选择转到新实体并清掉资产选择，于是"再点一次"既不是用户会做的事、
    /// 也让 gate 的失败原因变成驱动细节而不是被测行为。场景内容属于工程数据，
    /// 用 ABI 生成更稳定；**选择与交互**仍然全部走真实 UIA 控件。
    /// </summary>
    public static void PrepareMeshProject(string scratch, int objects = 1,
                                          string meshName = DefaultMeshName,
                                          string entityPrefix = "VP8Obj")
    {
        CreateProjectSkeleton(scratch);
        Directory.CreateDirectory(Path.Combine(scratch, "assets", "models"));
        string relative = "assets/models/" + meshName + ".obj";
        File.WriteAllText(Path.Combine(scratch, "assets", "models", meshName + ".obj"),
            BuildObliqueQuadObj(meshName));
        File.WriteAllText(Path.Combine(scratch, "assets", "models", meshName + ".mtl"),
            "newmtl MatVP8\nKd 1 1 1\n");

        _ = EditorBridgeApi.EditorBridge_RegisterMainThread();
        IntPtr session = EditorBridgeApi.EditorSession_Create();
        if (session == IntPtr.Zero)
            throw new InvalidOperationException("EditorSession_Create failed");
        try
        {
            if (!EditorBridgeApi.EditorSession_OpenProjectRooted(session, scratch,
                    "assets/gp01/manifest.json", "assets/gp01/Main.scene"))
                throw new InvalidOperationException("could not open the scratch project");
            int assetIndex = EditorBridgeApi.EditorSession_ImportAsset(session, relative, 2);
            if (assetIndex < 0)
                throw new InvalidOperationException("mesh import returned " + assetIndex);
            string guid = ReadSessionAssetGuid(session, assetIndex);
            if (string.IsNullOrEmpty(guid))
                throw new InvalidOperationException("the imported mesh has no GUID");

            // 4 列的展开布局、全部 z=0：任何一个实体都不会被另一个**完全遮挡**。
            // 完全被遮挡的实体会被区域查询正确判为不可见（产品正确的遮挡语义），
            // 但那会让"多选"场景实际变成少选，与性能无关。
            for (int i = 0; i < objects; ++i)
            {
                int entity = EditorBridgeApi.EditorSession_CreateEntity(
                    session, entityPrefix + i);
                if (entity < 0)
                    throw new InvalidOperationException("create entity #" + i + " failed");
                float px = (i % 4 - 1.5f) * 1.2f;
                float py = (i / 4 - 0.5f) * 1.6f;
                SetSessionEntityTransform(session, entity, px, py, 0f);
                if (EditorBridgeApi.EditorSession_AddComponent(session, entity, "Mesh") != 0)
                    throw new InvalidOperationException("add Mesh component failed");
                if (EditorBridgeApi.EditorSession_SetComponentProperty(
                        session, entity, "Mesh", "meshGuid", guid) != 0)
                    throw new InvalidOperationException("assign meshGuid failed");
            }
            if (!EditorBridgeApi.EditorSession_SaveProject(session))
                throw new InvalidOperationException("could not save the prepared scene");
        }
        finally { EditorBridgeApi.EditorSession_Destroy(session); }
    }

    private static string ReadSessionAssetGuid(IntPtr session, int assetIndex)
    {
        IntPtr buffer = Marshal.AllocHGlobal(256);
        try
        {
            int length = EditorBridgeApi.EditorSession_GetAssetGuid(
                session, assetIndex, buffer, 256);
            return length > 0 ? Marshal.PtrToStringUTF8(buffer) ?? "" : "";
        }
        finally { Marshal.FreeHGlobal(buffer); }
    }

    private static void SetSessionEntityTransform(IntPtr session, int entityIndex,
                                                  float x, float y, float z)
    {
        IntPtr pos = Marshal.AllocHGlobal(12);
        IntPtr euler = Marshal.AllocHGlobal(12);
        IntPtr scale = Marshal.AllocHGlobal(12);
        try
        {
            Marshal.Copy(new[] { x, y, z }, 0, pos, 3);
            Marshal.Copy(new[] { 0f, 0f, 0f }, 0, euler, 3);
            Marshal.Copy(new[] { 1f, 1f, 1f }, 0, scale, 3);
            if (EditorBridgeApi.EditorSession_SetEntityTransform(
                    session, entityIndex, pos, euler, scale) != 0)
                throw new InvalidOperationException(
                    "set transform of entity #" + entityIndex + " failed");
        }
        finally
        {
            Marshal.FreeHGlobal(pos);
            Marshal.FreeHGlobal(euler);
            Marshal.FreeHGlobal(scale);
        }
    }

    // ── VP8-D：稳定性证据面 ────────────────────────────────────────────

    /// <summary>
    /// `ViewportStabilityHints` 的结构化快照（全部是**真实计数**）。
    /// 缺字段时为 <c>0</c> / 默认值，调用方据此失败。
    /// </summary>
    public readonly record struct StabilityHints(
        ulong Frame, ulong Native, ulong Tick,
        long Pump, long PumpFailures, int Generation,
        uint ProbeId, uint ProbeWidth, uint ProbeHeight, bool ReadbackVerified,
        int BufferAllocations,
        int GlfwUsers, int GlfwInit, int GlfwTerminate,
        int LateEvents, int AcceptedEvents,
        int EditAccepted, int EditExecuted, int EditFailed, bool EditContextCurrent,
        bool Emergency, bool TeardownFailed,
        int ResizeDispatch, int ResizeRejected,
        uint SurfaceWidth, uint SurfaceHeight, int EntityCount)
    {
        public override string ToString()
            => $"frame={Frame} surf={SurfaceWidth}x{SurfaceHeight} ents={EntityCount} "
             + $"native={Native} "
             + $"pump={Pump} pfail={PumpFailures} gen={Generation} "
             + $"probe={ProbeId} {ProbeWidth}x{ProbeHeight} rbOk={(ReadbackVerified ? 1 : 0)} "
             + $"alloc={BufferAllocations} glfw={GlfwUsers}/{GlfwInit}/{GlfwTerminate} "
             + $"late={LateEvents} acc={AcceptedEvents} "
             + $"edit={EditAccepted}/{EditExecuted}/{EditFailed} emg={(Emergency ? 1 : 0)} "
             + $"tdown={(TeardownFailed ? 1 : 0)} resize={ResizeDispatch}/{ResizeRejected}";
    }

    public static StabilityHints ReadStabilityHints(AutomationElement root)
    {
        string hints = ReadText(root, "ViewportStabilityHints");
        var (probeWidth, probeHeight) = Pair(hints, "probeSize");
        var (surfaceWidth, surfaceHeight) = Pair(hints, "surf");
        var glfw = Triple(hints, "glfw");
        var edit = Triple(hints, "edit");
        var resize = SlashPair(hints, "resize");
        return new StabilityHints(
            Frame: ULong(hints, "frame"),
            Native: ULong(hints, "native"),
            Tick: ULong(hints, "tick"),
            Pump: Long(hints, "pump"),
            PumpFailures: Long(hints, "pfail"),
            Generation: (int)Long(hints, "gen"),
            ProbeId: (uint)ULong(hints, "probe"),
            ProbeWidth: (uint)ToCount(probeWidth),
            ProbeHeight: (uint)ToCount(probeHeight),
            ReadbackVerified: Field(hints, "rbOk") == "1",
            BufferAllocations: (int)Long(hints, "alloc"),
            GlfwUsers: (int)ToCount(glfw.A),
            GlfwInit: (int)ToCount(glfw.B),
            GlfwTerminate: (int)ToCount(glfw.C),
            LateEvents: (int)Long(hints, "late"),
            AcceptedEvents: (int)Long(hints, "acc"),
            EditAccepted: (int)ToCount(edit.A),
            EditExecuted: (int)ToCount(edit.B),
            EditFailed: (int)ToCount(edit.C),
            EditContextCurrent: Field(hints, "ectx") == "1",
            Emergency: Field(hints, "emg") == "1",
            TeardownFailed: Field(hints, "tdown") == "1",
            ResizeDispatch: (int)ToCount(resize.Left),
            ResizeRejected: (int)ToCount(resize.Right),
            SurfaceWidth: (uint)ToCount(surfaceWidth),
            SurfaceHeight: (uint)ToCount(surfaceHeight),
            EntityCount: (int)Long(hints, "ents"));
    }

    /// <summary>`k=N` → N；缺失/非数字 ⇒ 0（字段缺失时不能凭空造出数值）。</summary>
    public static ulong ULong(string hints, string name)
    {
        string field = Field(hints, name);
        return ulong.TryParse(field, NumberStyles.Integer, CultureInfo.InvariantCulture,
                              out ulong value) ? value : 0;
    }

    /// <summary>`k=a/b` 形式的两个整数（与 `Pair` 的 `x` 分隔不同）。</summary>
    public static (double Left, double Right) SlashPair(string hints, string name)
    {
        string field = Field(hints, name);
        if (string.IsNullOrEmpty(field)) return (double.NaN, double.NaN);
        string[] parts = field.Split('/');
        if (parts.Length != 2) return (double.NaN, double.NaN);
        return (Number("v=" + parts[0], "v"), Number("v=" + parts[1], "v"));
    }

    /// <summary>`k=N` 格式取整数。</summary>
    public static long Long(string hints, string name)
    {
        string field = Field(hints, name);
        return long.TryParse(field, NumberStyles.Integer, CultureInfo.InvariantCulture,
                             out long value) ? value : -1;
    }

    private static double ToCount(double value) => double.IsNaN(value) ? 0 : value;

    /// <summary>`k=a/b/c` 形式的三个整数（缺字段/非数字 ⇒ <see cref="double.NaN"/>）。</summary>
    public static (double A, double B, double C) Triple(string hints, string name)
    {
        string field = Field(hints, name);
        string[] parts = field.Split('/');
        if (parts.Length != 3)
            return (double.NaN, double.NaN, double.NaN);
        return (Number("v=" + parts[0], "v"),
                Number("v=" + parts[1], "v"),
                Number("v=" + parts[2], "v"));
    }
}
