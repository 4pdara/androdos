using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

// Stored by number. 0 and 1 were external engines that have been removed; such
// catalog entries stay listed but cannot be launched until the APK is added
// again. AndroDos is the project's own independent engine (run-app).
public enum EngineKind { AndroDos = 2 }
/// <param name="EngineBundle">Folder of the AndroDos engine bundle (see <see cref="AndroDos.Core.EngineBundle"/>).</param>
/// <param name="MicroG">The user turned microG on (<see cref="Core.MicroG"/>); off by default.</param>
/// <param name="MicroGAccount">The user agreed that microG registers this computer with Google, for a Google account and
/// for push; off by default, and nothing without <paramref name="MicroG"/>.</param>
/// <param name="MicroGPush">The user wants notifications of closed apps too (<see cref="PushBackground"/>); off by default,
/// and nothing without <paramref name="MicroGAccount"/>.</param>
/// <param name="Google">The user turned Google's own packages on (<see cref="GooglePackages"/>); off by default, and never with microG.</param>
/// <param name="BlockAds">Apps do not find ad servers (docs/ADS.md). Null: the user was not asked yet, and ads show.</param>
/// <param name="SiteKinds">Kinds of sites that apps do not find, with commas between them (<see cref="SiteBlocking"/>); null for none, as at first.</param>
/// <param name="SitesAllowed">The user's own domains that are never refused, likewise.</param>
/// <param name="SitesRefused">Those that always are.</param>
/// <param name="SafeYouTube">YouTube's restricted mode in the apps.</param>
/// <param name="BlockBrowsers">Browsers are not added and not opened (<see cref="AppBlocking"/>).</param>
/// <param name="AppsAllowed">Packages that are never refused, with commas between them.</param>
/// <param name="AppsRefused">Those that always are.</param>
public sealed record Settings(string EngineBundle = "", bool Dark = true, bool MicroG = false, bool Google = false, bool MicroGAccount = false,
    bool MicroGPush = false,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)] bool? BlockAds = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)] string? SiteKinds = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)] string? SitesAllowed = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)] string? SitesRefused = null,
    bool SafeYouTube = false, bool BlockBrowsers = false,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)] string? AppsAllowed = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)] string? AppsRefused = null)
{
    /// <summary>All three: microG, the account, and messages for closed apps.</summary>
    public bool WakesApps => MicroG && MicroGAccount && MicroGPush;
}
/// <summary>A folder of system apps for the engine (run-app <c>--system-apps</c>, art/framework/SYSTEM-APPS.md), with
/// the SHA-256 of its manifest. The engine checks every file against it at each run.</summary>
public sealed record SystemAppsFolder(string Folder, string ManifestSha256);
/// <param name="Internet">The manifest requests android.permission.INTERNET; only then is the app run with network access.</param>
public sealed record ApkIdentity(string Package, long VersionCode, string VersionName,
    string Signers, int Scheme, string Abis, int MinSdk, int TargetSdk, bool Internet = false);
/// <param name="Sha256">The base APK (or the single APK) in the store.</param>
/// <param name="Splits">For an app installed from a bundle (.apks, .apkm, .xapk): the SHA-256 of each split APK
/// chosen for this PC, in the store like the base; null for a single APK (and in catalogs written before bundles).</param>
/// <param name="SplitNames">The splits' manifest names, in the same order as <paramref name="Splits"/>.</param>
/// <param name="Mark">The user's own mark ("עובד טוב", "עובד חלקית", "לא עובד"); null for none (and in catalogs
/// written before marks). It wins over the compatibility list (<see cref="Compatibility.Resolve"/>).</param>
/// <param name="MarkedAt">When the user set <paramref name="Mark"/>.</param>
/// <param name="Window">The app's window mode (<see cref="AppWindowMode"/>); null is
/// <see cref="AppWindowMode.Automatic"/> (and catalogs written before window modes).</param>
/// <param name="FirstImportedAt">When the app was first added, once an update replaced <paramref name="ImportedAt"/>;
/// null for an app that was never updated (and in catalogs written before it was kept).</param>
/// <param name="ShowsAds">True: this app shows ads also while they are blocked (docs/ADS.md); null for the rest.</param>
public sealed record ManagedApp(string Id, ApkIdentity Identity, EngineKind Engine,
    string Sha256, string DisplayName, DateTimeOffset ImportedAt, string[]? Splits = null, string[]? SplitNames = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    AppMark? Mark = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    DateTimeOffset? MarkedAt = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    AppWindowMode? Window = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    DateTimeOffset? FirstImportedAt = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    bool? ShowsAds = null)
{
    /// <summary>When the user installed the app; updates do not change it.</summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public DateTimeOffset InstalledAt => FirstImportedAt ?? ImportedAt;
    [System.Text.Json.Serialization.JsonIgnore]
    public bool IsBundle => Splits is { Length: > 0 };
    /// <summary>The window mode the app opens in (null in the catalog: automatic).</summary>
    [System.Text.Json.Serialization.JsonIgnore]
    public AppWindowMode WindowMode => Window ?? AppWindowMode.Automatic;
}

/// <summary>
/// How an app's window opens (run-app <c>--window</c>; art/framework/WINDOW-HOST.md "Window modes").
/// Sizes are dp, converted with the window's monitor DPI as the display density is (160 x DPI / 96),
/// and kept inside the monitor's work area. A size and position the user gives the window are kept
/// by the engine per app and mode (<see cref="AppPaths.WindowPlacement"/>) and restored on the next run.
/// Stored by name in the catalog (<see cref="ManagedApp.Window"/>).
/// </summary>
[System.Text.Json.Serialization.JsonConverter(typeof(System.Text.Json.Serialization.JsonStringEnumConverter<AppWindowMode>))]
public enum AppWindowMode
{
    /// <summary>As <see cref="Phone"/>, on its side for an app locked to landscape; an app for
    /// tablets alone as <see cref="Regular"/>. The default.</summary>
    Automatic,
    /// <summary>Portrait, 412 x 915 dp.</summary>
    Phone,
    /// <summary>Landscape, 1280 x 800 dp.</summary>
    Tablet,
    /// <summary>1280 x 800 dp where Windows places a new window (the window before modes).</summary>
    Regular,
    /// <summary>The whole monitor, without a frame (Alt+F4 closes it).</summary>
    FullScreen
}

public static class AppWindowModes
{
    /// <summary>The engine's name for a mode (run-app <c>--window MODE</c>).</summary>
    public static string EngineName(AppWindowMode mode) => mode switch
    {
        AppWindowMode.Automatic => "auto",
        AppWindowMode.Phone => "phone",
        AppWindowMode.Tablet => "tablet",
        AppWindowMode.Regular => "regular",
        AppWindowMode.FullScreen => "fullscreen",
        _ => throw new ArgumentOutOfRangeException(nameof(mode))
    };
    /// <summary>A mode from the engine's name (the CLI takes these).</summary>
    public static AppWindowMode Parse(string name) => name.ToLowerInvariant() switch
    {
        "auto" or "automatic" => AppWindowMode.Automatic,
        "phone" => AppWindowMode.Phone,
        "tablet" => AppWindowMode.Tablet,
        "regular" => AppWindowMode.Regular,
        "fullscreen" => AppWindowMode.FullScreen,
        _ => throw new ArgumentException("window takes auto, phone, tablet, regular, fullscreen or reset.")
    };
}
public sealed record CommandSpec(string File, string[] Arguments, string WorkingDirectory);
public sealed record CommandResult(int ExitCode, string Output, string Error);

public sealed class AppPaths
{
    public string Root { get; }
    public string SettingsFile => Path.Combine(Root, "settings.json");
    public string CatalogFile => Path.Combine(Root, "apps.json");
    public string Logs => Path.Combine(Root, "logs");
    public string Store => Path.Combine(Root, "apks");
    public string Staging => Path.Combine(Root, "staging");
    /// <summary>The engine's DATA_ROOT: each app's profile data is DataRoot\{app id}\first.</summary>
    public string DataRoot => Path.Combine(Root, "data");
    public AppPaths(string? root = null)
    {
        Root = Path.GetFullPath(root ?? Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AndroDos"));
        foreach (var path in new[] { Root, Logs, Store, Staging }) Directory.CreateDirectory(path);
    }
    public string Apk(string digest)
    {
        if (!Regex.IsMatch(digest, "^[a-f0-9]{64}$")) throw new InvalidDataException("Invalid APK digest.");
        return Path.Combine(Store, digest + ".apk");
    }
    public string Data(ManagedApp app)
    {
        if (!Guid.TryParseExact(app.Id, "N", out _)) throw new InvalidDataException("Invalid application ID.");
        return Path.Combine(DataRoot, app.Id);
    }
    /// <summary>The app's shared storage (its /storage/emulated/0): files the user puts here are the app's
    /// "internal storage", and what the app saves there is here. Only this app sees it.</summary>
    public string SharedStorage(ManagedApp app) => Path.Combine(Data(app), "first", "media", "0");
    /// <summary>The window size and position the user last gave the app's window, kept by the engine
    /// (DATA_ROOT\{app id}\window-placement.txt, written outside the app's AppContainer; see engine/src/sandbox.cpp).
    /// Deleting it returns the app to its mode's size.</summary>
    public string WindowPlacement(ManagedApp app) => Path.Combine(Data(app), "window-placement.txt");
    /// <summary>The user's decisions about the microphone, location, camera and Bluetooth (<see cref="Core.DeviceAccess"/>).</summary>
    public string DeviceAccess(ManagedApp app) => Path.Combine(Data(app), "device-access.txt");
    /// <summary>A picture of the user's in the webcam's place (<see cref="Core.CameraPicture"/>).</summary>
    public string CameraPicture(ManagedApp app) => Path.Combine(Data(app), "camera-picture.bin");
    /// <summary>The user's decision about the app's notifications (<see cref="AppNotifications"/>).</summary>
    public string Notifications(ManagedApp app) => Path.Combine(Data(app), "notifications.txt");
    /// <summary>What the X of the app's window does (<see cref="AppBackground"/>).</summary>
    public string Background(ManagedApp app) => Path.Combine(Data(app), "background.txt");
    /// <summary>The app's name and package for the engine's questions (<see cref="Core.DeviceAccess.WriteName"/>).</summary>
    public string EngineAppName(ManagedApp app) => Path.Combine(Data(app), "app-name.txt");
}

public static class JsonFiles
{
    public static readonly JsonSerializerOptions Options = new() { WriteIndented = true };
    public static T Load<T>(string path, T fallback) => File.Exists(path)
        ? JsonSerializer.Deserialize<T>(File.ReadAllText(path), Options)
          ?? throw new InvalidDataException("Empty JSON document: " + path) : fallback;
    public static void Save<T>(string path, T value)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(value, Options));
            File.Move(temporary, path, true);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }
}

public static class VerificationFacts
{
    public static void CheckUpdate(ApkIdentity previous, ApkIdentity next)
    {
        if (previous.Package != next.Package || previous.Signers != next.Signers)
            throw InstallRefusals.Create(InstallRefusal.SignerChanged, "The update is signed by a different key. Key rotation is not supported yet.");
        if (next.VersionCode < previous.VersionCode)
            throw InstallRefusals.Create(InstallRefusal.OlderVersion, "Downgrading an installed application is blocked.");
    }
}
