using System.Runtime.InteropServices;

namespace AndroDos.Core;

/// <summary>
/// The display density the AndroDos engine gives apps on this PC
/// (art/framework/host HostDisplayManager): 160 x the effective DPI / 96 of the
/// primary monitor, where the engine opens an app's windows (Windows 100% = 160,
/// 125% = 200, 150% = 240, 200% = 320). The bundle intake chooses density splits
/// for that same density (docs/BUNDLES.md).
/// </summary>
public static class DisplayDensity
{
    /// <summary>The primary monitor's effective DPI (its Windows scale x 96); 96 without one.</summary>
    public static int PrimaryMonitorDpi()
    {
        if (!OperatingSystem.IsWindows()) return 96;
        try
        {
            // Read per-monitor aware (v2), as the engine's window thread is: an
            // unaware caller (the command line) would be told 96.
            var previous = SetThreadDpiAwarenessContext(new IntPtr(-4));
            try
            {
                var monitor = MonitorFromPoint(new Point(), 1 /* MONITOR_DEFAULTTOPRIMARY */);
                return monitor != IntPtr.Zero && GetDpiForMonitor(monitor, 0 /* MDT_EFFECTIVE_DPI */, out var x, out _) == 0 && x is >= 48 and <= 768
                    ? (int)x : 96;
            }
            finally
            {
                if (previous != IntPtr.Zero) SetThreadDpiAwarenessContext(previous);
            }
        }
        catch (Exception error) when (error is DllNotFoundException or EntryPointNotFoundException)
        {
            return 96;
        }
    }

    /// <summary>The density the engine reports to apps on this PC (DisplayMetrics.densityDpi).</summary>
    public static int EngineAndroidDpi() => BundleOptions.AndroidDpi(PrimaryMonitorDpi());

    [StructLayout(LayoutKind.Sequential)]
    private struct Point { public int X, Y; }

    [DllImport("user32.dll")]
    private static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);

    [DllImport("user32.dll")]
    private static extern IntPtr MonitorFromPoint(Point point, uint flags);

    [DllImport("shcore.dll")]
    private static extern int GetDpiForMonitor(IntPtr monitor, int type, out uint dpiX, out uint dpiY);
}
