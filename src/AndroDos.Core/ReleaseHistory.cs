using System.Text;

namespace AndroDos.Core;

/// <summary>What changed in one version, a line for each change.</summary>
public sealed record ReleaseNotes(string Version, IReadOnlyList<string> Changes);

/// <summary>The list of changes of every version, inside the program: docs/update-notes/VERSION.LANGUAGE.txt, the
/// same files that are signed into the update offers.</summary>
public static class ReleaseHistory
{
    private const string Prefix = "update-notes/";
    private static readonly System.Collections.Concurrent.ConcurrentDictionary<UiLanguage, IReadOnlyList<ReleaseNotes>> Included = new();

    /// <summary>In the language of AndroDos. The newest first, up to this program's own version.</summary>
    public static IReadOnlyList<ReleaseNotes> All => Included.GetOrAdd(UiLanguages.Current, Read);

    /// <summary>What to show by itself when AndroDos opens. Nothing on a first installation, after the same version
    /// or after an older one was installed; otherwise every version since the one that was here before, and only this
    /// one's when that is not known (earlier betas did not keep it).</summary>
    public static IReadOnlyList<ReleaseNotes> AfterUpdate(IReadOnlyList<ReleaseNotes> all, string? lastSeen, string current, bool usedBefore)
    {
        if (!usedBefore || !ProductVersion.TryParse(current, out var now)) return [];
        if (!ProductVersion.TryParse(lastSeen, out var before)) return [.. all.Where(x => x.Version == current)];
        return [.. all.Where(x => ProductVersion.TryParse(x.Version, out var v) && v.CompareTo(before) > 0 && v.CompareTo(now) <= 0)];
    }

    public static ReleaseNotes Parse(string version, string text) => new(version,
        [.. text.Split('\n').Select(line => line.Trim().TrimStart('•', '\uFEFF').Trim()).Where(line => line.Length > 0)]);

    private static IReadOnlyList<ReleaseNotes> Read(UiLanguage language)
    {
        var suffix = "." + UiLanguages.Code(language) + ".txt";
        var assembly = typeof(ReleaseHistory).Assembly;
        var found = new List<(ProductVersion Order, ReleaseNotes Notes)>();
        var known = ProductVersion.TryParse(Product.VersionName, out var current);
        foreach (var name in assembly.GetManifestResourceNames())
        {
            if (!name.StartsWith(Prefix, StringComparison.Ordinal) || !name.EndsWith(suffix, StringComparison.Ordinal)) continue;
            var version = name[Prefix.Length..^suffix.Length];
            if (!ProductVersion.TryParse(version, out var order) || known && order.CompareTo(current) > 0) continue;
            using var reader = new StreamReader(assembly.GetManifestResourceStream(name)!, Encoding.UTF8);
            found.Add((order, Parse(version, UiLanguages.Written(reader.ReadToEnd(), language))));
        }
        return [.. found.OrderByDescending(x => x.Order).Select(x => x.Notes)];
    }
}
