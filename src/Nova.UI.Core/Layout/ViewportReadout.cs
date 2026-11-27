using System.Globalization;

namespace Nova.UI.Core.Layout;

public static class ViewportReadout
{
    public static string DipText(ViewportRegion region)
        => string.Format(
            CultureInfo.InvariantCulture,
            "{0:0} × {1:0} DIP",
            NonNegative(region.Width),
            NonNegative(region.Height));

    public static string PixelText(ViewportPixelSize pixels)
        => string.Format(
            CultureInfo.InvariantCulture,
            "{0} × {1} px @ {2:0.00}",
            NonNegativeInt(pixels.Width),
            NonNegativeInt(pixels.Height),
            ScaleOf(pixels));

    public static (string Dip, string Pixels) Canvas(ViewportRegion canvas, double dpiScale)
    {
        var pixels = ViewportGridSpec.ToPixels(canvas, dpiScale);
        return (DipText(canvas), PixelText(pixels));
    }

    private static double NonNegative(double value)
        => double.IsFinite(value) && value > 0d ? value : 0d;

    private static int NonNegativeInt(int value) => value > 0 ? value : 0;

    private static double ScaleOf(ViewportPixelSize pixels)
        => double.IsFinite(pixels.Scale) && pixels.Scale > 0d ? pixels.Scale : 1d;
}
