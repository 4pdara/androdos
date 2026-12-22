using System.IO.Compression;
using System.Security.Cryptography;
using System.Security.Cryptography.Pkcs;
using System.Text;

namespace AndroDos.Core;

/// <summary>
/// JAR signing (APK Signature Scheme v1), the only signature of old Android apps. Checked as Android's
/// StrictJarVerifier and apksigner do: every signature block (META-INF/*.RSA, .DSA, .EC) over its .SF file, the .SF
/// file's digests over MANIFEST.MF, and MANIFEST.MF's digest of every file of the APK. Stricter than Android where a
/// v1 signature leaves room for tricks: every signer must cover every file, no name appears twice, and the file must
/// begin as a ZIP (Janus, CVE-2017-13156: a DEX file put before a signed APK).
/// </summary>
internal static class JarSignature
{
    /// <summary>Android 11 refuses an app for API 30 or newer that has only a v1 signature.</summary>
    public const int LastTargetSdk = 29;
    private const string Meta = "META-INF/";
    private const int MaxSignatureFile = 32 * 1024 * 1024, MaxSigners = 10;
    private const long MaxContent = 16L * 1024 * 1024 * 1024;
    // The strongest one present counts. No MD5 digest of a file, as in Android's StrictJarVerifier; the signature block
    // itself may use MD5 with RSA, as on Android (many apps of 2010-2013 have it).
    private static readonly (string Name, HashAlgorithmName Hash)[] Digests =
        [("SHA-512", HashAlgorithmName.SHA512), ("SHA-384", HashAlgorithmName.SHA384), ("SHA-256", HashAlgorithmName.SHA256),
         ("SHA1", HashAlgorithmName.SHA1), ("SHA-1", HashAlgorithmName.SHA1)];

    /// <returns>The SHA-256 of each signer's certificate.</returns>
    public static string[] Verify(FileStream file, ZipArchive zip, CancellationToken token)
    {
        Span<byte> start = stackalloc byte[4];
        file.Position = 0; file.ReadExactly(start);
        if (!start.SequenceEqual("PK\x03\x04"u8)) throw new InvalidDataException("The APK has data before its first file.");
        var entries = new Dictionary<string, ZipArchiveEntry>(StringComparer.Ordinal);
        foreach (var entry in zip.Entries)
            if (!entries.TryAdd(entry.FullName, entry)) throw new InvalidDataException("The APK has two files of the same name.");
        var blocks = entries.Keys.Where(x => IsTopLevelMeta(x) && Extension(x) is ".RSA" or ".DSA" or ".EC").Order(StringComparer.Ordinal).ToList();
        if (blocks.Count == 0 || !entries.TryGetValue(Meta + "MANIFEST.MF", out var manifestEntry))
            throw new InvalidDataException("The APK is not signed.");
        if (blocks.Count > MaxSigners) throw new InvalidDataException("The APK has too many signers.");
        var manifestBytes = Read(manifestEntry);
        var manifest = JarManifest.Parse(manifestBytes);
        var content = entries.Keys.Where(x => !x.EndsWith('/') && !x.StartsWith(Meta, StringComparison.Ordinal)).ToList();

        var signers = new List<string>();
        foreach (var block in blocks)
        {
            token.ThrowIfCancellationRequested();
            var name = block[..block.LastIndexOf('.')] + ".SF";
            if (!entries.TryGetValue(name, out var signatureEntry)) throw new InvalidDataException("An APK signature has no signature file.");
            var signatureBytes = Read(signatureEntry);
            signers.Add(VerifyBlock(Read(entries[block]), signatureBytes));
            var signature = JarManifest.Parse(signatureBytes);
            // A v2 or v3 signature was made too and is not there now: it was removed (rollback protection).
            if (signature.Main.TryGetValue("X-Android-APK-Signed", out var schemes) &&
                schemes.Split(',').Select(x => x.Trim()).Any(x => x is "2" or "3"))
                throw new InvalidDataException("The APK's newer signature was removed.");
            // The whole manifest, or (as Android, when that differs) each file's part of it.
            var whole = Matches(signature.Main, "-Digest-Manifest", manifestBytes) == true;
            if (!whole && Matches(signature.Main, "-Digest-Manifest-Main-Attributes", manifest.MainBytes) == false)
                throw new InvalidDataException("The APK's manifest does not match its signature.");
            foreach (var item in content)
            {
                if (!signature.Sections.TryGetValue(item, out var signed)) throw new InvalidDataException("A file of the APK is not signed.");
                if (!manifest.Sections.TryGetValue(item, out var listed)) throw new InvalidDataException("A file of the APK is not signed.");
                if (!whole && Matches(signed.Attributes, "-Digest", listed.Bytes) != true)
                    throw new InvalidDataException("The APK's manifest does not match its signature.");
            }
        }
        foreach (var name in manifest.Sections.Keys)
            if (!entries.ContainsKey(name)) throw new InvalidDataException("A signed file of the APK is missing.");

        // The files themselves. A file in META-INF may be unlisted, as on Android; a listed one must match.
        long total = 0;
        var buffer = new byte[128 * 1024];
        foreach (var (name, section) in manifest.Sections)
        {
            if (name.EndsWith('/')) continue;
            var (algorithm, expected) = Strongest(section.Attributes, "-Digest") ?? throw new InvalidDataException("A file of the APK has no supported digest.");
            using var hash = IncrementalHash.CreateHash(algorithm);
            using var stream = entries[name].Open();
            for (int count; (count = stream.Read(buffer)) > 0;)
            {
                token.ThrowIfCancellationRequested();
                if ((total += count) > MaxContent) throw new InvalidDataException("The APK's contents are too large.");
                hash.AppendData(buffer, 0, count);
            }
            if (!CryptographicOperations.FixedTimeEquals(hash.GetHashAndReset(), expected)) throw new InvalidDataException("APK contents do not match the signed digest.");
        }
        return signers.Distinct(StringComparer.Ordinal).ToArray();
    }

    private static string VerifyBlock(byte[] block, byte[] signatureFile)
    {
        try
        {
            var cms = new SignedCms(new ContentInfo(signatureFile), detached: true);
            cms.Decode(block);
            // Detached means detached: content inside the block would be what is checked instead of the .SF file.
            if (!cms.Detached || !cms.ContentInfo.Content.AsSpan().SequenceEqual(signatureFile))
                throw new InvalidDataException("The APK signature holds its own content.");
            if (cms.SignerInfos.Count != 1) throw new InvalidDataException("An APK signature must have one signer.");
            var signer = cms.SignerInfos[0];
            signer.CheckSignature(verifySignatureOnly: true);  // app certificates are self-signed: no chain, no dates
            var certificate = signer.Certificate ?? throw new InvalidDataException("The APK signature has no certificate.");
            return Convert.ToHexStringLower(SHA256.HashData(certificate.RawData));
        }
        catch (CryptographicException e) { throw new InvalidDataException("APK signature does not verify.", e); }
    }

    private static (HashAlgorithmName Hash, byte[] Value)? Strongest(Dictionary<string, string> attributes, string suffix)
    {
        foreach (var (name, hash) in Digests)
        {
            if (!attributes.TryGetValue(name + suffix, out var text)) continue;
            var value = new byte[64];
            return Convert.TryFromBase64String(text, value, out var length) ? (hash, value[..length])
                : throw new InvalidDataException("Invalid digest in the APK's manifest.");
        }
        return null;
    }

    /// <summary>Null when the attribute is absent.</summary>
    private static bool? Matches(Dictionary<string, string> attributes, string suffix, ReadOnlySpan<byte> data) =>
        Strongest(attributes, suffix) is { } found
            ? CryptographicOperations.FixedTimeEquals(CryptographicOperations.HashData(found.Hash, data), found.Value) : null;

    private static bool IsTopLevelMeta(string name) => name.StartsWith(Meta, StringComparison.Ordinal) && name.IndexOf('/', Meta.Length) < 0;
    private static string Extension(string name) => name.LastIndexOf('.') is var dot and >= 0 ? name[dot..].ToUpperInvariant() : "";

    private static byte[] Read(ZipArchiveEntry entry)
    {
        if (entry.Length > MaxSignatureFile) throw new InvalidDataException("An APK signature file is too large.");
        using var stream = entry.Open();
        using var data = new MemoryStream();
        var buffer = new byte[64 * 1024];
        for (int count; (count = stream.Read(buffer)) > 0;)
        {
            if (data.Length + count > MaxSignatureFile) throw new InvalidDataException("An APK signature file is too large.");
            data.Write(buffer, 0, count);
        }
        return data.ToArray();
    }

    /// <summary>A MANIFEST.MF or .SF file: its main attributes and one section per file, with the bytes of each.</summary>
    private sealed record JarManifest(Dictionary<string, string> Main, byte[] MainBytes, Dictionary<string, JarManifest.Section> Sections)
    {
        public sealed record Section(Dictionary<string, string> Attributes, byte[] Bytes);

        public static JarManifest Parse(byte[] data)
        {
            Dictionary<string, string>? main = null; byte[] mainBytes = [];
            var sections = new Dictionary<string, Section>(StringComparer.Ordinal);
            var at = 0;
            while (at < data.Length)
            {
                var start = at;
                var lines = new List<List<byte>>();
                while (at < data.Length)
                {
                    var line = Line(data, ref at);
                    if (line.Length == 0) break;  // the blank line belongs to its section
                    if (line[0] != ' ') lines.Add([.. line]);
                    else if (lines.Count == 0) throw new InvalidDataException("Invalid APK manifest.");
                    else lines[^1].AddRange(line[1..]);  // joined as bytes: a line may break inside a character
                }
                if (lines.Count == 0 && main is not null) continue;  // more than one blank line
                var attributes = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                foreach (var line in lines)
                {
                    var text = Encoding.UTF8.GetString([.. line]);
                    var colon = text.IndexOf(": ", StringComparison.Ordinal);
                    if (colon <= 0 || !attributes.TryAdd(text[..colon], text[(colon + 2)..])) throw new InvalidDataException("Invalid APK manifest.");
                }
                if (main is null) { main = attributes; mainBytes = data[start..at]; continue; }
                if (!attributes.TryGetValue("Name", out var name) || !sections.TryAdd(name, new(attributes, data[start..at])))
                    throw new InvalidDataException("Invalid APK manifest.");
            }
            return new(main ?? [], mainBytes, sections);
        }

        private static ReadOnlySpan<byte> Line(byte[] data, ref int at)
        {
            var rest = data.AsSpan(at);
            var end = rest.IndexOfAny((byte)'\r', (byte)'\n');
            if (end < 0) { at = data.Length; return rest; }
            at += end + (rest[end] == '\r' && end + 1 < rest.Length && rest[end + 1] == '\n' ? 2 : 1);
            return rest[..end];
        }
    }
}
