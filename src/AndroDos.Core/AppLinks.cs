using System.Collections.Concurrent;
using System.Runtime.Versioning;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace AndroDos.Core;

/// <summary>A kind of address an app takes from a browser: the scheme of "com.example.app:/signed-in", and the hosts it is
/// limited to (none: any).</summary>
public sealed record AppLink(string Scheme, IReadOnlyList<string> Hosts);

/// <summary>
/// A sign-in that an app opened in the user's browser ends with an address of the app's own kind, by which a phone goes back
/// to the app (art/framework/BACKGROUND-HOST.md, "A link that comes back"). While an app that takes such addresses runs,
/// Windows knows its kinds, for this user only: the browser asks its user, and starts AndroDos.exe --root ROOT --link ADDRESS,
/// which hands the address to the running app. A kind that some program of the computer already has is never touched, and
/// with the app's end Windows forgets it.
/// </summary>
public static partial class AppLinks
{
    public const string Option = "--link";
    /// <summary>The longest address that is handed over (engine/src/background_text.cpp, app_link).</summary>
    private const int Longest = 8000;
    private const string Classes = @"Software\Classes\", Known = @"Software\AndroDos\Links", Mark = "AndroDos";

    /// <summary>Kinds that are the web's, Android's or Windows' own: never an app's, whether or not a program has them here.</summary>
    private static readonly HashSet<string> Others = new(StringComparer.Ordinal)
    {
        "http", "https", "file", "content", "javascript", "data", "blob", "about", "intent", "android-app", "ws", "wss", "ftp",
        "mailto", "tel", "callto", "sms", "smsto", "mms", "mmsto", "geo", "market", "news", "nntp", "telnet", "ssh", "ldap", "ldaps",
        "search", "search-ms", "shell", "res", "mk", "urn", "view-source", "vbscript", "windowsdefender", "wscript",
    };

    [GeneratedRegex(@"\A[a-z][a-z0-9+.-]{1,199}\z", RegexOptions.CultureInvariant)]
    private static partial Regex Kind();

    /// <summary>Whether Windows may be told of this kind for an app.</summary>
    public static bool Allowed(string scheme) => Kind().IsMatch(scheme) && !Others.Contains(scheme) && !scheme.StartsWith("ms-", StringComparison.Ordinal);

    private static readonly ConcurrentDictionary<string, IReadOnlyList<AppLink>> read = new(StringComparer.Ordinal);

    /// <summary>What the app says it takes from a browser, without the web's own addresses. Empty for files that cannot be read.</summary>
    public static IReadOnlyList<AppLink> Of(AppPaths paths, ManagedApp app) => read.GetOrAdd(app.Sha256, digest =>
        ApkPresentation.Links(paths.Apk(digest), (app.Splits ?? []).Select(paths.Apk)).Where(x => Allowed(x.Scheme)).ToList());

    /// <summary>Whether the app would take the address on a phone, as far as its kind and host say.</summary>
    public static bool Takes(IEnumerable<AppLink> links, string address)
    {
        var colon = address.IndexOf(':');
        if (colon < 0) return false;
        var rest = address[(colon + 1)..];
        var host = rest.StartsWith("//", StringComparison.Ordinal) ? rest[2..].Split('/', '?', '#')[0] : "";
        host = host[(host.LastIndexOf('@') + 1)..].Split(':')[0];
        return links.Any(x => x.Scheme.Equals(address[..colon], StringComparison.OrdinalIgnoreCase) && (x.Hosts.Count == 0 || x.Hosts.Any(h =>
            h.StartsWith('*') ? host.EndsWith(h[1..], StringComparison.OrdinalIgnoreCase) : h.Equals(host, StringComparison.OrdinalIgnoreCase))));
    }

    /// <summary>The address among this program's own arguments. Only as <see cref="Command"/> has them: whatever a page puts into
    /// an address, it adds no option.</summary>
    public static (string Root, string Address)? Asked(IReadOnlyList<string> args) =>
        args.Count == 4 && args[0] == "--root" && args[2] == Option && args[3].Length <= Longest && args[3].All(c => c is > ' ' and <= '~')
            && Allowed(args[3].Split(':')[0].ToLowerInvariant()) ? (args[1], args[3]) : null;

    public static string Command(string program, string root) => $"\"{program}\" --root \"{Path.TrimEndingDirectorySeparator(root)}\" {Option} \"%1\"";

    /// <summary>Gives the address to the running app that takes it: of several, the one that opened the browser last. False when none does.</summary>
    public static bool Give(AppPaths paths, IEnumerable<ManagedApp> apps, string address)
    {
        DateTime Opened(ManagedApp app) => File.GetLastWriteTimeUtc(Path.Combine(paths.Data(app), "browser.txt"));
        foreach (var app in apps.Where(x => AppBackground.IsRunning(paths, x) && Takes(Of(paths, x), address)).OrderByDescending(Opened))
        {
            Write(paths, app, address);
            OpenRequests.LetAppComeForward();
            if (AppBackground.TakeLink(paths, app)) return true;
        }
        return false;
    }

    /// <summary>In a file that the app cannot open; its engine reads and deletes it.</summary>
    public static void Write(AppPaths paths, ManagedApp app, string address)
    {
        var file = Path.Combine(paths.Data(app), "link.txt");
        File.WriteAllText(file + ".new", address + "\n", Encoding.ASCII);
        File.Move(file + ".new", file, true);
    }

    /// <summary>Makes what Windows knows fit the apps that run. Another data folder's kinds stay.</summary>
    public static void Sync(AppPaths paths, IEnumerable<ManagedApp> running, string program)
    {
        if (!OperatingSystem.IsWindows()) return;
        try { Fit(paths.Root, running.SelectMany(x => Of(paths, x)).Select(x => x.Scheme).ToHashSet(StringComparer.Ordinal), program); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or System.Security.SecurityException) { /* The app runs all the same. */ }
    }

    [SupportedOSPlatform("windows")]
    private static void Fit(string root, HashSet<string> wanted, string program)
    {
        using var known = Registry.CurrentUser.CreateSubKey(Known);
        foreach (var gone in known.GetValueNames().Where(x => !wanted.Contains(x) && known.GetValue(x) as string == root))
        {
            if (Ours(gone)) Registry.CurrentUser.DeleteSubKeyTree(Classes + gone, throwOnMissingSubKey: false);
            known.DeleteValue(gone, throwOnMissingValue: false);
        }
        foreach (var scheme in wanted)
        {
            // Of the user's or the computer's programs, installed before or since.
            using (var there = Registry.ClassesRoot.OpenSubKey(scheme)) if (there is not null && !Ours(scheme)) continue;
            known.SetValue(scheme, root);  // first: what is written is always known, to the uninstaller too
            using var key = Registry.CurrentUser.CreateSubKey(Classes + scheme);
            key.SetValue(Mark, root);
            key.SetValue(null, "URL:" + scheme);
            key.SetValue("URL Protocol", "");
            using var icon = key.CreateSubKey("DefaultIcon");
            icon.SetValue(null, program + ",0");
            using var command = key.CreateSubKey(@"shell\open\command");
            command.SetValue(null, Command(program, root));
        }
    }

    [SupportedOSPlatform("windows")]
    private static bool Ours(string scheme)
    {
        using var key = Registry.CurrentUser.OpenSubKey(Classes + scheme);
        return key?.GetValue(Mark) is string;
    }
}
