using System.Globalization;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>Ads in apps (docs/ADS.md): what the engine is told and what it said. The names are the engine's own.</summary>
public static partial class AdBlocking
{
    /// <summary>Domains of ads that an app needs all the same: Amazon's own apps take pictures and offers from its ad server.</summary>
    public static IReadOnlyList<string> KeptFor(string package) =>
        package.StartsWith("com.amazon.", StringComparison.Ordinal) || package.StartsWith("in.amazon.", StringComparison.Ordinal) ? ["amazon-adsystem.com"] : [];

    /// <summary>How often an app asked for an ad server that it did not find, in its last run. <paramref name="More"/>: at least so often
    /// (the engine writes every tenth after the fortieth).</summary>
    public sealed record Refusals(int Count, bool More);

    /// <summary>Null: the app never ran, or its last run did not block ads.</summary>
    public static Refusals? LastRun(AppPaths paths, ManagedApp app)
    {
        try
        {
            if (ProblemReport.Launches(paths, app).FirstOrDefault() is not { } last) return null;
            using var stream = new FileStream(Path.Combine(paths.Logs, last.Name + ".stderr.txt"), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var reader = new StreamReader(stream);
            var blocks = false;
            var count = 0;
            while (reader.ReadLine() is { } line)
            {
                if (line.StartsWith("ANDRODOS_ADS blocked=1", StringComparison.Ordinal)) blocks = true;
                else if (Count().Match(line) is { Success: true } match && int.TryParse(match.Groups[1].ValueSpan, NumberStyles.None, CultureInfo.InvariantCulture, out var n))
                    count = Math.Max(count, n);
            }
            return blocks || count > 0 ? new(count, count >= 40) : null;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    [GeneratedRegex(@"^ANDRODOS_ADS not-found=\S+ count=(\d{1,9})\s*$", RegexOptions.CultureInvariant)]
    private static partial Regex Count();
}
