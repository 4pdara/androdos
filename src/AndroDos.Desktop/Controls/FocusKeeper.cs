using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;

namespace AndroDos.Desktop.Controls;

/// <summary>
/// Keeps the keyboard focus where the user left it. When the focused control disappears (its card is drawn again, its
/// banner closes, its page is replaced, or the page is disabled while something runs), WPF gives the focus to the window
/// itself: the user is thrown back to the first control and a screen reader falls silent. The keeper then moves it to the
/// same control, to the same control of the same card (of the card that took its place, when it was removed), or to the
/// first control of the nearest part that is still there.
/// </summary>
public sealed class FocusKeeper
{
    private readonly Window window;
    private readonly Func<object?, object?> cardKey;
    private UIElement? last;
    private List<UIElement> around = [];
    private object? lastCard;
    private int lastPlace, lastIndex;
    private Func<bool>? next;
    private bool waiting;

    /// <param name="cardKey">The identity of the item a control's data context shows (a card that is drawn again keeps it), or null.</param>
    public FocusKeeper(Window window, Func<object?, object?> cardKey)
    {
        (this.window, this.cardKey) = (window, cardKey);
        Keyboard.AddGotKeyboardFocusHandler(window, (_, e) => { if (e.NewFocus == window) Restore(); else if (e.NewFocus is UIElement element) Remember(element); });
    }

    /// <summary>For a dialog: keeps its focus too, and gives it one when it opens (by default the first control after the
    /// title bar's own close button), so that the keyboard and a screen reader start inside it.</summary>
    public static void ForDialog(Window dialog, Func<UIElement?>? first = null)
    {
        _ = new FocusKeeper(dialog, _ => null);
        dialog.Loaded += (_, _) =>
        {
            if (Keyboard.FocusedElement is UIElement at && at != dialog && dialog.IsAncestorOf(at)) return;
            var target = first?.Invoke();
            if (target is not { IsVisible: true, IsEnabled: true } || !target.Focus()) First(dialog)?.Focus();
        };
    }

    /// <summary>False while everything is disabled: call <see cref="Restore"/> when it ends.</summary>
    public Func<bool> Ready { get; init; } = () => true;

    /// <summary>Where the focus goes the next time it is lost (true when it went there).</summary>
    public void Prefer(Func<bool> target) { next = target; Restore(); }

    /// <summary>Moves the focus into the window's content when nothing in it has the focus.</summary>
    public void Restore()
    {
        if (waiting) return;
        waiting = true;
        // After the layout, so that new pages and cards are there.
        window.Dispatcher.InvokeAsync(() =>
        {
            waiting = false;
            if (!Ready() || !window.IsActive) return;
            var preferred = next;
            next = null;
            if (preferred?.Invoke() == true) return;
            if (Keyboard.FocusedElement is UIElement at && at != window && at.IsVisible && window.IsAncestorOf(at)) return;
            window.UpdateLayout();
            if (Usable(last) && last!.Focus()) return;
            if (SameControl() is { } same && same.Focus()) return;
            if (After(last) is { } after && after.Focus()) return;
            foreach (var part in around.Where(x => x.IsVisible && x.IsEnabled && window.IsAncestorOf(x)))
                if (First(part) is { } first && first.Focus()) return;
            First(window)?.Focus();
        }, DispatcherPriority.Input);
    }

    public static UIElement? First(DependencyObject part) => Stops(part).FirstOrDefault();

    private void Remember(UIElement element)
    {
        last = element;
        around = [];
        lastCard = null;
        var key = cardKey((element as FrameworkElement)?.DataContext);
        // An item of a list takes the focus itself; a card has controls in it.
        if (key is not null && element is ListBoxItem) (lastCard, lastPlace, lastIndex) = (key, 0, Index(element));
        for (DependencyObject? at = VisualTreeHelper.GetParent(element); at is not null and not Window; at = VisualTreeHelper.GetParent(at))
        {
            if (at is UIElement ui) around.Add(ui);
            if (key is null || at is not ContentPresenter card || !Equals(cardKey(card.Content), key)) continue;
            lastCard = key;
            lastPlace = Stops(card).TakeWhile(x => x != element).Count();
            lastIndex = Index(card);
        }
    }

    private static int Index(DependencyObject container) => ItemsControl.ItemsControlFromItemContainer(container)?.ItemContainerGenerator.IndexFromContainer(container) ?? -1;

    private UIElement? SameControl()
    {
        if (lastCard is null) return null;
        // The nearest part that is still in the window holds the new cards.
        if (around.OfType<ItemsControl>().FirstOrDefault(x => x.IsVisible && window.IsAncestorOf(x)) is not { Items.Count: > 0 } part) return null;
        var index = part.Items.Cast<object>().TakeWhile(x => !Equals(cardKey(x), lastCard)).Count();
        // Not there any more: the one that stands in its place, so that the page does not jump to its top.
        if (index == part.Items.Count) index = Math.Min(lastIndex, index - 1);
        if (index < 0 || part.ItemContainerGenerator.ContainerFromIndex(index) is not UIElement card) return null;
        if (card is ListBoxItem) return card;
        var stops = Stops(card).ToList();
        return stops.Count == 0 ? null : stops[Math.Min(lastPlace, stops.Count - 1)];
    }

    /// <summary>A control that is still there but disabled (its download started): the one after it, else the one before.</summary>
    private UIElement? After(UIElement? element)
    {
        if (element is not { IsVisible: true } || !window.IsAncestorOf(element)) return null;
        var all = Within(window).OfType<UIElement>().Where(x => x == element || Usable(x) && KeyboardNavigation.GetIsTabStop(x)).ToList();
        var at = all.IndexOf(element);
        return at < 0 ? null : at + 1 < all.Count ? all[at + 1] : at > 0 ? all[at - 1] : null;
    }

    private bool Usable(UIElement? element) => element is { IsVisible: true, IsEnabled: true, Focusable: true } && window.IsAncestorOf(element);

    private static IEnumerable<UIElement> Stops(DependencyObject part) =>
        Within(part).OfType<UIElement>().Where(x => x is { IsVisible: true, IsEnabled: true, Focusable: true } && KeyboardNavigation.GetIsTabStop(x));

    private static IEnumerable<DependencyObject> Within(DependencyObject parent)
    {
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++)
        {
            var child = VisualTreeHelper.GetChild(parent, i);
            yield return child;
            foreach (var inner in Within(child)) yield return inner;
        }
    }
}
