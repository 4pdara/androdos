using System.IO.Compression;
using System.Security.Cryptography;

namespace AndroDos.Core;

public sealed class RuntimeInstaller
{
    public const string Version = "v1.1.0-beta.1";
    public const string Sha256 = "d38e22c8bcef934112f12a31c5335e788cf2f13067dad0b01afbe31be38d6c5f";
    public const string DownloadUrl = "https://github.com/israel2176/win.apk/releases/download/v1.1.0-beta.1/Win.apk-windows-x64.zip";
    public async Task<string> InstallAsync(AppPaths paths, IProgress<string>? progress = null, CancellationToken token = default)
    {
        if (!OperatingSystem.IsWindows() || System.Runtime.InteropServices.RuntimeInformation.OSArchitecture !=
            System.Runtime.InteropServices.Architecture.X64)
            throw new PlatformNotSupportedException("The bundled engine setup currently supports Windows x64 only.");
        var root = Path.Combine(paths.Root, "runtimes");
        Directory.CreateDirectory(root);
        await using var setupLock = new FileStream(Path.Combine(root, "setup.lock"), FileMode.OpenOrCreate,
            FileAccess.ReadWrite, FileShare.None);
        var destination = Path.Combine(root, "winapk-" + Version);
        var temporary = Path.Combine(root, ".download-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(temporary);
        try
        {
            if (Directory.Exists(destination))
            {
                var existing = Directory.GetFiles(destination, "winapk-runtime.exe", SearchOption.AllDirectories);
                if (existing.Length == 1) return existing[0];
                throw new InvalidDataException("Existing runtime directory is incomplete. Remove it before retrying.");
            }
            using var client = new HttpClient { Timeout = TimeSpan.FromMinutes(10) };
            client.DefaultRequestHeaders.UserAgent.ParseAdd("AndroDos/0.1");
            using var response = await client.GetAsync(DownloadUrl, HttpCompletionOption.ResponseHeadersRead, token);
            response.EnsureSuccessStatusCode();
            var archive = Path.Combine(temporary, "runtime.zip");
            await using (var output = File.Create(archive))
            await using (var input = await response.Content.ReadAsStreamAsync(token))
            {
                var buffer = new byte[81920];
                long count = 0;
                int got, last = -1;
                while ((got = await input.ReadAsync(buffer, token)) > 0)
                {
                    count += got;
                    if (count > 512L * 1024 * 1024) throw new InvalidDataException("Runtime download exceeded size limit.");
                    await output.WriteAsync(buffer.AsMemory(0, got), token);
                    var mb = (int)(count / (1024 * 1024));
                    if (mb != last) { progress?.Report($"מוריד מנוע הרצה… {mb} MB"); last = mb; }
                }
            }
            progress?.Report("מאמת את קובץ מנוע ההרצה…");
            if (await ApkFiles.HashAsync(archive, token) != Sha256)
                throw new InvalidDataException("Runtime SHA-256 does not match the pinned release.");
            progress?.Report("פורס את מנוע ההרצה…");
            var extracted = Path.Combine(temporary, "extracted");
            Directory.CreateDirectory(extracted);
            using (var zip = ZipFile.OpenRead(archive))
            {
                if (zip.Entries.Count > 100_000 || zip.Entries.Sum(x => x.Length) > 4L * 1024 * 1024 * 1024)
                    throw new InvalidDataException("Runtime archive size limit exceeded.");
                var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (var entry in zip.Entries)
                {
                    token.ThrowIfCancellationRequested();
                    var target = Path.GetFullPath(Path.Combine(extracted, entry.FullName));
                    if (!target.StartsWith(extracted + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase) ||
                        !seen.Add(target)) throw new InvalidDataException("Unsafe runtime archive entry.");
                    if (entry.Name.Length == 0) { Directory.CreateDirectory(target); continue; }
                    Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                    await using var input = entry.Open();
                    await using var output = new FileStream(target, FileMode.CreateNew);
                    await input.CopyToAsync(output, token);
                }
            }
            var executables = Directory.GetFiles(extracted, "winapk-runtime.exe", SearchOption.AllDirectories);
            if (executables.Length != 1) throw new InvalidDataException("Runtime package layout is not recognized.");
            var relative = Path.GetRelativePath(extracted, executables[0]);
            Directory.Move(extracted, destination);
            return Path.Combine(destination, relative);
        }
        finally { Directory.Delete(temporary, true); }
    }
}
