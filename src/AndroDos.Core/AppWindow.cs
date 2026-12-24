using System.Diagnostics;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>
/// The window of an app that was just opened. The engine shows it without taking the keyboard, and Windows lets only the
/// program in front bring another one forward: where the user pressed something in AndroDos while the app was starting,
/// the app's window came up behind it. AndroDos therefore brings it forward itself, if the user is still here.
/// </summary>
public sealed class AppWindow
{
    private static readonly Regex Identity = new(@"^ANDRODOS_WINDOW_IDENTITY window=(?:0x)?([0-9A-Fa-f]{1,16}) ", RegexOptions.Multiline | RegexOptions.CultureInvariant);
    private static readonly Regex LastScreen = new(@"^ANDRODOS_ACTIVITY_STAGE=App-ran-and-closed\r?$", RegexOptions.Multiline | RegexOptions.CultureInvariant);
    private readonly TaskCompletionSource<nint> ready = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private readonly TaskCompletionSource closed = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private nint window;
    private bool drew;

    /// <summary>The window, once it drew its first picture; 0 when the run ended without one.</summary>
    public Task<nint> Ready => ready.Task;

    /// <summary>The app's last screen closed. Its process may still be saving for a moment.</summary>
    public Task Closed => closed.Task;

    /// <summary>Whole lines of the run's log, as they come.</summary>
    public void Read(string lines)
    {
        if (LastScreen.IsMatch(lines)) closed.TrySetResult();
        if (ready.Task.IsCompleted) return;
        foreach (Match match in Identity.Matches(lines))
            window = unchecked((nint)long.Parse(match.Groups[1].Value, NumberStyles.HexNumber, CultureInfo.InvariantCulture));
        drew |= lines.Contains(LaunchOutcomes.FirstFrameLine, StringComparison.Ordinal);
        if (drew && window != 0) ready.TrySetResult(window);
    }

    public void Ended()
    {
        ready.TrySetResult(0);
        closed.TrySetResult();
    }

    /// <summary>Brings the window in front of this program's, or only above it when <paramref name="takeKeyboard"/> is
    /// false. Does nothing when the user is in another program. True when the window is in front.</summary>
    public static async Task<bool> BringForwardAsync(nint window, bool takeKeyboard)
    {
        if (!OperatingSystem.IsWindows() || window == 0) return false;
        for (var i = 0; !IsWindowVisible(window); i++)  // the first picture is told a moment before the window is shown
        {
            if (i == 100 || !IsWindow(window)) return false;
            await Task.Delay(50);
        }
        // The log is written by the app's process too: only a window of the engine is moved.
        if (!IsOfEngine(window)) return false;
        var front = GetForegroundWindow();
        if (front == window) return true;
        GetWindowThreadProcessId(front, out var owner);
        if (owner != (uint)Environment.ProcessId) return false;
        if (takeKeyboard && SetForegroundWindow(window)) return true;
        SetWindowPos(window, 0, 0, 0, 0, 0, NoSize | NoMove | NoActivate);  // 0: HWND_TOP
        return false;
    }

    private static bool IsOfEngine(nint window)
    {
        if (GetWindowThreadProcessId(window, out var id) == 0) return false;
        try
        {
            using var process = Process.GetProcessById((int)id);
            return process.ProcessName.Equals("AndroDos.Engine", StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException) { return false; }
    }

    private const uint NoSize = 1, NoMove = 2, NoActivate = 16;
    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool IsWindow(nint window);
    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool IsWindowVisible(nint window);
    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint window, out uint process);
    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetForegroundWindow(nint window);
    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetWindowPos(nint window, nint after, int x, int y, int width, int height, uint flags);
}
