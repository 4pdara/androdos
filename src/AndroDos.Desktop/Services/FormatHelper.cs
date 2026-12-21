using System.Globalization;
using System.IO;
using System.Text;

namespace AndroDos.Desktop.Services;

/// <summary>
/// Formatting helpers for file sizes, SHA-256 fingerprints, dates, and ABI checks.
/// </summary>
public static class FormatHelper
{
    public static string FormatBytes(long bytes)
    {
        if (bytes < 0) return "0 B";
        if (bytes < 1024) return bytes.ToString(CultureInfo.InvariantCulture) + " B";
        var kb = bytes / 1024.0;
        if (kb < 1024) return kb.ToString("0.#", CultureInfo.InvariantCulture) + " KB";
        var mb = kb / 1024.0;
        if (mb < 1024) return mb.ToString("0.#", CultureInfo.InvariantCulture) + " MB";
        var gb = mb / 1024.0;
        return gb.ToString("0.##", CultureInfo.InvariantCulture) + " GB";
    }

    public static string GetFileSizeText(string? path)
    {
        if (string.IsNullOrWhiteSpace(path) || !File.Exists(path)) return "גודל לא זמין";
        try
        {
            return FormatBytes(new FileInfo(path).Length);
        }
        catch
        {
            return "גודל לא זמין";
        }
    }

    public static long GetDirectorySizeBytes(string path, int maxFiles = 5000)
    {
        if (string.IsNullOrWhiteSpace(path) || !Directory.Exists(path)) return 0;
        long total = 0;
        var count = 0;
        try
        {
            foreach (var file in Directory.EnumerateFiles(path, "*", SearchOption.AllDirectories))
            {
                if (++count > maxFiles) break;
                try { total += new FileInfo(file).Length; }
                catch { }
            }
        }
        catch
        {
            // Ignore inaccessible subdirectories inside isolated profiles.
        }
        return total;
    }

    public static string GetDriveFreeSpaceSummary(string path)
    {
        try
        {
            var root = Path.GetPathRoot(Path.GetFullPath(path));
            if (string.IsNullOrWhiteSpace(root)) return string.Empty;
            var drive = new DriveInfo(root);
            if (!drive.IsReady) return string.Empty;
            var label = root.TrimEnd('\\');
            return $"{FormatBytes(drive.AvailableFreeSpace)} פנויים בכונן {label}";
        }
        catch
        {
            return string.Empty;
        }
    }

    public static string FormatSha256(string raw)
    {
        if (string.IsNullOrWhiteSpace(raw)) return "—";
        var parts = raw.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        var formatted = new List<string>(parts.Length);
        foreach (var part in parts)
        {
            var hex = part.ToUpperInvariant();
            if (hex.Length == 64)
            {
                var sb = new StringBuilder(95);
                for (var i = 0; i < hex.Length; i += 2)
                {
                    if (i > 0) sb.Append(':');
                    sb.Append(hex, i, 2);
                }
                formatted.Add(sb.ToString());
            }
            else
            {
                formatted.Add(hex);
            }
        }
        return string.Join(Environment.NewLine, formatted);
    }

    public static string FormatHebrewDate(DateTimeOffset date) =>
        date.ToLocalTime().ToString("dd.MM.yyyy", CultureInfo.InvariantCulture);

    public static bool IsArmOnlyAbi(string? abis)
    {
        if (string.IsNullOrWhiteSpace(abis)) return false;
        var list = abis.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (list.Length == 0) return false;
        return !list.Any(abi => abi.Equals("x86_64", StringComparison.OrdinalIgnoreCase) ||
                                abi.Equals("x86", StringComparison.OrdinalIgnoreCase));
    }

    public static string DescribeAbis(string? abis)
    {
        if (string.IsNullOrWhiteSpace(abis)) return "Java / Kotlin בלבד (ללא קוד native)";
        return abis;
    }
}
