using System.Runtime.Versioning;
using System.Text;
using Microsoft.Win32;

namespace AndroDos.Core;

/// <summary>
/// microG while no app runs, so that a message pushed to a closed app comes (art/framework/SYSTEM-APPS.md, "Apps that wake
/// others"): the engine's process for the system apps stays, and starts the app a message is for through this program. By the
/// user's choice only (<see cref="Settings.MicroGPush"/>); then AndroDos also starts it when the user signs in to Windows.
/// </summary>
public static class PushBackground
{
    /// <summary>This program's own arguments: an app for a message, microG at the sign-in to Windows, and its end.</summary>
    public const string Wake = "--wake", Start = "--background", End = "--end-background";

    private const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run", RunName = "AndroDos";

    private static string Folder(AppPaths paths) => Path.Combine(paths.DataRoot, ".system");

    /// <summary>What the engine starts for an app that is not running; it adds the app's ID (engine/src/sandbox.cpp, AppWaker).</summary>
    public static string Launcher(string program, string root) => string.Join('\n', "androdos-launcher 1", program, "--root", root, Wake) + "\n";

    public static void WriteLauncher(AppPaths paths, string program)
    {
        Directory.CreateDirectory(Folder(paths));
        var file = Path.Combine(Folder(paths), "launcher.txt");
        var text = Launcher(program, paths.Root);
        if (File.Exists(file) && File.ReadAllText(file) == text) return;
        File.WriteAllText(file + ".new", text, new UTF8Encoding(false));
        File.Move(file + ".new", file, true);
    }

    /// <summary>Whether the system apps' process runs, for an app or by itself.</summary>
    public static bool IsRunning(AppPaths paths) => Use(paths, _ => true);

    /// <summary>Ends the system apps' process and waits for it: their files are then free. True also when it did not run.</summary>
    public static async Task<bool> StopAsync(AppPaths paths, TimeSpan? limit = null)
    {
        if (!Use(paths, x => x.Set())) return true;
        for (var until = DateTime.UtcNow + (limit ?? TimeSpan.FromSeconds(20)); DateTime.UtcNow < until; await Task.Delay(200))
            if (!IsRunning(paths)) { await Task.Delay(500); return true; }
        return false;
    }

    private static bool Use(AppPaths paths, Func<EventWaitHandle, bool> use)
    {
        if (!OperatingSystem.IsWindows()) return false;
        try
        {
            if (!EventWaitHandle.TryOpenExisting(AppBackground.EventName(Folder(paths), "close"), out var found)) return false;
            using (found) return use(found);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }

    /// <summary>What Windows runs when its user signs in.</summary>
    public static string StartCommand(string program, string root) => $"\"{program}\" --root \"{Path.TrimEndingDirectorySeparator(root)}\" {Start}";

    /// <summary>Whether it starts with Windows. The entry is the user's own and is seen in Windows' settings (Startup apps).</summary>
    [SupportedOSPlatform("windows")]
    public static void StartWithWindows(string program, string root, bool on)
    {
        using var key = Registry.CurrentUser.CreateSubKey(RunKey);
        if (on) key.SetValue(RunName, StartCommand(program, root));
        else key.DeleteValue(RunName, throwOnMissingValue: false);
    }
}
