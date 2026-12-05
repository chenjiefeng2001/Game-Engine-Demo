using System.Collections.Concurrent;
using Avalonia;
using Avalonia.Data.Converters;
using Avalonia.Media.Imaging;

namespace Nova.Editor.Views.Docking;

/// <summary>
/// Small, bounded image thumbnail converter for asset cards. Decode is capped
/// and failures return null rather than taking the panel down on a corrupt file.
/// The cache is keyed by write time so reimporting an image cannot leave a
/// stale card behind.
/// </summary>
public sealed class AssetThumbnailConverter : IValueConverter
{
    private const int MaxEntries = 256;
    private const int ThumbnailWidth = 64;

    public static AssetThumbnailConverter Instance { get; } = new();

    private readonly Dictionary<string, CacheEntry> _cache =
        new(StringComparer.OrdinalIgnoreCase);

    public object? Convert(object? value, Type targetType, object? parameter,
        System.Globalization.CultureInfo culture)
    {
        if (value is not string path || string.IsNullOrWhiteSpace(path))
            return null;

        long stamp;
        try
        {
            if (!File.Exists(path))
                return null;
            stamp = File.GetLastWriteTimeUtc(path).Ticks;
        }
        catch (Exception ex) when (ex is IOException
                                       or UnauthorizedAccessException
                                       or ArgumentException)
        {
            return null;
        }

        lock (_cache)
        {
            if (_cache.TryGetValue(path, out var cached) && cached.Stamp == stamp)
                return cached.Bitmap;
        }

        Bitmap? bitmap = null;
        try
        {
            using var stream = File.OpenRead(path);
            bitmap = Bitmap.DecodeToWidth(stream, ThumbnailWidth);
        }
        catch (Exception)
        {
            // A corrupt, unsupported or half-written image yields no thumbnail;
            // the card still renders its type icon and metadata.
        }

        lock (_cache)
        {
            if (_cache.Count >= MaxEntries)
                _cache.Clear();
            _cache[path] = new CacheEntry(stamp, bitmap);
        }

        return bitmap;
    }

    public object? ConvertBack(object? value, Type targetType, object? parameter,
        System.Globalization.CultureInfo culture)
        => throw new NotSupportedException();

    private readonly record struct CacheEntry(long Stamp, Bitmap? Bitmap);
}
