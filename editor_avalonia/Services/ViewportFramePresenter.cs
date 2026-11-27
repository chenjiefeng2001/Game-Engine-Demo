using System;
using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Platform;   // Avalonia 11: PixelFormat / AlphaFormat live here
using Avalonia.Threading;
using AvaloniaEditor.Native;

namespace AvaloniaEditor.Services;

/// <summary>
/// UI 侧"已显示帧"回执。**只用于 gate / 诊断**，不是产品状态。
///
/// 它的存在是为了让 U3 能证明的是"control 当前显示的 frame 是 N"，
/// 而不是"代码曾经创建过一张 bitmap"。
/// </summary>
public sealed class ViewportDisplayReceipt
{
    public ulong DisplayedFrameId { get; init; }

    /// <summary>该帧在 **presentation framebuffer** 里的像素宽（= DIP × render scaling）。</summary>
    public int Width { get; init; }

    /// <summary>该帧在 **presentation framebuffer** 里的像素高。</summary>
    public int Height { get; init; }

    /// <summary>
    /// VP8-A：呈现这张 bitmap 时使用的 DPI 缩放（1.0 = 100%）。
    /// bitmap 的 Dpi 被设成 <c>96 × Scale</c>，因此它在 DIP 坐标中的自然尺寸
    /// 恰好是 <see cref="DisplayWidthDip"/>×<see cref="DisplayHeightDip"/>。
    /// </summary>
    public double Scale { get; init; } = 1.0;

    /// <summary>
    /// VP8-A：该帧在 **DIP 坐标**中的显示尺寸（= 像素尺寸 / <see cref="Scale"/>）。
    /// pick / marquee / gizmo 全部必须用这个值做映射，**不能**用像素尺寸：
    /// `Stretch=None` 的显示矩形是"图像的自然尺寸"，而自然尺寸由 bitmap Dpi 决定。
    /// </summary>
    public double DisplayWidthDip { get; init; }

    public double DisplayHeightDip { get; init; }

    /// <summary>displayed bitmap 中的非 clear 像素数（U5 的判据）。</summary>
    public int NonClearPixels { get; init; }

    /// <summary>该回执对应的 WriteableBitmap 实例（U1：像素必须来自同一个 packet）。</summary>
    public WriteableBitmap Bitmap { get; init; } = null!;

    /// <summary>该回执是否真的绑定到了 production ViewportImage（U2）。</summary>
    public bool BoundToViewportImage { get; init; }

    /// <summary>bitmap 行序相对 packet 是否被上下翻转（GL 原生是左下角起，Avalonia 是左上角起）。</summary>
    public bool VerticallyFlipped { get; init; }

    /// <summary>presentation FBO 的 clear color（0.05,0.05,0.07,1.0）→ 13/13/18。</summary>
    public const byte ClearR = 13, ClearG = 13, ClearB = 18;

    /// <summary>bitmap 是否以 1:1 DIP↔像素关系呈现（`Stretch=None` + 匹配 DPI）。</summary>
    public bool IsDipExact
        => DisplayWidthDip > 0 && DisplayHeightDip > 0
           && Math.Abs(DisplayWidthDip - Width / Scale) < 0.01
           && Math.Abs(DisplayHeightDip - Height / Scale) < 0.01;

    public override string ToString()
        => $"ViewportDisplayReceipt(frame={DisplayedFrameId}, {Width}x{Height}px, " +
           $"dip={DisplayWidthDip:0.##}x{DisplayHeightDip:0.##}, scale={Scale:0.##}, " +
           $"nonClear={NonClearPixels}, bound={BoundToViewportImage}, flipped={VerticallyFlipped})";
}

/// <summary>
/// HRC-3 P2 UI Proof：把**已经取到的** <see cref="PresentationFrame"/> 呈现在
/// production <c>ViewportImage</c> 上。
///
/// 硬边界（本类严格遵守）：
///   - **不新增 ABI**：只调用已存在的 P2 Fetch 与唯一 pump 入口；
///   - **不调用 GL / glReadPixels / FBO**：本类完全不知道 GL 的存在；
///   - **不复用 legacy ViewportPanel 路径**：不碰 ViewportTick / GetViewportPixels；
///   - **不新增第二个 pump**：pump 由 <see cref="EditorHostService.RuntimeTick"/> 单一入口驱动；
///   - **不把上一帧 bitmap 当成新帧**：没有新帧就**完全不碰**控件；
///   - **不自行生成 frame_id**：一律用 packet 里的 frame_id；
///   - **不回退**：frame_id 必须严格递增，否则拒绝呈现（U4）。
///
/// VP8-A（DPI）：
///   framebuffer 尺寸 = 视口 DIP 尺寸 × render scaling（物理像素，清晰）。
///   要把这块"物理像素"画进"DIP 控件"里且**不裁剪、不缩放**，bitmap 必须以
///   <c>96 × scaling</c> 的 DPI 声明；此时 bitmap 的自然尺寸正好等于 DIP 尺寸。
///
///   反例（VP8 之前的行为，也是被修掉的缺陷）：bitmap 固定 96 DPI + `Stretch=None`
///   ⇒ 自然尺寸 = 像素尺寸 = DIP×scale ⇒ 在 150% 下图像比控件大 1.5 倍，
///   被 `ClipToBounds` 裁掉三分之一，而 pick 又按像素当 DIP 算，命中点整体偏移。
/// </summary>
public sealed class ViewportFramePresenter
{
    private WriteableBitmap? _bitmap;
    private ulong _displayedFrameId;
    private double _bitmapScale;

    public ViewportDisplayReceipt? LastDisplayed { get; private set; }

    public ulong DisplayedFrameId => _displayedFrameId;

    /// <summary>GL 原生行序（左下角起）与 Avalonia WriteableBitmap（左上角起）相反，故需要翻转。</summary>
    public const bool VerticallyFlipped = true;

    /// <summary>
    /// 从 host 消费"下一个新帧"并呈现。
    /// 返回 true 表示确实呈现了一帧**新的** frame；false 表示没有新帧（控件保持原样，绝不假装）。
    /// </summary>
    public bool PresentLatestFrame(EditorHostService host)
    {
        FrameFetchResult fetched = host.TryFetchPresentationFrame();
        if (!fetched.HasNewFrame || fetched.Frame is null)
        {
            // 没有新帧：**一个字节都不动**，不复用旧 bitmap 冒充新帧。
            return false;
        }
        return Present(fetched.Frame);
    }

    /// <summary>
    /// 呈现一个已取到的帧。**回退保护**：frame_id 必须严格大于当前已显示的 frame_id，
    /// 否则拒绝（U4：迟到的旧帧不得覆盖新帧）。
    /// </summary>
    public bool Present(PresentationFrame frame)
    {
        if (frame is null) throw new ArgumentNullException(nameof(frame));
        Dispatcher.UIThread.VerifyAccess();   // 呈现必须在 UI 线程

        if (frame.FrameId <= _displayedFrameId)
        {
            // 乱序/回退：拒绝呈现，绝不让 UI 退回旧帧。
            return false;
        }

        int w = frame.Width;
        int h = frame.Height;
        byte[] rgba = frame.Rgba;

        var image = ViewportImage;
        if (image is null) throw new InvalidOperationException("production ViewportImage is not bound");

        // VP8-A：呈现 DPI 来自**承载控件**当前所在的 TopLevel（不是进程 DPI、
        // 也不是编译期常量）。回退到 1.0 只发生在没有窗口的 gate 场景。
        double scale = ResolveRenderScaling(image);

        // 尺寸或 DPI 变化都要重建 WriteableBitmap：Dpi 是 bitmap 的属性，
        // 换 DPI 而不重建会让自然尺寸与控件 DIP 尺寸不再相等。
        if (_bitmap is null
            || _bitmap.PixelSize.Width != w
            || _bitmap.PixelSize.Height != h
            || Math.Abs(_bitmapScale - scale) > 0.0001)
        {
            _bitmap = new WriteableBitmap(
                new PixelSize(w, h),
                new Vector(96.0 * scale, 96.0 * scale),
                PixelFormat.Rgba8888,
                AlphaFormat.Unpremul);
            _bitmapScale = scale;
        }

        // GL 原生是"左下角起"，Avalonia 的 WriteableBitmap 是"左上角起" ⇒ 逐行翻转。
        using (var fb = _bitmap.Lock())
        {
            for (int y = 0; y < h; ++y)
            {
                int srcRow = VerticallyFlipped ? (h - 1 - y) : y;
                int srcOffset = srcRow * w * 4;
                int dstOffset = y * fb.RowBytes;
                Marshal.Copy(rgba, srcOffset, fb.Address + dstOffset, w * 4);
            }
        }

        // U2：真正绑定 production 控件，而不是 legacy placeholder / 旧 bitmap。
        image.Source = _bitmap;
        image.InvalidateVisual();
        if (ViewportPlaceholder is not null) ViewportPlaceholder.IsVisible = false;

        _displayedFrameId = frame.FrameId;
        LastDisplayed = new ViewportDisplayReceipt
        {
            DisplayedFrameId = frame.FrameId,
            Width = w,
            Height = h,
            Scale = scale,
            DisplayWidthDip = w / scale,
            DisplayHeightDip = h / scale,
            NonClearPixels = frame.CountNonClearPixels(
                ViewportDisplayReceipt.ClearR, ViewportDisplayReceipt.ClearG,
                ViewportDisplayReceipt.ClearB),
            Bitmap = _bitmap,
            BoundToViewportImage = ReferenceEquals(image.Source, _bitmap),
            VerticallyFlipped = VerticallyFlipped,
        };
        return true;
    }

    /// <summary>
    /// VP8-A：控件的真实呈现缩放。TopLevel 还没挂上（无窗口的 proof gate）时为 1.0，
    /// 非有限/非正值也回退到 1.0 —— 绝不把非法缩放带进 DPI 计算。
    /// </summary>
    public static double ResolveRenderScaling(Control? control)
    {
        var topLevel = control is null ? null : TopLevel.GetTopLevel(control);
        double scaling = topLevel?.RenderScaling ?? 1.0;
        return double.IsFinite(scaling) && scaling > 0.0 ? scaling : 1.0;
    }

    // ── 由 MainWindow 在构造时注入的 production 控件（不自己 FindControl 以便 gate 断言）──
    public Image? ViewportImage { get; set; }
    public TextBlock? ViewportPlaceholder { get; set; }
}
