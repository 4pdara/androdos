using System.IO.Compression;
using System.Text;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>
/// An app that wants to install another one, such as a store (art/framework/INSTALL-HOST.md). Its engine keeps the files
/// where the app cannot change them, DATA_ROOT\APP_ID\installs\N, and starts AndroDos.exe --root ROOT --install-from APP_ID N,
/// which shows them on the installation screen like any file. What the user decided goes back beside the files.
/// </summary>
public static partial class AppInstalls
{
    /// <summary>Who asks. App: null for a store that belongs to the system, such as Google Play, whose process is not an app's.</summary>
    public sealed record Asker(string DisplayName, ManagedApp? App);

    /// <summary>Instead of an app's ID: a user of the system apps (art/framework/SYSTEM-APPS.md), whose folder is DATA_ROOT\.system\USER.</summary>
    private const string OfSystem = "system:";
    [GeneratedRegex(@"^system:[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+\z")] private static partial Regex SystemId();

    private static string Home(AppPaths paths, string id) =>
        SystemId().IsMatch(id) ? Path.Combine(paths.DataRoot, ".system", id[OfSystem.Length..]) : Path.Combine(paths.DataRoot, id);

    public const string Option = "--install-from";
    private const string Folder = "installs", Result = "result.txt", Bundle = "app.apks";

    /// <summary>What the engine starts for an app's request; it adds the request's number (engine/src/install.cpp).</summary>
    public static string Launcher(string program, string root, string id) => string.Join('\n', "androdos-launcher 1", program, "--root", root, Option, id) + "\n";

    /// <summary>In a file that the app cannot open. Without it the app hears that it may not install.</summary>
    public static void WriteLauncher(AppPaths paths, ManagedApp app, string program) => WriteLauncher(paths, app.Id, program);

    /// <summary>The same for the system apps of one Android user. Whether they may install is for their own permissions to say, and AndroDos's user decides.</summary>
    public static void WriteSystemLauncher(AppPaths paths, string user, string program)
    {
        if (!SystemId().IsMatch(OfSystem + user)) throw new ArgumentException("Not a user of the system apps: " + user);
        Directory.CreateDirectory(Home(paths, OfSystem + user));
        WriteLauncher(paths, OfSystem + user, program);
    }

    private static void WriteLauncher(AppPaths paths, string id, string program)
    {
        var file = Path.Combine(Home(paths, id), "installer.txt");
        var text = Launcher(program, paths.Root, id);
        if (File.Exists(file) && File.ReadAllText(file) == text) return;
        File.WriteAllText(file + ".new", text, new UTF8Encoding(false));
        File.Move(file + ".new", file, true);
    }

    /// <summary>The request among this program's own arguments. Only as <see cref="Launcher"/> has them.</summary>
    public static (string Root, string Id, int Number)? Asked(IReadOnlyList<string> args) =>
        args.Count == 5 && args[0] == "--root" && args[2] == Option && (Guid.TryParseExact(args[3], "N", out _) || SystemId().IsMatch(args[3]))
            && args[4].Length <= 6 && int.TryParse(args[4], System.Globalization.NumberStyles.None, System.Globalization.CultureInfo.InvariantCulture, out var number)
            ? (args[1], args[3], number) : null;

    /// <summary>The one file of a request: its APK, or a bundle of its APKs. Null when there is none.</summary>
    public static string? Prepare(AppPaths paths, string id, int number)
    {
        var folder = Path.Combine(Home(paths, id), Folder, number.ToString(System.Globalization.CultureInfo.InvariantCulture));
        if (!Directory.Exists(folder)) return null;
        var files = Directory.GetFiles(folder, "*.apk");
        if (files.Length < 2) return files.FirstOrDefault();
        var bundle = Path.Combine(folder, Bundle);
        using var zip = new ZipArchive(new FileStream(bundle, FileMode.Create, FileAccess.Write, FileShare.None), ZipArchiveMode.Create);
        foreach (var file in files.Order(StringComparer.Ordinal))
        {
            using var from = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read);  // the engine holds it against changes
            using var to = zip.CreateEntry(Path.GetFileName(file), CompressionLevel.NoCompression).Open();
            from.CopyTo(to);
        }
        return bundle;
    }

    /// <summary>The app that asked for this file; null for every other file.</summary>
    public static Asker? AskerOf(AppPaths paths, IEnumerable<ManagedApp> apps, string file)
    {
        if (Path.GetDirectoryName(Path.GetDirectoryName(file)) is not { } installs) return null;
        if (apps.FirstOrDefault(x => Path.Combine(paths.Data(x), Folder).Equals(installs, StringComparison.OrdinalIgnoreCase)) is { } app) return new(app.DisplayName, app);
        if (!Path.GetFileName(installs).Equals(Folder, StringComparison.OrdinalIgnoreCase) || Path.GetDirectoryName(installs) is not { } home) return null;
        var user = Path.GetFileName(home);
        return SystemId().IsMatch(OfSystem + user) && Home(paths, OfSystem + user).Equals(home, StringComparison.OrdinalIgnoreCase)
            ? new(user == GooglePackages.Play ? "Google Play" : user, null) : null;
    }

    /// <summary>The app hears it from its engine. The first answer stays. False when there was one already, or nobody asks any more.</summary>
    public static bool Installed(string file, string package) => Answer(file, "installed " + package);
    public static bool Cancelled(string file) => Answer(file, "cancelled");
    public static bool Refused(string file, string why) => Answer(file, "failed " + why);

    private static bool Answer(string file, string text)
    {
        var target = Path.Combine(Path.GetDirectoryName(file)!, Result);
        try
        {
            if (File.Exists(target)) return false;
            var line = new string(text.Select(x => char.IsControl(x) ? ' ' : x).Take(300).ToArray());
            File.WriteAllText(target + ".new", line + "\n", new UTF8Encoding(false));
            File.Move(target + ".new", target);
            return true;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }
}
