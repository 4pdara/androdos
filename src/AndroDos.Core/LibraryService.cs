using System.Diagnostics;

namespace AndroDos.Core;

public sealed class LibraryService(AppPaths paths, ICommandRunner? runner = null,
    Func<string, CancellationToken, Task<ApkIdentity>>? verifier = null) : IDisposable
{
    private readonly ICommandRunner runner = runner ?? new CommandRunner();
    // AndroDos's own APK Signature Scheme v2/v3 verifier; replaceable in tests.
    private readonly Func<string, CancellationToken, Task<ApkIdentity>> verify = verifier ?? ApkVerifier.VerifyAsync;
    private readonly SemaphoreSlim gate = new(1, 1);
    private readonly List<Process> launches = [];
    public AppPaths Paths => paths;
    public Settings Settings => JsonFiles.Load(paths.SettingsFile, new Settings());
    public IReadOnlyList<ManagedApp> Apps => JsonFiles.Load(paths.CatalogFile, new List<ManagedApp>());
    public void SaveSettings(Settings settings) => JsonFiles.Save(paths.SettingsFile, settings);
    public event Action<string>? Status;

    public async Task<ManagedApp> ImportAsync(string source, EngineKind engine, string? displayName = null,
        CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        string? snapshot = null;
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var settings = Settings;
            EngineCommands.EnsureConfigured(settings, engine);
            Status?.Invoke("בודק את קובץ האפליקציה…");
            snapshot = await ApkFiles.SnapshotAsync(source, paths, token);
            var digest = await ApkFiles.HashAsync(snapshot, token);
            Status?.Invoke("מאמת חתימה וזהות…");
            ApkIdentity identity;
            try { identity = await verify(snapshot, token); }
            catch (Exception e) when (e is InvalidDataException or IOException or System.Security.Cryptography.CryptographicException)
            {
                Log("verification", new CommandResult(1, "", e.Message));
                throw new InvalidDataException("APK signature verification failed. " + e.Message, e);
            }
            Log("verification", new CommandResult(0, System.Text.Json.JsonSerializer.Serialize(identity), ""));
            var catalog = Apps.ToList();
            var existing = catalog.FirstOrDefault(x => x.Identity.Package == identity.Package && x.Engine == engine);
            if (existing is not null) VerificationFacts.CheckUpdate(existing.Identity, identity);
            var cached = paths.Apk(digest);
            if (!File.Exists(cached)) File.Move(snapshot, cached);
            else if (await ApkFiles.HashAsync(cached, token) != digest)
                throw new InvalidDataException("Cached APK was modified. Remove the damaged cached file before retrying.");
            var app = new ManagedApp(existing?.Id ?? Guid.NewGuid().ToString("N"), identity, engine, digest,
                string.IsNullOrWhiteSpace(displayName) ? Path.GetFileNameWithoutExtension(source) : displayName.Trim(), DateTimeOffset.UtcNow);
            Directory.CreateDirectory(paths.Data(app));
            Status?.Invoke("מתקין את האפליקציה…");
            var install = await runner.RunAsync(EngineCommands.App(settings, engine, cached, paths.Data(app), true),
                TimeSpan.FromMinutes(5), token);
            Log("install-" + app.Id, install);
            if (install.ExitCode != 0) throw new InvalidOperationException("Installation failed. See the local logs for details.");
            if (existing is not null) catalog.Remove(existing);
            catalog.Add(app);
            JsonFiles.Save(paths.CatalogFile, catalog);
            Status?.Invoke("האפליקציה נוספה לספרייה");
            return app;
        }
        finally
        {
            if (snapshot is not null && File.Exists(snapshot)) File.Delete(snapshot);
            gate.Release();
        }
    }

    public async Task<Process> LaunchAsync(ManagedApp app, CancellationToken token = default)
    {
        var apk = paths.Apk(app.Sha256);
        if (!File.Exists(apk) || await ApkFiles.HashAsync(apk, token) != app.Sha256)
            throw new InvalidDataException("The stored APK is missing or has changed. Reimport it before running.");
        Directory.CreateDirectory(paths.Data(app));
        var command = EngineCommands.App(Settings, app.Engine, apk, paths.Data(app), false);
        var process = Process.Start(CommandRunner.StartInfo(command)) ?? throw new IOException("Could not launch application.");
        launches.Add(process);
        var log = Path.Combine(paths.Logs, DateTimeOffset.UtcNow.ToString("yyyyMMdd-HHmmss-fff") + "-launch-" + app.Id);
        _ = MonitorLaunchAsync(process, log);
        Status?.Invoke("נשלחה בקשת פתיחה. הצלחת ההרצה תלויה בתאימות האפליקציה.");
        return process;
    }
    private async Task MonitorLaunchAsync(Process process, string log)
    {
        async Task Drain(StreamReader reader, string file)
        {
            try
            {
                using var writer = File.CreateText(file);
                var buffer = new char[4096];
                long written = 0;
                int count;
                while ((count = await reader.ReadAsync(buffer)) > 0)
                {
                    var keep = (int)Math.Min(count, Math.Max(0, 8 * 1024 * 1024 - written));
                    if (keep > 0) await writer.WriteAsync(buffer.AsMemory(0, keep));
                    written += keep;
                    await writer.FlushAsync();
                }
            }
            catch (Exception e) when (e is IOException or ObjectDisposedException) { /* Application shutting down. */ }
        }
        try
        {
            var output = Drain(process.StandardOutput, log + ".stdout.txt");
            var error = Drain(process.StandardError, log + ".stderr.txt");
            await process.WaitForExitAsync();
            JsonFiles.Save(log + ".exit.json", new ProblemReport.LaunchExit(process.ExitCode, DateTimeOffset.UtcNow));
            // Do not await pipes: Gesher may leave detached service/app processes running.
            _ = Task.WhenAll(output, error);
            if (process.ExitCode != 0) Status?.Invoke("מנוע ההרצה נסגר עם שגיאה. פרטים ביומן המקומי.");
        }
        catch (Exception e) when (e is InvalidOperationException or ObjectDisposedException) { }
    }
    public async Task RemoveFromLibraryAsync(string id, CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        try
        {
            await using var stateLock = await StateLock.AcquireAsync(paths, token);
            var apps = Apps.Where(x => x.Id != id).ToList();
            JsonFiles.Save(paths.CatalogFile, apps);
            // Keep engine data and cached APKs. This is explicitly a library removal, not an engine uninstall.
        }
        finally { gate.Release(); }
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
            Product = "AndroDos", Version = "0.1.0", OS = Environment.OSVersion.ToString(),
            Architecture = System.Runtime.InteropServices.RuntimeInformation.OSArchitecture.ToString(),
            GesherConfigured = File.Exists(Settings.GesherPath),
            ApplicationCount = Apps.Count, Isolation = "Windows user token; no AppContainer boundary in v0.1",
            CreatedUtc = DateTimeOffset.UtcNow
        };
        // No app list, source paths, logs, account data or network upload.
        JsonFiles.Save(target, report);
        return target;
    }
    private void Log(string action, CommandResult result) => JsonFiles.Save(
        Path.Combine(paths.Logs, DateTimeOffset.UtcNow.ToString("yyyyMMdd-HHmmss-fff") + "-" + action + ".json"), result);
    public void Dispose()
    {
        foreach (var process in launches) process.Dispose();
        gate.Dispose();
    }
}
