using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Security.Cryptography.Pkcs;
using System.Security.Cryptography.X509Certificates;
using System.Text;

/// <summary>
/// Builds small, really signed APKs (binary manifest + APK Signature Scheme
/// v2/v3) for verifier tests. Test data only: not installable Android apps.
/// </summary>
static class TestApk
{
    public sealed record Key(AsymmetricAlgorithm Private, byte[] Certificate, int Algorithm)
    {
        public string CertificateSha256 => Convert.ToHexStringLower(SHA256.HashData(Certificate));
        public byte[] PublicKey { get; } = X509CertificateLoader.LoadCertificate(Certificate).PublicKey.ExportSubjectPublicKeyInfo();
    }

    public static Key Rsa(string name = "AndroDos Test RSA")
    {
        var rsa = RSA.Create(2048);
        var request = new CertificateRequest("CN=" + name, rsa, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
        using var cert = request.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1), DateTimeOffset.UtcNow.AddYears(1));
        return new(rsa, cert.RawData, 0x0103);
    }

    public static Key Ec(string name = "AndroDos Test EC")
    {
        var ec = ECDsa.Create(ECCurve.NamedCurves.nistP256);
        var request = new CertificateRequest("CN=" + name, ec, HashAlgorithmName.SHA256);
        using var cert = request.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1), DateTimeOffset.UtcNow.AddYears(1));
        return new(ec, cert.RawData, 0x0201);
    }

    /// <param name="permissions">uses-permission entries (name, optional android:maxSdkVersion).</param>
    public static byte[] Manifest(string package, int versionCode, string versionName, int minSdk, int targetSdk,
        params (string Name, int? MaxSdk)[] permissions) => Manifest(package, versionCode, versionName, minSdk, targetSdk, null, permissions);

    /// <param name="split">The manifest's split attribute (a split APK), or null for a base APK.</param>
    public static byte[] Manifest(string package, int versionCode, string versionName, int minSdk, int targetSdk, string? split,
        params (string Name, int? MaxSdk)[] permissions) => Manifest(package, versionCode, versionName, minSdk, targetSdk, split, false, null, null, permissions);

    /// <param name="splitRequired">android:isSplitRequired="true".</param>
    /// <param name="requiredTypes">android:requiredSplitTypes.</param>
    /// <param name="types">android:splitTypes.</param>
    public static byte[] Manifest(string package, int versionCode, string versionName, int minSdk, int targetSdk, string? split,
        bool splitRequired, string? requiredTypes, string? types, params (string Name, int? MaxSdk)[] permissions)
    {
        // Resource-ID-mapped attribute names first, then plain strings.
        var strings = new List<string> { "versionCode", "versionName", "minSdkVersion", "targetSdkVersion", "name", "maxSdkVersion",
            "package", "manifest", "uses-sdk", "http://schemas.android.com/apk/res/android", package, versionName, "uses-permission" };
        var ids = new List<int> { 0x0101021b, 0x0101021c, 0x0101020c, 0x01010270, 0x01010003, 0x01010271 };
        const int android = 9;
        var firstPermission = strings.Count;
        strings.AddRange(permissions.Select(x => x.Name));
        var splitAt = strings.Count;
        if (split is not null) strings.AddRange(["split", split]);
        var parts = new List<(int Name, int Type, int Value)>();
        void Part(string name, int id, string? value)
        {
            while (ids.Count < strings.Count) ids.Add(0);
            strings.Add(name); ids.Add(id);
            if (value is not null) strings.Add(value);
            parts.Add(value is null ? (strings.Count - 1, 0x12, -1) : (strings.Count - 2, 0x03, strings.Count - 1));
        }
        if (splitRequired) Part("isSplitRequired", 0x01010591, null);
        if (requiredTypes is not null) Part("requiredSplitTypes", 0x0101064e, requiredTypes);
        if (types is not null) Part("splitTypes", 0x0101064f, types);
        var body = new MemoryStream();
        void U16(int v) { Span<byte> b = stackalloc byte[2]; BinaryPrimitives.WriteUInt16LittleEndian(b, (ushort)v); body.Write(b); }
        void U32(int v) { Span<byte> b = stackalloc byte[4]; BinaryPrimitives.WriteInt32LittleEndian(b, v); body.Write(b); }
        // String pool (UTF-16).
        var data = new MemoryStream();
        var offsets = new List<int>();
        foreach (var s in strings)
        {
            offsets.Add((int)data.Length);
            data.Write(BitConverter.GetBytes((ushort)s.Length));
            data.Write(Encoding.Unicode.GetBytes(s));
            data.Write(new byte[2]);
        }
        while (data.Length % 4 != 0) data.WriteByte(0);
        var poolHeader = 28; var poolSize = poolHeader + strings.Count * 4 + (int)data.Length;
        U16(0x0001); U16(poolHeader); U32(poolSize); U32(strings.Count); U32(0); U32(0); U32(poolHeader + strings.Count * 4); U32(0);
        foreach (var o in offsets) U32(o);
        body.Write(data.ToArray());
        U16(0x0180); U16(8); U32(8 + ids.Count * 4); foreach (var id in ids) U32(id);
        void Attribute(int ns, int name, int raw, int type, int value) { U32(ns); U32(name); U32(raw); U16(8); body.WriteByte(0); body.WriteByte((byte)type); U32(value); }
        void Start(int name, int count) { U16(0x0102); U16(16); U32(36 + 20 * count); U32(1); U32(-1); U32(-1); U32(name); U16(20); U16(20); U16(count); U16(0); U16(0); U16(0); }
        void End(int name) { U16(0x0103); U16(16); U32(24); U32(1); U32(-1); U32(-1); U32(name); }
        Start(7, (split is null ? 3 : 4) + parts.Count);
        Attribute(-1, 6, 10, 0x03, 10);
        if (split is not null) Attribute(-1, splitAt, splitAt + 1, 0x03, splitAt + 1);
        Attribute(android, 0, -1, 0x10, versionCode);
        Attribute(android, 1, 11, 0x03, 11);
        foreach (var part in parts) Attribute(android, part.Name, part.Type == 0x03 ? part.Value : -1, part.Type, part.Value);
        Start(8, 2);
        Attribute(android, 2, -1, 0x10, minSdk);
        Attribute(android, 3, -1, 0x10, targetSdk);
        End(8);
        for (var i = 0; i < permissions.Length; i++)
        {
            var max = permissions[i].MaxSdk;
            Start(12, max is null ? 1 : 2);
            Attribute(android, 4, firstPermission + i, 0x03, firstPermission + i);
            if (max is not null) Attribute(android, 5, -1, 0x10, max.Value);
            End(12);
        }
        End(7);
        var content = body.ToArray();
        var result = new byte[8 + content.Length];
        BinaryPrimitives.WriteUInt16LittleEndian(result, 0x0003); BinaryPrimitives.WriteUInt16LittleEndian(result.AsSpan(2), 8);
        BinaryPrimitives.WriteInt32LittleEndian(result.AsSpan(4), result.Length);
        content.CopyTo(result, 8);
        return result;
    }

    /// <summary>A compiled manifest from elements, each with its depth and its text attributes (resource ID, text), in document order.</summary>
    public static byte[] Xml(params (int Depth, string Name, (int Id, string Text)[] Attributes)[] elements)
    {
        var ids = elements.SelectMany(x => x.Attributes).Select(x => x.Id).Distinct().ToList();
        var strings = ids.Select(x => x == 0 ? "package" : "a" + x).ToList();  // that one has no resource ID
        int Index(string text) { var at = strings.IndexOf(text, ids.Count); if (at >= 0) return at; strings.Add(text); return strings.Count - 1; }
        var body = new List<byte>();
        void U16(int v) => body.AddRange(BitConverter.GetBytes((ushort)v));
        void U32(int v) => body.AddRange(BitConverter.GetBytes(v));
        var open = new Stack<int>();
        void End() { U16(0x0103); U16(16); U32(24); U32(1); U32(-1); U32(-1); U32(open.Pop()); }
        foreach (var (depth, name, attributes) in elements)
        {
            while (open.Count >= depth) End();
            open.Push(Index(name));
            U16(0x0102); U16(16); U32(36 + 20 * attributes.Length); U32(1); U32(-1); U32(-1); U32(open.Peek()); U16(20); U16(20); U16(attributes.Length); U16(0); U16(0); U16(0);
            foreach (var (id, text) in attributes) { U32(-1); U32(ids.IndexOf(id)); U32(Index(text)); U16(8); body.Add(0); body.Add(0x03); U32(Index(text)); }
        }
        while (open.Count > 0) End();
        var after = body.ToArray(); body.Clear();
        var data = new List<byte>(); var offsets = new List<int>();
        foreach (var text in strings) { offsets.Add(data.Count); data.AddRange(BitConverter.GetBytes((ushort)text.Length)); data.AddRange(Encoding.Unicode.GetBytes(text)); data.AddRange(new byte[2]); }
        while (data.Count % 4 != 0) data.Add(0);
        U16(0x0003); U16(8); U32(8 + 28 + strings.Count * 4 + data.Count + 8 + ids.Count * 4 + after.Length);
        U16(0x0001); U16(28); U32(28 + strings.Count * 4 + data.Count); U32(strings.Count); U32(0); U32(0); U32(28 + strings.Count * 4); U32(0);
        offsets.ForEach(U32); body.AddRange(data);
        U16(0x0180); U16(8); U32(8 + ids.Count * 4); ids.ForEach(U32);
        return [.. body, .. after];
    }

    public static byte[] Zip(byte[] manifest, params (string Name, byte[] Data)[] extra)
    {
        var stream = new MemoryStream();
        using (var zip = new ZipArchive(stream, ZipArchiveMode.Create, true))
        {
            foreach (var (name, data) in new[] { ("AndroidManifest.xml", manifest), ("classes.dex", "dex\n035\0test-only"u8.ToArray()) }.Concat(extra))
            {
                using var entry = zip.CreateEntry(name, CompressionLevel.Optimal).Open();
                entry.Write(data);
            }
        }
        return stream.ToArray();
    }

    /// <summary>Signs a ZIP's files with JAR signing (v1) only, as apksigner does. The options make the files a test needs refused.</summary>
    public static byte[] SignJar(byte[] zip, Key key, HashAlgorithmName? hash = null, string? stripped = null, string? unlisted = null,
        string? unsigned = null, bool wholeManifest = true, string? ghost = null, HashAlgorithmName? block = null)
    {
        var algorithm = hash ?? HashAlgorithmName.SHA256;
        var label = algorithm == HashAlgorithmName.SHA1 ? "SHA1" : algorithm == HashAlgorithmName.MD5 ? "MD5" : "SHA-256";
        string Digest(byte[] data) => Convert.ToBase64String(CryptographicOperations.HashData(algorithm, data));
        // Lines of at most 72 bytes, continued with a space (a break may fall inside a character).
        static byte[] Line(string text)
        {
            var bytes = Encoding.UTF8.GetBytes(text); var result = new List<byte>(); var room = 70;
            for (var at = 0; at < bytes.Length; at += room, room = 69)
            {
                if (at > 0) result.Add((byte)' ');
                result.AddRange(bytes.AsSpan(at, Math.Min(room, bytes.Length - at))); result.AddRange("\r\n"u8);
            }
            return [.. result];
        }
        byte[] Section(string name, string digest) => [.. Line("Name: " + name), .. Line($"{label}-Digest: {digest}"), .. "\r\n"u8];
        var files = new List<(string Name, byte[] Data)>();
        using (var source = new ZipArchive(new MemoryStream(zip)))
            foreach (var entry in source.Entries) { using var stream = entry.Open(); var data = new MemoryStream(); stream.CopyTo(data); files.Add((entry.FullName, data.ToArray())); }
        var sections = files.Where(x => x.Name != unlisted).Select(x => (x.Name, Bytes: Section(x.Name, Digest(x.Data)))).ToList();
        if (ghost is not null) sections.Add((ghost, Section(ghost, Digest([1]))));
        byte[] manifest = [.. "Manifest-Version: 1.0\r\n\r\n"u8, .. sections.SelectMany(x => x.Bytes)];
        var signature = new List<byte>(Line("Signature-Version: 1.0"));
        if (stripped is not null) signature.AddRange(Line("X-Android-APK-Signed: " + stripped));
        if (wholeManifest) signature.AddRange(Line($"{label}-Digest-Manifest: {Digest(manifest)}"));
        signature.AddRange("\r\n"u8);
        foreach (var (name, bytes) in sections.Where(x => x.Name != unsigned)) signature.AddRange(Section(name, Digest(bytes)));
        var cms = new SignedCms(new ContentInfo([.. signature]), detached: true);
        using var publicCertificate = X509CertificateLoader.LoadCertificate(key.Certificate);
        using var own = key.Private is RSA rsa ? publicCertificate.CopyWithPrivateKey(rsa) : publicCertificate.CopyWithPrivateKey((ECDsa)key.Private);
        cms.ComputeSignature(new CmsSigner(SubjectIdentifierType.IssuerAndSerialNumber, own)
        {
            IncludeOption = X509IncludeOption.EndCertOnly,
            DigestAlgorithm = new Oid((block ?? algorithm) == HashAlgorithmName.SHA1 ? "1.3.14.3.2.26" : (block ?? algorithm) == HashAlgorithmName.MD5 ? "1.2.840.113549.2.5" : "2.16.840.1.101.3.4.2.1")
        });
        var output = new MemoryStream();
        using (var result = new ZipArchive(output, ZipArchiveMode.Create, true))
            foreach (var (name, data) in files.Concat([("META-INF/MANIFEST.MF", manifest), ("META-INF/CERT.SF", signature.ToArray()),
                (key.Private is RSA ? "META-INF/CERT.RSA" : "META-INF/CERT.EC", cms.Encode())]))
            { using var entry = result.CreateEntry(name).Open(); entry.Write(data); }
        return output.ToArray();
    }

    /// <summary>Signs an unsigned ZIP. v2 and/or v3 blocks, one signer each. With <paramref name="rotated"/>, as
    /// Google's own apps: the v3 block's signer ends at API 32 and a v3.1 block holds the rotated signer from 33 on.</summary>
    public static byte[] Sign(byte[] zip, Key key, bool v2 = true, bool v3 = true, Key? v3Key = null, Key? rotated = null, Key? again = null)
    {
        var end = zip.Length - 22; // test ZIPs have no comment
        while (BinaryPrimitives.ReadUInt32LittleEndian(zip.AsSpan(end)) != 0x06054b50) end--;
        var cd = (int)BinaryPrimitives.ReadUInt32LittleEndian(zip.AsSpan(end + 16));
        var digest = ContentDigest(zip, cd, end);
        var pairs = new MemoryStream();
        void Pair(int id, byte[] value) { pairs.Write(BitConverter.GetBytes((long)value.Length + 4)); pairs.Write(BitConverter.GetBytes(id)); pairs.Write(value); }
        if (v2) Pair(0x7109871a, Block(key, digest, false));
        if (v3) Pair(unchecked((int)0xf05368c0), Block(v3Key ?? key, digest, true, 24, rotated is null ? int.MaxValue : 32));
        if (rotated is not null) Pair(0x1b93ad61, Block(rotated, digest, true, 33));
        if (again is not null) Pair(0x1b93ad61, Block(again, digest, true, 33)); // a second entry with the same number
        var size = pairs.Length + 8 + 16;
        var block = new MemoryStream();
        block.Write(BitConverter.GetBytes(size)); block.Write(pairs.ToArray()); block.Write(BitConverter.GetBytes(size)); block.Write("APK Sig Block 42"u8);
        var signed = new MemoryStream();
        signed.Write(zip, 0, cd); signed.Write(block.ToArray()); signed.Write(zip, cd, zip.Length - cd);
        var result = signed.ToArray();
        BinaryPrimitives.WriteUInt32LittleEndian(result.AsSpan(result.Length - 22 + 16), (uint)(cd + block.Length));
        return result;
    }

    private static byte[] Prefixed(params byte[][] parts)
    {
        var body = parts.SelectMany(x => x).ToArray();
        return [.. BitConverter.GetBytes(body.Length), .. body];
    }

    private static byte[] Block(Key key, byte[] digest, bool v3, int minSdk = 24, int maxSdk = int.MaxValue)
    {
        var signedData = new List<byte[]>
        {
            Prefixed(Prefixed(BitConverter.GetBytes(key.Algorithm), Prefixed(digest))),
            Prefixed(Prefixed(key.Certificate)),
        };
        if (v3) { signedData.Add(BitConverter.GetBytes(minSdk)); signedData.Add(BitConverter.GetBytes(maxSdk)); }
        signedData.Add(Prefixed());
        var data = signedData.SelectMany(x => x).ToArray();
        var signature = key.Private switch
        {
            RSA rsa => rsa.SignData(data, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1),
            ECDsa ec => ec.SignData(data, HashAlgorithmName.SHA256, DSASignatureFormat.Rfc3279DerSequence),
            _ => throw new NotSupportedException()
        };
        var signer = new List<byte[]> { Prefixed(data) };
        if (v3) { signer.Add(BitConverter.GetBytes(minSdk)); signer.Add(BitConverter.GetBytes(maxSdk)); }
        signer.Add(Prefixed(Prefixed(BitConverter.GetBytes(key.Algorithm), Prefixed(signature))));
        signer.Add(Prefixed(key.PublicKey));
        return Prefixed(Prefixed(signer.SelectMany(x => x).ToArray()));
    }

    private static byte[] ContentDigest(byte[] zip, int cd, int end)
    {
        var chunks = new List<byte[]>();
        void Section(int start, int length)
        {
            for (var at = start; at < start + length; at += 1 << 20)
            {
                var count = Math.Min(1 << 20, start + length - at);
                chunks.Add(SHA256.HashData([0xa5, .. BitConverter.GetBytes(count), .. zip.AsSpan(at, count)]));
            }
        }
        Section(0, cd); Section(cd, end - cd); Section(end, zip.Length - end);
        return SHA256.HashData([0x5a, .. BitConverter.GetBytes(chunks.Count), .. chunks.SelectMany(x => x)]);
    }
}
