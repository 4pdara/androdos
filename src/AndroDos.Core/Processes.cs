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
public sealed record EngineBundle(string Root, string Engine, string Runtime, string Framework, string FrameworkSha256)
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
    /// <c>AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK SHA256 DATA_ROOT APP_ID [--internet]</c>.
    /// The app runs in its own persistent AppContainer profile (AndroDos.App.APP_ID) over
    /// DATA_ROOT\APP_ID\first. Network access (--internet, the internetClient capability)
    /// is granted only when the manifest requests android.permission.INTERNET.
    /// </summary>
    public static CommandSpec App(Settings settings, ManagedApp app, string apk, string dataRoot)
    {
        var bundle = EnsureConfigured(settings, app.Engine);
        // The engine accepts [A-Za-z0-9._], at most 50 characters; the catalog ID is a 32-digit GUID.
        if (!Guid.TryParseExact(app.Id, "N", out _)) throw new InvalidDataException("Invalid application ID.");
        var arguments = new List<string> { "run-app", bundle.Runtime, Path.GetFullPath(apk), bundle.Framework,
            bundle.FrameworkSha256, Path.GetFullPath(dataRoot), app.Id };
        if (app.Identity.Internet) arguments.Add("--internet");
        return new(bundle.Engine, arguments.ToArray(), bundle.Root);
    }
}
