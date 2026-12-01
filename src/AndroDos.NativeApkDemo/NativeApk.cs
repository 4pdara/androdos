using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace AndroDos.NativeApkDemo;

public sealed record TrustedApk(string ApkSha256, string CertificateSha256, string ManifestSha256,
                                string Variant, IReadOnlyDictionary<string, string> Libraries);
public sealed record PreparedNativeApk(TrustedApk Trust, NativeManifest Manifest, string ApkSha256,
                                      string LibrarySha256, string Entry, byte[] Library);

public static class NativeApk
{
    public const int MaxApkBytes = 32 * 1024 * 1024;
    private const int MaxExpandedBytes = 16 * 1024 * 1024;
    private const int MaxLibraryBytes = 8 * 1024 * 1024;
    private sealed record Entry(string Name, int Compressed, int Expanded, int LocalOffset, ushort Flags, ushort Method, uint Crc);
    private static InvalidDataException Invalid(string text) => new(text);
    public static string Hash(byte[] data) => Convert.ToHexStringLower(SHA256.HashData(data));
    private static void Range(byte[] b, int offset, int count)
    {
        if (offset < 0 || count < 0 || offset > b.Length || count > b.Length - offset) throw Invalid("ZIP range exceeds APK bytes");
    }
    private static ushort U16(byte[] b, int o) { Range(b, o, 2); return BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(o, 2)); }
    private static uint U32(byte[] b, int o) { Range(b, o, 4); return BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(o, 4)); }
    private static int Size(byte[] b, int o) => U32(b, o) <= int.MaxValue ? (int)U32(b, o) : throw Invalid("ZIP64/oversized ZIP field unsupported");

    public static PreparedNativeApk Prepare(string path, string abi, IReadOnlyDictionary<string, TrustedApk> trust)
    {
        if (abi is not ("x86_64" or "arm64-v8a")) throw Invalid("Unsupported native ABI");
        byte[] apk;
        using (var input = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            if (input.Length is < 22 or > MaxApkBytes) throw Invalid("APK size exceeds development fixture limit");
            apk = new byte[checked((int)input.Length)];
            input.ReadExactly(apk);
            if (input.ReadByte() != -1) throw Invalid("APK changed during snapshot");
        }
        // Trust is compiled from APKs verified by the official apksigner during the build.
        // There is no runtime flag/file that can bypass or extend this development allowlist.
        string digest = Hash(apk);
        if (!trust.TryGetValue(digest, out var approved) || !digest.Equals(approved.ApkSha256, StringComparison.Ordinal))
            throw Invalid("APK is not a build-approved, signature-verified development fixture");
        var central = InspectZip(apk);
        if (central.Any(x => Regex.IsMatch(x.Name, @"(^|/)classes[0-9]*\.dex$", RegexOptions.IgnoreCase)))
            throw Invalid("Java/DEX APKs are not supported by the native-only development runtime");
        var data = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        using (var archive = new ZipArchive(new MemoryStream(apk, writable: false), ZipArchiveMode.Read, false))
        {
            if (archive.Entries.Count != central.Count) throw Invalid("ZIP directory interpretation mismatch");
            int expanded = 0;
            for (int i = 0; i < central.Count; ++i)
            {
                var spec = central[i];
                var entry = archive.Entries[i];
                if (entry.FullName != spec.Name || entry.Length != spec.Expanded || entry.CompressedLength != spec.Compressed)
                    throw Invalid("ZIP parser disagreement");
                using var source = entry.Open();
                using var output = new MemoryStream();
                var buffer = new byte[8192];
                int actual = 0, count;
                while ((count = source.Read(buffer)) > 0)
                {
                    actual = checked(actual + count);
                    expanded = checked(expanded + count);
                    if (actual > spec.Expanded || actual > MaxLibraryBytes || expanded > MaxExpandedBytes)
                        throw Invalid("Actual decompressed size exceeds bounds");
                    output.Write(buffer, 0, count);
                }
                if (actual != spec.Expanded) throw Invalid("Truncated decompressed ZIP entry");
                var bytes = output.ToArray();
                if (Crc32(bytes) != spec.Crc) throw Invalid("ZIP entry CRC mismatch");
                data.Add(spec.Name, bytes);
            }
        }
        if (!data.TryGetValue("AndroidManifest.xml", out var manifest) || manifest.Length is < 8 or > 262144 ||
            Hash(manifest) != approved.ManifestSha256) throw Invalid("Missing or changed binary manifest");
        var identity = AndroidBinaryManifest.Parse(manifest);
        string name = "lib/" + abi + "/lib" + identity.LibraryName + ".so";
        if (!data.TryGetValue(name, out var library) || library.Length is < 64 or > MaxLibraryBytes ||
            !approved.Libraries.TryGetValue(abi, out var expected) || Hash(library) != expected)
            throw Invalid("Missing or changed selected native library");
        if (U32(library, 0) != 0x464c457f || library[4] != 2 || library[5] != 1 || U16(library, 16) != 3 ||
            U16(library, 18) != (abi == "x86_64" ? 62 : 183)) throw Invalid("Selected library ELF ABI mismatch");
        return new(approved, identity, digest, Hash(library), name, library);
    }

    private static List<Entry> InspectZip(byte[] apk)
    {
        int eocd = -1;
        for (int i = apk.Length - 22; i >= Math.Max(0, apk.Length - 65557); --i)
            if (U32(apk, i) == 0x06054b50 && i + 22 + U16(apk, i + 20) == apk.Length) { eocd = i; break; }
        if (eocd < 0 || U16(apk, eocd + 4) != 0 || U16(apk, eocd + 6) != 0 ||
            U16(apk, eocd + 8) != U16(apk, eocd + 10)) throw Invalid("Invalid single-disk ZIP directory");
        int count = U16(apk, eocd + 10), directorySize = Size(apk, eocd + 12), directory = Size(apk, eocd + 16);
        if (count is < 1 or > 256 || directory > eocd || directorySize != eocd - directory)
            throw Invalid("ZIP directory limits or offsets invalid");
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var entries = new List<Entry>();
        var ranges = new List<(int Begin, int End)>();
        int cursor = directory, expanded = 0;
        for (int n = 0; n < count; ++n)
        {
            Range(apk, cursor, 46);
            if (cursor > eocd - 46 || U32(apk, cursor) != 0x02014b50) throw Invalid("Invalid ZIP central entry");
            ushort flags = U16(apk, cursor + 8), method = U16(apk, cursor + 10);
            int compressed = Size(apk, cursor + 20), length = Size(apk, cursor + 24);
            int nameLength = U16(apk, cursor + 28), extra = U16(apk, cursor + 30), comment = U16(apk, cursor + 32);
            uint external = U32(apk, cursor + 38);
            int local = Size(apk, cursor + 42);
            if ((flags & ~0x080eu) != 0 || (flags & 1) != 0 || method is not (0 or 8) ||
                U16(apk, cursor + 34) != 0 || nameLength is < 1 or > 256 ||
                length > MaxLibraryBytes || compressed > MaxApkBytes || (expanded = checked(expanded + length)) > MaxExpandedBytes)
                throw Invalid("Unsupported/encrypted/oversized ZIP entry");
            int next = checked(cursor + 46 + nameLength + extra + comment);
            if (next > eocd) throw Invalid("ZIP central entry exceeds directory");
            var rawName = apk.AsSpan(cursor + 46, nameLength);
            if (rawName.ContainsAnyExceptInRange((byte)0x21, (byte)0x7e)) throw Invalid("Only canonical ASCII fixture paths are supported");
            string name = Encoding.ASCII.GetString(rawName);
            if (name.Contains('\\') || name.Contains(':') || name.StartsWith('/') || name.Contains("//") ||
                name.Split('/').Any(part => part is "." or "..") || !names.Add(name)) throw Invalid("Unsafe or ambiguous ZIP path");
            uint kind = (external >> 16) & 0xf000u;
            if (kind != 0 && kind != (name.EndsWith('/') ? 0x4000u : 0x8000u) || (external & 0x400u) != 0)
                throw Invalid("Non-regular ZIP member rejected");
            CheckExtra(apk, cursor + 46 + nameLength, extra);
            Range(apk, local, 30);
            if (local >= directory || U32(apk, local) != 0x04034b50 || U16(apk, local + 6) != flags ||
                U16(apk, local + 8) != method || U16(apk, local + 26) != nameLength) throw Invalid("ZIP local header disagreement");
            int localExtra = U16(apk, local + 28), payload = checked(local + 30 + nameLength + localExtra);
            if (payload > directory || compressed > directory - payload ||
                !apk.AsSpan(local + 30, nameLength).SequenceEqual(rawName)) throw Invalid("ZIP local payload disagreement");
            if ((flags & 8) == 0 && (U32(apk, local + 14) != U32(apk, cursor + 16) ||
                Size(apk, local + 18) != compressed || Size(apk, local + 22) != length)) throw Invalid("ZIP local sizes disagree");
            CheckExtra(apk, local + 30 + nameLength, localExtra);
            ranges.Add((local, payload + compressed));
            entries.Add(new(name, compressed, length, local, flags, method, U32(apk, cursor + 16)));
            cursor = next;
        }
        if (cursor != eocd) throw Invalid("Trailing ZIP central-directory bytes");
        var ordered = ranges.OrderBy(r => r.Begin).ToArray();
        for (int i = 1; i < ordered.Length; ++i) if (ordered[i].Begin < ordered[i - 1].End) throw Invalid("Overlapping ZIP records");
        return entries;
    }

    private static void CheckExtra(byte[] data, int at, int length)
    {
        int end = checked(at + length); Range(data, at, length);
        while (at < end)
        {
            if (end - at < 4) throw Invalid("Truncated ZIP extra field");
            ushort id = U16(data, at), size = U16(data, at + 2);
            if (id == 1 || size > end - at - 4) throw Invalid("ZIP64/invalid extra field rejected");
            at += 4 + size;
        }
    }

    private static uint Crc32(byte[] data)
    {
        uint crc = uint.MaxValue;
        foreach (byte b in data)
        {
            crc ^= b;
            for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0u);
        }
        return ~crc;
    }
}
