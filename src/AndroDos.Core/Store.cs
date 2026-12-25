using System.Formats.Asn1;
using System.IO.Compression;
using System.Net;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

public enum StoreGroup { Communication, Tools, Media, Navigation, Games, Other }

/// <summary>A repository the store reads (docs/STORE.md): an F-Droid repository, version 2, whose signing key is pinned here.</summary>
/// <param name="Certificate">SHA-256 of the repository's signing certificate, as the repository publishes it.</param>
/// <param name="Kept">The name of its list in the store's folder.</param>
public sealed record StoreSource(string Id, string Name, string Repository, string Certificate, string Kept)
{
    public static readonly StoreSource FDroid = new("fdroid", "F-Droid", FDroidIndex.Repository, FDroidIndex.Certificate, "catalog.json");
    /// <summary>The developers' own builds of open source apps (its key: apt.izzysoft.de/fdroid/index/info).</summary>
    public static readonly StoreSource Izzy = new("izzy", "IzzyOnDroid", "https://apt.izzysoft.de/fdroid/repo",
        "3bf0d6abfeae2f401707b6d966be743bf0eee49c2561b9ba39073711f628937a", "catalog-izzy.json");
    /// <summary>In the order in which they are preferred for an app that is in both.</summary>
    public static readonly IReadOnlyList<StoreSource> All = [FDroid, Izzy];
    public static StoreSource Of(StoreApp app) => All.FirstOrDefault(x => x.Id == app.Source) ?? throw new InvalidDataException("Unknown source: " + app.Source);
}

/// <summary>One app the store offers: its newest version that this engine can run, from a repository's signed index.</summary>
/// <param name="File">The APK's name in the repository; <paramref name="Sha256"/> and <paramref name="Bytes"/> are the index's.</param>
/// <param name="Translated">It has ARM code and no version with x86_64 code: only an engine that translates runs it (<see cref="Arm"/>).</param>
/// <param name="Name">In Hebrew where F-Droid has it, else in English, as <paramref name="Summary"/>. What the user sees is
/// <see cref="ShownName"/> and <see cref="ShownSummary"/>.</param>
/// <param name="Notes">F-Droid's anti-feature names (for example NonFreeNet, Tracking), shown to the user.</param>
public sealed record StoreApp(string Package, string Name, string Summary, string Author, StoreGroup Group, string License, string SourceCode,
    string Version, long VersionCode, long Bytes, string File, string Sha256, string Signer, int MinSdk, int TargetSdk, bool Internet,
    string Updated, string? Icon, string? IconSha256, string[] Notes, bool Translated = false)
{
    /// <summary><see cref="StoreSource.Id"/>. A catalog of beta 13 or older has none: F-Droid's.</summary>
    public string Source { get; init; } = "fdroid";

    /// <summary>Of the apps that are <paramref name="Translated"/>: its ARM code is 32-bit only.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] public bool Only32Bit { get; init; }
    /// <summary>The ARM code an engine has to translate to run it.</summary>
    [JsonIgnore] public ArmCode Arm => Only32Bit ? ArmCode.Arm32 : Translated ? ArmCode.Arm64 : ArmCode.None;

    /// <summary>In English and in French, where the index has other words than <see cref="Name"/> and <see cref="Summary"/>.</summary>
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? EnglishName { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? FrenchName { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? EnglishSummary { get; init; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] public string? FrenchSummary { get; init; }

    [JsonIgnore] public string ShownName => UiLanguages.Pick(Name, EnglishName ?? Name, FrenchName ?? EnglishName ?? Name);
    [JsonIgnore] public string ShownSummary => UiLanguages.Pick(Summary, EnglishSummary ?? Summary, FrenchSummary ?? EnglishSummary ?? Summary);

    [JsonIgnore] public ApkIdentity Identity => new(Package, VersionCode, Version, Signer, 0, Arm switch { ArmCode.Arm32 => "armeabi-v7a", ArmCode.Arm64 => "arm64-v8a", _ => "" }, MinSdk, TargetSdk, Internet);
}

public sealed record StoreCatalog(long Timestamp, string IndexSha256, DateTimeOffset Fetched, IReadOnlyList<StoreApp> Apps)
{
    /// <summary>Whether the apps have their texts in every language of AndroDos. Not in a catalog that beta 11 or older kept:
    /// it is read again at the next daily refresh, also when the index did not change.</summary>
    public bool EveryLanguage { get; init; }
    /// <summary>The sources without a list here. Of all sources together, <see cref="Fetched"/> is the oldest list's.</summary>
    [JsonIgnore] public IReadOnlyList<StoreSource> Missing { get; init; } = [];
    /// <summary>The sources whose list could not be refreshed just now.</summary>
    [JsonIgnore] public IReadOnlyList<(StoreSource Source, Exception Error)> Failed { get; init; } = [];
}

/// <summary>
/// The index of an F-Droid repository, version 2: entry.jar is signed with the repository's key (pinned: <see cref="StoreSource"/>) and names index-v2.json
/// by its SHA-256, and the index names every APK by its SHA-256 and signer. So a changed answer from the network, a
/// mirror or a proxy is refused at each step.
/// </summary>
public static class FDroidIndex
{
    public const string Repository = "https://f-droid.org/repo";
    /// <summary>SHA-256 of F-Droid's repository signing certificate (published at f-droid.org).</summary>
    public const string Certificate = "43238d512c1e5eb2d6569f4a3afbf5523418b82e0a3ed1552770abb9a9c9ccab";
    public const int MaxEntryBytes = 1024 * 1024;
    public const long MaxIndexBytes = 400L * 1024 * 1024;
    /// <summary>The platform level the engine runs (Android 16).</summary>
    public const int PlatformSdk = 36;

    public sealed record Entry(long Timestamp, string IndexName, string IndexSha256, long IndexBytes);

    public static Entry ReadEntry(byte[] jar, string certificate = Certificate)
    {
        if (jar.Length > MaxEntryBytes) throw new InvalidDataException("The repository's entry is too large.");
        try
        {
            using var zip = new ZipArchive(new MemoryStream(jar), ZipArchiveMode.Read);
            byte[] Read(string name)
            {
                var found = zip.Entries.Where(x => x.FullName == name).ToList();
                if (found.Count != 1 || found[0].Length > MaxEntryBytes) throw new InvalidDataException("Unexpected repository entry: " + name);
                using var stream = found[0].Open();
                var buffer = new byte[found[0].Length];
                stream.ReadExactly(buffer);
                return buffer;
            }
            var blocks = zip.Entries.Where(x => x.FullName.StartsWith("META-INF/", StringComparison.Ordinal) && x.FullName.EndsWith(".RSA", StringComparison.Ordinal)).ToList();
            if (blocks.Count != 1) throw new InvalidDataException("The repository's entry is not signed by one signer.");
            var signatureFile = Read(blocks[0].FullName[..^4] + ".SF");
            VerifySignature(Read(blocks[0].FullName), signatureFile, certificate);
            var manifest = Read("META-INF/MANIFEST.MF");
            var entry = Read("entry.json");
            Require(Attribute(signatureFile, null, "SHA-256-Digest-Manifest"), manifest);
            Require(Attribute(manifest, "entry.json", "SHA-256-Digest"), entry);
            using var json = JsonDocument.Parse(entry);
            var index = json.RootElement.GetProperty("index");
            var result = new Entry(json.RootElement.GetProperty("timestamp").GetInt64(), index.GetProperty("name").GetString()!,
                index.GetProperty("sha256").GetString()!, index.GetProperty("size").GetInt64());
            if (!Regex.IsMatch(result.IndexName, @"^/[A-Za-z0-9._-]{1,80}\z") || !Regex.IsMatch(result.IndexSha256, @"^[0-9a-f]{64}\z")
                || result.IndexBytes is <= 0 or > MaxIndexBytes) throw new InvalidDataException("Unexpected values in the repository's entry.");
            return result;
        }
        catch (Exception e) when (e is JsonException or KeyNotFoundException or InvalidOperationException or FormatException or AsnContentException
                                      or CryptographicException or EndOfStreamException or NullReferenceException)
        {
            throw new InvalidDataException("The repository's entry is not valid.", e);
        }
    }

    private static void Require(string digest, byte[] content)
    {
        if (!CryptographicOperations.FixedTimeEquals(Convert.FromBase64String(digest), SHA256.HashData(content)))
            throw new InvalidDataException("The repository's entry does not match its signature.");
    }

    // A JAR manifest: "Name: value" lines, continued by lines that begin with a space; sections divided by empty lines.
    private static string Attribute(byte[] manifest, string? section, string name)
    {
        var text = Encoding.UTF8.GetString(manifest).Replace("\r\n", "\n").Replace("\n ", "");
        var sections = text.Split("\n\n").Select(x => x.Split('\n', StringSplitOptions.RemoveEmptyEntries)).ToList();
        var lines = section is null ? sections[0] : sections.Single(x => x.Contains("Name: " + section));
        return lines.Single(x => x.StartsWith(name + ": ", StringComparison.Ordinal))[(name.Length + 2)..];
    }

    // CMS SignedData with one RSA/SHA-256 signer whose certificate is the pinned one (RFC 5652).
    private static void VerifySignature(byte[] block, byte[] content, string certificate)
    {
        var context0 = new Asn1Tag(TagClass.ContextSpecific, 0, true);
        var signed = new AsnReader(block, AsnEncodingRules.BER).ReadSequence();
        signed.ReadObjectIdentifier();
        var data = signed.ReadSequence(context0).ReadSequence();
        data.ReadInteger();
        data.ReadSetOf();
        data.ReadSequence();
        X509Certificate2? signer = null;
        var certificates = data.ReadSetOf(context0);
        while (certificates.HasData)
        {
            var raw = certificates.ReadEncodedValue().ToArray();
            if (Convert.ToHexStringLower(SHA256.HashData(raw)) == certificate) signer = X509CertificateLoader.LoadCertificate(raw);
        }
        if (signer is null) throw new InvalidDataException("The repository's entry is signed with another key.");
        using (signer)
        {
            if (data.PeekTag().TagClass == TagClass.ContextSpecific) data.ReadEncodedValue();
            var info = data.ReadSetOf().ReadSequence();
            info.ReadInteger();
            info.ReadSequence();
            if (info.ReadSequence().ReadObjectIdentifier() != "2.16.840.1.101.3.4.2.1") throw new InvalidDataException("Unexpected digest in the repository's signature.");
            var message = content;
            if (info.PeekTag().HasSameClassAndValue(context0))
            {
                // Signed attributes: the signature is over them (as a SET), and they hold the content's digest.
                message = info.ReadEncodedValue().ToArray();
                message[0] = 0x31;
                var attributes = new AsnReader(message, AsnEncodingRules.BER).ReadSetOf();
                var matched = false;
                while (attributes.HasData)
                {
                    var attribute = attributes.ReadSequence();
                    if (attribute.ReadObjectIdentifier() == "1.2.840.113549.1.9.4")
                        matched = attribute.ReadSetOf().ReadOctetString().AsSpan().SequenceEqual(SHA256.HashData(content));
                }
                if (!matched) throw new InvalidDataException("The repository's entry does not match its signature.");
            }
            info.ReadSequence();
            using var key = signer.GetRSAPublicKey() ?? throw new InvalidDataException("Unexpected key in the repository's signature.");
            if (!key.VerifyData(message, info.ReadOctetString(), HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1))
                throw new InvalidDataException("The repository's signature does not verify.");
        }
    }

    /// <summary>The apps with a version an engine can run: no native code or x86_64 code, for this platform level; or,
    /// where no version is so, arm64-v8a code, or else 32-bit ARM code (<see cref="StoreApp.Arm"/>).</summary>
    public static IReadOnlyList<StoreApp> ReadIndex(ReadOnlyMemory<byte> index, string source = "fdroid")
    {
        using var json = JsonDocument.Parse(index);
        var apps = new List<StoreApp>();
        foreach (var package in json.RootElement.GetProperty("packages").EnumerateObject())
            if (Read(package) is { } app) apps.Add(app with { Source = source });
        return apps;
    }

    private static StoreApp? Read(JsonProperty package)
    {
        try
        {
            var metadata = package.Value.GetProperty("metadata");
            var preferred = Text(metadata, "preferredSigner");
            JsonElement? best = null;
            long bestCode = -1;
            var needs = ArmCode.Arm32;
            foreach (var version in package.Value.GetProperty("versions").EnumerateObject())
            {
                var candidate = version.Value.GetProperty("manifest");
                var code = candidate.GetProperty("versionCode").GetInt64();
                if (Runs(candidate) is not { } arm || (arm == needs ? code <= bestCode : arm > needs) || preferred.Length > 0 && Signer(candidate) != preferred
                    || version.Value.TryGetProperty("releaseChannels", out var channels) && channels.GetArrayLength() > 0) continue;
                best = version.Value;
                (bestCode, needs) = (code, arm);
            }
            if (best is not { } chosen) return null;
            var manifest = chosen.GetProperty("manifest");
            var file = chosen.GetProperty("file");
            var name = file.GetProperty("name").GetString() ?? "";
            var digest = file.GetProperty("sha256").GetString() ?? "";
            var signer = Signer(manifest);
            if (!Regex.IsMatch(package.Name, @"^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+\z") || !Regex.IsMatch(name, @"^/[A-Za-z0-9._-]{1,250}\.apk\z")
                || !Regex.IsMatch(digest, @"^[0-9a-f]{64}\z") || !Regex.IsMatch(signer, @"^[0-9a-f]{64}\z")) return null;
            var sdk = manifest.TryGetProperty("usesSdk", out var uses) ? uses : default;
            int Sdk(string key) => sdk.ValueKind == JsonValueKind.Object && sdk.TryGetProperty(key, out var level) ? level.GetInt32() : 1;
            var icon = Localized(metadata, "icon", UiLanguage.Hebrew);
            string? iconName = null, iconSha256 = null;
            if (icon is { ValueKind: JsonValueKind.Object } picture && picture.GetProperty("name").GetString() is { } path
                && Regex.IsMatch(path, @"^/[A-Za-z0-9._/@=+-]{1,300}\.(png|jpe?g)\z") && !path.Contains("..", StringComparison.Ordinal))
                (iconName, iconSha256) = (path, picture.GetProperty("sha256").GetString());
            string Name(UiLanguage language) => Short(Localized(metadata, "name", language)?.GetString() ?? package.Name, 80);
            string Summary(UiLanguage language) => Short(Localized(metadata, "summary", language)?.GetString() ?? "", 200);
            static string? Other(string text, string shown) => text == shown ? null : text;
            var (appName, english) = (Name(UiLanguage.Hebrew), Name(UiLanguage.English));
            var (summary, englishSummary) = (Summary(UiLanguage.Hebrew), Summary(UiLanguage.English));
            return new(package.Name, appName, summary,
                Short(Text(metadata, "authorName"), 80), Group(metadata), Short(Text(metadata, "license"), 60), Web(Text(metadata, "sourceCode")),
                Short(Text(manifest, "versionName"), 60), bestCode, file.GetProperty("size").GetInt64(), name, digest, signer, Sdk("minSdkVersion"), Sdk("targetSdkVersion"),
                manifest.TryGetProperty("usesPermission", out var permissions) && permissions.EnumerateArray().Any(x => Text(x, "name") == EngineCommands.InternetPermission),
                DateTimeOffset.FromUnixTimeMilliseconds(chosen.GetProperty("added").GetInt64()).ToString("yyyy-MM-dd", System.Globalization.CultureInfo.InvariantCulture),
                iconName, iconSha256,
                chosen.TryGetProperty("antiFeatures", out var notes) && notes.ValueKind == JsonValueKind.Object ? [.. notes.EnumerateObject().Select(x => x.Name).Take(20)] : [], needs != ArmCode.None)
            {
                Only32Bit = needs == ArmCode.Arm32,
                EnglishName = Other(english, appName), FrenchName = Other(Name(UiLanguage.French), english),
                EnglishSummary = Other(englishSummary, summary), FrenchSummary = Other(Summary(UiLanguage.French), englishSummary)
            };
        }
        // One malformed app does not take the store down; it is not offered.
        catch (Exception e) when (e is KeyNotFoundException or InvalidOperationException or FormatException or ArgumentOutOfRangeException) { return null; }
    }

    // Null: no engine runs it; else what ARM code an engine has to translate for it.
    private static ArmCode? Runs(JsonElement manifest)
    {
        if (manifest.TryGetProperty("usesSdk", out var sdk) && sdk.TryGetProperty("minSdkVersion", out var min) && min.GetInt32() > PlatformSdk) return null;
        if (!manifest.TryGetProperty("nativecode", out var native) || native.GetArrayLength() == 0) return ArmCode.None;
        var abis = native.EnumerateArray().Select(x => x.GetString()).ToList();
        return abis.Contains("x86_64") ? ArmCode.None : abis.Contains("arm64-v8a") ? ArmCode.Arm64 : abis.Contains("armeabi-v7a") || abis.Contains("armeabi") ? ArmCode.Arm32 : null;
    }

    private static string Signer(JsonElement manifest) =>
        manifest.TryGetProperty("signer", out var signer) && signer.TryGetProperty("sha256", out var digests) && digests.GetArrayLength() == 1 ? digests[0].GetString() ?? "" : "";
    private static string Text(JsonElement element, string name) =>
        element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString()! : "";
    private static string Web(string link) => Uri.TryCreate(link, UriKind.Absolute, out var uri) && uri.Scheme == Uri.UriSchemeHttps ? link : "";
    private static string Short(string text, int length)
    {
        var clean = new string(text.Where(c => !char.IsControl(c) && char.GetUnicodeCategory(c) != System.Globalization.UnicodeCategory.Format).ToArray()).Trim();
        return clean.Length <= length ? clean : clean[..(length - 1)] + "…";
    }

    private static readonly string[] InHebrew = ["he", "iw", "he-IL", "iw-IL"], InEnglish = ["en-US", "en", "en-GB"], InFrench = ["fr", "fr-FR", "fr-CA", "fr-BE", "fr-CH"];

    // In the language, else in English, else in the first there is.
    private static JsonElement? Localized(JsonElement metadata, string name, UiLanguage wanted)
    {
        if (!metadata.TryGetProperty(name, out var values) || values.ValueKind != JsonValueKind.Object) return null;
        foreach (var language in (wanted switch { UiLanguage.Hebrew => InHebrew, UiLanguage.French => InFrench, _ => [] }).Concat(InEnglish))
            if (values.TryGetProperty(language, out var value)) return value;
        foreach (var first in values.EnumerateObject()) return first.Value;
        return null;
    }

    private static StoreGroup Group(JsonElement metadata)
    {
        if (!metadata.TryGetProperty("categories", out var list)) return StoreGroup.Other;
        var names = list.EnumerateArray().Select(x => x.GetString() ?? "").ToList();
        if (names.Any(x => x.EndsWith("Game", StringComparison.Ordinal) || x is "Dice" or "Emulator" or "Visual Novel" or "Games")) return StoreGroup.Games;
        if (names.Any(x => x is "Messaging" or "Email" or "Phone & SMS" or "Social Network" or "Voice & Video Chat" or "Contact" or "Forum" or "AI Chat")) return StoreGroup.Communication;
        if (names.Any(x => x is "Navigation" or "Public Transport" or "Location Tracker & Sharer")) return StoreGroup.Navigation;
        if (names.Any(x => x is "Multimedia" or "Online Media Player" or "Local Media Player" or "Graphics" or "Camera" or "Gallery" or "Draw" or "Podcast" or "Radio"
                or "Recorder" or "Audiobook" or "Wallpaper" or "Music Practice Tool" or "Lyrics" or "Cast")) return StoreGroup.Media;
        if (names.Any(x => x is "System" or "Writing" or "Note" or "Task" or "Time" or "Office" or "Automation" or "Security" or "Connectivity" or "Internet" or "Keyboard & IME" or "Development" or "Calculator"
                or "File Manager" or "File Transfer" or "Clock" or "Timer" or "Alarm Clock" or "Browser" or "Calendar & Agenda" or "Password & 2FA" or "Text Editor"
                or "Clipboard" or "Launcher" or "App Manager" or "Unit Convertor" or "Flashlight" or "OCR")) return StoreGroup.Tools;
        return StoreGroup.Other;
    }
}

/// <summary>The store (docs/STORE.md): the catalogs of its sources, kept on this computer, refreshed at most once a day and only
/// when the user opens the store. An app is downloaded, held to the signed index's size, SHA-256 and signer, and then
/// added to the library as any APK the user chooses.</summary>
public sealed class StoreService(AppPaths paths, Func<string, CancellationToken, Task<Stream>>? open = null, IReadOnlyList<StoreSource>? sources = null)
{
    public static readonly TimeSpan Interval = TimeSpan.FromDays(1);
    /// <summary>A server that sends nothing for this long is asked again; replaceable in tests.</summary>
    public TimeSpan IdleLimit { get; init; } = TimeSpan.FromSeconds(60);
    /// <summary>The waits before a file is asked for again when the server or the connection failed for a moment; replaceable in tests.</summary>
    public IReadOnlyList<TimeSpan> RetryWaits { get; init; } = [TimeSpan.FromSeconds(2), TimeSpan.FromSeconds(6)];
    private static readonly Lazy<HttpClient> Http = new(() =>
    {
        var http = new HttpClient(new SocketsHttpHandler { AutomaticDecompression = DecompressionMethods.All, PooledConnectionLifetime = TimeSpan.FromMinutes(5) }) { Timeout = Timeout.InfiniteTimeSpan };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("AndroDos/" + Product.VersionName);
        return http;
    });
    private readonly Func<string, CancellationToken, Task<Stream>> open = open ?? ((url, token) => Http.Value.GetStreamAsync(url, token));

    public string Folder => Path.Combine(paths.Root, "store");
    private readonly IReadOnlyList<StoreSource> sources = sources ?? StoreSource.All;
    private string CatalogFile(StoreSource source) => Path.Combine(Folder, source.Kept);

    /// <summary>What is kept of all sources, or null when nothing is.</summary>
    public StoreCatalog? Load() => Join([.. sources.Select(Load)], []);

    private StoreCatalog? Load(StoreSource source)
    {
        try { return File.Exists(CatalogFile(source)) ? JsonSerializer.Deserialize<StoreCatalog>(File.ReadAllBytes(CatalogFile(source))) : null; }
        catch (Exception e) when (e is JsonException or IOException or UnauthorizedAccessException) { return null; }
    }

    // An app can be in it twice, with the key of each source: OnePerApp.
    private StoreCatalog? Join(IReadOnlyList<StoreCatalog?> each, IReadOnlyList<(StoreSource, Exception)> failed)
    {
        var there = each.OfType<StoreCatalog>().ToList();
        return there.Count == 0 ? null : there[0] with
        {
            Fetched = there.Min(x => x.Fetched), Apps = [.. there.SelectMany(x => x.Apps)], Failed = failed,
            Missing = [.. sources.Where((_, i) => each[i] is null)],
        };
    }

    /// <summary>The current catalog of all sources: a kept list while it is fresh, else the source's. A source that does not
    /// answer, or whose answer does not verify, keeps its kept list and is in <see cref="StoreCatalog.Failed"/>; throws when no source answered.</summary>
    public async Task<StoreCatalog> RefreshAsync(DateTimeOffset now, bool force = false, IProgress<double>? progress = null, CancellationToken token = default)
    {
        var each = new List<StoreCatalog?>();
        var failed = new List<(StoreSource Source, Exception Error)>();
        foreach (var source in sources)
        {
            var before = each.Count;
            var part = progress is null ? null : new Part(progress, before, sources.Count);
            try { each.Add(await RefreshAsync(source, now, force, part, token)); }
            catch (Exception e) when (!token.IsCancellationRequested && e is HttpRequestException or IOException or InvalidDataException or UnauthorizedAccessException or OperationCanceledException)
            {
                token.ThrowIfCancellationRequested();
                failed.Add((source, e));
                each.Add(Load(source));
            }
        }
        if (failed.Count == sources.Count) System.Runtime.ExceptionServices.ExceptionDispatchInfo.Throw(failed[0].Error);
        return Join(each, failed)!;
    }

    private sealed class Part(IProgress<double> whole, int before, int count) : IProgress<double>
    {
        public void Report(double value) => whole.Report((before + value) / count);
    }

    private async Task<StoreCatalog> RefreshAsync(StoreSource source, DateTimeOffset now, bool force, IProgress<double>? progress, CancellationToken token)
    {
        var kept = Load(source);
        if (kept is not null && !force && now >= kept.Fetched && now - kept.Fetched < Interval) return kept;
        var entry = FDroidIndex.ReadEntry(await FetchAsync(source.Repository + "/entry.jar", FDroidIndex.MaxEntryBytes, null, null, token), source.Certificate);
        // An older signed index is refused: it could hide a security update.
        if (kept is not null && entry.Timestamp < kept.Timestamp) throw new InvalidDataException("The repository offered an older index.");
        StoreCatalog next;
        if (kept is { EveryLanguage: true } && kept.IndexSha256 == entry.IndexSha256) next = kept with { Fetched = now, Timestamp = entry.Timestamp };
        else
        {
            var index = await FetchAsync(source.Repository + entry.IndexName, entry.IndexBytes, entry.IndexSha256, progress, token);
            try { next = new(entry.Timestamp, entry.IndexSha256, now, await Task.Run(() => FDroidIndex.ReadIndex(index, source.Id), token)) { EveryLanguage = true }; }
            catch (Exception e) when (e is JsonException or KeyNotFoundException) { throw new InvalidDataException("The repository's index is not valid.", e); }
        }
        Directory.CreateDirectory(Folder);
        var temporary = CatalogFile(source) + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            await File.WriteAllBytesAsync(temporary, JsonSerializer.SerializeToUtf8Bytes(next), token);
            File.Move(temporary, CatalogFile(source), true);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
        return next;
    }

    /// <summary>The app's APK, checked against the signed index. The caller imports it and deletes it.</summary>
    public async Task<string> DownloadAsync(StoreApp app, IProgress<double>? progress = null, CancellationToken token = default)
    {
        Directory.CreateDirectory(paths.Staging);
        var target = Path.Combine(paths.Staging, "store-" + Guid.NewGuid().ToString("N") + ".apk");
        try
        {
            await using (var output = File.Create(target)) await CopyAsync(StoreSource.Of(app).Repository + app.File, output, app.Bytes, app.Sha256, progress, token);
            var identity = await ApkVerifier.VerifyAsync(target, token);
            if (identity.Package != app.Package || identity.VersionCode != app.VersionCode || identity.Signers != app.Signer)
                throw new InvalidDataException("The downloaded app is not the one the repository describes.");
            return target;
        }
        catch { File.Delete(target); throw; }
    }

    /// <summary>The icon of an installed app if this computer has it already, from the store; nothing is requested.</summary>
    public string? KeptIcon(StoreCatalog catalog, ApkIdentity installed) =>
        catalog.Apps.FirstOrDefault(x => x.Package == installed.Package && x.Signer == installed.Signers) is { Icon: not null, IconSha256: not null } app
        && Regex.IsMatch(app.IconSha256, @"^[0-9a-f]{64}\z") && IconFile(app) is var file && File.Exists(file) ? file : null;

    private string IconFile(StoreApp app) => Path.Combine(Folder, "icons", app.IconSha256 + Path.GetExtension(app.Icon));

    /// <summary>The app's icon file (kept), or null when there is none or it does not match the index.</summary>
    public async Task<string?> IconAsync(StoreApp app, CancellationToken token = default)
    {
        if (app.Icon is null || app.IconSha256 is null || !Regex.IsMatch(app.IconSha256, @"^[0-9a-f]{64}\z")) return null;
        var file = IconFile(app);
        if (File.Exists(file)) return file;
        try
        {
            var bytes = await FetchAsync(StoreSource.Of(app).Repository + app.Icon, 2 * 1024 * 1024, app.IconSha256, null, token, exact: false);
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            var temporary = file + "." + Guid.NewGuid().ToString("N") + ".tmp";
            await File.WriteAllBytesAsync(temporary, bytes, token);
            File.Move(temporary, file, true);
            return file;
        }
        catch (Exception e) when (e is IOException or HttpRequestException or InvalidDataException or UnauthorizedAccessException || e is OperationCanceledException && !token.IsCancellationRequested) { return null; }
    }

    /// <summary>Each app once. The same app can be in several sources, and signed there with other keys: of these comes the one that
    /// updates the installed app, else the one AndroDos was tested with, else one that runs without translation, else the first source's.
    /// The same app under another package name in another source (same name, same source code) is one app too.</summary>
    public static IReadOnlyList<StoreApp> OnePerApp(IEnumerable<StoreApp> apps, IReadOnlyList<ManagedApp> library, CompatList? tested)
    {
        var installed = library.Select(x => (x.Identity.Package, x.Identity.Signers)).ToHashSet();
        var packages = library.Select(x => x.Identity.Package).ToHashSet(StringComparer.Ordinal);
        var known = (tested?.Entries ?? []).Select(x => (x.Package, x.Signer)).ToHashSet();
        var order = StoreSource.All.Select((x, i) => (x.Id, i)).ToDictionary(x => x.Id, x => x.i, StringComparer.Ordinal);
        var each = apps.Where(x => order.ContainsKey(x.Source)).GroupBy(x => x.Package, StringComparer.Ordinal).Select(package => package
            .GroupBy(x => x.Signer).Select(same => same.OrderBy(x => x.Arm).ThenByDescending(x => x.VersionCode).ThenBy(x => order[x.Source]).First())
            .OrderByDescending(x => installed.Contains((x.Package, x.Signer))).ThenByDescending(x => known.Contains((x.Package, x.Signer)))
            .ThenBy(x => x.Arm).ThenBy(x => order[x.Source]).First()).ToList();
        var twins = new HashSet<StoreApp>(ReferenceEqualityComparer.Instance);
        foreach (var same in each.Where(x => x.SourceCode.Length > 0).GroupBy(x => ((x.EnglishName ?? x.Name).ToLowerInvariant(), Code(x.SourceCode))))
        {
            if (same.Select(x => x.Source).Distinct().Count() < 2) continue;
            var shown = same.OrderByDescending(x => packages.Contains(x.Package)).ThenByDescending(x => known.Contains((x.Package, x.Signer)))
                .ThenBy(x => x.Arm).ThenBy(x => order[x.Source]).First();
            twins.UnionWith(same.Where(x => x.Source != shown.Source && !packages.Contains(x.Package)));
        }
        return [.. each.Where(x => !twins.Contains(x))];

        static string Code(string link)
        {
            var plain = link.ToLowerInvariant().TrimEnd('/');
            return plain.EndsWith(".git", StringComparison.Ordinal) ? plain[..^4] : plain;
        }
    }

    /// <summary>Apps in the library that the store has a newer version of, signed by the same key.</summary>
    /// <param name="translates">The ARM code the engine runs, in apps that have no other.</param>
    public static IReadOnlyList<(ManagedApp Installed, StoreApp Offered)> Updates(StoreCatalog? catalog, IReadOnlyList<ManagedApp> library, ArmCode translates = ArmCode.Arm32)
    {
        if (catalog is null) return [];
        var offered = catalog.Apps.Where(x => x.Arm <= translates).GroupBy(x => (x.Package, x.Signer)).ToDictionary(x => x.Key, x => x.MaxBy(app => app.VersionCode)!);
        return library.Where(x => offered.TryGetValue((x.Identity.Package, x.Identity.Signers), out var app) && app.VersionCode > x.Identity.VersionCode)
            .Select(x => (x, offered[(x.Identity.Package, x.Identity.Signers)])).ToList();
    }

    private async Task<byte[]> FetchAsync(string url, long limit, string? sha256, IProgress<double>? progress, CancellationToken token, bool exact = true)
    {
        using var buffer = new MemoryStream(sha256 is not null && exact ? checked((int)limit) : 0);
        await CopyAsync(url, buffer, limit, sha256, progress, token, exact);
        return buffer.Length == buffer.Capacity ? buffer.GetBuffer() : buffer.ToArray();
    }

    // From the start again after a failure that can pass: F-Droid answers "502 Bad Gateway" now and then,
    // or stops in the middle of a file (nothing for a minute: IdleLimit). A file that
    // does not match what was signed, an answer that says no (404) and a computer without a network are final. An icon
    // (exact: false) is asked for once.
    private async Task CopyAsync(string url, Stream output, long limit, string? sha256, IProgress<double>? progress, CancellationToken token, bool exact = true)
    {
        for (var attempt = 0; ; attempt++)
        {
            try { await CopyOnceAsync(url, output, limit, sha256, progress, token, exact); return; }
            catch (Exception e) when (exact && attempt < RetryWaits.Count && !token.IsCancellationRequested && Passes(e)) { }
            await Task.Delay(RetryWaits[attempt], token);
            output.SetLength(0);
        }
    }

    private static bool Passes(Exception e) => e switch
    {
        HttpRequestException { StatusCode: { } status } => (int)status >= 500 || status is System.Net.HttpStatusCode.RequestTimeout or System.Net.HttpStatusCode.TooManyRequests,
        HttpRequestException { HttpRequestError: HttpRequestError.SecureConnectionError or HttpRequestError.NameResolutionError } => false,
        HttpRequestException or HttpIOException or IOException { InnerException: System.Net.Sockets.SocketException } => true,
        OperationCanceledException => true,  // not by the user (CopyAsync asked): the server went silent
        _ => false,
    };

    // Exactly the signed size (or at most the limit when no size is signed), and the signed digest.
    private async Task CopyOnceAsync(string url, Stream output, long limit, string? sha256, IProgress<double>? progress, CancellationToken token, bool exact)
    {
        using var idle = CancellationTokenSource.CreateLinkedTokenSource(token);
        idle.CancelAfter(IdleLimit);
        await using var input = await open(url, idle.Token);
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var chunk = new byte[1 << 16];
        long total = 0;
        int read;
        while ((read = await input.ReadAsync(chunk, idle.Token)) > 0)
        {
            idle.CancelAfter(IdleLimit);
            total += read;
            if (total > limit) throw new InvalidDataException("The repository sent more than it signed: " + url);
            hash.AppendData(chunk, 0, read);
            await output.WriteAsync(chunk.AsMemory(0, read), token);
            progress?.Report((double)total / limit);
        }
        if (sha256 is not null && (exact && total != limit || Convert.ToHexStringLower(hash.GetHashAndReset()) != sha256))
            throw new InvalidDataException("The downloaded file is not the one the repository signed: " + url);
    }
}
