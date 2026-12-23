using System.IO.Compression;
using System.Security.Cryptography;

namespace AndroDos.Core;

public static class ApkFiles
{
    public const long MaxBytes = 1024L * 1024 * 1024;
    public static async Task<string> HashAsync(string file, CancellationToken token = default)
    {
        await using var stream = File.OpenRead(file);
        return Convert.ToHexStringLower(await SHA256.HashDataAsync(stream, token));
    }
    /// <summary>
    /// Structural preflight of an APK (a ZIP): entry count, names, sizes and a manifest. Refusals carry
    /// <see cref="InstallRefusal.Unsafe"/> (structure) or <see cref="InstallRefusal.TooLarge"/>.
    /// Names that differ only by case are distinct entries, as on Android (large R8-optimized apps have
    /// res/aB.xml beside res/Ab.xml); an exact duplicate name, an absolute path, a ':' and '.' or '..'
    /// segments are refused. Nothing is extracted here.
    /// </summary>
    public static void InspectArchive(string path)
    {
        ZipArchive zip;
        try { zip = ZipFile.OpenRead(path); }
        catch (InvalidDataException e) { throw InstallRefusals.Create(InstallRefusal.Unsafe, "The file is not a readable APK (ZIP) archive.", e); }
        using (zip)
        {
            if (zip.Entries.Count > 100_000) throw InstallRefusals.Create(InstallRefusal.Unsafe, "Too many APK entries.");
            var names = new HashSet<string>(StringComparer.Ordinal);
            long total = 0;
            foreach (var entry in zip.Entries)
            {
                var name = entry.FullName.Replace('\\', '/');
                if (name.StartsWith('/') || name.Contains(':') || name.Split('/').Any(x => x is ".." or "."))
                    throw InstallRefusals.Create(InstallRefusal.Unsafe, "Unsafe APK entry name: " + Shown(name));
                if (!names.Add(name))
                    throw InstallRefusals.Create(InstallRefusal.Unsafe, "Duplicate APK entry name: " + Shown(name));
                total = checked(total + entry.Length);
                if (entry.Length > MaxBytes || total > 4 * MaxBytes)
                    throw InstallRefusals.Create(InstallRefusal.TooLarge, "APK expanded size limit exceeded.");
            }
            var manifest = zip.GetEntry("AndroidManifest.xml");
            if (manifest is null || manifest.Length is < 8 or > 16 * 1024 * 1024)
                throw InstallRefusals.Create(InstallRefusal.Unsafe, "Missing or oversized Android manifest.");
            // Do not extract or execute anything during the structural preflight.
            // Package identity and signature are verified separately.
        }
    }
    private static string Shown(string name) =>
        new string(name.Take(120).Select(c => char.IsControl(c) ? '?' : c).ToArray());
    /// <summary>The binary manifest's facts (package, version, split name). Not a signature check.</summary>
    public static BinaryXml.ManifestFacts ReadManifest(string apk) => BinaryXml.ReadManifest(ManifestBytes(apk), ApkVerifier.PlatformSdk);
    /// <summary>The compiled AndroidManifest.xml.</summary>
    public static byte[] ManifestBytes(string apk)
    {
        using var zip = ZipFile.OpenRead(apk);
        var manifest = zip.Entries.Where(x => x.FullName == "AndroidManifest.xml").ToList();
        if (manifest.Count != 1 || manifest[0].Length is <= 8 or > 8 * 1024 * 1024)
            throw new InvalidDataException("Missing or invalid AndroidManifest.xml.");
        using var stream = manifest[0].Open();
        using var buffer = new MemoryStream();
        stream.CopyTo(buffer);
        return buffer.ToArray();
    }
    public static async Task<string> SnapshotAsync(string source, AppPaths paths, CancellationToken token)
    {
        if (!Path.GetExtension(source).Equals(".apk", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException(AppBundles.IsBundle(source)
                ? "App bundles are opened with AppBundles.OpenAsync, not as a single APK."
                : "Choose an .apk, .apks, .apkm or .xapk file.");
        var target = Path.Combine(paths.Staging, Guid.NewGuid().ToString("N") + ".apk");
        try
        {
            await using (var input = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read))
            await using (var output = new FileStream(target, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                if (input.Length > MaxBytes) throw InstallRefusals.Create(InstallRefusal.TooLarge, "APK size limit exceeded.");
                if (input.Length < 8) throw InstallRefusals.Create(InstallRefusal.Unsafe, "The file is too small to be an APK.");
                var buffer = new byte[81920];
                long copied = 0;
                int count;
                while ((count = await input.ReadAsync(buffer, token)) > 0)
                {
                    copied += count;
                    if (copied > MaxBytes) throw InstallRefusals.Create(InstallRefusal.TooLarge, "APK size limit exceeded.");
                    await output.WriteAsync(buffer.AsMemory(0, count), token);
                }
            }
            InspectArchive(target);
            return target;
        }
        catch { File.Delete(target); throw; }
    }
}
