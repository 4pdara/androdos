using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;

namespace AndroDos.Core;

/// <summary>
/// App files opened from Windows (a double click, "Open with", the file's menu; packaging/androdos.iss registers them):
/// AndroDos.exe FILE. One AndroDos runs for a library, so a second one hands the file to the first and closes.
/// What arrives is only a path: the file is inspected as one chosen in the window, and nothing is installed by it.
/// On the pipe: the path's length (4 bytes), the path, and one byte back when it was taken.
/// </summary>
public static class OpenRequests
{
    /// <summary>The longest path Windows has, in UTF-8.</summary>
    private const int Longest = 4 * 32767;

    /// <summary>The app file among the arguments: the first that is neither an option nor an option's value, as a full path.</summary>
    public static string? FileOf(IReadOnlyList<string> args)
    {
        for (var i = 0; i < args.Count; i++)
        {
            if (args[i].StartsWith("--", StringComparison.Ordinal)) { i++; continue; }
            return Checked(args[i]);
        }
        return null;
    }

    private static string? Checked(string path)
    {
        if (string.IsNullOrWhiteSpace(path) || !AppBundles.IsAppFile(path)) return null;
        try { return Path.GetFullPath(path); }
        catch (Exception e) when (e is ArgumentException or IOException or NotSupportedException) { return null; }
    }

    /// <summary>
    /// Hands the file (or, with none, the wish to see the window) to the AndroDos that is open. False when none answers.
    /// </summary>
    public static async Task<bool> SendAsync(string channel, string? file, TimeSpan wait)
    {
        using var patience = new CancellationTokenSource(wait);
        // Again when the answer did not come: the other was between two files, or is only starting.
        while (!patience.IsCancellationRequested)
        {
            if (await SendOnceAsync(channel, Encoding.UTF8.GetBytes(file ?? ""), patience.Token)) return true;
            await Task.Delay(50);
        }
        return false;
    }

    private static async Task<bool> SendOnceAsync(string channel, byte[] path, CancellationToken token)
    {
        try
        {
            await using var pipe = new NamedPipeClientStream(".", channel, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
            await pipe.ConnectAsync(token);
            // This process was started by the user's click, so it may give the other the foreground.
            if (OperatingSystem.IsWindows() && GetNamedPipeServerProcessId(pipe.SafePipeHandle.DangerousGetHandle(), out var owner)) AllowSetForegroundWindow(owner);
            await pipe.WriteAsync((byte[])[.. BitConverter.GetBytes(path.Length), .. path], token);
            await pipe.FlushAsync(token);
            return await pipe.ReadAsync(new byte[1], token) == 1;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or OperationCanceledException or TimeoutException) { return false; }
    }

    /// <summary>Gives <paramref name="opened"/> each file that is handed over, null for the window alone, until cancelled.</summary>
    public static async Task ListenAsync(string channel, Action<string?> opened, CancellationToken token)
    {
        while (!token.IsCancellationRequested)
        {
            try
            {
                await using var pipe = new NamedPipeServerStream(channel, PipeDirection.InOut, NamedPipeServerStream.MaxAllowedServerInstances,
                    PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                await pipe.WaitForConnectionAsync(token);
                using var patience = CancellationTokenSource.CreateLinkedTokenSource(token);
                patience.CancelAfter(TimeSpan.FromSeconds(5));
                var length = new byte[4];
                await pipe.ReadExactlyAsync(length, patience.Token);
                var count = BitConverter.ToInt32(length);
                if (count is < 0 or > Longest) continue;
                var path = new byte[count];
                await pipe.ReadExactlyAsync(path, patience.Token);
                await pipe.WriteAsync(new byte[] { 1 }, patience.Token);
                await pipe.FlushAsync(patience.Token);
                var text = Encoding.UTF8.GetString(path);
                if (text.Length == 0) opened(null);
                else if (Checked(text) is { } file) opened(file);
            }
            catch (OperationCanceledException) { /* Closing, or a sender that stopped in the middle. */ }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException)
            {
                try { await Task.Delay(500, token); } catch (OperationCanceledException) { }
            }
        }
    }

    /// <summary>
    /// The user's click also lets the app that is opened come to the front: its window belongs to another process,
    /// and AndroDos's own window stays where it is.
    /// </summary>
    public static void LetAppComeForward()
    {
        if (OperatingSystem.IsWindows()) AllowSetForegroundWindow(uint.MaxValue); // ASFW_ANY, until the next click or key
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetNamedPipeServerProcessId(nint pipe, out uint process);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AllowSetForegroundWindow(uint process);
}
