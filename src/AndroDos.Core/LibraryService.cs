using System.Diagnostics;

namespace AndroDos.Core;

/// <summary>A launch of one app: the engine process, its log name (logs\{Log}.stdout.txt,
/// .stderr.txt, .exit.json) and a task that completes with the engine's exit code once
/// its output is recorded.</summary>
public sealed record AppLaunch(Process Process, string Log, Task<int> Completion, AppWindow Window);

public sealed class LibraryService(AppPaths paths,
    Func<string, CancellationToken, Task<ApkIdentity>>? verifier = null,
    Func<ProcessStartInfo, Process?>? starter = null) : IDisposable
{
    // AndroDos's own APK Signature Scheme v2/v3 verifier; replaceable in tests.
    private readonly Func<string, CancellationToken, Task<ApkIdentity>> verify = verifier ?? ApkVerifier.VerifyAsync;
    // Starts the engine process; replaceable in tests.
    private readonly Func<ProcessStartInfo, Process?> start = starter ?? (info => Process.Start(info));
    private readonly SemaphoreSlim gate = new(1, 1);
    private readonly List<Process> launches = [];
    public AppPaths Paths => paths;
    /// <summary>What the user chose, and over it what an administrator locked (<see cref="BlockingLock"/>).</summary>
    public Settings Settings => BlockingLock.Over(JsonFiles.Load(paths.SettingsFile, new Settings()), LockedBlocking());
    /// <summary>The locked blocking of this Windows account, or null; replaceable in tests.</summary>
    public Func<string?> LockedBlocking { get; set; } = OperatingSystem.IsWindows() ? BlockingLock.Read : () => null;
    public IReadOnlyList<ManagedApp> Apps => JsonFiles.Load(paths.CatalogFile, new List<ManagedApp>());
    public void SaveSettings(Settings settings)
    {
        // Both are com.google.android.gms: a device has one.
        if (settings is { MicroG: true, Google: true }) throw new InvalidOperationException("microG and Google's packages exclude one another.");
        if (LockedBlocking() is { } locked && BlockingLock.Text(settings) != BlockingLock.Text(BlockingLock.Over(settings, locked)))
            throw new InvalidOperationException(Strings.BlockingIsLocked);
        JsonFiles.Save(paths.SettingsFile, settings);
    }
    public event Action<string>? Status;

    /// <summary>Whether the configured engine takes run-app <c>--window</c>; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineSupportsWindowModes { get; set; } = EngineCapabilities.WindowModes;

    /// <summary>Whether the configured engine applies microG's rules; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineSupportsMicroG { get; set; } = EngineCapabilities.MicroG;
    public MicroG MicroG { get; } = new(paths);

    /// <summary>Whether the user chose software (CPU) drawing for this app. Otherwise the engine chooses by itself: the
    /// graphics card after a self-check, else the CPU (art/framework/GPU-HOST.md, "Automatic selection").</summary>
    public Func<ManagedApp, bool> DrawsWithCpu { get; set; } = _ => false;

    /// <summary>The language the user set for AndroDos itself ("he", "en", "fr"), or null.</summary>
    public Func<string?> InterfaceLanguage { get; set; } = () => null;

    /// <summary>What the engine is told about the direction of Back and Forward in the apps' windows
    /// (art/framework/WINDOW-HOST.md, "Back"): left-to-right when the user chose such a language for AndroDos, also on a
    /// Hebrew Windows. Hebrew is what nobody chose, so it says nothing: then the language of the apps decides.</summary>
    public static string? NavigationDirection(string? language) => language is "en" or "fr" ? "ltr" : null;
    /// <summary>Whether the configured engine runs system apps in processes of their own; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineSupportsSystemProcesses { get; set; } = EngineCapabilities.SystemAppProcesses;
    /// <summary>Google's own packages; nothing to offer while the pinned list is empty.</summary>
    public GooglePackages Google { get; init; } = new(paths);

    /// <summary>The system apps the user turned on, if they are there and the engine can run them; never both.</summary>
    public SystemAppsFolder? SystemApps(Settings settings, EngineBundle engine) =>
        settings.Google ? Google.Installed && EngineSupportsSystemProcesses(engine) ? Google.SystemApps : null
        : settings.MicroG && MicroG.Installed && EngineSupportsMicroG(engine) ? MicroG.SystemApps(settings.MicroGAccount, settings.WakesApps && EngineWakesApps(engine)) : null;
    /// <summary>Whether the configured engine can start a closed app for a message; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineWakesApps { get; set; } = EngineCapabilities.WakesApps;
    /// <summary>Whether the configured engine can keep an app running after its window closed (<see cref="AppBackground"/>).</summary>
    public Func<EngineBundle, bool> EngineSupportsBackground { get; set; } = EngineCapabilities.BackgroundApps;
    /// <summary>Whether the configured engine translates arm64-v8a apps; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineSupportsArm64 { get; set; } = EngineCapabilities.Arm64;

    /// <summary>Whether the configured engine can block ads in an app; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineSupportsAdBlocking { get; set; } = EngineCapabilities.BlocksAds;

    /// <summary>Whether the configured engine can block sites; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineSupportsSiteBlocking { get; set; } = EngineCapabilities.BlocksSites;

    /// <summary>What a bundle import chooses for this PC (the desktop app sets the screen density).</summary>
    public BundleOptions BundleOptions { get; set; } = new();

    /// <summary>
    /// Adds an app to the library from a single .apk or from a bundle (.apks, .apkm, .xapk; see
    /// <see cref="AppBundles"/>). Every APK kept is verified, stored by its SHA-256 and recorded in
    /// the catalog; an update keeps <see cref="VerificationFacts.CheckUpdate"/>'s rules.
    /// </summary>
    /// <param name="replaceSame">False: an app that is already there in this version is not installed again
    /// (<see cref="AlreadyInstalledException"/>), unless its stored files are missing or changed.</param>
    public async Task<ManagedApp> ImportAsync(string source, EngineKind engine, string? displayName = null,
        CancellationToken token = default, bool replaceSame = true)
    {
        await gate.WaitAsync(token);
        string? snapshot = null;
        BundleIntake? bundle = null;
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var arm64 = EngineSupportsArm64(EngineCommands.EnsureConfigured(Settings, engine));
            Status?.Invoke(Strings.LibraryChecking);
            ApkIdentity identity;
            string digest;
            if (AppBundles.IsBundle(source))
            {
                Status?.Invoke(Strings.LibraryCheckingBundle);
                try { bundle = await AppBundles.OpenAsync(source, paths.Staging, BundleOptions with { Arm64 = arm64 }, verify, token); }
                catch (InvalidDataException e)
                {
                    Log("verification", new CommandResult(1, "", InstallRefusals.Of(e) + ": " + e.Message));
                    throw;
                }
                snapshot = bundle.Base.File;
                identity = bundle.Base.Identity;
                digest = await ApkFiles.HashAsync(snapshot, token);
                Log("verification", new CommandResult(0, System.Text.Json.JsonSerializer.Serialize(new
                {
                    Bundle = bundle.Kind, Base = identity, Splits = bundle.Splits.Select(x => new { x.Split, x.Role }),
                    bundle.TotalApks, bundle.Skipped
                }), ""));
            }
            else
            {
                snapshot = await ApkFiles.SnapshotAsync(source, paths, token);
                digest = await ApkFiles.HashAsync(snapshot, token);
                Status?.Invoke(Strings.LibraryVerifying);
                try { identity = await verify(snapshot, token); }
                catch (Exception e) when (e is InvalidDataException or IOException or System.Security.Cryptography.CryptographicException)
                {
                    Log("verification", new CommandResult(1, "", e.Message));
                    throw InstallRefusals.Create(InstallRefusal.Unverified, "APK signature verification failed. " + e.Message, e);
                }
                Log("verification", new CommandResult(0, System.Text.Json.JsonSerializer.Serialize(identity), ""));
                InstallRefusals.RequireWhole([ApkFiles.ReadManifest(snapshot)]);
                InstallRefusals.RequireRunnableCode(identity.Abis, arm64);
            }
            AppBlocking.Require(AppBlocking.Of(Settings), identity.Package, snapshot);
            var catalog = Apps.ToList();
            var existing = catalog.FirstOrDefault(x => x.Identity.Package == identity.Package && x.Engine == engine);
            if (existing is not null) VerificationFacts.CheckUpdate(existing.Identity, identity);
            if (!replaceSame && existing is not null && existing.Identity.VersionCode == identity.VersionCode && await StoredAsync(existing, token))
            {
                var files = new List<string> { digest };
                foreach (var split in bundle?.Splits ?? []) files.Add(await ApkFiles.HashAsync(split.File, token));
                throw new AlreadyInstalledException(existing, files.Order().SequenceEqual((existing.Splits ?? []).Prepend(existing.Sha256).Order()));
            }
            await StoreAsync(snapshot, digest, token);
            string[]? splits = null, splitNames = null;
            if (bundle is not null)
            {
                splits = new string[bundle.Splits.Count];
                for (var i = 0; i < splits.Length; i++)
                {
                    splits[i] = await ApkFiles.HashAsync(bundle.Splits[i].File, token);
                    await StoreAsync(bundle.Splits[i].File, splits[i], token);
                }
                splitNames = bundle.Splits.Select(x => x.Split).ToArray();
            }
            // Without a chosen name: the one the app gives itself, then the bundle's, then the file's.
            var name = !string.IsNullOrWhiteSpace(displayName) ? displayName.Trim()
                : ApkPresentation.Read(paths.Apk(digest), splits?.Select(paths.Apk)).Label ?? bundle?.DisplayName ?? Path.GetFileNameWithoutExtension(source);
            // The user's mark is about one version: it is kept when the same version is added again, and
            // cleared by an update (the new version has not been tried yet).
            var keepMark = existing is not null && existing.Identity.VersionCode == identity.VersionCode;
            // The window mode is the user's choice for the app: kept by updates.
            var app = new ManagedApp(existing?.Id ?? Guid.NewGuid().ToString("N"), identity, engine, digest, name,
                DateTimeOffset.UtcNow, splits, splitNames, keepMark ? existing!.Mark : null, keepMark ? existing!.MarkedAt : null,
                existing?.Window, existing?.InstalledAt);
            Directory.CreateDirectory(paths.Data(app));
            // The engine has no install step: run-app stages the verified APK (and splits) for each run.
            // This record is what a problem report shows about the import.
            Log("install-" + app.Id, new CommandResult(0, System.Text.Json.JsonSerializer.Serialize(new
            {
                Engine = engine.ToString(), identity.Package, identity.VersionCode, ApkSha256 = digest,
                Bundle = bundle?.Kind, SplitNames = splitNames, SplitSha256 = splits, BundleApks = bundle?.TotalApks,
                NetworkAccess = identity.Internet ? "granted: the manifest requests " + EngineCommands.InternetPermission : "not granted"
            }), ""));
            if (existing is not null) catalog.Remove(existing);
            catalog.Add(app);
            JsonFiles.Save(paths.CatalogFile, catalog);
            Status?.Invoke(Strings.LibraryAdded);
            return app;
        }
        finally
        {
            if (snapshot is not null && File.Exists(snapshot)) File.Delete(snapshot);
            bundle?.Dispose();
            gate.Release();
        }
    }

    /// <summary>
    /// Gives apps that were added under their installation file's name (before AndroDos read the app's own)
    /// the name the app gives itself. A name the user wrote stays. Returns how many changed.
    /// </summary>
    public async Task<int> NameAppsAsync(CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        try
        {
            if (!Apps.Any(x => ApkPresentation.IsFileName(x.DisplayName, x.Identity))) return 0;
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var catalog = Apps.ToList();
            var changed = 0;
            for (var i = 0; i < catalog.Count; i++)
            {
                var app = catalog[i];
                if (!ApkPresentation.IsFileName(app.DisplayName, app.Identity)) continue;
                if (ApkPresentation.Read(paths.Apk(app.Sha256), app.Splits?.Select(paths.Apk)).Label is not { } label || label == app.DisplayName) continue;
                catalog[i] = app with { DisplayName = label };
                changed++;
            }
            if (changed > 0) JsonFiles.Save(paths.CatalogFile, catalog);
            return changed;
        }
        finally { gate.Release(); }
    }

    /// <summary>Every stored file of the app is there and is the one that was installed.</summary>
    private async Task<bool> StoredAsync(ManagedApp app, CancellationToken token)
    {
        foreach (var digest in (app.Splits ?? []).Prepend(app.Sha256))
            if (!File.Exists(paths.Apk(digest)) || await ApkFiles.HashAsync(paths.Apk(digest), token) != digest) return false;
        return true;
    }

    /// <summary>Moves a verified file into the store under its SHA-256 (an identical stored file is kept).</summary>
    private async Task StoreAsync(string file, string digest, CancellationToken token)
    {
        var cached = paths.Apk(digest);
        if (!File.Exists(cached)) File.Move(file, cached);
        else if (await ApkFiles.HashAsync(cached, token) != digest)
            throw new InvalidDataException("Cached APK was modified. Remove the damaged cached file before retrying.");
    }

    /// <summary>
    /// Runs the app with the AndroDos engine's product mode (see <see cref="EngineCommands.App"/>).
    /// The engine's stdout (its JSON proof) and stderr (its run log) are recorded under
    /// logs\ as {time}-launch-{id}.stdout.txt / .stderr.txt with the exit code in .exit.json;
    /// problem reports include them.
    /// </summary>
    public async Task<AppLaunch> LaunchAsync(ManagedApp app, CancellationToken token = default, bool woken = false)
    {
        var apk = paths.Apk(app.Sha256);
        var splits = (app.Splits ?? []).Select(paths.Apk).ToList();
        var settings = Settings;
        var engine = EngineCommands.EnsureConfigured(settings, app.Engine);
        var windowModes = EngineSupportsWindowModes(engine);
        // An app added before the intake refused it: said now, instead of a failure in the engine.
        InstallRefusals.RequireRunnableCode(app.Identity.Abis, EngineSupportsArm64(engine));
        var system = SystemApps(settings, engine);
        var command = EngineCommands.App(settings, app, apk, paths.DataRoot, splits, windowModes, system, woken,
            blockAds: settings.BlockAds == true && app.ShowsAds != true && EngineSupportsAdBlocking(engine),
            sites: SiteBlocking.Of(settings) is { Any: true } sites && EngineSupportsSiteBlocking(engine) ? sites : null);
        foreach (var (file, digest) in new[] { (apk, app.Sha256) }.Concat(splits.Zip(app.Splits ?? [])))
            if (!File.Exists(file) || await ApkFiles.HashAsync(file, token) != digest)
                throw new InvalidDataException("The stored APK is missing or has changed. Reimport it before running.");
        AppBlocking.Require(AppBlocking.Of(settings), app.Identity.Package, apk);
        Directory.CreateDirectory(paths.Data(app));
        try { DeviceAccess.WriteName(paths, app); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { /* The question shows the app's ID instead. */ }
        try
        {
            if (LinkProgram is { } installer)
            {
                AppInstalls.WriteLauncher(paths, app, installer);
                // Google Play installs through AndroDos too; microG has nothing to install.
                if (settings.Google && system is not null)
                    foreach (var user in Google.List.Packages.Select(x => x.User).Distinct()) AppInstalls.WriteSystemLauncher(paths, user, installer);
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { /* It hears that it may not install others. */ }
        var name = DateTimeOffset.UtcNow.ToString("yyyyMMdd-HHmmss-fff") + (woken ? "-woken-" : "-launch-") + app.Id;  // AppUse counts what the user opened
        var started = CommandRunner.StartInfo(command);
        if (DrawsWithCpu(app)) started.Environment["ANDRODOS_GPU"] = "0";
        if (NavigationDirection(InterfaceLanguage()) is { } direction) started.Environment["ANDRODOS_NAVIGATION_DIRECTION"] = direction;
        var process = start(started) ?? throw new IOException("Could not start the AndroDos engine.");
        launches.Add(process);
        var links = LinkProgram is not null && EngineOpensLinks(engine);
        if (links) await Task.Run(() => SyncLinks(app), CancellationToken.None);
        var window = new AppWindow();
        var completion = MonitorLaunchAsync(process, Path.Combine(paths.Logs, name), window, links);
        Status?.Invoke(windowModes || app.WindowMode is AppWindowMode.Automatic or AppWindowMode.Regular
            ? Strings.LibraryLaunchAsked
            : Strings.LibraryLaunchOldEngine);
        return new(process, name, completion, window);
    }
    /// <summary>microG by itself, when the user chose notifications of closed apps (<see cref="PushBackground"/>).
    /// False when they did not, or when this engine cannot.</summary>
    /// <param name="program">This program: the engine starts apps through it.</param>
    public async Task<bool> StartSystemAsync(string program, CancellationToken token = default)
    {
        var settings = Settings;
        if (!settings.WakesApps) return false;
        var engine = EngineBundle.Open(settings.EngineBundle);
        if (!EngineWakesApps(engine) || SystemApps(settings, engine) is not { } system) return false;
        PushBackground.WriteLauncher(paths, program);
        using var process = start(CommandRunner.StartInfo(EngineCommands.SystemStart(engine, paths.DataRoot, system), redirected: false))
            ?? throw new IOException("Could not start the AndroDos engine.");
        await process.WaitForExitAsync(token).WaitAsync(TimeSpan.FromMinutes(3), token);
        return process.ExitCode == 0;
    }
    /// <summary>AndroDos.exe, which Windows starts for an address that a browser gives back to a running app; null: Windows is
    /// told nothing.</summary>
    public string? LinkProgram { get; set; }
    /// <summary>Whether the configured engine gives a running app such an address; replaceable in tests.</summary>
    public Func<EngineBundle, bool> EngineOpensLinks { get; set; } = EngineCapabilities.OpensLinks;
    /// <summary>What Windows knows of the running apps' addresses, after an app started or ended, also in another AndroDos.</summary>
    public void SyncLinks(ManagedApp? started = null)
    {
        if (LinkProgram is { } program) AppLinks.Sync(paths, Apps.Where(x => x.Id == started?.Id || AppBackground.HasEngine(paths, x)).ToList(), program);
    }
    private async Task<int> MonitorLaunchAsync(Process process, string log, AppWindow window, bool links)
    {
        async Task Drain(StreamReader reader, string file, Action<string>? lines = null)
        {
            try
            {
                using var log = new RunLog(file, lines: lines);
                var buffer = new char[4096];
                int count;
                while ((count = await reader.ReadAsync(buffer)) > 0) await log.WriteAsync(buffer.AsMemory(0, count));
            }
            catch (Exception e) when (e is IOException or ObjectDisposedException) { /* Application shutting down. */ }
        }
        try
        {
            var output = Drain(process.StandardOutput, log + ".stdout.txt");
            var error = Drain(process.StandardError, log + ".stderr.txt", window.Read);
            await process.WaitForExitAsync();
            // The engine waits for its app process; the bound only guards against a
            // stray child that keeps an inherited pipe open.
            try { await Task.WhenAll(output, error).WaitAsync(TimeSpan.FromSeconds(10)); }
            catch (TimeoutException) { }
            JsonFiles.Save(log + ".exit.json", new ProblemReport.LaunchExit(process.ExitCode, DateTimeOffset.UtcNow));
            if (process.ExitCode != 0) Status?.Invoke(Strings.LibraryEngineFailed);
            return process.ExitCode;
        }
        catch (Exception e) when (e is InvalidOperationException or ObjectDisposedException) { return -1; }
        finally
        {
            window.Ended();
            if (links) await Task.Run(() => SyncLinks());
        }
    }
    /// <summary>Removes an app as a phone uninstalls it: its data (also what it saved in its own storage), its logs and
    /// its APK files, except those another app in the library uses. True when nothing was left behind.</summary>
    public async Task<bool> RemoveFromLibraryAsync(string id, CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var catalog = Apps;
            if (catalog.FirstOrDefault(x => x.Id == id) is not { } app) return true;
            var apps = catalog.Where(x => x.Id != id).ToList();
            JsonFiles.Save(paths.CatalogFile, apps);
            var used = apps.SelectMany(Files).ToHashSet(StringComparer.Ordinal);
            var unused = Files(app).Where(x => !used.Contains(x)).ToList();
            AppNotifications.Forget(app);
            // What is still in use now is deleted the next time the manager starts (FinishRemovalsAsync).
            var pending = Path.Combine(paths.DataRoot, app.Id + PendingRemoval);
            Directory.CreateDirectory(paths.DataRoot);
            await File.WriteAllLinesAsync(pending, unused, CancellationToken.None);
            return await Task.Run(() => FinishRemoval(pending, apps), CancellationToken.None);

            static IEnumerable<string> Files(ManagedApp x) => (x.Splits ?? []).Prepend(x.Sha256);
        }
        finally { gate.Release(); }
    }
    private const string PendingRemoval = ".removed";
    /// <summary>Deletes what an earlier removal could not (a file that was in use). Only folders and APKs a removal
    /// named, and that no app in the library uses.</summary>
    public async Task FinishRemovalsAsync(CancellationToken token = default)
    {
        if (!Directory.Exists(paths.DataRoot) || !Directory.EnumerateFiles(paths.DataRoot, "*" + PendingRemoval).Any()) return;
        await gate.WaitAsync(token);
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var apps = Apps;
            await Task.Run(() => { foreach (var file in Directory.GetFiles(paths.DataRoot, "*" + PendingRemoval)) FinishRemoval(file, apps); }, token);
        }
        finally { gate.Release(); }
    }
    private bool FinishRemoval(string pending, IReadOnlyCollection<ManagedApp> apps)
    {
        try
        {
            var id = Path.GetFileNameWithoutExtension(pending);
            var used = apps.SelectMany(x => (x.Splits ?? []).Prepend(x.Sha256)).ToHashSet(StringComparer.Ordinal);
            var all = Guid.TryParseExact(id, "N", out _) && apps.All(x => x.Id != id) ? FileTree.Delete(Path.Combine(paths.DataRoot, id)) : true;
            foreach (var digest in File.ReadAllLines(pending))
                if (digest.Length == 64 && digest.All(char.IsAsciiHexDigitLower) && !used.Contains(digest)) all &= FileTree.Delete(paths.Apk(digest));
            if (apps.All(x => x.Id != id)) LogPrivacy.DeleteOf(paths, id);
            return all && FileTree.Delete(pending);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }
    /// <summary>Sets or clears (null) the user's own mark for an app. Only the user sets it: a crash or a
    /// launch without a window may lead the UI to suggest "לא עובד", never to set it.</summary>
    public async Task<ManagedApp> SetMarkAsync(string id, AppMark? mark, CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var catalog = Apps.ToList();
            var index = catalog.FindIndex(x => x.Id == id);
            if (index < 0) throw new InvalidOperationException("The application is not in the library.");
            var app = catalog[index] with { Mark = mark, MarkedAt = mark is null ? null : DateTimeOffset.UtcNow };
            catalog[index] = app;
            JsonFiles.Save(paths.CatalogFile, catalog);
            return app;
        }
        finally { gate.Release(); }
    }
    /// <summary>Sets the app's window mode (<see cref="AppWindowMode"/>; automatic is stored as none). A new
    /// mode starts from its own size: the size and position kept from the earlier mode are deleted.</summary>
    public async Task<ManagedApp> SetWindowModeAsync(string id, AppWindowMode mode, CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var catalog = Apps.ToList();
            var index = catalog.FindIndex(x => x.Id == id);
            if (index < 0) throw new InvalidOperationException("The application is not in the library.");
            if (!Enum.IsDefined(mode)) throw new ArgumentOutOfRangeException(nameof(mode));
            var previous = catalog[index].WindowMode;
            var app = catalog[index] with { Window = mode == AppWindowMode.Automatic ? null : mode };
            catalog[index] = app;
            JsonFiles.Save(paths.CatalogFile, catalog);
            if (previous != mode) DeleteWindowPlacement(app);
            return app;
        }
        finally { gate.Release(); }
    }
    /// <summary>Whether this app shows ads although they are blocked in the others (docs/ADS.md); from its next run.</summary>
    public async Task<ManagedApp> SetShowsAdsAsync(string id, bool shows, CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var catalog = Apps.ToList();
            var index = catalog.FindIndex(x => x.Id == id);
            if (index < 0) throw new InvalidOperationException("The application is not in the library.");
            catalog[index] = catalog[index] with { ShowsAds = shows ? true : null };
            JsonFiles.Save(paths.CatalogFile, catalog);
            return catalog[index];
        }
        finally { gate.Release(); }
    }
    /// <summary>Whether the engine kept a size and position the user gave the app's window.</summary>
    public bool HasWindowPlacement(ManagedApp app) => File.Exists(paths.WindowPlacement(app));
    /// <summary>The "reset" control: the app's next run opens at its mode's size again. Returns whether a kept
    /// size and position were deleted.</summary>
    public bool ResetWindowPlacement(ManagedApp app) => DeleteWindowPlacement(app);
    private bool DeleteWindowPlacement(ManagedApp app)
    {
        var file = paths.WindowPlacement(app);
        if (!File.Exists(file)) return false;
        File.Delete(file);
        return true;
    }
    /// <summary>Explicit, user-initiated report for one app (see ProblemReport for what it contains).</summary>
    public string CreateProblemReport(string id, string target, string? note = null)
    {
        var app = Apps.SingleOrDefault(x => x.Id == id) ?? throw new InvalidOperationException("The application is not in the library.");
        return ProblemReport.Create(paths, app, target, note);
    }
    public string ExportDiagnostics(string target)
    {
        var report = new
        {
            Product = "AndroDos", Version = Core.Product.VersionName, OS = Environment.OSVersion.ToString(),
            Architecture = System.Runtime.InteropServices.RuntimeInformation.OSArchitecture.ToString(),
            EngineConfigured = EngineConfigured(),
            ApplicationCount = Apps.Count, Isolation = "AndroDos engine run-app: a persistent AppContainer profile per app (in qualification)",
            CreatedUtc = DateTimeOffset.UtcNow
        };
        // No app list, source paths, logs, account data or network upload.
        JsonFiles.Save(target, report);
        return target;
    }
    /// <summary>Whether the engine bundle in Settings is complete (see <see cref="EngineBundle.Open"/>).</summary>
    public bool EngineConfigured()
    {
        try { EngineBundle.Open(Settings.EngineBundle); return true; }
        catch (Exception e) when (e is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException) { return false; }
    }
    private void Log(string action, CommandResult result) => JsonFiles.Save(
        Path.Combine(paths.Logs, DateTimeOffset.UtcNow.ToString("yyyyMMdd-HHmmss-fff") + "-" + action + ".json"), result);
    public void Dispose()
    {
        foreach (var process in launches) process.Dispose();
        gate.Dispose();
    }
}
