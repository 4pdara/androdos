using System.Windows;
using System.Windows.Media;
using Microsoft.Win32;

namespace AndroDos.Desktop.Controls;

/// <summary>
/// Fits a window to the user's screen before it opens: its text follows the "Text size" of Windows (WPF itself follows only
/// the display scale), and it is never larger than the screen, so that its buttons stay in sight at 200%.
/// </summary>
public static class WindowFit
{
    /// <summary>For the accessibility run: this instead of the user's setting.</summary>
    internal static double? Shown { get; set; }

    /// <summary>"Text size" in the accessibility settings of Windows: 1 to 2.25.</summary>
    public static double TextScale()
    {
        if (Shown is { } shown) return shown;
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Accessibility");
            return key?.GetValue("TextScaleFactor") is int percent ? Math.Clamp(percent / 100.0, 1, 2.25) : 1;
        }
        catch (Exception e) when (e is System.Security.SecurityException or UnauthorizedAccessException or System.IO.IOException) { return 1; }
    }

    public static void Apply(Window window) => Apply(window, TextScale(), SystemParameters.WorkArea.Size);

    internal static void Apply(Window window, double scale, Size screen)
    {
        // Not larger than what still leaves the smallest layout of the window on the screen.
        scale = Math.Max(1, Math.Min(scale, Math.Min(screen.Width / window.MinWidth, window.MinHeight > 0 ? screen.Height / window.MinHeight : scale)));
        if (scale > 1 && window.Content is FrameworkElement content)
        {
            content.LayoutTransform = new ScaleTransform(scale, scale);
            (window.Width, window.MinWidth, window.MinHeight, window.MaxHeight) = (window.Width * scale, window.MinWidth * scale, window.MinHeight * scale, window.MaxHeight * scale);
            if (!double.IsNaN(window.Height)) window.Height *= scale;
        }
        window.MinWidth = Math.Min(window.MinWidth, screen.Width);
        window.MinHeight = Math.Min(window.MinHeight, screen.Height);
        window.Width = Math.Min(window.Width, screen.Width);
        if (double.IsNaN(window.Height)) window.MaxHeight = Math.Min(window.MaxHeight, screen.Height);
        else window.Height = Math.Min(window.Height, screen.Height);
    }
}
