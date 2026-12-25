using System.Globalization;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>Blocked sites by kind (docs/SITES.md): what the user may choose, and what the engine is told and says.</summary>
/// <param name="Kinds">The engine's words for the chosen kinds (<see cref="SiteBlocking.Kinds"/>).</param>
/// <param name="Allowed">Domains that are never refused.</param>
/// <param name="Refused">Domains that always are.</param>
public sealed record BlockedSites(IReadOnlyList<string> Kinds, IReadOnlyList<string> Allowed, IReadOnlyList<string> Refused, bool SafeYouTube)
{
    public bool Any => Kinds.Count > 0 || Refused.Count > 0 || SafeYouTube;
}

public static partial class SiteBlocking
{
    /// <summary>In the order in which they are shown. The words are those of art/windows/sites/site_lists.hpp; "sects" is not among
    /// them, because no list of such sites can be answered for (docs/SITES.md).</summary>
    public static IReadOnlyList<string> Kinds { get; } = ["adults", "fraud", "gambling", "dating", "violence", "drugs", "crypto", "around"];

    /// <summary>The names of the sites that apps open are asked of Cloudflare: only with the user's agreement.</summary>
    public static bool AsksService(string kind) => kind is "adults" or "fraud";

    /// <summary>As much as the engine takes (plain_domains, engine/src/sandbox.cpp).</summary>
    private const int LongestList = 8000;

    public static BlockedSites Of(Settings settings) => new(
        [.. Kinds.Where(Split(settings.SiteKinds).Contains)], Known(settings.SitesAllowed), Known(settings.SitesRefused), settings.SafeYouTube);

    /// <summary>What the settings keep; nothing at all for an empty list.</summary>
    public static string? Join(IEnumerable<string> words) => string.Join(',', words) is { Length: > 0 } text ? text : null;

    private static IEnumerable<string> Split(string? text) => (text ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
    // The file of the settings may have been written by hand.
    private static IReadOnlyList<string> Known(string? text) => [.. Split(text).Where(x => Domain(x) == x)];

    /// <summary>The domain of what a user writes or pastes: a name or a whole address, in any script. Null: there is none in it.
    /// A name covers what is under it, so "www." goes.</summary>
    public static string? Domain(string text)
    {
        text = text.Trim();
        var scheme = text.IndexOf("://", StringComparison.Ordinal);
        if (scheme >= 0) text = text[(scheme + 3)..];
        var end = text.IndexOfAny(['/', '?', '#', '\\']);
        if (end >= 0) text = text[..end];
        text = text[(text.LastIndexOf('@') + 1)..].TrimEnd('.');
        var port = text.IndexOf(':');
        if (port >= 0) text = text[..port];
        if (text.StartsWith("*.", StringComparison.Ordinal)) text = text[2..];
        try { text = new IdnMapping().GetAscii(text).ToLowerInvariant(); }
        catch (ArgumentException) { return null; }
        if (text.StartsWith("www.", StringComparison.Ordinal) && text.IndexOf('.', 4) > 0) text = text[4..];
        return text.Length is > 3 and < 100 && Name().IsMatch(text) ? text : null;
    }

    /// <summary>A list as the user wrote it: a site in each line, or with commas or spaces between them.</summary>
    /// <param name="wrong">The first word that is no site; null: all are.</param>
    /// <returns>Null when something is wrong, or when the list is longer than the engine takes (then <paramref name="wrong"/> is null).</returns>
    public static IReadOnlyList<string>? Read(string text, out string? wrong)
    {
        wrong = null;
        var domains = new List<string>();
        foreach (var word in text.Split([' ', '\t', '\r', '\n', ',', ';'], StringSplitOptions.RemoveEmptyEntries))
        {
            if (Domain(word) is not { } domain) { wrong = word; return null; }
            if (!domains.Contains(domain)) domains.Add(domain);
        }
        return domains.Sum(x => x.Length + 1) <= LongestList ? domains : null;
    }

    /// <summary>The engine's options for an app with INTERNET.</summary>
    public static IEnumerable<string> Arguments(BlockedSites sites)
    {
        if (sites.Kinds.Count > 0) { yield return "--block-sites"; yield return string.Join(',', sites.Kinds); }
        if (sites.Refused.Count > 0) { yield return "--sites-refused"; yield return string.Join(',', sites.Refused); }
        if (sites.Allowed.Count > 0 && (sites.Kinds.Count > 0 || sites.Refused.Count > 0)) { yield return "--sites-allowed"; yield return string.Join(',', sites.Allowed); }
        if (sites.SafeYouTube) yield return "--safe-youtube";
    }

    /// <summary>How often an app was refused a site in its last run; the log has no names. Null: the app never ran, or no sites were blocked in it.</summary>
    /// <param name="NoAnswer">A site was refused because the service did not answer.</param>
    public sealed record Refusals(int Count, bool More, bool NoAnswer);

    public static Refusals? LastRun(AppPaths paths, ManagedApp app)
    {
        try
        {
            if (ProblemReport.Launches(paths, app).FirstOrDefault() is not { } last) return null;
            using var stream = new FileStream(Path.Combine(paths.Logs, last.Name + ".stderr.txt"), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var reader = new StreamReader(stream);
            var (blocks, silent, count) = (false, false, 0);
            while (reader.ReadLine() is { } line)
            {
                if (line.StartsWith("ANDRODOS_SITES blocked=1", StringComparison.Ordinal)) blocks = true;
                else if (Count().Match(line) is { Success: true } match && int.TryParse(match.Groups[2].ValueSpan, NumberStyles.None, CultureInfo.InvariantCulture, out var n))
                {
                    count = Math.Max(count, n);
                    silent |= match.Groups[1].Value == "no-answer";
                }
            }
            return blocks || count > 0 ? new(count, count >= 40, silent) : null;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    [GeneratedRegex(@"^[a-z0-9]([a-z0-9-]*[a-z0-9])?(\.[a-z0-9]([a-z0-9-]*[a-z0-9])?)+$", RegexOptions.CultureInvariant)]
    private static partial Regex Name();
    [GeneratedRegex(@"^ANDRODOS_SITES refused=([a-z-]+) count=(\d{1,9})\s*$", RegexOptions.CultureInvariant)]
    private static partial Regex Count();
}
