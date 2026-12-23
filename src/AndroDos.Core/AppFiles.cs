namespace AndroDos.Core;

/// <summary>The user's files in an app's own storage (<see cref="AppPaths.SharedStorage"/>).</summary>
public static class AppFiles
{
    /// <summary>The Download folder of the app's storage, created when the app has not run yet. The app can
    /// write there, so a folder it replaced by a link to another place is refused.</summary>
    public static string Folder(AppPaths paths, ManagedApp app)
    {
        var folder = new DirectoryInfo(Path.Combine(paths.SharedStorage(app), "Download"));
        var top = Path.TrimEndingDirectorySeparator(paths.Data(app));
        void Check()
        {
            for (var at = folder; at is not null && at.FullName.Length > top.Length; at = at.Parent)
                if (at.Exists && (at.Attributes & FileAttributes.ReparsePoint) != 0)
                    throw new IOException("The app's storage folder is a link to another place: " + at.FullName);
        }
        Check();
        folder.Create();
        Check();
        return folder.FullName;
    }

    /// <summary>Deletes what Android calls the app's cache: what it can make or load again. Its data, its settings and
    /// the user's files stay. The bytes that went, and whether nothing is left (an open app keeps some files in use).</summary>
    public static (long Bytes, bool All) ClearCache(AppPaths paths, ManagedApp app)
    {
        var first = Path.Combine(paths.Data(app), "first");
        var own = Folders(Path.Combine(first, "user", "0")).SelectMany(x => new[] { Path.Combine(x, "cache"), Path.Combine(x, "code_cache") });
        var shared = Folders(Path.Combine(paths.SharedStorage(app), "Android", "data")).Select(x => Path.Combine(x, "cache"));
        long bytes = 0;
        var all = true;
        foreach (var cache in own.Concat(shared).Where(IsFolder).ToList())
        {
            var before = AppSizes.Folder(cache);
            all &= FileTree.DeleteContents(cache);
            bytes += before - AppSizes.Folder(cache);
        }
        return (Math.Max(0, bytes), all);

        // The app can write there: a link it made may lead elsewhere, and nothing is deleted through one.
        bool IsFolder(string path)
        {
            for (var at = new DirectoryInfo(path); at is not null && at.FullName.Length > first.Length; at = at.Parent)
                if (!at.Exists || (at.Attributes & FileAttributes.ReparsePoint) != 0) return false;
            return true;
        }
        IEnumerable<string> Folders(string path) => IsFolder(path) ? Directory.EnumerateDirectories(path) : [];
    }

    /// <summary>Copies the files in; a name that is taken gets a number, nothing is replaced. A copy that
    /// fails leaves no part of itself behind. The files keep the folder's permissions, not their own.</summary>
    public static IReadOnlyList<string> CopyIn(AppPaths paths, ManagedApp app, IEnumerable<string> files)
    {
        var folder = Folder(paths, app);
        var copied = new List<string>();
        foreach (var file in files)
        {
            var stem = Path.GetFileNameWithoutExtension(file);
            var extension = Path.GetExtension(file);
            using var source = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            for (var number = 0; ; number++)
            {
                var target = Path.Combine(folder, number == 0 ? stem + extension : $"{stem} ({number}){extension}");
                FileStream created;
                try { created = new FileStream(target, FileMode.CreateNew, FileAccess.Write); }
                catch (IOException) when (File.Exists(target) || Directory.Exists(target)) { if (number < 10000) continue; throw; }
                try { using (created) source.CopyTo(created, 1 << 20); }
                catch { try { File.Delete(target); } catch (IOException) { } throw; }
                try { File.SetLastWriteTimeUtc(target, File.GetLastWriteTimeUtc(file)); } catch (IOException) { }
                copied.Add(target);
                break;
            }
        }
        return copied;
    }
}
