using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>Where an address is, for a site's page inside the store. Files: only downloads come from there, never a page.</summary>
public enum SitePlace { Inside, Files, Outside, Refused }

/// <summary>A site whose own pages the store shows in a browser of its own (docs/STORE.md). AndroDos does not read the pages: the user
/// searches and clicks there, and AndroDos takes the file that the click downloads and checks it as any other file.</summary>
/// <param name="Domains">Its pages: each name and what is under it.</param>
/// <param name="FileDomains">Where its files may come from. A page from there is not shown.</param>
/// <param name="Search">The address of its own search, with WORDS in place of the words.</param>
public sealed record SiteRecord(string Id, string Name, string Home, IReadOnlyList<string> Domains, IReadOnlyList<string> FileDomains, string Search, bool Offered)
{
    // One switch for each site. APKMirror waits until its whole permission was seen (docs/STORE.md).
    public const bool ApkMirrorOffered = false;
    public const bool ApkPureOffered = true;

    // The search addresses and the file domains were written from memory: only a run on the real site shows that they are right.
    public static readonly SiteRecord ApkMirror = new("apkmirror", "APKMirror", "https://www.apkmirror.com/", ["apkmirror.com"], [],
        "https://www.apkmirror.com/?post_type=app_release&searchtype=apk&s=WORDS", ApkMirrorOffered);
    public static readonly SiteRecord ApkPure = new("apkpure", "APKPure", "https://apkpure.com/", ["apkpure.com"], ["pureapk.com", "winudf.com"],
        "https://apkpure.com/search?q=WORDS", ApkPureOffered);

    /// <summary>In the order they are shown.</summary>
    public static readonly IReadOnlyList<SiteRecord> All = [ApkMirror, ApkPure];
    public static IReadOnlyList<SiteRecord> Shown { get; } = [.. All.Where(x => x.Offered)];

    private const int LongestAddress = 8192, LongestSearch = 100;
    private bool IsLocal { get; init; }

    /// <summary>A small server on this computer, for the check on Windows (scripts/windows-smoke.py). No other http address is ever inside.</summary>
    public static SiteRecord Local(string address) =>
        Uri.TryCreate(address, UriKind.Absolute, out var uri) && uri is { Scheme: "http", Host: "127.0.0.1", UserInfo: "", PathAndQuery: "/" }
            ? new("local", "Local", uri.AbsoluteUri, [], [], uri.AbsoluteUri + "search?q=WORDS", false) { IsLocal = true }
            : throw new ArgumentException("Not a server on this computer.", nameof(address));

    /// <summary>The site's own search for the words, or its home page without words.</summary>
    public string AddressFor(string? words)
    {
        var asked = string.Join(' ', (words ?? "").Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries));
        if (asked.Length > LongestSearch) asked = asked[..(char.IsHighSurrogate(asked[LongestSearch - 1]) ? LongestSearch - 1 : LongestSearch)];
        return asked.Length == 0 ? Home : Search.Replace("WORDS", Uri.EscapeDataString(asked), StringComparison.Ordinal);
    }

    public SitePlace PlaceOf(string? address)
    {
        if (address is null || address.Length > LongestAddress || !Uri.TryCreate(address, UriKind.Absolute, out var uri) || uri.UserInfo.Length > 0) return SitePlace.Refused;
        if (IsLocal && uri is { Scheme: "http", Host: "127.0.0.1" }) return uri.Port == new Uri(Home).Port ? SitePlace.Inside : SitePlace.Outside;
        if (uri.Scheme != Uri.UriSchemeHttps || uri.HostNameType != UriHostNameType.Dns) return SitePlace.Refused;
        bool Under(string domain) => uri.IsDefaultPort && (uri.IdnHost == domain || uri.IdnHost.EndsWith("." + domain, StringComparison.Ordinal));
        return Domains.Any(Under) ? SitePlace.Inside : FileDomains.Any(Under) ? SitePlace.Files : SitePlace.Outside;
    }

    /// <summary>The address for a person's eyes: it is written in ASCII, so no letter of another alphabet can stand for one of the site's.</summary>
    public static string Readable(string address)
    {
        if (!Uri.TryCreate(address, UriKind.Absolute, out var uri)) return "";
        var text = uri.IdnHost + (uri.IsDefaultPort ? "" : ":" + uri.Port) + uri.PathAndQuery;
        return text.Length > 300 ? text[..300] + "…" : text;
    }
}

/// <summary>A file that a site's page downloads: its name comes from the site and is not trusted. Each has a folder of its own in the
/// staging folder until it was installed or left.</summary>
public static class SiteFiles
{
    private const string Prefix = "site-";
    private const int LongestName = 100;

    /// <summary>The name to keep the file under, or null when it is not the kind of file that AndroDos opens.</summary>
    public static string? SafeName(string? offered)
    {
        var name = new StringBuilder();
        foreach (var rune in (offered ?? "").EnumerateRunes())
        {
            // Marks that turn the direction of the text can show another ending than the real one.
            if (Rune.GetUnicodeCategory(rune) is UnicodeCategory.Control or UnicodeCategory.Format or UnicodeCategory.PrivateUse or UnicodeCategory.OtherNotAssigned
                or UnicodeCategory.LineSeparator or UnicodeCategory.ParagraphSeparator || rune == Rune.ReplacementChar) continue;
            if (rune.Value is '/' or '\\') name.Clear();
            else name.Append(rune.Value is '<' or '>' or ':' or '"' or '|' or '?' or '*' ? "_" : rune.ToString());
        }
        var whole = name.ToString().Trim().TrimEnd('.', ' ');
        var dot = whole.LastIndexOf('.');
        if (dot < 0 || !AppBundles.IsAppFile(whole)) return null;
        var (stem, kind) = (whole[..dot].Trim().Trim('.', ' '), whole[dot..].ToLowerInvariant());
        if (stem.Length == 0) stem = "app";
        if (Regex.IsMatch(stem.Split('.')[0].TrimEnd(), "^(con|prn|aux|nul|conin\\$|conout\\$|(com|lpt)[0-9\u00b9\u00b2\u00b3])$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)) stem = "_" + stem;
        if (stem.Length > LongestName) stem = stem[..(char.IsHighSurrogate(stem[LongestName - 1]) ? LongestName - 1 : LongestName)].TrimEnd('.', ' ');
        return stem + kind;
    }

    public static string NewFile(AppPaths paths, string safeName)
    {
        if (safeName != SafeName(safeName)) throw new ArgumentException("Not a safe name.", nameof(safeName));
        var folder = Path.Combine(paths.Staging, Prefix + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        return Path.Combine(folder, safeName);
    }

    /// <summary>Whether the file is one of these, and not a file of the user's.</summary>
    public static bool IsOurs(AppPaths paths, string? file) =>
        Path.GetDirectoryName(file) is { } folder && string.Equals(Path.GetDirectoryName(folder), paths.Staging, StringComparison.OrdinalIgnoreCase) && IsFolder(folder);

    private static bool IsFolder(string folder) => Regex.IsMatch(Path.GetFileName(folder), "^" + Prefix + "[0-9a-f]{32}$");

    /// <summary>Deletes the file with its folder. What is still in use goes at the next start.</summary>
    public static void Delete(AppPaths paths, string? file)
    {
        if (IsOurs(paths, file)) DeleteFolder(Path.GetDirectoryName(file)!);
    }

    /// <summary>What an earlier run left: files of downloads that did not end, or were not installed.</summary>
    public static void CleanUp(AppPaths paths)
    {
        foreach (var folder in Directory.EnumerateDirectories(paths.Staging, Prefix + "*").Where(IsFolder)) DeleteFolder(folder);
    }

    private static void DeleteFolder(string folder)
    {
        try { if (Directory.Exists(folder)) Directory.Delete(folder, true); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
    }
}

/// <param name="IsDeveloper">Whether the key is known to be the developer's own. F-Droid signs most of its apps itself.</param>
public sealed record KnownSigner(string Signer, bool IsDeveloper);

/// <summary>What the key that signed a file says about where it came from. A valid signature alone does not say who signed.</summary>
public enum SignerOrigin
{
    /// <summary>Nothing to compare with.</summary>
    Unknown,
    SameAsInstalled, SameAsDeveloper,
    /// <summary>The key of an app that AndroDos knows, though not known as the developer's.</summary>
    SameAsKnown,
    /// <summary>Another key than one that is not the developer's: expected, and says nothing.</summary>
    NotComparable,
    /// <summary>A warning.</summary>
    OtherThanInstalled, OtherThanDeveloper
}

public static class SignerCheck
{
    /// <param name="known">The keys of this package that are known.</param>
    /// <param name="installed">The key of the installed app with this package, if there is one.</param>
    public static SignerOrigin Compare(string signer, IEnumerable<KnownSigner> known, string? installed = null)
    {
        bool Same(string x) => string.Equals(x, signer, StringComparison.OrdinalIgnoreCase);
        var keys = known.ToList();
        // The warnings first: a key that matches one thing and contradicts another is not in order.
        if (!string.IsNullOrEmpty(installed) && !Same(installed)) return SignerOrigin.OtherThanInstalled;
        if (keys.Any(x => x.IsDeveloper) && !keys.Any(x => x.IsDeveloper && Same(x.Signer))) return SignerOrigin.OtherThanDeveloper;
        if (keys.Any(x => x.IsDeveloper)) return SignerOrigin.SameAsDeveloper;
        if (!string.IsNullOrEmpty(installed)) return SignerOrigin.SameAsInstalled;
        return keys.Any(x => Same(x.Signer)) ? SignerOrigin.SameAsKnown : keys.Count > 0 ? SignerOrigin.NotComparable : SignerOrigin.Unknown;
    }

    public static bool IsWarning(SignerOrigin origin) => origin is SignerOrigin.OtherThanInstalled or SignerOrigin.OtherThanDeveloper;

    /// <summary>The keys that AndroDos knows for a package: from the store's list and from the compatibility list.</summary>
    public static IReadOnlyList<KnownSigner> KnownFor(string package, StoreCatalog? catalog, CompatList? tested) =>
    [
        .. (catalog?.Apps ?? []).Where(x => x.Package == package).Select(x => new KnownSigner(x.Signer, x.Source == StoreSource.Izzy.Id)),
        .. (tested?.Entries ?? []).Where(x => x.Package == package).Select(x => new KnownSigner(x.Signer, false))
    ];
}
