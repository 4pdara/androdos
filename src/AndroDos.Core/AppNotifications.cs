using System.Text;
using Microsoft.Win32;

namespace AndroDos.Core;

/// <summary>
/// The user's decision about an app's notifications, kept with the engine in DATA_ROOT\{app id}\notifications.txt
/// (engine/src/notifications.cpp), which the app cannot write. As on Android: an app for Android 12 or older may show
/// them until its user says no; an app for Android 13 (API 33) or newer asks first, and the engine keeps the answer.
/// A running app is held to a change from its next notification.
/// </summary>
public static class AppNotifications
{
    private const string Allowed = "notifications=allowed\n", Denied = "notifications=denied\n";
    public const string Permission = "android.permission.POST_NOTIFICATIONS";
    /// <summary>The first target API whose apps ask.</summary>
    public const int AskingTargetSdk = 33;

    public static bool Asks(ManagedApp app) => app.Identity.TargetSdk >= AskingTargetSdk;

    /// <summary>The decision that holds. Unasked only for an app that asks.</summary>
    public static DeviceDecision Read(AppPaths paths, ManagedApp app)
    {
        var file = paths.Notifications(app);
        if (!File.Exists(file)) return Asks(app) ? DeviceDecision.Unasked : DeviceDecision.Allowed;
        using var stream = DeviceAccess.Open(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        if (stream.Length != Allowed.Length) return DeviceDecision.Denied;  // also what the engine takes a damaged file for
        var data = new byte[Allowed.Length];
        stream.ReadExactly(data);
        return Encoding.ASCII.GetString(data) == Allowed ? DeviceDecision.Allowed : DeviceDecision.Denied;
    }

    /// <summary>Unasked forgets the decision: an app that asks may ask again, another may show them.</summary>
    public static void Set(AppPaths paths, ManagedApp app, DeviceDecision decision)
    {
        var file = paths.Notifications(app);
        if (decision == DeviceDecision.Unasked) { File.Delete(file); return; }
        Directory.CreateDirectory(paths.Data(app));
        File.WriteAllText(file + ".new", decision == DeviceDecision.Allowed ? Allowed : Denied);
        File.Move(file + ".new", file, overwrite: true);
    }

    /// <summary>What Windows keeps for a removed app: the name its notifications had (the engine removes it when a run
    /// ends, unless the engine was stopped), and the user's switch for it in Windows' own settings.</summary>
    public static void Forget(ManagedApp app)
    {
        if (!OperatingSystem.IsWindows()) return;
        foreach (var parent in new[] { @"Software\Classes\AppUserModelId\", @"Software\Microsoft\Windows\CurrentVersion\Notifications\Settings\" })
            try { Registry.CurrentUser.DeleteSubKeyTree(parent + "AndroDos.App." + app.Id, throwOnMissingSubKey: false); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or System.Security.SecurityException) { /* A name without an app does nothing. */ }
    }
}
