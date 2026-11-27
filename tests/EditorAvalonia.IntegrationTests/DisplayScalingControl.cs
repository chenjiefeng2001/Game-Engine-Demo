using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Threading;

namespace EditorAvalonia.IntegrationTests;

/// <summary>
/// UI-VP8-A：**真实**系统显示缩放控制（`DISPLAYCONFIG_DEVICE_INFO_SET_DPI_SCALE`）。
///
/// 为什么不用 SPI_SETLOGICALDPIOVERRIDE / 注册表：在本机实测这两条路径对已登录
/// 会话没有任何效果（写进去也读不出变化）。唯一真正生效的是显示配置 API，且它
/// 作用在 **source** LUID/Id 上（target LUID 会返回 ERROR_INVALID_PARAMETER）。
///
/// 安全边界：
///   - 每次 apply 之后都**回读**（`GetDpiForWindow` 对真窗口取当前值），
///     绝不假设"设了就等于变了"；
///   - 调用方必须在 <c>finally</c> 里 <see cref="Restore"/>，本类提供幂等恢复；
///   - 恢复的目标是最初读到的相对索引，不是"猜测的 100%"。
/// </summary>
internal static class DisplayScalingControl
{
    private const uint QueryOnlyActivePaths = 0x00000002;
    private const uint GetDpiScaleInfoType = 0xFFFFFFFD;
    private const uint SetDpiScaleInfoType = 0xFFFFFFFC;

    /// <summary>本机最初（gate 开始时）的相对索引，用于恢复。0 = 未捕获。</summary>
    private static int _originalRelative;
    private static bool _captured;

    /// <summary>
    /// VP8-A 的阶梯：相对索引 → 该机器的目标比例。
    /// 这**不是**查表断言：测试一律用 <see cref="ReadWindowScale"/> 回读真值，
    /// 这里的标签只用于日志与"预期至少是哪个档位"的合理区间检查。
    /// </summary>
    public static readonly IReadOnlyList<(int Relative, double ExpectedScale, string Label)>
        Ladder = new[]
        {
            (-2, 1.00, "100%"),
            (-1, 1.25, "125%"),
            (0, 1.50, "150%"),
            (1, 1.75, "175%"),
            (2, 2.00, "200%"),
        };

    /// <summary>设置 DPI 感知上下文，使 <see cref="GetDpiForWindow"/> 返回真实值。</summary>
    public static void EnsureDpiAware()
    {
        try { SetProcessDpiAwarenessContext(new IntPtr(-4)); } catch { }
    }

    public static bool TryCaptureOriginal(string label)
    {
        int? current = ReadCurrentRelative();
        if (current is null) return false;
        _originalRelative = current.Value;
        _captured = true;
        Console.WriteLine($"[VP8A] captured original DPI rel={_originalRelative} ({label})");
        return true;
    }

    /// <summary>当前（source）相对缩放索引。null = 查询失败。</summary>
    public static int? ReadCurrentRelative()
    {
        foreach (var path in Paths())
        {
            int value = GetScale(path.SourceInfo.AdapterId, path.SourceInfo.Id);
            if (value != int.MinValue) return value;
        }
        return null;
    }

    /// <summary>
    /// 应用一个相对索引并等待真实生效。返回实际生效的窗口缩放倍数
    /// （取自**编辑器窗口**，不是本进程）。
    /// </summary>
    public static double Apply(IntPtr windowHandle, int relative,
                                TimeSpan? settle = null)
    {
        var paths = Paths();
        if (paths.Count == 0)
            throw new InvalidOperationException("no active display path is available");

        var info = new SetDpiScaleInfo
        {
            Header = new Header
            {
                Type = SetDpiScaleInfoType,
                Size = (uint)Marshal.SizeOf<SetDpiScaleInfo>(),
                AdapterId = paths[0].SourceInfo.AdapterId,
                Id = paths[0].SourceInfo.Id,
            },
            ScaleRel = relative,
        };
        int rc = DisplayConfigSetDeviceInfo(ref info);
        if (rc != 0)
            throw new InvalidOperationException(
                $"DisplayConfigSetDeviceInfo(rel={relative}) failed with {rc}");

        var deadline = DateTime.UtcNow + (settle ?? TimeSpan.FromSeconds(6));
        double scale = ReadWindowScale(windowHandle);
        while (DateTime.UtcNow < deadline)
        {
            Thread.Sleep(250);
            scale = ReadWindowScale(windowHandle);
            if (Math.Abs(scale - ExpectedScaleFor(relative)) < 0.02) return scale;
        }
        return scale;
    }

    /// <summary>真实窗口的缩放（= 该窗口所在监视器的有效 DPI / 96）。</summary>
    public static double ReadWindowScale(IntPtr windowHandle)
    {
        if (windowHandle == IntPtr.Zero) return 0.0;
        uint dpi = GetDpiForWindow(windowHandle);
        return dpi == 0 ? 0.0 : dpi / 96.0;
    }

    public static double ExpectedScaleFor(int relative)
    {
        foreach (var step in Ladder)
            if (step.Relative == relative) return step.ExpectedScale;
        return double.NaN;
    }

    /// <summary>幂等恢复：只有捕获过原始值才动作；恢复后回读确认。</summary>
    public static double Restore(IntPtr windowHandle)
    {
        if (!_captured) return ReadWindowScale(windowHandle);
        double scale = Apply(windowHandle, _originalRelative);
        Console.WriteLine($"[VP8A] restored DPI rel={_originalRelative} scale={scale:0.##}");
        return scale;
    }

    public static bool Captured => _captured;

    private static int GetScale(Luid adapter, uint id)
    {
        var info = new GetDpiScaleInfo
        {
            Header = new Header
            {
                Type = GetDpiScaleInfoType,
                Size = (uint)Marshal.SizeOf<GetDpiScaleInfo>(),
                AdapterId = adapter,
                Id = id,
            },
        };
        return DisplayConfigGetDeviceInfo(ref info) == 0 ? info.CurrentRel : int.MinValue;
    }

    private static List<PathInfo> Paths()
    {
        uint pathCount = 0, modeCount = 0;
        if (GetDisplayConfigBufferSizes(QueryOnlyActivePaths, out pathCount, out modeCount) != 0)
            return new List<PathInfo>();
        var paths = new PathInfo[pathCount];
        var modes = new ModeInfo[modeCount];
        if (QueryDisplayConfig(QueryOnlyActivePaths, ref pathCount, paths,
                               ref modeCount, modes, IntPtr.Zero) != 0)
            return new List<PathInfo>();
        var result = new List<PathInfo>();
        for (int i = 0; i < pathCount; ++i) result.Add(paths[i]);
        return result;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Luid { public uint Low; public int High; }

    [StructLayout(LayoutKind.Sequential)]
    private struct Header
    {
        public uint Type;
        public uint Size;
        public Luid AdapterId;
        public uint Id;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SourceInfo
    {
        public Luid AdapterId;
        public uint Id;
        public uint ModeInfoIdx;
        public uint StatusFlags;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Rational { public uint Numerator; public uint Denominator; }

    [StructLayout(LayoutKind.Sequential)]
    private struct TargetInfo
    {
        public Luid AdapterId;
        public uint Id;
        public uint ModeInfoIdx;
        public uint OutputTechnology;
        public uint Rotation;
        public uint Scaling;
        public Rational RefreshRate;
        public uint ScanLineOrdering;
        public int TargetAvailable;
        public uint StatusFlags;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PathInfo
    {
        public SourceInfo SourceInfo;
        public TargetInfo TargetInfo;
        public uint Flags;
    }

    [StructLayout(LayoutKind.Sequential, Size = 64)]
    private struct ModeInfo
    {
        public uint InfoType;
        public uint Id;
        public Luid AdapterId;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct GetDpiScaleInfo
    {
        public Header Header;
        public int MinScale;
        public int CurrentRel;
        public int MaxScale;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SetDpiScaleInfo
    {
        public Header Header;
        public int ScaleRel;
    }

    [DllImport("user32.dll")]
    private static extern bool SetProcessDpiAwarenessContext(IntPtr context);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(IntPtr hwnd);
    [DllImport("user32.dll")]
    private static extern int GetDisplayConfigBufferSizes(uint flags,
        out uint paths, out uint modes);
    [DllImport("user32.dll")]
    private static extern int QueryDisplayConfig(uint flags, ref uint pathCount,
        [Out] PathInfo[] paths, ref uint modeCount, [Out] ModeInfo[] modes,
        IntPtr topologyId);
    [DllImport("user32.dll")]
    private static extern int DisplayConfigGetDeviceInfo(ref GetDpiScaleInfo info);
    [DllImport("user32.dll")]
    private static extern int DisplayConfigSetDeviceInfo(ref SetDpiScaleInfo info);
}
