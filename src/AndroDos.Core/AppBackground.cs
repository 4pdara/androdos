using System.Runtime.InteropServices;
using System.Text;

namespace AndroDos.Core;

/// <summary>
/// What the X of an app's window does, and the apps that go on without a window (art/framework/BACKGROUND-HOST.md).
/// The user's choice is in DATA_ROOT\{app id}\background.txt, which the app cannot write; the engine reads it at each X.
/// A running app's engine holds named events in the user's session, by which any program of the user finds it,
/// opens its window or ends it, also an app that an earlier manager window started. They end with the engine.
/// </summary>
public static class AppBackground
{
    private const string Keeps = "close=background\n";

    /// <summary>Whether the X keeps the app running. Anything but what <see cref="Set"/> writes is no, as for the engine.</summary>
    public static bool Read(AppPaths paths, ManagedApp app)
    {
        var file = paths.Background(app);
        if (!File.Exists(file)) return false;
        using var stream = DeviceAccess.Open(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (stream.Length != Keeps.Length) return false;
        var data = new byte[Keeps.Length];
        stream.ReadExactly(data);
        return Encoding.ASCII.GetString(data) == Keeps;
    }

    public static void Set(AppPaths paths, ManagedApp app, bool keepsRunning)
    {
        var file = paths.Background(app);
        if (!keepsRunning) { File.Delete(file); return; }
        Directory.CreateDirectory(paths.Data(app));
        File.WriteAllText(file + ".new", Keeps);
        File.Move(file + ".new", file, overwrite: true);
    }

    /// <summary>The app runs and its window is closed.</summary>
    public static bool IsHidden(AppPaths paths, ManagedApp app) => Use(paths, app, "hidden", x => x.WaitOne(0));

    /// <summary>A notification of the running app waits for its user, who has not opened the app since it came: its icons have
    /// a dot, as on Android. False for an engine that does not say.</summary>
    public static bool HasNotice(AppPaths paths, ManagedApp app) => Use(paths, app, "notice", x => x.WaitOne(0));

    /// <summary>The app runs, with a window or without, and is not ending. False for an engine without background work.</summary>
    public static bool IsRunning(AppPaths paths, ManagedApp app) => Use(paths, app, "open", _ => true);

    /// <summary>Whether an engine still holds the app's files, also one whose app is ending (AppRun in engine/src/sandbox.cpp).</summary>
    public static bool HasEngine(AppPaths paths, ManagedApp app)
    {
        if (!OperatingSystem.IsWindows()) return false;
        try
        {
            if (!Mutex.TryOpenExisting(@"Local\AndroDos.AppRun." + Hash(paths.Data(app)), out var found)) return false;
            found.Dispose();
            return true;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return true; }
    }

    /// <summary>Opens the running app's window. False when it does not run.</summary>
    public static bool Open(AppPaths paths, ManagedApp app)
    {
        // The app's window may then come in front of this one, where the user asked for it.
        if (OperatingSystem.IsWindows()) AllowSetForegroundWindow(AnyProcess);
        return Use(paths, app, "open", x => x.Set());
    }

    /// <summary>Ends the running app; its engine ends one that does not answer after ten seconds. False when it does not run.</summary>
    public static bool Close(AppPaths paths, ManagedApp app) => Use(paths, app, "close", x => x.Set());

    /// <summary>The app's link.txt has an address for it (<see cref="AppLinks"/>). False when it does not run, or its engine is an older one.</summary>
    public static bool TakeLink(AppPaths paths, ManagedApp app) => Use(paths, app, "link", x => x.Set());

    /// <summary>The app was started long ago, does nothing and has never shown a window (engine/src/background.cpp, RunWatch).</summary>
    public static bool IsStuck(AppPaths paths, ManagedApp app) => Use(paths, app, "stuck", x => x.WaitOne(0));

    /// <summary>Ends the app at once, whatever it does, also before its code runs. False when the engine is an older one or
    /// the app does not run.</summary>
    public static bool End(AppPaths paths, ManagedApp app) => Use(paths, app, "end", x => x.Set());

    /// <summary>The name of one of the app's events: FNV-1a over the UTF-16 units of its folder's path, with A-Z made
    /// small (engine/src/background_text.cpp, background_event).</summary>
    public static string EventName(string folder, string what) => @"Local\AndroDos.App." + Hash(folder) + "." + what;

    private static string Hash(string folder)
    {
        var hash = 14695981039346656037UL;
        foreach (var c in folder) hash = unchecked((hash ^ (c is >= 'A' and <= 'Z' ? (ulong)(c + 32) : c)) * 1099511628211UL);
        return hash.ToString(System.Globalization.CultureInfo.InvariantCulture);
    }

    private static bool Use(AppPaths paths, ManagedApp app, string what, Func<EventWaitHandle, bool> use)
    {
        if (!OperatingSystem.IsWindows()) return false;
        try
        {
            if (!EventWaitHandle.TryOpenExisting(EventName(paths.Data(app), what), out var found)) return false;
            using (found) return use(found);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }

    private const int AnyProcess = -1;  // ASFW_ANY
    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AllowSetForegroundWindow(int process);
}
