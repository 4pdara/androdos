namespace AndroDos.Core;

/// <summary>Deleting folders an app wrote: it may have made files read-only, or links that lead elsewhere.</summary>
public static class FileTree
{
    /// <summary>Deletes a file or a folder with everything in it. A link is deleted itself, never what it leads to.
    /// It goes on past what cannot be deleted (a file still in use) and returns whether nothing is left.</summary>
    public static bool Delete(string path)
    {
        try
        {
            var attributes = File.GetAttributes(path);
            if (attributes.HasFlag(FileAttributes.ReadOnly)) File.SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
            if (!attributes.HasFlag(FileAttributes.Directory)) { File.Delete(path); return true; }
            var all = attributes.HasFlag(FileAttributes.ReparsePoint) || DeleteContents(path);
            if (all) Directory.Delete(path, false);
            return all;
        }
        catch (Exception e) when (e is FileNotFoundException or DirectoryNotFoundException) { return true; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }

    /// <summary>Deletes everything in a folder and keeps the folder.</summary>
    public static bool DeleteContents(string folder)
    {
        try { return Directory.EnumerateFileSystemEntries(folder).ToList().Aggregate(true, (all, entry) => Delete(entry) && all); }
        catch (DirectoryNotFoundException) { return true; }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return false; }
    }
}
