using System.Security.Cryptography;
using System.Text;

namespace AndroDos.Core;

/// <summary>
/// microG (microg.org, Apache License 2.0), an open source stand-in for Google Play services, as an option the user
/// turns on; off by default, and then nothing is fetched or passed to the engine (art/framework/MICROG-HOST.md).
/// AndroDos does not contain it: turning it on downloads these two pinned files from microG itself. They are checked
/// (size, SHA-256, microG's own signing key) and kept as a system apps folder, which the engine checks again at
/// every run (run-app --system-apps). It runs in a process of its own, shared by the apps (version 2 of the engine's
/// manifest). Without the user's agreement to an account it registers nothing with Google. Attestation (SafetyNet, Play Integrity) is removed in the engine.
/// </summary>
public sealed class MicroG(AppPaths paths)
{
    public sealed record Package(string Name, string Directory, long VersionCode, long Bytes, string Sha256)
    {
        public string FileName => $"{Name}-{VersionCode}.apk";
        public string SystemPath => $"priv-app/{Directory}/{Directory}.apk";
        /// <summary>microG's own repository, then the same file on its GitHub release.</summary>
        public IReadOnlyList<string> Sources =>
        [
            "https://microg.org/fdroid/repo/" + FileName,
            $"https://github.com/microg/GmsCore/releases/download/{Release}/{FileName}",
        ];
    }

    public const string Version = "0.3.19";
    private const string Release = "v0.3.19.252432";
    public const string Signer = "9bd06727e62796c0130eb6dab39b73157451582cbd138e86c468acc395d14165";
    public static readonly IReadOnlyList<Package> Packages =
    [
        new("com.android.vending", "FakeStore", 85222538, 4219114, "8d4cd000ea32321e6a26f5aa81781d38f9a245420a46061122564b7d284fc82e"),
        new("com.google.android.gms", "GmsCore", 252432038, 108649515, "9538d04e2a9dec0d4bc6bf1fdc6f10fa1d538633b5c2bef828f4225ab3fe2390"),
    ];
    public static long TotalBytes => Packages.Sum(x => x.Bytes);

    /// <summary>The engine's manifest of the folder: the pins above, so it is the same on every computer.</summary>
    /// <summary>What microG starts with (its /system/etc/microg.xml): the device as it is, and its registration with
    /// Google only by the user's choice. What the user sets in microG's own settings comes before it.</summary>
    private const string SettingsText = """
        <?xml version='1.0' encoding='utf-8' standalone='yes' ?>
        <map>
            <string name="device_profile">native</string>
            <boolean name="checkin_enable_service" value="ACCOUNT" />
            <boolean name="gcm_enable_mcs_service" value="ACCOUNT" />
        </map>
        """;
    private const string SettingsPath = "etc/microg.xml";
    public static string SettingsFile(bool account) => SettingsText.ReplaceLineEndings("\n").Replace("ACCOUNT", account ? "true" : "false") + "\n";

    /// <summary>The engine's manifest, version 2: each package is an Android user of its own.</summary>
    /// <param name="stays">Google's services go on without an app, and wake the one a message is for (<see cref="PushBackground"/>).</param>
    public static string Manifest(bool account, bool stays = false)
    {
        var settings = Encoding.ASCII.GetBytes(SettingsFile(account));
        return "androdos-system-apps 2\n" + string.Concat(Packages.Select(x => $"package {x.Name} priv-app/{x.Directory} {x.Name}{(stays && x.Directory == "GmsCore" ? " stays" : "")}\n")) +
            $"file {Convert.ToHexStringLower(SHA256.HashData(settings))} {settings.Length} {SettingsPath}\n" +
            string.Concat(Packages.OrderBy(x => x.SystemPath, StringComparer.Ordinal).Select(x => $"file {x.Sha256} {x.Bytes} {x.SystemPath}\n"));
    }

    public string Root => Path.Combine(paths.Root, "microg");
    public string Folder => Path.Combine(Root, Version);
    /// <summary>What microG stores for all the apps, accounts included (the engine's DATA_ROOT\.system).</summary>
    public string Data => Path.Combine(paths.DataRoot, ".system");
    public bool HasData => Directory.Exists(Data);

    /// <summary>The folder for the engine, with the user's choice written in it. An installation of an earlier version, whose
    /// files are the same, becomes this one here. The choice changes only while no app runs.</summary>
    public SystemAppsFolder SystemApps(bool account, bool stays = false)
    {
        var manifest = Manifest(account, stays);
        var file = Path.Combine(Folder, "system-apps.sha256");
        var settings = Path.Combine(Folder, SettingsPath);
        if (!File.Exists(settings) || File.ReadAllText(settings) != SettingsFile(account)) Write(settings, SettingsFile(account));
        if (File.ReadAllText(file) != manifest) Write(file, manifest);
        return new(Folder, Convert.ToHexStringLower(SHA256.HashData(Encoding.ASCII.GetBytes(manifest))));
    }

    private static void Write(string file, string text)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file + ".new", text, new ASCIIEncoding());
        File.Move(file + ".new", file, true);
    }

    /// <summary>Complete by name and size; the engine checks every byte at each run.</summary>
    public bool Installed
    {
        get
        {
            try
            {
                return File.Exists(Path.Combine(Folder, "system-apps.sha256"))
                    && Packages.All(x => new FileInfo(Path.Combine(Folder, x.SystemPath)) is { Exists: true } file && file.Length == x.Bytes);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
        }
    }

    /// <summary>Downloads and checks both files; nothing is kept unless both are right.</summary>
    /// <param name="open">A source's content (replaceable in tests).</param>
    /// <param name="verify">The APK's own signature (ApkVerifier).</param>
    public async Task InstallAsync(IProgress<double>? progress = null, Func<string, CancellationToken, Task<Stream>>? open = null,
        Func<string, CancellationToken, Task<ApkIdentity>>? verify = null, IReadOnlyList<Package>? packages = null, CancellationToken token = default)
    {
        if (packages is null && Installed) return;
        using var http = new HttpClient { Timeout = Timeout.InfiniteTimeSpan };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("AndroDos/" + Product.VersionName);
        open ??= (url, cancel) => http.GetStreamAsync(url, cancel);
        verify ??= (file, cancel) => ApkVerifier.VerifyAsync(file, cancel);
        var wanted = packages ?? Packages;
        var staged = Path.Combine(paths.Staging, "microg-" + Guid.NewGuid().ToString("N"));
        try
        {
            long done = 0;
            foreach (var package in wanted)
            {
                var target = Path.Combine(staged, package.SystemPath);
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                Exception? failure = null;
                foreach (var source in package.Sources)
                {
                    try
                    {
                        failure = null;
                        await FetchAsync(source, package, target, open, bytes => progress?.Report((double)(done + bytes) / wanted.Sum(x => x.Bytes)), token);
                        break;
                    }
                    catch (Exception e) when (e is HttpRequestException or IOException or InvalidDataException || e is OperationCanceledException && !token.IsCancellationRequested) { failure = e; }
                }
                if (failure is not null) throw new IOException("microG could not be downloaded: " + failure.Message, failure);
                var identity = await verify(target, token);
                if (identity.Package != package.Name || identity.VersionCode != package.VersionCode || identity.Signers != Signer)
                    throw new InvalidDataException("The downloaded microG package is not signed by microG.");
                done += package.Bytes;
            }
            Write(Path.Combine(staged, SettingsPath), SettingsFile(false));
            Write(Path.Combine(staged, "system-apps.sha256"), Manifest(false));
            if (Directory.Exists(Root)) Directory.Delete(Root, true);
            Directory.CreateDirectory(Root);
            Directory.Move(staged, Folder);
        }
        finally { if (Directory.Exists(staged)) Directory.Delete(staged, true); }
    }

    private static async Task FetchAsync(string source, Package package, string target, Func<string, CancellationToken, Task<Stream>> open,
        Action<long> report, CancellationToken token)
    {
        using var idle = CancellationTokenSource.CreateLinkedTokenSource(token);
        idle.CancelAfter(TimeSpan.FromSeconds(60));
        await using var input = await open(source, idle.Token);
        await using var output = File.Create(target);
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var chunk = new byte[1 << 16];
        long total = 0;
        int read;
        while ((read = await input.ReadAsync(chunk, idle.Token)) > 0)
        {
            idle.CancelAfter(TimeSpan.FromSeconds(60));
            total += read;
            if (total > package.Bytes) break;
            hash.AppendData(chunk, 0, read);
            await output.WriteAsync(chunk.AsMemory(0, read), token);
            report(total);
        }
        if (total != package.Bytes || Convert.ToHexStringLower(hash.GetHashAndReset()) != package.Sha256)
            throw new InvalidDataException("The downloaded file is not the pinned one: " + package.FileName);
    }

    /// <summary>Removes its files and everything it stored for the apps, accounts included. False: an app still uses it.</summary>
    public bool Remove() => FileTree.Delete(Root) & FileTree.Delete(Data);

    /// <summary>Removes what it stored, accounts included; its files stay. False: an app still uses it.</summary>
    public bool RemoveData() => FileTree.Delete(Data);
}
