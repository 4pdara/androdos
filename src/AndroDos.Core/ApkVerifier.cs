using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>
/// AndroDos's own APK verifier (replaces the external engine's --verify-apk).
/// Verifies APK Signature Scheme v3 and v2 as apksigner does: every signer's
/// signatures over its signed data, the signed algorithm list, the first
/// certificate's public key, and the chunked whole-file content digests. An APK
/// with only a JAR (v1) signature is accepted for apps up to API 29, as on
/// Android (JarSignature). The identity comes from the binary manifest.
/// </summary>
public static class ApkVerifier
{
    public const int SchemeV2BlockId = 0x7109871a;
    public const int SchemeV3BlockId = unchecked((int)0xf05368c0);
    /// <summary>APK Signature Scheme v3.1 (Android 13): the v3 format, for a signer rotated to from a platform level
    /// on. The older signer stays in the v3.0 block for the levels before it (Google's own apps are signed so).</summary>
    public const int SchemeV31BlockId = 0x1b93ad61;
    /// <summary>The platform level used to select the v3 signer (Android 16).</summary>
    public const int PlatformSdk = 36;
    private const long MaxSigningBlock = 16L * 1024 * 1024;
    private const int ChunkSize = 1024 * 1024;
    private static readonly byte[] Magic = "APK Sig Block 42"u8.ToArray();

    public static Task<ApkIdentity> VerifyAsync(string apk, CancellationToken token = default) =>
        Task.Run(() => Verify(apk, token), token);

    public static ApkIdentity Verify(string apk, CancellationToken token = default)
    {
        using var file = new FileStream(apk, FileMode.Open, FileAccess.Read, FileShare.Read);
        var layout = Layout.Read(file);
        var blocks = SigningBlock(file, layout);
        string[]? signers; int scheme;
        if (blocks.TryGetValue(SchemeV31BlockId, out var v31))
        {
            // As Android 13+: the v3.1 signer whose range holds this platform is the app's signer. The v3.0 block
            // must be there and verify too (each signer for its own range), and a v2 block must be its signer's.
            // The app is known by the new signer only: nothing is trusted because of the old one, so the rotation's
            // lineage grants nothing here (the engine's original PackageParser verifies it when it installs).
            if (!blocks.TryGetValue(SchemeV3BlockId, out var v30)) throw new InvalidDataException("APK v3.1 signature without a v3.0 signature.");
            var previous = VerifyScheme(file, layout, v30, true, token, everyRange: true);
            signers = VerifyScheme(file, layout, v31, true, token); scheme = 3;
            if (blocks.TryGetValue(SchemeV2BlockId, out var v2) && VerifyScheme(file, layout, v2, false, token).Except(previous).Any())
                throw new InvalidDataException("APK v2 and v3 signers differ. Key rotation is not supported yet.");
        }
        else if (blocks.TryGetValue(SchemeV3BlockId, out var v3))
        {
            signers = VerifyScheme(file, layout, v3, true, token); scheme = 3;
            if (blocks.TryGetValue(SchemeV2BlockId, out var v2))
            {
                var older = VerifyScheme(file, layout, v2, false, token);
                // Without key rotation the v2 and v3 signers are the same certificates.
                if (!older.Order(StringComparer.Ordinal).SequenceEqual(signers.Order(StringComparer.Ordinal)))
                    throw new InvalidDataException("APK v2 and v3 signers differ. Key rotation is not supported yet.");
            }
        }
        else if (blocks.TryGetValue(SchemeV2BlockId, out var v2)) { signers = VerifyScheme(file, layout, v2, false, token); scheme = 2; }
        else { signers = null; scheme = 1; }
        file.Position = 0;
        using var zip = new ZipArchive(file, ZipArchiveMode.Read, true);
        signers ??= JarSignature.Verify(file, zip, token);
        var manifest = zip.Entries.Where(x => x.FullName == "AndroidManifest.xml").ToList();
        if (manifest.Count != 1 || manifest[0].Length is <= 8 or > 8 * 1024 * 1024)
            throw new InvalidDataException("Missing or invalid AndroidManifest.xml.");
        byte[] manifestBytes;
        using (var stream = manifest[0].Open())
        using (var buffer = new MemoryStream())
        {
            stream.CopyTo(buffer);
            manifestBytes = buffer.ToArray();
        }
        var facts = BinaryXml.ReadManifest(manifestBytes, PlatformSdk);
        if (scheme == 1 && facts.TargetSdk > JarSignature.LastTargetSdk)
            throw new InvalidDataException("The APK has only a JAR (v1) signature. Android accepts it for apps up to API 29 only.");
        var abis = zip.Entries.Select(x => x.FullName.Split('/'))
            .Where(x => x.Length == 3 && x[0] == "lib" && x[2].EndsWith(".so", StringComparison.Ordinal) && Regex.IsMatch(x[1], "^[a-z0-9_-]{1,32}$"))
            .Select(x => x[1]).Distinct().Order(StringComparer.Ordinal);
        var package = facts.Package;
        if (package.Length > 240 || !Regex.IsMatch(package, @"^[a-zA-Z][a-zA-Z0-9_]*(\.[a-zA-Z][a-zA-Z0-9_]*)+$"))
            throw new InvalidDataException("Invalid Android package name.");
        if (facts.VersionCode < 0) throw new InvalidDataException("Invalid APK version.");
        return new(package, facts.VersionCode, facts.VersionName, string.Join(',', signers.Order(StringComparer.Ordinal)),
            scheme, string.Join(',', abis), facts.MinSdk, facts.TargetSdk,
            facts.Permissions.Contains(EngineCommands.InternetPermission));
    }

    private sealed record Layout(long CentralDirectory, long CentralDirectorySize, long End, byte[] EndRecord)
    {
        public static Layout Read(FileStream file)
        {
            var length = file.Length;
            if (length < 22 || length > 4L * 1024 * 1024 * 1024) throw new InvalidDataException("Invalid APK size.");
            var tail = (int)Math.Min(length, 22 + 65535);
            var buffer = new byte[tail];
            file.Position = length - tail; file.ReadExactly(buffer);
            for (var i = tail - 22; i >= 0; i--)
            {
                if (BinaryPrimitives.ReadUInt32LittleEndian(buffer.AsSpan(i)) != 0x06054b50) continue;
                if (BinaryPrimitives.ReadUInt16LittleEndian(buffer.AsSpan(i + 20)) != tail - i - 22) continue;
                var size = BinaryPrimitives.ReadUInt32LittleEndian(buffer.AsSpan(i + 12));
                var offset = BinaryPrimitives.ReadUInt32LittleEndian(buffer.AsSpan(i + 16));
                var end = length - tail + i;
                if (offset == uint.MaxValue || size == uint.MaxValue) throw new InvalidDataException("ZIP64 APKs are not supported.");
                if (offset + (long)size != end) throw new InvalidDataException("The ZIP central directory is not adjacent to its end record.");
                return new(offset, size, end, buffer[i..]);
            }
            throw new InvalidDataException("The APK is not a ZIP archive.");
        }
    }

    private static Dictionary<int, byte[]> SigningBlock(FileStream file, Layout layout)
    {
        if (layout.CentralDirectory < 32) return [];
        var footer = new byte[24];
        file.Position = layout.CentralDirectory - 24; file.ReadExactly(footer);
        if (!footer.AsSpan(8).SequenceEqual(Magic)) return [];
        var size = BinaryPrimitives.ReadInt64LittleEndian(footer);
        if (size < 24 || size > MaxSigningBlock || size + 8 > layout.CentralDirectory) throw new InvalidDataException("Invalid APK signing block size.");
        var start = layout.CentralDirectory - size - 8;
        var block = new byte[size + 8];
        file.Position = start; file.ReadExactly(block);
        if (BinaryPrimitives.ReadInt64LittleEndian(block) != size) throw new InvalidDataException("APK signing block sizes disagree.");
        var pairs = new Dictionary<int, byte[]>();
        var reader = new Reader(block.AsMemory(8, block.Length - 8 - 24));
        while (reader.Remaining > 0)
        {
            var length = reader.Int64();
            if (length < 4 || length > reader.Remaining) throw new InvalidDataException("Invalid APK signing block entry.");
            var id = reader.Int32();
            var value = reader.Bytes((int)length - 4).ToArray();
            // An entry may come twice (WhatsApp's v3.1 one does): Android takes the first (findApkSignatureSchemeBlock).
            pairs.TryAdd(id, value);
        }
        return pairs;
    }

    private static string[] VerifyScheme(FileStream file, Layout layout, byte[] value, bool v3, CancellationToken token, bool everyRange = false)
    {
        var signers = new Reader(value).Prefixed();
        var digests = new List<string>();
        var computed = new Dictionary<int, byte[]>();
        while (signers.Remaining > 0)
        {
            var signer = signers.Prefixed();
            var signedData = signer.PrefixedBytes();
            int minSdk = 0, maxSdk = int.MaxValue;
            if (v3) { minSdk = signer.Int32(); maxSdk = signer.Int32(); }
            var signatures = signer.Prefixed();
            var publicKey = signer.PrefixedBytes().ToArray();
            if (signer.Remaining != 0) throw new InvalidDataException("Trailing data in APK signer.");
            if (v3 && !everyRange && (PlatformSdk < minSdk || PlatformSdk > maxSdk)) continue;
            // 1. Signatures over the signed data.
            var algorithms = new List<int>();
            var verified = 0;
            while (signatures.Remaining > 0)
            {
                var entry = signatures.Prefixed();
                var algorithm = entry.Int32();
                var signature = entry.PrefixedBytes();
                algorithms.Add(algorithm);
                if (!Algorithm.Supported(algorithm)) continue;
                if (!Algorithm.Verify(algorithm, publicKey, signedData.Span, signature.Span))
                    throw new InvalidDataException("APK signature does not verify.");
                verified++;
            }
            if (verified == 0) throw new InvalidDataException("No supported APK signature algorithm.");
            // 2. Signed data: digests, certificates, (v3: sdk range), attributes.
            var data = new Reader(signedData);
            var digestList = data.Prefixed();
            var signedAlgorithms = new List<int>();
            var expected = new Dictionary<int, byte[]>();
            while (digestList.Remaining > 0)
            {
                var entry = digestList.Prefixed();
                var algorithm = entry.Int32();
                signedAlgorithms.Add(algorithm);
                expected[algorithm] = entry.PrefixedBytes().ToArray();
            }
            if (!signedAlgorithms.SequenceEqual(algorithms)) throw new InvalidDataException("APK signature algorithms differ from the signed digest list.");
            var certificates = data.Prefixed();
            var first = certificates.PrefixedBytes().ToArray();
            using (var certificate = X509CertificateLoader.LoadCertificate(first))
                if (!certificate.PublicKey.ExportSubjectPublicKeyInfo().AsSpan().SequenceEqual(publicKey))
                    throw new InvalidDataException("APK certificate does not match the signing public key.");
            if (v3 && (data.Int32() != minSdk || data.Int32() != maxSdk)) throw new InvalidDataException("APK v3 SDK range differs from the signed data.");
            // 3. Whole-file content digests.
            foreach (var (algorithm, digest) in expected)
            {
                if (!Algorithm.Supported(algorithm)) continue;
                var kind = Algorithm.ContentDigest(algorithm);
                if (!computed.TryGetValue(kind, out var actual))
                    computed[kind] = actual = ContentDigest(file, layout, kind == 512, token);
                if (!CryptographicOperations.FixedTimeEquals(actual, digest)) throw new InvalidDataException("APK contents do not match the signed digest.");
            }
            digests.Add(Convert.ToHexStringLower(SHA256.HashData(first)));
        }
        if (digests.Count == 0) throw new InvalidDataException("No APK signer applies to this platform.");
        return digests.ToArray();
    }

    private static byte[] ContentDigest(FileStream file, Layout layout, bool sha512, CancellationToken token)
    {
        // The signed EOCD names the signing block start as the central directory offset.
        var footer = new byte[8];
        file.Position = layout.CentralDirectory - 24; file.ReadExactly(footer);
        var blockStart = layout.CentralDirectory - BinaryPrimitives.ReadInt64LittleEndian(footer) - 8;
        var end = (byte[])layout.EndRecord.Clone();
        BinaryPrimitives.WriteUInt32LittleEndian(end.AsSpan(16), checked((uint)blockStart));
        var chunks = new List<byte[]>();
        var buffer = new byte[ChunkSize];
        var name = sha512 ? HashAlgorithmName.SHA512 : HashAlgorithmName.SHA256;
        void Chunk(ReadOnlySpan<byte> data)
        {
            using var hash = IncrementalHash.CreateHash(name);
            Span<byte> prefix = stackalloc byte[5];
            prefix[0] = 0xa5; BinaryPrimitives.WriteInt32LittleEndian(prefix[1..], data.Length);
            hash.AppendData(prefix); hash.AppendData(data);
            chunks.Add(hash.GetHashAndReset());
        }
        void Section(long start, long length)
        {
            file.Position = start;
            while (length > 0)
            {
                token.ThrowIfCancellationRequested();
                var count = (int)Math.Min(length, ChunkSize);
                file.ReadExactly(buffer, 0, count);
                Chunk(buffer.AsSpan(0, count));
                length -= count;
            }
        }
        Section(0, blockStart);
        Section(layout.CentralDirectory, layout.CentralDirectorySize);
        for (var offset = 0; offset < end.Length; offset += ChunkSize) Chunk(end.AsSpan(offset, Math.Min(ChunkSize, end.Length - offset)));
        using var top = IncrementalHash.CreateHash(name);
        Span<byte> header = stackalloc byte[5];
        header[0] = 0x5a; BinaryPrimitives.WriteInt32LittleEndian(header[1..], chunks.Count);
        top.AppendData(header);
        foreach (var chunk in chunks) top.AppendData(chunk);
        return top.GetHashAndReset();
    }

    private static class Algorithm
    {
        public static bool Supported(int id) => id is 0x0101 or 0x0102 or 0x0103 or 0x0104 or 0x0201 or 0x0202 or 0x0301;
        public static int ContentDigest(int id) => id is 0x0102 or 0x0104 or 0x0202 ? 512 : 256;
        public static bool Verify(int id, byte[] key, ReadOnlySpan<byte> data, ReadOnlySpan<byte> signature)
        {
            var hash = ContentDigest(id) == 512 ? HashAlgorithmName.SHA512 : HashAlgorithmName.SHA256;
            try
            {
                switch (id)
                {
                    case 0x0101 or 0x0102 or 0x0103 or 0x0104:
                        using (var rsa = RSA.Create())
                        {
                            rsa.ImportSubjectPublicKeyInfo(key, out var read);
                            if (read != key.Length) return false;
                            return rsa.VerifyData(data, signature, hash, id is 0x0101 or 0x0102 ? RSASignaturePadding.Pss : RSASignaturePadding.Pkcs1);
                        }
                    case 0x0201 or 0x0202:
                        using (var ecdsa = ECDsa.Create())
                        {
                            ecdsa.ImportSubjectPublicKeyInfo(key, out var read);
                            if (read != key.Length) return false;
                            return ecdsa.VerifyData(data, signature, hash, DSASignatureFormat.Rfc3279DerSequence);
                        }
                    default:
                        using (var dsa = DSA.Create())
                        {
                            dsa.ImportSubjectPublicKeyInfo(key, out var read);
                            if (read != key.Length) return false;
                            return dsa.VerifyData(data, signature, hash, DSASignatureFormat.Rfc3279DerSequence);
                        }
                }
            }
            catch (CryptographicException) { return false; }
        }
    }

    /// <summary>Little-endian reader for APK signing block structures with strict bounds.</summary>
    private struct Reader(ReadOnlyMemory<byte> data)
    {
        private ReadOnlyMemory<byte> rest = data;
        public readonly int Remaining => rest.Length;
        public ReadOnlyMemory<byte> Bytes(int count)
        {
            if (count < 0 || count > rest.Length) throw new InvalidDataException("Truncated APK signing data.");
            var value = rest[..count]; rest = rest[count..]; return value;
        }
        public int Int32() => BinaryPrimitives.ReadInt32LittleEndian(Bytes(4).Span);
        public long Int64() => BinaryPrimitives.ReadInt64LittleEndian(Bytes(8).Span);
        public ReadOnlyMemory<byte> PrefixedBytes() => Bytes(Int32());
        public Reader Prefixed() => new(PrefixedBytes());
    }
}
