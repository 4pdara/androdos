namespace AndroDos.Core;

// The GUI and CLI can use the same library. Serialize catalog mutations across
// processes, including the read/check/install/commit sequence of an update.
internal static class StateLock
{
    public static async Task<FileStream> AcquireAsync(AppPaths paths, CancellationToken token)
    {
        var deadline = DateTime.UtcNow.AddMinutes(6);
        while (true)
        {
            token.ThrowIfCancellationRequested();
            try
            {
                return new FileStream(Path.Combine(paths.Root, "library.lock"), FileMode.OpenOrCreate,
                    FileAccess.ReadWrite, FileShare.None);
            }
            catch (IOException) when (DateTime.UtcNow < deadline) { await Task.Delay(100, token); }
        }
    }
}
