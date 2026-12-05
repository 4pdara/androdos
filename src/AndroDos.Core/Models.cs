using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

// Stored by number. 0 was the removed external Win.apk engine; such catalog
// entries stay listed but cannot be launched until reinstalled.
public enum EngineKind { Gesher = 1 }
public sealed record Settings(string GesherPath = "", bool Dark = true);
public sealed record ApkIdentity(string Package, long VersionCode, string VersionName,
    string Signers, int Scheme, string Abis, int MinSdk, int TargetSdk);
public sealed record ManagedApp(string Id, ApkIdentity Identity, EngineKind Engine,
    string Sha256, string DisplayName, DateTimeOffset ImportedAt);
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
        return Path.Combine(Root, "data", app.Id);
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
