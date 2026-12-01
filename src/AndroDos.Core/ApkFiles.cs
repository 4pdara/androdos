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
    public static void InspectArchive(string path)
    {
        using var zip = ZipFile.OpenRead(path);
        if (zip.Entries.Count > 100_000) throw new InvalidDataException("Too many APK entries.");
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        long total = 0;
        foreach (var entry in zip.Entries)
        {
            var name = entry.FullName.Replace('\\', '/');
            if (name.StartsWith('/') || name.Contains(':') || name.Split('/').Any(x => x is ".." or ".") || !names.Add(name))
                throw new InvalidDataException("Ambiguous or unsafe APK entry name.");
            total = checked(total + entry.Length);
            if (entry.Length > MaxBytes || total > 4 * MaxBytes)
                throw new InvalidDataException("APK expanded size limit exceeded.");
        }
        var manifest = zip.GetEntry("AndroidManifest.xml");
        if (manifest is null || manifest.Length is < 8 or > 16 * 1024 * 1024)
            throw new InvalidDataException("Missing or oversized Android manifest.");
        // Do not extract or execute anything during the structural preflight.
        // Package identity and signature are verified separately by the engine.
    }
    public static async Task<string> SnapshotAsync(string source, AppPaths paths, CancellationToken token)
    {
        if (!Path.GetExtension(source).Equals(".apk", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Choose a single .apk file. Split bundles are not supported yet.");
        var target = Path.Combine(paths.Staging, Guid.NewGuid().ToString("N") + ".apk");
        try
        {
            await using (var input = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read))
            await using (var output = new FileStream(target, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                if (input.Length is < 8 or > MaxBytes) throw new InvalidDataException("APK size limit exceeded.");
                var buffer = new byte[81920];
                long copied = 0;
                int count;
                while ((count = await input.ReadAsync(buffer, token)) > 0)
                {
                    copied += count;
                    if (copied > MaxBytes) throw new InvalidDataException("APK size limit exceeded.");
                    await output.WriteAsync(buffer.AsMemory(0, count), token);
                }
            }
            InspectArchive(target);
            return target;
        }
        catch { File.Delete(target); throw; }
    }
}
