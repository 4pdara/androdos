using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

public static class CommandRunner
{
    public static ProcessStartInfo StartInfo(CommandSpec command, bool redirected = true)
    {
        var start = new ProcessStartInfo(command.File)
        {
            UseShellExecute = false, CreateNoWindow = true,
            WorkingDirectory = command.WorkingDirectory,
            RedirectStandardOutput = redirected, RedirectStandardError = redirected
        };
        if (redirected) { start.StandardOutputEncoding = Encoding.UTF8; start.StandardErrorEncoding = Encoding.UTF8; }
        foreach (var argument in command.Arguments) start.ArgumentList.Add(argument);
        // Engine/app processes do not inherit common CI credentials or developer tokens.
        foreach (var key in start.Environment.Keys.ToArray())
            if (key.Contains("TOKEN", StringComparison.OrdinalIgnoreCase) ||
                key.Contains("SECRET", StringComparison.OrdinalIgnoreCase) ||
                key.Contains("PASSWORD", StringComparison.OrdinalIgnoreCase) ||
                key.Equals("GIT_ASKPASS", StringComparison.OrdinalIgnoreCase)) start.Environment.Remove(key);
        return start;
    }
}

/// <summary>
/// The AndroDos engine as the manager runs it: one folder (the engine bundle)
/// that holds
/// <list type="bullet">
/// <item><c>AndroDos.Engine.exe</c>: the engine; the manager runs its product mode <c>run-app</c>,</item>
/// <item><c>runtime\</c>: the ART runtime directory the engine stages for each run (RUNTIME),</item>
/// <item><c>framework.jar</c>: the audited Android Framework (FRAMEWORK),</item>
/// <item><c>framework.jar.sha256</c>: its SHA-256, 64 hex digits (sha256sum format accepted). The
/// engine refuses to stage a framework that does not match it.</item>
/// </list>
/// Packaging the bundle with the installer is release work (M6); until then
/// the user selects a bundle folder in Settings (CLI: <c>configure-engine FOLDER</c>).
/// </summary>
public sealed partial record EngineBundle(string Root, string Engine, string Runtime, string Framework, string FrameworkSha256)
{
    public const string EngineFile = "AndroDos.Engine.exe", RuntimeDirectory = "runtime",
        FrameworkFile = "framework.jar", FrameworkHashFile = "framework.jar.sha256";
    public const string NotConfigured = "The AndroDos engine is not configured. Choose the engine bundle folder " +
        "(AndroDos.Engine.exe, runtime\\, framework.jar, framework.jar.sha256) in Settings, or run: configure-engine FOLDER.";

    /// <summary>Checks the bundle layout. Throws <see cref="InvalidOperationException"/> or
    /// <see cref="InvalidDataException"/> with a message that names what is missing.</summary>
    public static EngineBundle Open(string? folder)
    {
        if (string.IsNullOrWhiteSpace(folder)) throw new InvalidOperationException(NotConfigured);
        var root = Path.GetFullPath(folder);
        if (!Directory.Exists(root)) throw new InvalidOperationException("The AndroDos engine bundle folder does not exist: " + root);
        if (File.Exists(Path.Combine(root, InstalledManifest)) && !File.Exists(Path.Combine(root, EngineFile)))
            return OpenInstalled(root);
        string Need(string name)
        {
            var path = Path.Combine(root, name);
            if (!File.Exists(path)) throw new InvalidOperationException("The AndroDos engine bundle has no " + name + ": " + root);
            return path;
        }
        var engine = Need(EngineFile);
        var runtime = Path.Combine(root, RuntimeDirectory);
        if (!Directory.Exists(runtime)) throw new InvalidOperationException("The AndroDos engine bundle has no runtime folder: " + root);
        var framework = Need(FrameworkFile);
        var hashFile = Need(FrameworkHashFile);
        if (new FileInfo(hashFile).Length > 4096) throw new InvalidDataException(FrameworkHashFile + " is too large.");
        var hash = File.ReadAllText(hashFile).Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries)
            .FirstOrDefault()?.ToLowerInvariant() ?? "";
        if (!Regex.IsMatch(hash, "^[0-9a-f]{64}$"))
            throw new InvalidDataException(FrameworkHashFile + " must hold the SHA-256 of framework.jar (64 hex digits).");
        return new(root, engine, runtime, framework, hash);
    }
}

public sealed partial record EngineBundle
{
    /// <summary>The engine's version for reports: the installer's version (install-manifest.json) for an
    /// installed engine, "bundle" for a bundle folder, "not configured" when there is none.</summary>
    public static string VersionOf(string? folder)
    {
        try
        {
            var bundle = Open(folder);
            var manifest = Path.Combine(bundle.Root, InstalledManifest);
            if (!File.Exists(manifest) || new FileInfo(manifest).Length > 16 * 1024 * 1024) return "bundle";
            using var document = System.Text.Json.JsonDocument.Parse(File.ReadAllText(manifest));
            return document.RootElement.TryGetProperty("version", out var version) && version.ValueKind == System.Text.Json.JsonValueKind.String
                   && version.GetString() is { Length: > 0 and <= 40 } text && Regex.IsMatch(text, @"^[0-9A-Za-z.+-]+$") ? text : "installed";
        }
        catch (Exception e) when (e is InvalidOperationException or InvalidDataException or IOException or
                                   UnauthorizedAccessException or System.Text.Json.JsonException) { return "not configured"; }
    }

    /// <summary>The engine installer's program folder (docs/INSTALLER.md): <c>engine\AndroDos.Engine.exe</c>,
    /// <c>runtime\</c>, <c>framework\*.jar</c> and <c>install-manifest.json</c>, which holds every
    /// installed file's SHA-256.</summary>
    public const string InstalledManifest = "install-manifest.json";

    /// <summary>The per-user install location of the AndroDos Engine installer.</summary>
    public static string DefaultInstallFolder =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs", "AndroDos Engine");

    /// <summary>The installed engine, when the installer's folder holds a complete one; otherwise null.</summary>
    public static EngineBundle? FindInstalled(string? folder = null)
    {
        try { return Open(folder ?? DefaultInstallFolder); }
        catch (Exception e) when (e is InvalidOperationException or InvalidDataException or IOException or
                                   UnauthorizedAccessException or System.Text.Json.JsonException) { return null; }
    }

    static EngineBundle OpenInstalled(string root)
    {
        var engine = Path.Combine(root, "engine", EngineFile);
        if (!File.Exists(engine)) throw new InvalidOperationException("The installed AndroDos engine has no engine\\" + EngineFile + ": " + root);
        var runtime = Path.Combine(root, RuntimeDirectory);
        if (!Directory.Exists(runtime)) throw new InvalidOperationException("The installed AndroDos engine has no runtime folder: " + root);
        var frameworkDir = Path.Combine(root, "framework");
        var jars = Directory.Exists(frameworkDir) ? Directory.GetFiles(frameworkDir, "*.jar") : [];
        if (jars.Length != 1) throw new InvalidOperationException("The installed AndroDos engine must hold exactly one framework jar: " + root);
        var manifestPath = Path.Combine(root, InstalledManifest);
        if (new FileInfo(manifestPath).Length > 16 * 1024 * 1024) throw new InvalidDataException(InstalledManifest + " is too large.");
        using var manifest = System.Text.Json.JsonDocument.Parse(File.ReadAllText(manifestPath));
        var relative = "framework/" + Path.GetFileName(jars[0]);
        string? hash = null;
        foreach (var entry in manifest.RootElement.GetProperty("files").EnumerateArray())
            if (entry.GetProperty("file").GetString() == relative) hash = entry.GetProperty("sha256").GetString()?.ToLowerInvariant();
        if (hash is null || !Regex.IsMatch(hash, "^[0-9a-f]{64}$"))
            throw new InvalidDataException(InstalledManifest + " has no SHA-256 for " + relative + ".");
        return new(root, engine, runtime, jars[0], hash);
    }
}

/// <summary>
/// What an engine can do, from its own <c>doctor</c> report (one JSON line). Engines before window modes
/// refuse <c>--window</c>, so the manager passes it only to an engine whose report says
/// <c>"window_modes":true</c>. Asked once per engine file (path, size and time), at most 10 seconds;
/// an engine that cannot be asked is treated as having none of them.
/// </summary>
public static class EngineCapabilities
{
    private static readonly Dictionary<string, string> reports = new(StringComparer.OrdinalIgnoreCase);

    public static bool WindowModes(EngineBundle bundle) => Has(bundle, "\"window_modes\":true");

    /// <summary>The engine applies microG's rules (no attestation; the certificate apps look for), in a
    /// process of its own, and takes its settings file: MICROG-HOST.md.</summary>
    public static bool MicroG(EngineBundle bundle) => Has(bundle, "\"microg_settings\":true") && SystemAppProcesses(bundle);

    /// <summary>The engine gives system apps processes of their own: art/framework/SYSTEM-APPS.md, manifest version 2.</summary>
    public static bool SystemAppProcesses(EngineBundle bundle) => Has(bundle, "\"system_app_processes\":true");
    /// <summary>What ARM code the engine translates, for apps that have no x86_64 code (docs/ARM-TRANSLATION.md).</summary>
    public static ArmCode Arm(EngineBundle bundle) =>
        !Has(bundle, "\"arm64_apps\":true") ? ArmCode.None : Has(bundle, "\"arm32_apps\":true") ? ArmCode.Arm32 : ArmCode.Arm64;

    /// <summary>The engine can keep an app running after its window closed: art/framework/BACKGROUND-HOST.md.</summary>
    public static bool BackgroundApps(EngineBundle bundle) => Has(bundle, "\"background_apps\":true");

    /// <summary>The engine can start a closed app for a message, and keep the system apps that get it: SYSTEM-APPS.md.</summary>
    public static bool WakesApps(EngineBundle bundle) => Has(bundle, "\"wakes_apps\":true");

    /// <summary>A running app gets an address that its user's browser gives back (<see cref="AppLinks"/>).</summary>
    public static bool OpensLinks(EngineBundle bundle) => Has(bundle, "\"opens_links\":true");

    /// <summary>The engine takes <c>--block-ads</c>: docs/ADS.md.</summary>
    public static bool BlocksAds(EngineBundle bundle) => Has(bundle, "\"blocks_ads\":true");

    /// <summary>The engine takes <c>--block-sites</c> and its companions: docs/SITES.md.</summary>
    public static bool BlocksSites(EngineBundle bundle) => Has(bundle, "\"blocks_sites\":true");

    private static bool Has(EngineBundle bundle, string fact)
    {
        string key;
        try
        {
            var file = new FileInfo(bundle.Engine);
            key = file.FullName + "|" + file.Length + "|" + file.LastWriteTimeUtc.Ticks;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or ArgumentException) { return false; }
        // One question answers for every fact; a second one waits for its answer.
        lock (reports)
        {
            if (!reports.TryGetValue(key, out var report)) reports[key] = report = Report(bundle);
            return report.Contains(fact, StringComparison.Ordinal);
        }
    }

    private static string Report(EngineBundle bundle)
    {
        try
        {
            using var process = Process.Start(CommandRunner.StartInfo(new CommandSpec(bundle.Engine, ["doctor"], bundle.Root)));
            if (process is null) return "";
            var output = process.StandardOutput.ReadToEndAsync();
            _ = process.StandardError.ReadToEndAsync();
            if (!process.WaitForExit(10_000)) { try { process.Kill(true); } catch (InvalidOperationException) { } return ""; }
            return process.ExitCode == 0 && output.Wait(2_000) && output.Result.Length < 65536 ? output.Result : "";
        }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException or IOException
                                   or UnauthorizedAccessException or PlatformNotSupportedException) { return ""; }
    }
}

public static class EngineCommands
{
    public const string InternetPermission = "android.permission.INTERNET";

    /// <summary>Fails before any file work when the app's engine is not available.</summary>
    public static EngineBundle EnsureConfigured(Settings settings, EngineKind engine)
    {
        if (engine != EngineKind.AndroDos)
            throw new InvalidOperationException("This application's engine was removed. Add the APK again to run it with the AndroDos engine.");
        return EngineBundle.Open(settings.EngineBundle);
    }

    /// <summary>
    /// The engine's product run, exactly as engine/src/main.cpp takes it:
    /// <c>AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK SHA256 DATA_ROOT APP_ID --window MODE [--internet] [--split SPLIT.apk ...]</c>.
    /// <c>--window</c> is the app's window mode (<see cref="AppWindowMode"/>, engine names
    /// <c>auto|phone|tablet|regular|fullscreen</c>; art/framework/WINDOW-HOST.md "Window modes"): the engine
    /// sizes the app's display and first window from it (dp converted with the monitor's DPI, kept in its work
    /// area; automatic is phone for a portrait-locked or phone-only app, else regular), the app sees it as its
    /// Configuration, and a size and position the user gives the window are kept in
    /// DATA_ROOT\APP_ID\window-placement.txt for the next run in the same mode (<see cref="AppPaths.WindowPlacement"/>).
    /// The app runs in its own persistent AppContainer profile (AndroDos.App.APP_ID) over
    /// DATA_ROOT\APP_ID\first. Network access (--internet, the internetClient capability)
    /// is granted only when the manifest requests android.permission.INTERNET. An app installed from
    /// a bundle adds <c>--split SPLIT.apk</c> for each split APK chosen for this PC: the engine places
    /// the APK as base.apk and each split beside it under its own (store) file name, and installs
    /// the set as PackageManager does (art/framework/SPLIT-APK.md).
    /// </summary>
    /// <param name="systemApps">microG's folder or that of Google's packages; one at most.</param>
    /// <param name="hidden">It starts behind its icon in the notification area, for a message (<see cref="PushBackground"/>).</param>
    /// <param name="blockAds">The app is not to find ad servers (<see cref="EngineCapabilities.BlocksAds"/>).</param>
    /// <param name="sites">Sites that the app is not to find (<see cref="EngineCapabilities.BlocksSites"/>); null for none.</param>
    /// <param name="windowModes">The engine takes <c>--window</c> (<see cref="EngineCapabilities.WindowModes"/>); an
    /// engine from before window modes is run without it and opens the regular window.</param>
    public static CommandSpec App(Settings settings, ManagedApp app, string apk, string dataRoot, IReadOnlyList<string>? splits = null,
        bool windowModes = true, SystemAppsFolder? systemApps = null, bool hidden = false, bool blockAds = false, BlockedSites? sites = null)
    {
        var bundle = EnsureConfigured(settings, app.Engine);
        // The engine accepts [A-Za-z0-9._], at most 50 characters; the catalog ID is a 32-digit GUID.
        if (!Guid.TryParseExact(app.Id, "N", out _)) throw new InvalidDataException("Invalid application ID.");
        var arguments = new List<string> { "run-app", bundle.Runtime, Path.GetFullPath(apk), bundle.Framework,
            bundle.FrameworkSha256, Path.GetFullPath(dataRoot), app.Id };
        if (windowModes) { arguments.Add("--window"); arguments.Add(AppWindowModes.EngineName(app.WindowMode)); }
        if (app.Identity.Internet) arguments.Add("--internet");
        if (splits is { Count: > AppBundles.MaxChosen - 1 }) throw new InvalidDataException("Too many split APKs.");
        foreach (var split in splits ?? []) { arguments.Add("--split"); arguments.Add(Path.GetFullPath(split)); }
        if (systemApps is not null) arguments.AddRange(["--system-apps", systemApps.Folder, systemApps.ManifestSha256]);
        if (blockAds && app.Identity.Internet)
        {
            arguments.Add("--block-ads");
            foreach (var domain in AdBlocking.KeptFor(app.Identity.Package)) arguments.AddRange(["--keep-ads-of", domain]);
        }
        if (sites is not null && app.Identity.Internet) arguments.AddRange(SiteBlocking.Arguments(sites));
        if (hidden) arguments.Add("--start-hidden");
        return new(bundle.Engine, arguments.ToArray(), bundle.Root);
    }

    /// <summary>The system apps by themselves (<see cref="PushBackground"/>); ends when they are up, or already were.</summary>
    public static CommandSpec SystemStart(EngineBundle bundle, string dataRoot, SystemAppsFolder systemApps) => new(bundle.Engine,
        ["system-start", bundle.Runtime, bundle.Framework, bundle.FrameworkSha256, Path.GetFullPath(dataRoot), systemApps.Folder, systemApps.ManifestSha256], bundle.Root);
}
