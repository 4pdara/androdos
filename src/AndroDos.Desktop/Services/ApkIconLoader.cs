using System.IO;
using System.IO.Compression;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>
/// The app's own icon, as its manifest states it (<see cref="ApkPresentation"/>), else the picture whose
/// file name says it is a launcher icon; with strict size caps and an in-memory cache. An icon that is
/// drawn (adaptive, vector) is drawn here. Null (none of it can be shown) lets callers render an accessible
/// letter tile.
/// </summary>
public sealed class ApkIconLoader
{
    private const int MaxIconBytes = 2 * 1024 * 1024;
    /// <summary>The densest launcher icon of Android (xxxhdpi): enough for the 56 units of the icon grid up to a scale of 340%.</summary>
    private const int Pixels = 192;
    private readonly Dictionary<string, ImageSource?> cache = new(StringComparer.OrdinalIgnoreCase);

    /// <summary>Another picture of an app whose file holds none that can be shown (the store's).</summary>
    public Func<ManagedApp, ImageSource?>? Otherwise { get; set; }

    public ImageSource? TryLoadIcon(ManagedApp app, AppPaths paths) =>
        TryLoadIcon(app.Sha256, paths.Apk(app.Sha256), (app.Splits ?? []).Select(paths.Apk).ToList()) ?? Otherwise?.Invoke(app);

    public ImageSource? TryLoadIcon(string cacheKey, string apkPath, IReadOnlyList<string>? splits = null)
    {
        if (cache.TryGetValue(cacheKey, out var cached)) return cached;
        var loaded = ExtractIconFromApk(apkPath, ApkPresentation.Read(apkPath, splits));
        cache[cacheKey] = loaded;
        return loaded;
    }

    /// <summary>The icon of an APK whose name and icon were already looked up.</summary>
    public static ImageSource? ExtractIconFromApk(string apkPath, ApkPresentation stated)
    {
        foreach (var picture in stated.Icons)
            if (Decode(picture) is { } icon) return icon;
        // A picture under the usual launcher name is the maker's own flattening of a drawn icon.
        return ExtractByFileName(apkPath) ?? Draw(stated);
    }

    /// <summary>An icon stated as layers (adaptive, vector), drawn; null when nothing of it can be.</summary>
    private static ImageSource? Draw(ApkPresentation stated)
    {
        if (stated.Drawn.Count == 0) return null;
        try
        {
            const double size = Pixels;
            var drawn = false;
            var visual = new DrawingVisual();
            using (var draw = visual.RenderOpen())
            {
                // Adaptive layers are 108 dp of which the middle 72 dp show; the mask is the launcher's to choose.
                var full = stated.Adaptive ? new Rect(-size / 4, -size / 4, size * 1.5, size * 1.5) : new Rect(0, 0, size, size);
                draw.PushClip(new RectangleGeometry(new Rect(0, 0, size, size), stated.Adaptive ? size * 0.21 : 0, stated.Adaptive ? size * 0.21 : 0));
                foreach (var layer in stated.Drawn)
                {
                    var area = Rect.Inflate(full, -full.Width * layer.Inset, -full.Height * layer.Inset);
                    if (layer.Color is { } color) draw.DrawRectangle(Brush(color), null, area);
                    else if (layer.Picture is { } picture && Decode(picture) is { } image) { draw.DrawImage(image, area); drawn = true; }
                    else if (layer.Vector is { } vector)
                    {
                        draw.PushTransform(new MatrixTransform(area.Width / vector.Width, 0, 0, area.Height / vector.Height, area.X, area.Y));
                        foreach (var path in vector.Paths)
                        {
                            // Path data is SVG's, which WPF reads; its fill rule is a prefix (F1: non-zero).
                            var geometry = Geometry.Parse((path.EvenOdd ? "F0 " : "F1 ") + path.Data);
                            var t = path.Transform;
                            draw.PushTransform(new MatrixTransform(t.M11, t.M12, t.M21, t.M22, t.M31, t.M32));
                            draw.DrawGeometry(path.Fill is { } fill ? Brush(fill) : null,
                                path.Stroke is { } stroke && path.StrokeWidth > 0 ? new Pen(Brush(stroke), path.StrokeWidth) : null, geometry);
                            draw.Pop();
                            drawn = true;
                        }
                        draw.Pop();
                    }
                }
                draw.Pop();
            }
            if (!drawn) return null; // a plain color says less than the letter tile
            var bitmap = new RenderTargetBitmap((int)size, (int)size, 96, 96, PixelFormats.Pbgra32);
            bitmap.Render(visual);
            bitmap.Freeze();
            return bitmap;
        }
        catch (Exception e) when (e is FormatException or InvalidOperationException or ArgumentException or OverflowException) { return null; }
    }

    private static SolidColorBrush Brush(uint argb)
    {
        var brush = new SolidColorBrush(Color.FromArgb((byte)(argb >> 24), (byte)(argb >> 16), (byte)(argb >> 8), (byte)argb));
        brush.Freeze();
        return brush;
    }

    private static BitmapImage? Decode(ApkPicture picture)
    {
        try
        {
            using var zip = ZipFile.OpenRead(picture.File);
            return zip.GetEntry(picture.Entry) is { Length: > 0 and <= MaxIconBytes } entry ? Decode(entry) : null;
        }
        catch { return null; } // presentation only: a damaged or unsupported picture is no picture
    }

    private static BitmapImage? Decode(ZipArchiveEntry entry)
    {
        using var stream = entry.Open();
        var bytes = new byte[entry.Length];
        stream.ReadExactly(bytes);
        var image = new BitmapImage();
        image.BeginInit();
        image.CacheOption = BitmapCacheOption.OnLoad;
        image.DecodePixelWidth = Pixels;
        image.StreamSource = new MemoryStream(bytes);
        image.EndInit();
        image.Freeze();
        return image;
    }

    private static ImageSource? ExtractByFileName(string apkPath)
    {
        if (string.IsNullOrWhiteSpace(apkPath) || !File.Exists(apkPath)) return null;
        try
        {
            using var zip = ZipFile.OpenRead(apkPath);
            ZipArchiveEntry? bestEntry = null;
            var bestScore = int.MinValue;

            foreach (var entry in zip.Entries)
            {
                if (entry.Length is <= 0 or > MaxIconBytes) continue;
                var name = entry.FullName.Replace('\\', '/');
                if (!name.StartsWith("res/", StringComparison.OrdinalIgnoreCase)) continue;
                if (name.EndsWith(".9.png", StringComparison.OrdinalIgnoreCase)) continue;

                var isPng = name.EndsWith(".png", StringComparison.OrdinalIgnoreCase);
                var isJpg = !isPng && (name.EndsWith(".jpg", StringComparison.OrdinalIgnoreCase) ||
                                       name.EndsWith(".jpeg", StringComparison.OrdinalIgnoreCase));
                if (!isPng && !isJpg) continue;

                var fileName = Path.GetFileNameWithoutExtension(name).ToLowerInvariant();
                if (!fileName.Contains("launcher") && fileName is not ("icon" or "app_icon" or "ic_app")) continue;

                var score = ScoreEntry(name.ToLowerInvariant(), fileName, isPng);
                if (score > bestScore)
                {
                    bestScore = score;
                    bestEntry = entry;
                }
            }

            return bestEntry is null ? null : Decode(bestEntry);
        }
        catch
        {
            return null;
        }
    }

    private static int ScoreEntry(string fullPath, string fileName, bool isPng)
    {
        var score = isPng ? 50 : 20;

        if (fileName == "ic_launcher") score += 400;
        else if (fileName == "ic_launcher_round") score += 350;
        else if (fileName.StartsWith("ic_launcher", StringComparison.Ordinal)) score += 260;
        else if (fileName is "icon" or "app_icon" or "ic_app") score += 220;
        else score += 120;

        if (fileName.Contains("foreground") || fileName.Contains("background") || fileName.Contains("monochrome"))
        {
            score -= 250;
        }

        if (fullPath.Contains("/mipmap-", StringComparison.Ordinal)) score += 100;
        else if (fullPath.Contains("/drawable-", StringComparison.Ordinal)) score += 60;

        if (fullPath.Contains("xxxhdpi", StringComparison.Ordinal)) score += 90;
        else if (fullPath.Contains("xxhdpi", StringComparison.Ordinal)) score += 80;
        else if (fullPath.Contains("xhdpi", StringComparison.Ordinal)) score += 70;
        else if (fullPath.Contains("hdpi", StringComparison.Ordinal)) score += 50;
        else if (fullPath.Contains("mdpi", StringComparison.Ordinal)) score += 30;
        else if (fullPath.Contains("ldpi", StringComparison.Ordinal)) score += 10;

        return score;
    }

    public static string GetMonogramLetter(string displayName, string package)
    {
        var source = !string.IsNullOrWhiteSpace(displayName) ? displayName.Trim() : package.Trim();
        foreach (var ch in source)
        {
            if (char.IsLetterOrDigit(ch))
            {
                return char.ToUpperInvariant(ch).ToString();
            }
        }
        return "A";
    }

    public static int GetPaletteIndex(string key)
    {
        unchecked
        {
            var hash = 23;
            foreach (var ch in key)
            {
                hash = hash * 31 + ch;
            }
            return Math.Abs(hash) % 6;
        }
    }
}
