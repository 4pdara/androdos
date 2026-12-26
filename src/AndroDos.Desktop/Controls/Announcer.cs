using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Automation.Peers;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Threading;

namespace AndroDos.Desktop.Controls;

/// <summary>
/// Text that a screen reader says by itself when it changes or appears. In WPF AutomationProperties.LiveSetting alone does
/// nothing: the element must also raise LiveRegionChanged. <c>controls:Announcer.Live="Polite"</c> on a TextBlock does both.
/// </summary>
public static class Announcer
{
    public static readonly DependencyProperty LiveProperty = DependencyProperty.RegisterAttached(
        "Live", typeof(AutomationLiveSetting), typeof(Announcer), new PropertyMetadata(AutomationLiveSetting.Off, OnLiveChanged));
    private static readonly DependencyProperty WatchedTextProperty = DependencyProperty.RegisterAttached(
        "WatchedText", typeof(string), typeof(Announcer), new PropertyMetadata(null, (d, _) => Changed((TextBlock)d)));
    private static readonly ConditionalWeakTable<TextBlock, State> States = [];

    private sealed class State { public bool Shown; public bool Waiting; public string? Said; public int Step = -1; }

    public static AutomationLiveSetting GetLive(DependencyObject element) => (AutomationLiveSetting)element.GetValue(LiveProperty);
    public static void SetLive(DependencyObject element, AutomationLiveSetting value) => element.SetValue(LiveProperty, value);

    // A result often comes together with a new page and a new focus. A screen reader that is busy with the focus may drop the
    // result, so it waits until the focus has stayed in its place for a moment, but never long.
    private static readonly TimeSpan FocusRest = TimeSpan.FromMilliseconds(400), LongestWait = TimeSpan.FromMilliseconds(1500);
    private static long focusMoved = Environment.TickCount64 - 10_000;

    static Announcer() => EventManager.RegisterClassHandler(typeof(Window), Keyboard.GotKeyboardFocusEvent,
        new KeyboardFocusChangedEventHandler((_, _) => focusMoved = Environment.TickCount64), handledEventsToo: true);

    /// <summary>How many texts wait to be announced, for the accessibility check: it goes on when they were, as a person would.</summary>
    internal static int Pending { get; private set; }

    /// <summary>Everything announced, for the accessibility check.</summary>
    internal static event Action<string>? Announced;

    /// <summary>The text of something that advances, said when it starts, at every quarter
    /// and at its end, not at every percent.</summary>
    public static void Progress(TextBlock element, string text, double part)
    {
        var state = States.GetOrCreateValue(element);
        var step = part >= 1 ? text.GetHashCode() | 4 : (int)(Math.Max(part, 0) * 4);
        // An element with Live would say every change by itself.
        state.Said = text;
        element.Text = text;
        if (step == state.Step) return;
        state.Step = step;
        AutomationProperties.SetLiveSetting(element, AutomationLiveSetting.Polite);
        element.Dispatcher.InvokeAsync(() => Say(element), DispatcherPriority.Background);
    }

    /// <summary>The next <see cref="Progress"/> on this element is a new one.</summary>
    public static void EndProgress(TextBlock element) => States.GetOrCreateValue(element).Step = -1;

    private static void OnLiveChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not TextBlock element) throw new InvalidOperationException("Announcer.Live belongs on the TextBlock that holds the text: a panel has no automation peer.");
        AutomationProperties.SetLiveSetting(element, (AutomationLiveSetting)e.NewValue);
        if ((AutomationLiveSetting)e.OldValue != AutomationLiveSetting.Off) return;
        BindingOperations.SetBinding(element, WatchedTextProperty, new Binding(nameof(TextBlock.Text)) { RelativeSource = RelativeSource.Self, Mode = BindingMode.OneWay });
        element.Loaded += (_, _) =>
        {
            // What a page shows from its start is read with the page.
            var state = States.GetOrCreateValue(element);
            if (!state.Shown && element.IsVisible) state.Said = element.Text;
            state.Shown = true;
        };
        // The same when the page comes back; only an urgent message is still news then.
        DependencyPropertyChangedEventHandler pageShown = (_, _) => element.Dispatcher.InvokeAsync(() =>
        {
            if (element.IsVisible && GetLive(element) != AutomationLiveSetting.Assertive) States.GetOrCreateValue(element).Said = element.Text;
        }, DispatcherPriority.Loaded);
        element.Loaded += (_, _) => { if (Page(element) is { } page) { page.IsVisibleChanged -= pageShown; page.IsVisibleChanged += pageShown; } };
        element.IsVisibleChanged += (_, _) =>
        {
            if (element.IsVisible) Changed(element);
            // Closed on its own (a banner), not with its whole page: the same words are news when it opens again.
            else if (Page(element) is not { IsVisible: false }) States.GetOrCreateValue(element).Said = null;
        };
    }

    private static UIElement? Page(DependencyObject element)
    {
        for (var at = element; at is not null; at = LogicalTreeHelper.GetParent(at) ?? System.Windows.Media.VisualTreeHelper.GetParent(at))
            if (at is UserControl or Window) return (UIElement)at;
        return null;
    }

    private static void Changed(TextBlock element)
    {
        var state = States.GetOrCreateValue(element);
        if (state.Waiting) return;
        state.Waiting = true;
        Pending++;
        // Together with everything else that changes in this turn: once, with the last text.
        var since = Environment.TickCount64;
        element.Dispatcher.InvokeAsync(async () =>
        {
            while (FocusRest.TotalMilliseconds - (Environment.TickCount64 - focusMoved) is > 0 and var rest
                && Environment.TickCount64 - since < LongestWait.TotalMilliseconds) await Task.Delay((int)rest);
            state.Waiting = false;
            Pending--;
            if (!state.Shown || !element.IsVisible || string.IsNullOrWhiteSpace(element.Text) || element.Text == state.Said) return;
            state.Said = element.Text;
            Say(element);
        }, DispatcherPriority.Background);
    }

    private static void Say(TextBlock element)
    {
        if (!element.IsVisible || string.IsNullOrWhiteSpace(element.Text)) return;
        UIElementAutomationPeer.CreatePeerForElement(element)?.RaiseAutomationEvent(AutomationEvents.LiveRegionChanged);
        Announced?.Invoke(element.Text);
    }
}
