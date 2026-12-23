using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

public enum GoogleRefusal { Missing, Changed, Signer, Package, NotX64, Place }

/// <summary>Why delivered Google packages were not installed. Nothing of them is kept then.</summary>
/// <param name="files">The files it is about, by the names the list gives them.</param>
public sealed class GooglePackagesException(GoogleRefusal reason, IReadOnlyList<string> files, string detail)
    : Exception(reason + ": " + string.Join(", ", files) + (detail.Length > 0 ? ". " + detail : ""))
{
    public GoogleRefusal Reason => reason;
    public IReadOnlyList<string> Files => files;

    /// <summary>For the user.</summary>
    public string Text
    {
        get
        {
            var names = string.Join(", ", files);
            return reason switch
            {
                GoogleRefusal.Missing => $"בתיקייה חסרים קבצים שהגרסה הזאת צריכה: {names}.",
                GoogleRefusal.Changed => $"הקובץ {names} אינו זהה לקובץ שהגרסה הזאת מכירה. ייתכן שזו גרסה אחרת, או שהקובץ נפגם בהעתקה.",
                GoogleRefusal.Signer => $"הקובץ {names} אינו חתום בחתימה של Google שהגרסה הזאת מכירה.",
                GoogleRefusal.Package => $"הקובץ {names} אינו החבילה או הגרסה הרשומה עבורו.",
                GoogleRefusal.NotX64 => $"הקובץ {names} מיועד למעבד אחר, ולא למחשב הזה (x86_64).",
                _ => "אי אפשר לשמור את הקבצים בתוך תיקייה של קוד המקור.",
            };
        }
    }
}

/// <summary>
/// The Google packages this version accepts: art/google/gms-inputs.lock.json, built into the program, and empty until
/// the owner delivers them (docs/GOOGLE-SERVICES.md). Every fact about a file is pinned in it, so nothing about a
/// delivered file is taken from the file itself.
/// </summary>
public sealed partial class GoogleLock
{
    /// <param name="File">The delivered file's name.</param>
    /// <param name="Directory">Where it is installed: priv-app/NAME or app/NAME; the splits of a package share it.</param>
    /// <param name="User">The package's android:sharedUserId if it applies on this Android version, else its name: the packages of one user share a process.</param>
    /// <param name="Persistent">android:persistent: started with the first app.</param>
    public sealed record Package(string File, string Name, long VersionCode, long Bytes, string Sha256, IReadOnlyList<string> Signers,
        string Directory, string User, bool Persistent)
    {
        public string Path => Directory + "/" + File;
    }
    /// <summary>A file for the device's /system/etc (permissions, sysconfig or default-permissions).</summary>
    public sealed record Configuration(string File, string Path, long Bytes, string Sha256);

    public IReadOnlyList<Package> Packages { get; }
    public IReadOnlyList<Configuration> Configurations { get; }
    /// <summary>The engine's manifest of the installed folder (version 2), from the pins alone.</summary>
    public string Manifest { get; }
    public string ManifestSha256 { get; }
    public bool IsEmpty => Packages.Count == 0;
    public long TotalBytes => Packages.Sum(x => x.Bytes) + Configurations.Sum(x => x.Bytes);

    private static readonly Lazy<GoogleLock> built = new(() =>
    {
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("gms-inputs.lock.json")
            ?? throw new InvalidOperationException("The list of Google packages is missing from this build.");
        using var reader = new StreamReader(stream);
        return Parse(reader.ReadToEnd());
    });
    /// <summary>This version's list.</summary>
    public static GoogleLock Current => built.Value;

    [GeneratedRegex("^[0-9a-f]{64}$")] private static partial Regex Digest();
    [GeneratedRegex(@"^[A-Za-z0-9_-][A-Za-z0-9._-]{0,99}\.apk$")] private static partial Regex ApkName();
    [GeneratedRegex(@"^[A-Za-z0-9_-][A-Za-z0-9._-]{0,99}\.xml$")] private static partial Regex XmlName();
    [GeneratedRegex(@"^(priv-app|app)/[A-Za-z0-9_-][A-Za-z0-9._-]{0,99}$")] private static partial Regex AppDirectory();
    [GeneratedRegex(@"^etc/(permissions|sysconfig|default-permissions)/[A-Za-z0-9_-][A-Za-z0-9._-]{0,99}\.xml$")] private static partial Regex ConfigurationPath();
    [GeneratedRegex(@"^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+$")] private static partial Regex PackageName();

    private GoogleLock(IReadOnlyList<Package> packages, IReadOnlyList<Configuration> configurations)
    {
        Packages = packages;
        Configurations = configurations;
        var text = new StringBuilder("androdos-system-apps 2\n");
        foreach (var package in packages.DistinctBy(x => x.Name))
            text.Append($"package {package.Name} {package.Directory} {package.User}{(package.Persistent ? " persistent" : "")}\n");
        foreach (var (path, bytes, sha256) in packages.Select(x => (x.Path, x.Bytes, x.Sha256)).Concat(configurations.Select(x => (x.Path, x.Bytes, x.Sha256)))
                     .OrderBy(x => x.Path, StringComparer.Ordinal))
            text.Append($"file {sha256} {bytes} {path}\n");
        Manifest = text.ToString();
        ManifestSha256 = Convert.ToHexStringLower(SHA256.HashData(Encoding.ASCII.GetBytes(Manifest)));
    }

    /// <summary>Reads a list; one that is incomplete or contradicts itself is refused as a whole.</summary>
    public static GoogleLock Parse(string json)
    {
        try
        {
            using var document = JsonDocument.Parse(json);
            var root = document.RootElement;
            Need(root.GetProperty("schema").GetInt32() == 1, "schema");
            var packages = root.GetProperty("packages").EnumerateArray().Select(x => new Package(
                Text(x, "file"), Text(x, "package"), x.GetProperty("version_code").GetInt64(), x.GetProperty("bytes").GetInt64(), Text(x, "sha256"),
                x.GetProperty("signer_sha256").EnumerateArray().Select(s => s.GetString() ?? "").ToList(),
                Text(x, "directory"), Text(x, "user"), x.GetProperty("persistent").GetBoolean())).ToList();
            var configurations = root.TryGetProperty("configuration", out var listed)
                ? listed.EnumerateArray().Select(x => new Configuration(Text(x, "file"), Text(x, "path"), x.GetProperty("bytes").GetInt64(), Text(x, "sha256"))).ToList()
                : [];
            foreach (var x in packages)
            {
                Need(ApkName().IsMatch(x.File) && PackageName().IsMatch(x.Name) && x.Name.Length <= 120 && AppDirectory().IsMatch(x.Directory)
                    && PackageName().IsMatch(x.User) && x.User.Length <= 48, x.File);
                Need(x.VersionCode > 0 && x.Bytes > 0 && Digest().IsMatch(x.Sha256) && x.Signers.Count > 0 && x.Signers.All(s => Digest().IsMatch(s)), x.File);
                // The splits of a package: one place, version, user and signer.
                var first = packages.First(y => y.Name == x.Name);
                Need(x.Directory == first.Directory && x.User == first.User && x.Persistent == first.Persistent && x.VersionCode == first.VersionCode
                    && x.Signers.ToHashSet().SetEquals(first.Signers), x.File);
                Need(packages.All(y => y.Name == x.Name || !y.Directory.Equals(x.Directory, StringComparison.OrdinalIgnoreCase)), x.Directory);
            }
            foreach (var x in configurations)
                Need(XmlName().IsMatch(x.File) && ConfigurationPath().IsMatch(x.Path) && x.Bytes > 0 && Digest().IsMatch(x.Sha256), x.File);
            Need(Unique(packages.Select(x => x.File).Concat(configurations.Select(x => x.File))), "file names");
            Need(Unique(packages.Select(x => x.Path).Concat(configurations.Select(x => x.Path))), "paths");
            Need(packages.Count > 0 || configurations.Count == 0, "packages");
            return new(packages, configurations);
        }
        catch (Exception e) when (e is JsonException or KeyNotFoundException or InvalidOperationException or FormatException)
        {
            throw new InvalidDataException("The list of Google packages is not valid: " + e.Message, e);
        }

        static void Need(bool ok, string what) { if (!ok) throw new InvalidDataException("The list of Google packages is not valid: " + what); }
        static bool Unique(IEnumerable<string> names) { var all = names.ToList(); return all.Distinct(StringComparer.OrdinalIgnoreCase).Count() == all.Count; }
        static string Text(JsonElement x, string name) => x.GetProperty(name).GetString() ?? "";
    }
}

/// <summary>
/// Google's own packages (Play services, Services Framework, Play Store), from a folder the owner delivers. AndroDos
/// contains none of them and downloads none. A delivered file is accepted only if it is the pinned one: its size and
/// SHA-256, its APK signature by the pinned signer, and its package, version and Android user (<see cref="GoogleLock"/>).
/// They are kept as a system apps folder, which the engine checks again at every run and runs in processes of their
/// own (art/framework/SYSTEM-APPS.md). Nothing here speaks for the device: an attestation says what Google's own
/// package finds.
/// </summary>
public sealed class GooglePackages(AppPaths paths, GoogleLock? list = null)
{
    private const int SharedUserId = 0x0101000b, SharedUserMaxSdk = 0x0101064d, PersistentId = 0x0101000d;

    public GoogleLock List { get; } = list ?? GoogleLock.Current;
    /// <summary>Whether this version has anything to offer; if not, the manager shows nothing about it.</summary>
    public bool Offered => !List.IsEmpty;
    public string Root => Path.Combine(paths.Root, "google");
    public string Folder => Path.Combine(Root, List.ManifestSha256[..16]);
    public SystemAppsFolder SystemApps => new(Folder, List.ManifestSha256);
    /// <summary>What the packages store, accounts included (the engine's DATA_ROOT\.system).</summary>
    public string Data => Path.Combine(paths.DataRoot, ".system");

    /// <summary>Complete by name and size; the engine checks every byte at each run.</summary>
    public bool Installed
    {
        get
        {
            if (!Offered) return false;
            try
            {
                var manifest = Path.Combine(Folder, "system-apps.sha256");
                return File.Exists(manifest) && File.ReadAllText(manifest) == List.Manifest
                    && Expected().All(x => new FileInfo(Path.Combine(Folder, x.Path)) is { Exists: true } file && file.Length == x.Bytes);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
        }
    }

    private IEnumerable<(string File, string Path, long Bytes, string Sha256)> Expected() =>
        List.Packages.Select(x => (x.File, x.Path, x.Bytes, x.Sha256)).Concat(List.Configurations.Select(x => (x.File, x.Path, x.Bytes, x.Sha256)));

    /// <summary>Checks the delivered files and installs them; nothing is kept unless all are right.</summary>
    /// <exception cref="GooglePackagesException">Why they were refused.</exception>
    public async Task ImportAsync(string delivered, IProgress<double>? progress = null, CancellationToken token = default)
    {
        if (!Offered) throw new InvalidOperationException("This version accepts no Google packages.");
        // A licensed package must never be committed by accident.
        for (var folder = new DirectoryInfo(paths.Root); folder is not null; folder = folder.Parent)
            if (Path.Exists(Path.Combine(folder.FullName, ".git"))) throw new GooglePackagesException(GoogleRefusal.Place, [], folder.Name);
        var missing = Expected().Where(x => !File.Exists(Path.Combine(delivered, x.File))).Select(x => x.File).ToList();
        if (missing.Count > 0) throw new GooglePackagesException(GoogleRefusal.Missing, missing, "");
        var staged = Path.Combine(paths.Staging, "google-" + Guid.NewGuid().ToString("N"));
        try
        {
            long done = 0;
            foreach (var x in Expected())
            {
                // The copy is what is checked and kept: a delivered file may change meanwhile.
                var target = Path.Combine(staged, x.Path);
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                if (!await CopyAsync(Path.Combine(delivered, x.File), target, x.Bytes, x.Sha256, bytes => progress?.Report((double)(done + bytes) / List.TotalBytes), token))
                    throw new GooglePackagesException(GoogleRefusal.Changed, [x.File], "Not the pinned size or SHA-256");
                done += x.Bytes;
            }
            foreach (var package in List.Packages) await CheckAsync(Path.Combine(staged, package.Path), package, token);
            foreach (var package in List.Packages.GroupBy(x => x.Name))
                if (package.Count(x => ApkFiles.ReadManifest(Path.Combine(staged, x.Path)).Split.Length == 0) != 1)
                    throw new GooglePackagesException(GoogleRefusal.Package, package.Select(x => x.File).ToList(), "One base APK expected");
            await File.WriteAllTextAsync(Path.Combine(staged, "system-apps.sha256"), List.Manifest, new ASCIIEncoding(), token);
            if (!FileTree.Delete(Root)) throw new IOException("The previous Google packages are in use.");
            Directory.CreateDirectory(Root);
            Directory.Move(staged, Folder);
        }
        finally { FileTree.Delete(staged); }
    }

    private static async Task<bool> CopyAsync(string source, string target, long bytes, string sha256, Action<long> report, CancellationToken token)
    {
        await using var input = File.OpenRead(source);
        if (input.Length != bytes) return false;
        await using var output = File.Create(target);
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var chunk = new byte[1 << 20];
        long total = 0;
        int read;
        while ((read = await input.ReadAsync(chunk, token)) > 0)
        {
            total += read;
            if (total > bytes) return false;
            hash.AppendData(chunk, 0, read);
            await output.WriteAsync(chunk.AsMemory(0, read), token);
            report(total);
        }
        return total == bytes && Convert.ToHexStringLower(hash.GetHashAndReset()) == sha256;
    }

    private static async Task CheckAsync(string file, GoogleLock.Package package, CancellationToken token)
    {
        ApkIdentity identity;
        try { identity = await ApkVerifier.VerifyAsync(file, token); }
        catch (Exception e) when (e is InvalidDataException or CryptographicException) { throw new GooglePackagesException(GoogleRefusal.Signer, [package.File], e.Message); }
        // A JAR signature alone does not cover the whole file.
        var signers = identity.Signers.Split(',', StringSplitOptions.RemoveEmptyEntries);
        if (identity.Scheme < 2 || signers.Length == 0 || signers.Except(package.Signers).Any())
            throw new GooglePackagesException(GoogleRefusal.Signer, [package.File], "Signed by " + identity.Signers);
        if (identity.Package != package.Name || identity.VersionCode != package.VersionCode)
            throw new GooglePackagesException(GoogleRefusal.Package, [package.File], identity.Package + " " + identity.VersionCode);
        var abis = identity.Abis.Split(',', StringSplitOptions.RemoveEmptyEntries);
        if (abis.Length > 0 && !abis.Contains("x86_64")) throw new GooglePackagesException(GoogleRefusal.NotX64, [package.File], identity.Abis);
        if (ApkFiles.ReadManifest(file).Split.Length > 0) return;  // the base says the rest
        var (user, persistent) = Process(ApkFiles.ManifestBytes(file), identity.Package);
        if (user != package.User || persistent != package.Persistent)
            throw new GooglePackagesException(GoogleRefusal.Package, [package.File], $"Android user {user}, persistent {persistent}");
    }

    /// <summary>The package's Android user, as PackageParser reads it, and android:persistent.</summary>
    public static (string User, bool Persistent) Process(byte[] manifest, string package)
    {
        var user = package;
        var persistent = false;
        foreach (var (name, attributes, depth) in BinaryXml.Elements(manifest))
        {
            if (depth == 1 && name == "manifest" && attributes.FirstOrDefault(x => x.Id == SharedUserId) is { Id: SharedUserId } shared)
            {
                var until = attributes.FirstOrDefault(x => x.Id == SharedUserMaxSdk).Value;
                if (until == 0 || until >= ApkVerifier.PlatformSdk) user = shared.Text ?? throw new InvalidDataException("sharedUserId is not a plain text.");
            }
            if (depth == 2 && name == "application") persistent |= attributes.Any(x => x.Id == PersistentId && x.Type == 0x12 && x.Value != 0);
        }
        return (user, persistent);
    }

    /// <summary>Removes the packages and everything they stored, accounts included. False: an app still uses them.</summary>
    public bool Remove() => FileTree.Delete(Root) & FileTree.Delete(Data);
}
