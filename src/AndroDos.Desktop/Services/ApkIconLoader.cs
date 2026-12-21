using System.IO;
using System.IO.Compression;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace AndroDos.Desktop.Services;

/// <summary>
/// Safely extracts a bitmap launcher icon from a verified APK archive when present,
/// with strict size caps and an in-memory cache. Falls back to null so callers render
/// an accessible monogram letter tile.
/// </summary>
public sealed class ApkIconLoader
{
    private const int MaxIconBytes = 2 * 1024 * 1024;
    private readonly Dictionary<string, ImageSource?> cache = new(StringComparer.OrdinalIgnoreCase);

    public ImageSource? TryLoadIcon(string cacheKey, string apkPath)
    {
        if (cache.TryGetValue(cacheKey, out var cached)) return cached;
        var loaded = ExtractIconFromApk(apkPath);
        cache[cacheKey] = loaded;
        return loaded;
    }

    public static ImageSource? ExtractIconFromApk(string apkPath)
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

            if (bestEntry is null) return null;

            using var entryStream = bestEntry.Open();
            using var buffer = new MemoryStream();
            var chunk = new byte[16384];
            var totalRead = 0;
            int read;
            while ((read = entryStream.Read(chunk, 0, chunk.Length)) > 0)
            {
                totalRead += read;
                if (totalRead > MaxIconBytes) return null;
                buffer.Write(chunk, 0, read);
            }

            buffer.Position = 0;
            var image = new BitmapImage();
            image.BeginInit();
            image.CacheOption = BitmapCacheOption.OnLoad;
            image.DecodePixelWidth = 96;
            image.StreamSource = buffer;
            image.EndInit();
            image.Freeze();
            return image;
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
