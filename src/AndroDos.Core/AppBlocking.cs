using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>Apps that AndroDos does not add and does not open (docs/SITES.md, "Apps"): browsers, VPN apps, and those the user chose.</summary>
/// <param name="Vpn">With the kind of sites "ways around": a VPN app is one too.</param>
/// <param name="Allowed">Packages that are never refused: an app that only looks like a browser, or a browser that is wanted.</param>
/// <param name="Refused">Packages that always are.</param>
public sealed record BlockedApps(bool Browsers, bool Vpn, IReadOnlyList<string> Allowed, IReadOnlyList<string> Refused)
{
    public bool Any => Browsers || Vpn || Refused.Count > 0;

    /// <summary>Null: the app may be added and opened.</summary>
    public InstallRefusal? Why(string package, AppKind kind) =>
        Refused.Contains(package) ? InstallRefusal.BlockedApp
        : Allowed.Contains(package) ? null
        : Browsers && kind.HasFlag(AppKind.Browser) ? InstallRefusal.BlockedBrowser
        : Vpn && kind.HasFlag(AppKind.Vpn) ? InstallRefusal.BlockedVpn : null;
}

[Flags]
public enum AppKind { None = 0, Browser = 1, Vpn = 2 }

public static partial class AppBlocking
{
    public static BlockedApps Of(Settings settings) => new(settings.BlockBrowsers, SiteBlocking.Of(settings).Kinds.Contains("around"),
        Known(settings.AppsAllowed), Known(settings.AppsRefused));

    private static IReadOnlyList<string> Known(string? text) =>
        [.. (text ?? "").Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).Where(x => Name().IsMatch(x)).Distinct()];

    /// <summary>What an app is by its manifest: a browser opens every address of the web, a VPN app has Android's service for one.</summary>
    public static AppKind KindOf(string apk)
    {
        const int nameId = 0x01010003, permissionId = 0x01010006, schemeId = 0x01010027, hostId = 0x01010028;
        var kind = AppKind.None;
        HashSet<string> says = [];
        bool activity = false, web = false, narrower = false;
        void End()
        {
            // A filter that names more than a scheme (hosts, paths, types of files) is of an app for some addresses, such as a player.
            if (activity && says.Contains("android.intent.category.APP_BROWSER") ||
                activity && web && !narrower && says.Contains("android.intent.action.VIEW") && says.Contains("android.intent.category.BROWSABLE")) kind |= AppKind.Browser;
            says = []; web = narrower = false;
        }
        foreach (var (name, attributes, depth) in BinaryXml.Elements(ApkFiles.ManifestBytes(apk)))
        {
            string? Text(int id) => attributes.FirstOrDefault(x => x.Id == id).Text;
            if (depth <= 4) End();
            if (depth == 3)
            {
                activity = name is "activity" or "activity-alias";
                if (name == "service" && Text(permissionId) == "android.permission.BIND_VPN_SERVICE") kind |= AppKind.Vpn;
            }
            if (depth != 5) continue;
            if (name is "action" or "category") says.Add(Text(nameId) ?? "");
            if (name == "action" && Text(nameId) == "android.net.VpnService") kind |= AppKind.Vpn;
            if (name != "data") continue;
            web |= Text(schemeId) is "http" or "https";
            narrower |= attributes.Any(x => x.Id is not schemeId && !(x.Id is hostId && x.Text is "*"));
        }
        End();
        return kind;
    }

    /// <summary>Refuses an app that the settings block (<see cref="InstallRefusal.BlockedBrowser"/> and its like).</summary>
    /// <param name="apk">The app's base APK. It is read only when something is blocked.</param>
    public static void Require(BlockedApps blocked, string package, string apk)
    {
        if (!blocked.Any || blocked.Why(package, KindOf(apk)) is not { } why) return;
        throw InstallRefusals.Create(why, package + " is blocked by the settings of AndroDos.");
    }

    /// <summary>The package of what a user writes or pastes: the name itself, or the address of the app's page in a store. Null: there is none in it.</summary>
    public static string? Package(string text)
    {
        text = text.Trim();
        if (InAddress().Match(text) is { Success: true } there) text = there.Groups[1].Value;
        return text.Length < 256 && Name().IsMatch(text) ? text : null;
    }

    /// <summary>A list as the user wrote it; null with the first word that names no app.</summary>
    public static IReadOnlyList<string>? Read(string text, out string? wrong)
    {
        wrong = null;
        var packages = new List<string>();
        foreach (var word in text.Split([' ', '\t', '\r', '\n', ',', ';'], StringSplitOptions.RemoveEmptyEntries))
        {
            if (Package(word) is not { } package) { wrong = word; return null; }
            if (!packages.Contains(package)) packages.Add(package);
        }
        return packages;
    }

    /// <summary>The user's lists after a choice for each installed app. A browser that was allowed stays so while browsers are not blocked.</summary>
    /// <param name="allowed">Packages that are not installed, likewise <paramref name="refused"/>.</param>
    public static (IReadOnlyList<string> Allowed, IReadOnlyList<string> Refused) Chosen(BlockedApps before, IEnumerable<(string Package, AppKind Kind, bool Blocked)> installed,
        IReadOnlyList<string> allowed, IReadOnlyList<string> refused)
    {
        var bare = before with { Allowed = [], Refused = [] };
        List<string> open = [.. allowed], closed = [.. refused];
        foreach (var (package, kind, blocked) in installed)
        {
            open.Remove(package);
            closed.Remove(package);
            var byKind = bare.Why(package, kind) is not null;
            if (blocked && !byKind) closed.Add(package);
            else if (!blocked && (byKind || before.Allowed.Contains(package))) open.Add(package);
        }
        return (open, closed);
    }

    [GeneratedRegex(@"^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+$", RegexOptions.CultureInvariant)]
    private static partial Regex Name();
    // Google Play and Aurora write id=NAME, F-Droid and IzzyOnDroid packages/NAME or apk/NAME, APKPure ends with it.
    [GeneratedRegex(@"^https?://\S+?(?:[?&]id=|/)([A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z][A-Za-z0-9_]*)+)/?(?:[&#]\S*)?$", RegexOptions.CultureInvariant)]
    private static partial Regex InAddress();
}
