using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

public enum EngineKind { WinApk, Gesher }
public sealed record Settings(string WinApkPath = "", string GesherPath = "", bool Dark = true);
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
    public static ApkIdentity Parse(CommandResult result)
    {
        var facts = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var line in result.Output.Split('\n'))
        {
            var pair = line.TrimEnd('\r').Split('\t', 2);
            if (pair.Length != 2 || !Regex.IsMatch(pair[0], "^[A-Z]+$")) continue;
            if (!facts.TryAdd(pair[0], pair[1])) throw new InvalidDataException("Duplicate verification fact.");
        }
        string Get(string key) => facts.GetValueOrDefault(key, "");
        if (result.ExitCode is not (0 or 4) || Get("VERIFIED") != "1")
            throw new InvalidDataException("APK signature verification failed. " + Get("REASON"));
        var package = Get("PACKAGE");
        if (package.Length > 240 || !Regex.IsMatch(package, @"^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+$"))
            throw new InvalidDataException("Invalid Android package name.");
        var signers = Get("SIGNER").ToLowerInvariant().Split(',').Order(StringComparer.Ordinal).ToArray();
        if (signers.Length == 0 || signers.Any(x => !Regex.IsMatch(x, "^[a-f0-9]{64}$")) || signers.Distinct().Count() != signers.Length)
            throw new InvalidDataException("Missing or invalid signing certificate digest.");
        if (!long.TryParse(Get("VERSIONCODE"), out var version) || version < 0 ||
            !int.TryParse(Get("SCHEME"), out var scheme) || scheme is < 1 or > 3)
            throw new InvalidDataException("Invalid APK version or signature scheme.");
        int Number(string key) => int.TryParse(Get(key), out var n) ? n : 0;
        return new(package, version, Get("VERSIONNAME"), string.Join(',', signers), scheme,
            Get("ABIS"), Number("MINSDK"), Number("TARGETSDK"));
    }
    public static void CheckUpdate(ApkIdentity previous, ApkIdentity next)
    {
        if (previous.Package != next.Package || previous.Signers != next.Signers)
            throw new InvalidDataException("The update is signed by a different key. Key rotation is not supported yet.");
        if (next.VersionCode < previous.VersionCode)
            throw new InvalidDataException("Downgrading an installed application is blocked.");
    }
}
