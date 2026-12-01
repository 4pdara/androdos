using System.IO.Compression;
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using AndroDos.NativeApkDemo;

if (args.Length != 2) throw new ArgumentException("FIXTURE_DIRECTORY ABI required");
string folder = Path.GetFullPath(args[0]), abi = args[1];
using var document = JsonDocument.Parse(File.ReadAllText(Path.Combine(folder, "native-apk-manifest.json")));
var sample = document.RootElement.GetProperty("samples")[0];
var libraries = sample.GetProperty("libraries").EnumerateObject().ToDictionary(x => x.Name, x => x.Value.GetProperty("sha256").GetString()!);
var approved = new TrustedApk(sample.GetProperty("apk_sha256").GetString()!, sample.GetProperty("certificate_sha256").GetString()!,
    sample.GetProperty("manifest_sha256").GetString()!, "a", libraries);
var manifest = File.ReadAllBytes(Path.Combine(folder, "manifest-a.bin"));
var original = File.ReadAllBytes(Path.Combine(folder, sample.GetProperty("apk").GetString()!));
var cases = new List<string>();
void Reject(string name, Action action, string? expectedReason = null)
{
    try { action(); } catch (Exception e) when (e is InvalidDataException or ArgumentException or OverflowException or EndOfStreamException)
    {
        if (expectedReason is not null && !e.Message.Contains(expectedReason, StringComparison.Ordinal))
            throw new Exception("Wrong rejection reason for " + name + ": " + e.Message);
        cases.Add(name); return;
    }
    throw new Exception("Malformed input was accepted: " + name);
}
var parsed = AndroidBinaryManifest.Parse(manifest);
if (parsed.Activity != "android.app.NativeActivity" || parsed.LibraryName != "androdos_sample") throw new Exception("Valid AXML interpretation changed");
cases.Add("valid-binary-manifest");
Reject("truncated-xml", () => AndroidBinaryManifest.Parse(manifest[..^1]));
Reject("trailing-xml", () => AndroidBinaryManifest.Parse([..manifest, 0]));
var changed = (byte[])manifest.Clone(); changed[0] = 0;
Reject("wrong-document-kind", () => AndroidBinaryManifest.Parse(changed));
byte[] ReplaceText(byte[] source, string text)
{
    var result = (byte[])source.Clone(); var needle = Encoding.UTF8.GetBytes(text);
    int at = result.AsSpan().IndexOf(needle);
    if (at < 0) { needle = Encoding.Unicode.GetBytes(text); at = result.AsSpan().IndexOf(needle); }
    if (at < 0) throw new Exception("Expected aapt2 string not found for test: " + text);
    result[at] ^= 1; return result;
}
Reject("android-namespace-uri", () => AndroidBinaryManifest.Parse(ReplaceText(manifest, "http://schemas.android.com/apk/res/android")));
Reject("missing-hasCode-attribute", () => AndroidBinaryManifest.Parse(ReplaceText(manifest, "hasCode")));
Reject("wrong-native-activity", () => AndroidBinaryManifest.Parse(ReplaceText(manifest, "android.app.NativeActivity")));
Reject("wrong-library-metadata", () => AndroidBinaryManifest.Parse(ReplaceText(manifest, "android.app.lib_name")));
var boolChanged = (byte[])manifest.Clone();
byte[] booleanFalse = [8, 0, 0, 0x12, 0, 0, 0, 0];
int booleanAt = boolChanged.AsSpan().IndexOf(booleanFalse);
if (booleanAt < 0) throw new Exception("Expected typed hasCode=false not found");
boolChanged[booleanAt + 4] = 1;
Reject("hasCode-true", () => AndroidBinaryManifest.Parse(boolChanged));

var temporary = Path.Combine(Path.GetTempPath(), "androdos-apk-parser-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(temporary);
try
{
    string validPath = Path.Combine(folder, sample.GetProperty("apk").GetString()!);
    _ = NativeApk.Prepare(validPath, abi, new Dictionary<string, TrustedApk> { [approved.ApkSha256] = approved });
    cases.Add("approved-package-valid");
    void WriteUnitArchive(string path, Action<ZipArchive> add)
    {
        using var zip = ZipFile.Open(path, ZipArchiveMode.Create);
        using (var entry = zip.CreateEntry("AndroidManifest.xml").Open()) entry.Write(manifest);
        using (var entry = zip.CreateEntry("lib/" + abi + "/libandrodos_sample.so").Open())
            entry.Write(File.ReadAllBytes(Path.Combine(folder, "a-" + abi + ".so")));
        add(zip);
    }
    string unitBaseline = Path.Combine(temporary, "unit-baseline.apk");
    WriteUnitArchive(unitBaseline, _ => { });
    string baselineHash = NativeApk.Hash(File.ReadAllBytes(unitBaseline));
    _ = NativeApk.Prepare(unitBaseline, abi, new Dictionary<string, TrustedApk> { [baselineHash] = approved with { ApkSha256 = baselineHash } });
    cases.Add("complete-structural-unit-baseline-valid");
    var encrypted = File.ReadAllBytes(unitBaseline);
    int eocd = encrypted.Length - 22;
    int central = checked((int)BinaryPrimitives.ReadUInt32LittleEndian(encrypted.AsSpan(eocd + 16, 4)));
    int local = checked((int)BinaryPrimitives.ReadUInt32LittleEndian(encrypted.AsSpan(central + 42, 4)));
    encrypted[central + 8] |= 1; encrypted[local + 6] |= 1;
    string encryptedPath = Path.Combine(temporary, "encrypted.apk"); File.WriteAllBytes(encryptedPath, encrypted);
    string encryptedHash = NativeApk.Hash(encrypted);
    Reject("encrypted-entry", () => NativeApk.Prepare(encryptedPath, abi,
        new Dictionary<string, TrustedApk> { [encryptedHash] = approved with { ApkSha256 = encryptedHash } }),
        "Unsupported/encrypted/oversized ZIP entry");
    void CheckArchive(string name, Action<ZipArchive> add, string expectedReason)
    {
        string path = Path.Combine(temporary, name + ".apk");
        WriteUnitArchive(path, add);
        var content = File.ReadAllBytes(path); string hash = NativeApk.Hash(content);
        var unitTrust = approved with { ApkSha256 = hash };
        // This test-only registry intentionally reaches structural guards. The launcher exposes no such bypass.
        Reject(name, () => NativeApk.Prepare(path, abi, new Dictionary<string, TrustedApk> { [hash] = unitTrust }), expectedReason);
    }
    CheckArchive("parent-traversal", zip => { using var s = zip.CreateEntry("../escape").Open(); s.WriteByte(1); }, "Unsafe or ambiguous ZIP path");
    CheckArchive("backslash-path", zip => { using var s = zip.CreateEntry("bad\\path").Open(); s.WriteByte(1); }, "Unsafe or ambiguous ZIP path");
    CheckArchive("absolute-path", zip => { using var s = zip.CreateEntry("/absolute").Open(); s.WriteByte(1); }, "Unsafe or ambiguous ZIP path");
    CheckArchive("ads-path", zip => { using var s = zip.CreateEntry("bad:stream").Open(); s.WriteByte(1); }, "Unsafe or ambiguous ZIP path");
    CheckArchive("case-collision", zip => { using var s = zip.CreateEntry("androidmanifest.xml").Open(); s.WriteByte(1); }, "Unsafe or ambiguous ZIP path");
    CheckArchive("duplicate-path", zip => { using var s = zip.CreateEntry("AndroidManifest.xml").Open(); s.WriteByte(1); }, "Unsafe or ambiguous ZIP path");
    CheckArchive("symlink-member", zip => { var e = zip.CreateEntry("link"); e.ExternalAttributes = unchecked((int)0xa1ff0000); using var s = e.Open(); s.WriteByte(1); }, "Non-regular ZIP member");
    CheckArchive("java-dex-member", zip => { using var s = zip.CreateEntry("classes.dex").Open(); s.WriteByte(1); }, "Java/DEX APKs");
    CheckArchive("oversized-expanded-member", zip => { using var s = zip.CreateEntry("large", CompressionLevel.Optimal).Open(); s.Write(new byte[NativeApk.MaxApkBytes / 4 + 1]); }, "Unsupported/encrypted/oversized ZIP entry");
    var badHash = (byte[])original.Clone(); badHash[badHash.Length / 2] ^= 1;
    string changedPath = Path.Combine(temporary, "changed.apk"); File.WriteAllBytes(changedPath, badHash);
    Reject("unapproved-apk-digest", () => NativeApk.Prepare(changedPath, abi, new Dictionary<string, TrustedApk> { [approved.ApkSha256] = approved }));
}
finally { Directory.Delete(temporary, recursive: true); }
Console.WriteLine(JsonSerializer.Serialize(new { kind = "Native APK package/parser tests", cases, passed = true,
    scope = "Structural cases use an explicit test-only trust registry; production launcher accepts only compiled approved signed fixtures" }));
