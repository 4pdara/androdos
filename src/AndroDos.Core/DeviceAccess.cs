using System.Text;

namespace AndroDos.Core;

/// <summary>What an app may use of this PC only when its user says so (art/framework/DEVICE-ACCESS.md).</summary>
public enum AppDevice { Microphone, Location, Camera, Bluetooth }

/// <summary>The user's decision about a device for one app. Unasked: the engine asks when the app first wants it.</summary>
public enum DeviceDecision { Unasked, Allowed, Denied }

/// <summary>
/// The decisions, kept with the engine in DATA_ROOT\{app id}\device-access.txt (engine/src/device_access.cpp), which
/// the app cannot write: one "microphone=allowed" or "camera=denied" line each. The engine asks and writes the
/// answer, the manager shows and changes it. A running app loses a device at its next use of it.
/// </summary>
public static class DeviceAccess
{
    private const int MaxFile = 256;
    private static readonly string[] Names = ["microphone", "location", "camera", "bluetooth"];
    private static readonly string[][] Permissions =
        [["android.permission.RECORD_AUDIO"],
         ["android.permission.ACCESS_FINE_LOCATION", "android.permission.ACCESS_COARSE_LOCATION"],
         ["android.permission.CAMERA"],
         // Since Android 12, and the two before it.
         ["android.permission.BLUETOOTH_SCAN", "android.permission.BLUETOOTH_CONNECT", "android.permission.BLUETOOTH_ADVERTISE",
          "android.permission.BLUETOOTH", "android.permission.BLUETOOTH_ADMIN"]];

    public static IReadOnlyList<AppDevice> All { get; } = [AppDevice.Microphone, AppDevice.Location, AppDevice.Camera, AppDevice.Bluetooth];
    /// <summary>The engine's name for a device (its file and the CLI).</summary>
    public static string EngineName(AppDevice device) => Names[(int)device];
    public static AppDevice Parse(string name) => Array.IndexOf(Names, name.ToLowerInvariant()) is var at and >= 0 ? (AppDevice)at
        : throw new ArgumentException("A device is microphone, location, camera or bluetooth.");

    /// <summary>The devices an app can ask for: those its manifest requests.</summary>
    public static IReadOnlySet<AppDevice> Requested(IEnumerable<string> permissions)
    {
        var requested = permissions.ToHashSet(StringComparer.Ordinal);
        return All.Where(x => Permissions[(int)x].Any(requested.Contains)).ToHashSet();
    }

    /// <summary>All four decisions. A file that is not as the engine writes it counts as no decision, as in the engine.</summary>
    public static IReadOnlyDictionary<AppDevice, DeviceDecision> Read(AppPaths paths, ManagedApp app)
    {
        if (!File.Exists(paths.DeviceAccess(app))) return Decisions("");
        using var file = Open(paths.DeviceAccess(app), FileMode.Open, FileAccess.Read, FileShare.Read);
        return Decisions(Text(file));
    }

    /// <summary>Changes one decision; Unasked forgets it, so the user is asked again.</summary>
    public static void Set(AppPaths paths, ManagedApp app, AppDevice device, DeviceDecision decision)
    {
        Directory.CreateDirectory(paths.Data(app));
        using var file = Open(paths.DeviceAccess(app), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        var decisions = Decisions(Text(file));
        decisions[device] = decision;
        var text = string.Concat(All.Where(x => decisions[x] != DeviceDecision.Unasked)
            .Select(x => $"{EngineName(x)}={(decisions[x] == DeviceDecision.Allowed ? "allowed" : "denied")}\n"));
        file.Position = 0;
        file.Write(Encoding.ASCII.GetBytes(text));
        file.SetLength(file.Position);
    }

    /// <summary>The name the engine's question calls the app by: its name in the library, and its package.</summary>
    public static void WriteName(AppPaths paths, ManagedApp app)
    {
        static string Line(string text) => new(text.Where(x => !char.IsControl(x)).Take(100).ToArray());
        Directory.CreateDirectory(paths.Data(app));
        File.WriteAllText(paths.EngineAppName(app), Line(app.DisplayName) + "\n" + Line(app.Identity.Package) + "\n");
    }

    /// <summary>The engine writes the file in place, in one step, and nobody else may have it open meanwhile.</summary>
    internal static FileStream Open(string path, FileMode mode, FileAccess access, FileShare share)
    {
        for (var attempt = 0; ; attempt++)
        {
            try { return new FileStream(path, mode, access, share); }
            catch (IOException e) when (e is not (FileNotFoundException or DirectoryNotFoundException) && attempt < 20) { Thread.Sleep(25); }
        }
    }

    private static string Text(FileStream file)
    {
        if (file.Length > MaxFile) return "\n";  // not as written
        var data = new byte[file.Length];
        file.ReadExactly(data);
        return Encoding.ASCII.GetString(data);
    }

    private static Dictionary<AppDevice, DeviceDecision> Decisions(string text)
    {
        var none = All.ToDictionary(x => x, _ => DeviceDecision.Unasked);
        var read = new Dictionary<AppDevice, DeviceDecision>(none);
        if (text.Length == 0) return none;
        if (!text.EndsWith('\n')) return none;
        foreach (var line in text[..^1].Split('\n'))
        {
            var parts = line.Split('=');
            if (parts.Length != 2 || Array.IndexOf(Names, parts[0]) is not (var at and >= 0) || parts[1] is not ("allowed" or "denied")
                || read[(AppDevice)at] != DeviceDecision.Unasked) return none;
            read[(AppDevice)at] = parts[1] == "allowed" ? DeviceDecision.Allowed : DeviceDecision.Denied;
        }
        return read;
    }
}
