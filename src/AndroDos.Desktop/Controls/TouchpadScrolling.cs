using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;

namespace AndroDos.Desktop.Controls;

/// <summary>
/// WPF scrolls a whole wheel notch (48 units) for every wheel message, whatever its size. A mouse sends one message
/// of 120 per notch; a precision touchpad sends many small ones, so a light swipe flew over the page. Here a message
/// smaller than a notch scrolls by its share of one. Whole notches (every ordinary mouse) stay WPF's own.
/// </summary>
public static class TouchpadScrolling
{
    public const double UnitsPerNotch = 48;
    private static readonly ConditionalWeakTable<ScrollViewer, StrongBox<int>> kept = new();
    private static bool registered;

    /// <summary>For every scrolled area of the program, once. The innermost one gets the message first.</summary>
    public static void Register()
    {
        if (registered) return;
        registered = true;
        EventManager.RegisterClassHandler(typeof(ScrollViewer), UIElement.MouseWheelEvent, new MouseWheelEventHandler(OnWheel));
    }

    private static void OnWheel(object sender, MouseWheelEventArgs e)
    {
        // A text box scrolls its own content (TextBoxBase), and lets the page scroll when it has nothing to scroll.
        if (e.Handled || e.Delta == 0 || e.Delta % Mouse.MouseWheelDeltaForOneLine == 0 || sender is not ScrollViewer viewer || viewer.TemplatedParent is TextBoxBase) return;
        if (viewer.CanContentScroll)
        {
            // Lists that move by items: one step once the small messages add up to a notch (WPF's own handler does it).
            var sum = kept.GetOrCreateValue(viewer);
            if (Math.Sign(sum.Value) == -Math.Sign(e.Delta)) sum.Value = 0;
            sum.Value += e.Delta;
            if (Math.Abs(sum.Value) >= Mouse.MouseWheelDeltaForOneLine) { sum.Value %= Mouse.MouseWheelDeltaForOneLine; return; }
        }
        else
        {
            viewer.ScrollToVerticalOffset(viewer.VerticalOffset - e.Delta * UnitsPerNotch / Mouse.MouseWheelDeltaForOneLine);
        }
        e.Handled = true;
    }
}
