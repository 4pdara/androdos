using System.Globalization;
using System.IO;
using System.Text;
using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>
/// Formatting helpers for file sizes, SHA-256 fingerprints, dates, and ABI checks.
/// </summary>
public static class FormatHelper
{
    public static string FormatBytes(long bytes) => UiFormat.Bytes(bytes);

    public static string GetFileSizeText(string? path)
    {
        if (string.IsNullOrWhiteSpace(path) || !File.Exists(path)) return Strings.SizeUnknown;
        try
        {
            return FormatBytes(new FileInfo(path).Length);
        }
        catch
        {
            return Strings.SizeUnknown;
        }
    }

    /// <summary>For the details and the settings, which wait for it: at most this many files.</summary>
    public static long GetDirectorySizeBytes(string path, int maxFiles = 5000) => AppSizes.Folder(path, maxFiles);

    public static string GetDriveFreeSpaceSummary(string path)
    {
        try
        {
            var root = Path.GetPathRoot(Path.GetFullPath(path));
            if (string.IsNullOrWhiteSpace(root)) return string.Empty;
            var drive = new DriveInfo(root);
            if (!drive.IsReady) return string.Empty;
            var label = root.TrimEnd('\\');
            return Strings.FreeOnDrive(FormatBytes(drive.AvailableFreeSpace), label);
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

    public static string FormatDate(DateTimeOffset date) => UiFormat.Date(date);

    /// <summary>What to say about an app built for ARM only, which runs translated.</summary>
    public static string TranslatedNote => Strings.ArmWarning;

    public static string DescribeAbis(string? abis)
    {
        if (string.IsNullOrWhiteSpace(abis)) return UiLanguages.RightToLeft ? "\u202B" + Strings.JavaOnly + "\u202C" : Strings.JavaOnly;  // its field is written from the left
        return abis;
    }
}
