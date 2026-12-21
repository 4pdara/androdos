using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

// Stored by number. 0 and 1 were external engines that have been removed; such
// catalog entries stay listed but cannot be launched until the APK is added
// again. AndroDos is the project's own independent engine (run-app).
public enum EngineKind { AndroDos = 2 }
/// <param name="EngineBundle">Folder of the AndroDos engine bundle (see <see cref="AndroDos.Core.EngineBundle"/>).</param>
public sealed record Settings(string EngineBundle = "", bool Dark = true);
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
public sealed record ManagedApp(string Id, ApkIdentity Identity, EngineKind Engine,
    string Sha256, string DisplayName, DateTimeOffset ImportedAt, string[]? Splits = null, string[]? SplitNames = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    AppMark? Mark = null,
    [property: System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    DateTimeOffset? MarkedAt = null)
{
    [System.Text.Json.Serialization.JsonIgnore]
    public bool IsBundle => Splits is { Length: > 0 };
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
            throw new InvalidDataException("The update is signed by a different key. Key rotation is not supported yet.");
        if (next.VersionCode < previous.VersionCode)
            throw new InvalidDataException("Downgrading an installed application is blocked.");
    }
}
