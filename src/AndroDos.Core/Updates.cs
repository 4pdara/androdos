using System.Globalization;
using System.Numerics;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>The product's version, stated once in Directory.Build.props (AndroDosVersionName).</summary>
public static class Product
{
    /// <summary>For example 0.2.0-beta.5.</summary>
    public static string VersionName { get; } =
        typeof(Product).Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion ?? "0.0.0";

    /// <summary>False in a final version (one without "-beta.N"): then nothing in the program calls it a beta.</summary>
    public static bool IsBeta { get; } = !ProductVersion.TryParse(VersionName, out var own) || own.Beta is not null;

    /// <summary>For people: "0.2.0 בטא 5".</summary>
    public static string DisplayVersion => Display(VersionName);

    public static string Display(string versionName) =>
        ProductVersion.TryParse(versionName, out var v)
            ? v.Beta is { } beta ? Strings.VersionBeta($"{v.Major}.{v.Minor}.{v.Patch}", beta) : $"{v.Major}.{v.Minor}.{v.Patch}"
            : versionName;
}

/// <summary>MAJOR.MINOR.PATCH or MAJOR.MINOR.PATCH-beta.N; a release is newer than its betas.</summary>
public readonly record struct ProductVersion(int Major, int Minor, int Patch, int? Beta) : IComparable<ProductVersion>
{
    private static readonly Regex Format = new(@"^(\d{1,4})\.(\d{1,4})\.(\d{1,4})(?:-beta\.(\d{1,4}))?\z", RegexOptions.CultureInvariant);

    public static bool TryParse(string? text, out ProductVersion version)
    {
        version = default;
        var match = Format.Match(text ?? "");
        if (!match.Success) return false;
        int N(int group) => int.Parse(match.Groups[group].Value, CultureInfo.InvariantCulture);
        version = new(N(1), N(2), N(3), match.Groups[4].Success ? N(4) : null);
        return true;
    }

    public int CompareTo(ProductVersion other)
    {
        var order = (Major, Minor, Patch).CompareTo((other.Major, other.Minor, other.Patch));
        return order != 0 ? order : (Beta ?? int.MaxValue).CompareTo(other.Beta ?? int.MaxValue);
    }
}

/// <summary>Ed25519 signature verification (RFC 8032, section 5.1.7), for the signed update manifest only.
/// Verification handles public data, so it needs no constant-time arithmetic; signing is done elsewhere
/// (scripts/owner/publish-update.py, OpenSSL). Tested with the RFC's vectors and OpenSSL signatures.</summary>
public static class Ed25519
{
    private static readonly BigInteger P = BigInteger.Pow(2, 255) - 19;
    private static readonly BigInteger L = BigInteger.Pow(2, 252) + BigInteger.Parse("27742317777372353535851937790883648493", CultureInfo.InvariantCulture);
    private static readonly BigInteger D = Mod(-121665 * Inverse(121666));
    private static readonly BigInteger SqrtMinusOne = BigInteger.ModPow(2, (P - 1) / 4, P);
    private static readonly Point Base = FromAffine(
        BigInteger.Parse("15112221349535400772501151409588531511454012693041857206046113283949847762202", CultureInfo.InvariantCulture),
        BigInteger.Parse("46316835694926478169428394003475163141307993866256225615783033603165251855960", CultureInfo.InvariantCulture));

    private readonly record struct Point(BigInteger X, BigInteger Y, BigInteger Z, BigInteger T);

    public static bool Verify(ReadOnlySpan<byte> publicKey, ReadOnlySpan<byte> message, ReadOnlySpan<byte> signature)
    {
        if (publicKey.Length != 32 || signature.Length != 64) return false;
        if (Decompress(publicKey) is not { } a) return false;
        var r = signature[..32];
        var s = new BigInteger(signature[32..], isUnsigned: true, isBigEndian: false);
        if (s >= L) return false;
        using var sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA512);
        sha.AppendData(r);
        sha.AppendData(publicKey);
        sha.AppendData(message);
        var h = new BigInteger(sha.GetHashAndReset(), isUnsigned: true, isBigEndian: false) % L;
        // R = [S]B - [h]A, compared as encoded: a non-canonical R never matches.
        var check = Add(Multiply(Base, s), Multiply(Negate(a), h));
        return CryptographicOperations.FixedTimeEquals(Encode(check), r);
    }

    private static BigInteger Mod(BigInteger value)
    {
        var result = value % P;
        return result.Sign < 0 ? result + P : result;
    }

    private static BigInteger Inverse(BigInteger value) => BigInteger.ModPow(Mod(value), P - 2, P);
    private static Point FromAffine(BigInteger x, BigInteger y) => new(x, y, BigInteger.One, Mod(x * y));
    private static Point Negate(Point p) => new(Mod(-p.X), p.Y, p.Z, Mod(-p.T));

    // The complete addition law of the twisted Edwards curve (a = -1): also doubles.
    private static Point Add(Point p, Point q)
    {
        var a = Mod((p.Y - p.X) * (q.Y - q.X));
        var b = Mod((p.Y + p.X) * (q.Y + q.X));
        var c = Mod(p.T * 2 * D * q.T);
        var d = Mod(p.Z * 2 * q.Z);
        var e = b - a;
        var f = d - c;
        var g = d + c;
        var h = b + a;
        return new(Mod(e * f), Mod(g * h), Mod(f * g), Mod(e * h));
    }

    private static Point Multiply(Point p, BigInteger scalar)
    {
        var result = new Point(BigInteger.Zero, BigInteger.One, BigInteger.One, BigInteger.Zero);
        for (var bit = (int)scalar.GetBitLength() - 1; bit >= 0; bit--)
        {
            result = Add(result, result);
            if (!((scalar >> bit) & 1).IsZero) result = Add(result, p);
        }
        return result;
    }

    private static byte[] Encode(Point p)
    {
        var inverse = Inverse(p.Z);
        var x = Mod(p.X * inverse);
        var y = Mod(p.Y * inverse);
        var bytes = new byte[32];
        y.TryWriteBytes(bytes, out _, isUnsigned: true, isBigEndian: false);
        if (!x.IsEven) bytes[31] |= 0x80;
        return bytes;
    }

    private static Point? Decompress(ReadOnlySpan<byte> encoded)
    {
        Span<byte> bytes = stackalloc byte[32];
        encoded.CopyTo(bytes);
        var odd = (bytes[31] & 0x80) != 0;
        bytes[31] &= 0x7F;
        var y = new BigInteger(bytes, isUnsigned: true, isBigEndian: false);
        if (y >= P) return null;
        var u = Mod(y * y - 1);
        var v = Mod(D * y * y + 1);
        var x = Mod(u * BigInteger.ModPow(v, 3, P) * BigInteger.ModPow(Mod(u * BigInteger.ModPow(v, 7, P)), (P - 5) / 8, P));
        var check = Mod(v * x * x);
        if (check != u)
        {
            if (check != Mod(-u)) return null;
            x = Mod(x * SqrtMinusOne);
        }
        if (x.IsZero && odd) return null;
        if (x.IsEven == odd) x = Mod(-x);
        return FromAffine(x, y);
    }
}

/// <summary>What the signed manifest offers.</summary>
public sealed record UpdateOffer(string Version, string Published, string Notes, string FileName, long Bytes, string Sha256)
{
    /// <summary>The notes in English and French: in manifests from beta 11 on.</summary>
    public string? EnglishNotes { get; init; }
    public string? FrenchNotes { get; init; }

    /// <summary>What changes, in the language of AndroDos; in Hebrew where the manifest has no other.</summary>
    public string NotesToShow => UiLanguages.Pick(Notes, EnglishNotes ?? Notes, FrenchNotes ?? Notes);
}

/// <summary>The update manifest as the relay serves it (GET /v1/update): the payload's exact bytes and an Ed25519
/// signature over them. The relay and the network are not trusted: only the owner's key makes an offer valid.</summary>
public static class UpdateManifest
{
    public const string Schema = "androdos-update/1";
    public const int MaxBytes = 64 * 1024;
    public const long MaxFileBytes = 1024L * 1024 * 1024;
    /// <summary>The owner's update signing keys (public). A second key can be added here for a change of keys.</summary>
    public static readonly IReadOnlyList<string> ProductKeys = ["OH6sbLrLmCx7tNf9gMVo08skRC4uspaozUJ1Sjv5r0I="];
    private static readonly Regex SetupName = new(@"^AndroDos-Setup-([0-9A-Za-z.\-]{1,40})-x64\.exe\z", RegexOptions.CultureInvariant);

    /// <summary>Checks the signature, then the payload. Throws InvalidDataException for anything else than a valid offer.</summary>
    public static UpdateOffer Parse(string json, IReadOnlyList<string> keys)
    {
        if (Encoding.UTF8.GetByteCount(json) > MaxBytes) throw new InvalidDataException("The update manifest is too large.");
        try
        {
            using var envelope = JsonDocument.Parse(json);
            var root = envelope.RootElement;
            if (Text(root, "schema") != Schema) throw new InvalidDataException("Unknown update manifest schema.");
            var payload = Convert.FromBase64String(Text(root, "payload"));
            var signature = Convert.FromBase64String(Text(root, "signature"));
            if (!keys.Any(key => Ed25519.Verify(Convert.FromBase64String(key), payload, signature)))
                throw new InvalidDataException("The update manifest is not signed by AndroDos.");
            using var document = JsonDocument.Parse(payload);
            var offer = document.RootElement;
            var file = offer.GetProperty("file");
            var result = new UpdateOffer(Text(offer, "version"), Text(offer, "published"), Text(offer, "notes"),
                Text(file, "name"), file.GetProperty("bytes").GetInt64(), Text(file, "sha256"))
            {
                // Beside the Hebrew "notes", which is all that a manager up to beta 11 knows.
                EnglishNotes = offer.TryGetProperty("notes_en", out _) ? Text(offer, "notes_en") : null,
                FrenchNotes = offer.TryGetProperty("notes_fr", out _) ? Text(offer, "notes_fr") : null
            };
            var name = SetupName.Match(result.FileName);
            if (Text(offer, "product") != "AndroDos" || !ProductVersion.TryParse(result.Version, out _)
                || !name.Success || name.Groups[1].Value != result.Version
                || !DateOnly.TryParseExact(result.Published, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out _)
                || result.Notes.Length > 4000 || result.EnglishNotes?.Length > 4000 || result.FrenchNotes?.Length > 4000 || result.Bytes is <= 0 or > MaxFileBytes
                || !Regex.IsMatch(result.Sha256, @"^[0-9a-f]{64}\z", RegexOptions.CultureInvariant))
                throw new InvalidDataException("The signed update manifest holds unexpected values.");
            return result;
        }
        catch (Exception e) when (e is JsonException or FormatException or KeyNotFoundException or InvalidOperationException)
        {
            throw new InvalidDataException("The update manifest is not valid.", e);
        }
    }

    private static string Text(JsonElement element, string name) =>
        element.GetProperty(name).GetString() ?? throw new InvalidDataException("Missing " + name + " in the update manifest.");

    /// <summary>Whether the offer is newer than the running version.</summary>
    public static bool IsNewer(UpdateOffer offer, string current) =>
        ProductVersion.TryParse(offer.Version, out var offered) && ProductVersion.TryParse(current, out var running)
        && offered.CompareTo(running) > 0;
}

/// <summary>Where updates come from: the relay with the owner's key, or, for tests only, a server on this computer.</summary>
public sealed record UpdateSource(string BaseUrl, IReadOnlyList<string> Keys, bool Test)
{
    public const string RelayBase = "https://androdos-report-relay.androdos.workers.dev";

    /// <summary>ANDRODOS_UPDATE_TEST=http://127.0.0.1:PORT|BASE64KEY: CI's tests serve a manifest signed with their own
    /// key. Only plain http to 127.0.0.1 is accepted, so it cannot point the manager at another server.</summary>
    public static UpdateSource FromEnvironment() => Parse(Environment.GetEnvironmentVariable("ANDRODOS_UPDATE_TEST"));

    public static UpdateSource Parse(string? test)
    {
        var match = Regex.Match(test ?? "", @"^(http://127\.0\.0\.1:\d{2,5})\|([A-Za-z0-9+/]{43}=)\z", RegexOptions.CultureInvariant);
        return match.Success ? new(match.Groups[1].Value, [match.Groups[2].Value], true)
                             : new(RelayBase, UpdateManifest.ProductKeys, false);
    }
}

/// <summary>When AndroDos tells of a new version by itself.</summary>
public static class UpdateNotice
{
    /// <summary>After "not now" the window comes again for the same version; the button in the side bar stays all along.</summary>
    public static readonly TimeSpan Again = TimeSpan.FromDays(3);

    public static bool Due(string version, string? shownVersion, DateTimeOffset? shownAt, DateTimeOffset now) =>
        version != shownVersion || shownAt is not { } at || now < at || now - at >= Again;
}

/// <summary>Checks for an update, downloads it and checks it against the signed manifest. Installing is a separate,
/// explicit step (<see cref="StartSetup"/>). Sends only the request itself (the manager's version in User-Agent).</summary>
public sealed class UpdateClient(UpdateSource source, string folder)
{
    private const string KeptName = "offer.json";
    private string Kept => Path.Combine(folder, KeptName);
    public UpdateSource Source => source;

    /// <summary>The offer the last check found, as it was signed, or null: so that it is shown again at each start
    /// without another request. Its signature is checked again, as if it had just arrived.</summary>
    public UpdateOffer? Last(string current)
    {
        try
        {
            if (!File.Exists(Kept) || new FileInfo(Kept).Length > UpdateManifest.MaxBytes) return null;
            var offer = UpdateManifest.Parse(File.ReadAllText(Kept), source.Keys);
            return UpdateManifest.IsNewer(offer, current) ? offer : null;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { return null; }
    }

    private void Keep(string? manifest)
    {
        try
        {
            if (manifest is null) { File.Delete(Kept); return; }
            Directory.CreateDirectory(folder);
            File.WriteAllText(Kept, manifest);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }  // then the next check finds it again
    }

    /// <summary>The newer version offered, or null. Throws when the relay cannot be reached or its manifest is not valid.</summary>
    public async Task<UpdateOffer?> CheckAsync(string current, CancellationToken token = default)
    {
        using var http = Client(TimeSpan.FromSeconds(20));
        using var response = await http.GetAsync(source.BaseUrl + "/v1/update", HttpCompletionOption.ResponseHeadersRead, token);
        if (response.StatusCode == System.Net.HttpStatusCode.NotFound) { Keep(null); return null; }
        response.EnsureSuccessStatusCode();
        await using var stream = await response.Content.ReadAsStreamAsync(token);
        var buffer = new MemoryStream();
        var chunk = new byte[16384];
        int read;
        while ((read = await stream.ReadAsync(chunk, token)) > 0)
        {
            if (buffer.Length + read > UpdateManifest.MaxBytes) throw new InvalidDataException("The update manifest is too large.");
            buffer.Write(chunk, 0, read);
        }
        var manifest = Encoding.UTF8.GetString(buffer.ToArray());
        var offer = UpdateManifest.Parse(manifest, source.Keys);
        var newer = UpdateManifest.IsNewer(offer, current);
        Keep(newer ? manifest : null);
        return newer ? offer : null;
    }

    /// <summary>The checked Setup file. A file already downloaded and still matching is used as it is; other files in the
    /// folder (older versions, interrupted downloads) are removed.</summary>
    public async Task<string> DownloadAsync(UpdateOffer offer, IProgress<double>? progress = null, CancellationToken token = default)
    {
        Directory.CreateDirectory(folder);
        var target = Path.Combine(folder, offer.FileName);
        foreach (var old in Directory.EnumerateFiles(folder).Where(x => !string.Equals(x, target, StringComparison.OrdinalIgnoreCase) && x != Kept))
            try { File.Delete(old); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        if (File.Exists(target) && Matches(target, offer)) { progress?.Report(1); return target; }
        var partial = target + ".partial";
        using var http = Client(Timeout.InfiniteTimeSpan);
        using var response = await http.GetAsync(source.BaseUrl + "/v1/update/file/" + offer.FileName, HttpCompletionOption.ResponseHeadersRead, token);
        response.EnsureSuccessStatusCode();
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        long total = 0;
        await using (var input = await response.Content.ReadAsStreamAsync(token))
        await using (var output = new FileStream(partial, FileMode.Create, FileAccess.Write, FileShare.None, 1 << 16, true))
        {
            var chunk = new byte[1 << 16];
            int read;
            using var idle = CancellationTokenSource.CreateLinkedTokenSource(token);
            while (true)
            {
                idle.CancelAfter(TimeSpan.FromSeconds(60));
                if ((read = await input.ReadAsync(chunk, idle.Token)) <= 0) break;
                total += read;
                if (total > offer.Bytes) throw new InvalidDataException("The update is larger than the signed manifest says.");
                hash.AppendData(chunk, 0, read);
                await output.WriteAsync(chunk.AsMemory(0, read), token);
                progress?.Report((double)total / offer.Bytes);
            }
        }
        if (total != offer.Bytes || Convert.ToHexStringLower(hash.GetHashAndReset()) != offer.Sha256)
        {
            File.Delete(partial);
            throw new InvalidDataException("The downloaded update does not match the signed manifest.");
        }
        File.Move(partial, target, true);
        return target;
    }

    /// <summary>Removes Setup files of versions that are installed by now, and interrupted downloads.</summary>
    public void RemoveInstalled(string current)
    {
        if (!Directory.Exists(folder) || !ProductVersion.TryParse(current, out var running)) return;
        foreach (var file in Directory.EnumerateFiles(folder))
        {
            var name = Path.GetFileName(file);
            if (name == KeptName && Last(current) is not null) continue;
            var newer = name.StartsWith("AndroDos-Setup-", StringComparison.Ordinal) && name.EndsWith("-x64.exe", StringComparison.Ordinal)
                && ProductVersion.TryParse(name["AndroDos-Setup-".Length..^"-x64.exe".Length], out var version) && version.CompareTo(running) > 0;
            if (!newer) try { File.Delete(file); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
    }

    /// <summary>Whether a file is exactly the one the signed manifest names. Checked again just before it is run.</summary>
    public static bool Matches(string file, UpdateOffer offer)
    {
        using var stream = File.OpenRead(file);
        return stream.Length == offer.Bytes && Convert.ToHexStringLower(SHA256.HashData(stream)) == offer.Sha256;
    }

    /// <summary>Setup shows only its progress, installs over this version and opens AndroDos again (packaging/androdos.iss).</summary>
    public static readonly IReadOnlyList<string> SetupArguments = ["/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CLOSEAPPLICATIONS", "/RELAUNCH=1"];

    /// <summary>Checks the file once more and starts it. The file stays open against changes in between.</summary>
    public static System.Diagnostics.Process StartSetup(string file, UpdateOffer offer)
    {
        using var held = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (held.Length != offer.Bytes || Convert.ToHexStringLower(SHA256.HashData(held)) != offer.Sha256)
            throw new InvalidDataException("The downloaded update changed before it was started.");
        var start = new System.Diagnostics.ProcessStartInfo(file) { UseShellExecute = false, WorkingDirectory = Path.GetTempPath() };
        foreach (var argument in SetupArguments) start.ArgumentList.Add(argument);
        return System.Diagnostics.Process.Start(start) ?? throw new InvalidOperationException("Setup did not start.");
    }

    private static HttpClient Client(TimeSpan timeout)
    {
        var http = new HttpClient { Timeout = timeout };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("AndroDos/" + Product.VersionName);
        return http;
    }
}
