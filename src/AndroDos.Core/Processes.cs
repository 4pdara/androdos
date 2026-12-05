using System.Diagnostics;
using System.Text;

namespace AndroDos.Core;

public interface ICommandRunner
{
    Task<CommandResult> RunAsync(CommandSpec command, TimeSpan timeout, CancellationToken token);
}
public sealed class CommandRunner : ICommandRunner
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
        start.Environment["GESHER_APP_WINDOW"] = "window";
        return start;
    }
    private static async Task<string> CaptureAsync(StreamReader reader)
    {
        var capture = new StringBuilder();
        var buffer = new char[4096];
        int count;
        while ((count = await reader.ReadAsync(buffer)) > 0)
            if (capture.Length < 131072) capture.Append(buffer, 0, Math.Min(count, 131072 - capture.Length));
        return capture.ToString();
    }
    public async Task<CommandResult> RunAsync(CommandSpec command, TimeSpan timeout, CancellationToken token)
    {
        using var process = Process.Start(StartInfo(command)) ?? throw new IOException("Could not start runtime.");
        var stdout = CaptureAsync(process.StandardOutput);
        var stderr = CaptureAsync(process.StandardError);
        using var deadline = CancellationTokenSource.CreateLinkedTokenSource(token);
        deadline.CancelAfter(timeout);
        try
        {
            await process.WaitForExitAsync(deadline.Token);
            // A detached child might keep a pipe open after the CLI exits.
            await Task.WhenAll(stdout, stderr).WaitAsync(TimeSpan.FromSeconds(8), token);
            return new(process.ExitCode, await stdout, await stderr);
        }
        catch
        {
            if (!process.HasExited) process.Kill(true);
            throw;
        }
    }
}

public static class EngineCommands
{
    /// <summary>Absolute path of a Windows system tool (System32). Never resolved through PATH.</summary>
    public static string SystemTool(params string[] parts)
    {
        var system = Environment.GetFolderPath(Environment.SpecialFolder.System);
        if (string.IsNullOrEmpty(system)) system = @"C:\Windows\System32"; // command construction only; running needs Windows
        return Path.Combine([system, .. parts]);
    }
    public static string CheckPath(string path, string expectedName)
    {
        if (string.IsNullOrWhiteSpace(path)) throw new InvalidOperationException("Configure the runtime in Settings first.");
        path = Path.GetFullPath(path);
        if (!Path.GetFileName(path).Equals(expectedName, StringComparison.OrdinalIgnoreCase) || !File.Exists(path))
            throw new FileNotFoundException("Select " + expectedName + ".", path);
        return path;
    }
    /// <summary>Fails before any file work when the chosen engine is not installed.</summary>
    public static void EnsureConfigured(Settings settings, EngineKind engine)
    {
        if (engine != EngineKind.Gesher)
            throw new InvalidOperationException("This application's engine was removed. Add the APK again with an available engine.");
        CheckPath(settings.GesherPath, "gesher-app.ps1");
    }
    public static CommandSpec App(Settings settings, EngineKind engine, string apk, string data, bool install)
    {
        if (engine != EngineKind.Gesher)
            throw new InvalidOperationException("This application's engine was removed. Add the APK again with an available engine.");
        var script = CheckPath(settings.GesherPath, "gesher-app.ps1");
        // Absolute system PowerShell path avoids PATH-based executable substitution.
        var powershell = SystemTool("WindowsPowerShell", "v1.0", "powershell.exe");
        var args = new List<string> { "-NoLogo", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script };
        args.AddRange(install ? ["install", apk] : [apk, "--window"]);
        return new(powershell, args.ToArray(), Path.GetDirectoryName(script)!);
    }
}
