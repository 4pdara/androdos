using System.Windows;
using System.Windows.Automation;
using System.Windows.Automation.Peers;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using AndroDos.Core;
using AndroDos.Desktop.Controls;

namespace AndroDos.Desktop.Services;

/// <summary>What the accessibility check found on one screen or dialog. Every problem names the element.</summary>
public sealed record ScreenAudit(string Screen, int Controls, int TabStops, IReadOnlyList<string> Headings, IReadOnlyList<string> Problems);

/// <summary>
/// The automatic part of the accessibility check (scripts/windows-smoke.py, docs/ui/DESIGN.md section 5). It reads the
/// same automation peers that UI Automation gives a screen reader, and presses Tab through the input system as a user does.
/// </summary>
public static class AccessibilityAudit
{
    private const int MostTabStops = 400;

    /// <param name="isPage">False for a part that stands beside every page (the navigation, the status bar): it has no main heading.</param>
    public static ScreenAudit Run(string screen, Window window, UIElement root, bool isPage = true)
    {
        window.UpdateLayout();
        var problems = new List<string>();
        var headings = new List<string>();
        var peers = new List<AutomationPeer>();
        if (UIElementAutomationPeer.CreatePeerForElement(window) is { } top) Collect(top, root, false, peers);

        var controls = 0;
        foreach (var peer in peers.Distinct().Where(x => x.IsControlElement()))
        {
            var level = peer.GetHeadingLevel();
            if (level != AutomationHeadingLevel.None) headings.Add($"{(int)level}: {peer.GetName()}");
            if (peer.GetAutomationControlType() is AutomationControlType.ScrollBar or AutomationControlType.Thumb) continue;
            if (!NeedsName(peer)) continue;
            controls++;
            var name = peer.GetName();
            if (string.IsNullOrWhiteSpace(name) || IsInternal(name))
                problems.Add($"no name: {Describe(peer)}");
            else if (peer is UIElementAutomationPeer { Owner: ButtonBase button } && VisibleLabel(button) is { Length: > 0 } label && !Words(name).Contains(Words(label), StringComparison.OrdinalIgnoreCase))  // who speaks the words says no capitals
                problems.Add($"the name \"{name}\" does not contain the visible text \"{label}\"");
        }
        Headings(headings, problems, isPage);
        Texts(root, problems);
        Contrast(root, problems);
        Order(root, problems);
        Cut(root, problems);
        Squeezed(root, problems);
        Fields(root, problems);
        Choices(root, problems);
        Languages(peers, root, problems);
        var stops = Walk(window, root, problems);
        return new(screen, controls, stops, headings, problems);
    }

    /// <summary>An open menu: the arrows go through all that is shown in it, and every entry says what it shows.</summary>
    public static IReadOnlyList<string> MenuProblems(ContextMenu menu)
    {
        var problems = new List<string>();
        foreach (var expected in menu.Items.OfType<MenuItem>().Where(x => x.IsEnabled && x.Visibility == Visibility.Visible))
        {
            Press(Key.Down);
            if (Keyboard.FocusedElement != expected) { problems.Add($"the arrows go to {Label(Keyboard.FocusedElement)} instead of {Label(expected)}"); break; }
            var name = UIElementAutomationPeer.CreatePeerForElement(expected).GetName();
            var shown = Within<TextBlock>(expected).Where(x => x.IsVisible).Select(x => x.Text).FirstOrDefault(HasLetters) ?? "";
            if (string.IsNullOrWhiteSpace(name) || !Words(name).Contains(Words(shown), StringComparison.OrdinalIgnoreCase)) problems.Add($"the name \"{name}\" does not contain the visible text \"{shown}\"");
        }
        return problems;
    }

    /// <summary>Contrast alone, for the other themes.</summary>
    public static IReadOnlyList<string> ContrastProblems(Window window, UIElement root)
    {
        window.UpdateLayout();
        var problems = new List<string>();
        Contrast(root, problems);
        return problems;
    }

    // ------------------------------------------------------------------ names

    /// <summary>The peers under <paramref name="root"/>: many of its panels have none of their own, so the way starts at the window.</summary>
    private static void Collect(AutomationPeer peer, UIElement root, bool inside, List<AutomationPeer> all)
    {
        if (peer is UIElementAutomationPeer { Owner: var owner }) inside = owner == root || root.IsAncestorOf(owner);
        if (inside) all.Add(peer);
        // The parts of a scroll bar are for the mouse; the keyboard and a screen reader scroll without them.
        if (peer.GetAutomationControlType() == AutomationControlType.ScrollBar) return;
        // Kept from the last time it was asked; a client that listens gets the changes by events.
        peer.ResetChildrenCache();
        foreach (var child in peer.GetChildren() ?? []) Collect(child, root, inside, all);
    }

    /// <summary>The name of a class or the inside of a record, which .NET gives for an object that has no text of its own.</summary>
    private static bool IsInternal(string name) =>
        name.Contains("AndroDos.", StringComparison.Ordinal) && name.Contains("Desktop", StringComparison.Ordinal) || name.StartsWith("System.", StringComparison.Ordinal)
        || System.Text.RegularExpressions.Regex.IsMatch(name, @"^\w+ \{ \w+ = ");

    /// <summary>A closed list says the choice that it shows: a screen reader asks the chosen entry for its name.</summary>
    private static void Choices(UIElement root, List<string> problems)
    {
        foreach (var list in Within<ComboBox>(root).Where(x => x.IsVisible && x.SelectedItem is not null))
        {
            var shown = Within<TextBlock>(list).Where(x => x.IsVisible).Select(x => x.Text).FirstOrDefault(HasLetters) ?? "";
            var chosen = (UIElementAutomationPeer.CreatePeerForElement(list).GetPattern(PatternInterface.Selection) as System.Windows.Automation.Provider.ISelectionProvider)?.GetSelection() ?? [];
            var said = chosen.Length == 1 ? chosen[0].GetPropertyValue(System.Windows.Automation.AutomationElementIdentifiers.NameProperty.Id) as string ?? "" : "";
            if (Words(said) != Words(shown)) problems.Add($"the list {Path(list)} shows \"{Short(shown)}\" and says \"{Short(said)}\"");
        }
    }

    private static bool NeedsName(AutomationPeer peer) =>
        peer.IsKeyboardFocusable() || peer.GetAutomationControlType() is AutomationControlType.ProgressBar or AutomationControlType.Image or AutomationControlType.ListItem
        || new[] { PatternInterface.Invoke, PatternInterface.Toggle, PatternInterface.SelectionItem, PatternInterface.ExpandCollapse }.Any(x => peer.GetPattern(x) is not null);

    private static string Describe(AutomationPeer peer)
    {
        var owner = (peer as UIElementAutomationPeer)?.Owner as FrameworkElement;
        return $"{peer.GetAutomationControlType()} {owner?.GetType().Name} {(owner is null ? "" : Path(owner))}".Trim();
    }

    private static string Path(DependencyObject element)
    {
        var names = new List<string>();
        for (var at = element; at is not null && names.Count < 3; at = VisualTreeHelper.GetParent(at))
            if (at is FrameworkElement { Name.Length: > 0 } named) names.Add(named.Name);
        return string.Join(" < ", names);
    }

    private static string Label(IInputElement? element) => element is not UIElement ui ? "(none)"
        : $"{ui.GetType().Name} \"{UIElementAutomationPeer.CreatePeerForElement(ui)?.GetName()}\" {Path(ui)}".Trim();

    /// <summary>The first text a sighted user sees on the control (WCAG 2.5.3: speaking it must work).</summary>
    private static string VisibleLabel(ButtonBase button) =>
        Within<TextBlock>(button).Where(x => x.IsVisible && !SaysState(x)).Select(x => x.Text).FirstOrDefault(HasLetters) ?? "";

    private static string Words(string text) =>
        string.Join(' ', new string([.. text.Select(x => char.IsLetterOrDigit(x) ? x : ' ')]).Split(' ', StringSplitOptions.RemoveEmptyEntries));

    /// <summary>Words that a template adds for the eye ("on", "show"), which the control says as its state.</summary>
    private static bool SaysState(TextBlock text) => text.Name is "StateLabel" or "HintText" && text.TemplatedParent is ToggleButton;

    private static bool HasLetters(string? text) => text is not null && text.Any(char.IsLetter);

    // ------------------------------------------------------------------ headings and texts

    private static void Headings(List<string> headings, List<string> problems, bool isPage)
    {
        var levels = headings.Select(x => x[0] - '0').ToList();
        if (!isPage) { if (levels.Contains(1)) problems.Add("a main heading outside the page"); return; }
        if (levels.Count(x => x == 1) != 1) problems.Add($"{levels.Count(x => x == 1)} main headings instead of one: {string.Join(" | ", headings)}");
        for (var i = 1; i < levels.Count; i++)
            if (levels[i] > levels[i - 1] + 1) problems.Add($"a heading level is skipped before \"{headings[i]}\"");
    }

    /// <summary>Text on the screen that no screen reader can reach: inside a template and not part of a name or a description.</summary>
    private static void Texts(UIElement root, List<string> problems)
    {
        foreach (var text in Within<TextBlock>(root).Where(x => x.IsVisible && HasLetters(x.Text)))
        {
            if (UIElementAutomationPeer.CreatePeerForElement(text)?.IsControlElement() == true || SaysState(text)) continue;
            var words = Words(text.Text);
            var said = false;
            for (DependencyObject? at = VisualTreeHelper.GetParent(text); at is not null && !said; at = VisualTreeHelper.GetParent(at))
                if (at is UIElement ui && UIElementAutomationPeer.CreatePeerForElement(ui) is { } peer && peer.IsControlElement())
                    said = Words(peer.GetName()).Contains(words, StringComparison.Ordinal) || Words(peer.GetHelpText()).Contains(words, StringComparison.Ordinal) || Words(peer.GetItemStatus()).Contains(words, StringComparison.Ordinal);
            if (!said) problems.Add($"text not exposed: \"{Short(text.Text)}\" {Path(text)}");
        }
    }

    /// <summary>Text that got less room than it needs: WPF cuts it at the edge without a sign. A text of another language may be longer.</summary>
    private static void Cut(UIElement root, List<string> problems)
    {
        foreach (var text in Within<TextBlock>(root).Where(x => x.IsVisible && HasLetters(x.Text)))
            for (DependencyObject? at = text; at is not null && at != root && at is not ScrollContentPresenter; at = VisualTreeHelper.GetParent(at))
                if (at is FrameworkElement part && LayoutInformation.GetLayoutClip(part) is { } clip && (clip.Bounds.Width < part.RenderSize.Width - 1.5 || clip.Bounds.Height < part.RenderSize.Height - 1.5))
                {
                    problems.Add($"cut to {clip.Bounds.Width:0}x{clip.Bounds.Height:0} of {part.RenderSize.Width:0}x{part.RenderSize.Height:0}: \"{Short(text.Text)}\" {Path(text)}");
                    break;
                }
    }

    /// <summary>A label that others leave no room for: words broken into a column of a few letters.</summary>
    private static void Squeezed(UIElement root, List<string> problems)
    {
        foreach (var text in Within<TextBlock>(root).Where(x => x.IsVisible && x.TextWrapping != TextWrapping.NoWrap && HasLetters(x.Text)))
            if (text.ActualWidth < text.FontSize * 4 && text.ActualHeight > text.FontSize * 5) problems.Add($"squeezed to {text.ActualWidth:0}x{text.ActualHeight:0}: \"{Short(text.Text)}\" {Path(text)}");
    }

    /// <summary>What is typed in an empty field starts where its example text stands, so nothing jumps with the first letter.</summary>
    private static void Fields(UIElement root, List<string> problems)
    {
        foreach (var box in Within<TextBox>(root).Where(x => x.IsVisible && x.Text.Length == 0 && !string.IsNullOrEmpty(Controls.TextBoxHelper.GetPlaceholder(x))))
        {
            var typed = box.GetRectFromCharacterIndex(0);
            if (Within<TextBlock>(box).FirstOrDefault(x => x.Name == "PlaceholderText" && x.IsVisible) is not { } example || typed.IsEmpty) { problems.Add($"the example text or the caret is not there: {Path(box)}"); continue; }
            var at = example.TransformToAncestor(box).Transform(new Point(example.Padding.Left, example.Padding.Top));
            if (Math.Abs(at.X - typed.X) > 1.5 || Math.Abs(at.Y - typed.Y) > 1.5) problems.Add($"typed text starts at {typed.X:0.#},{typed.Y:0.#} and the example at {at.X:0.#},{at.Y:0.#}: {Path(box)}");
        }
    }

    /// <summary>In English and French nothing on the screen or in what a screen reader says is left in Hebrew, but the name of
    /// the language itself. The made-up apps have names in the language of the run.</summary>
    private static void Languages(List<AutomationPeer> peers, UIElement root, List<string> problems)
    {
        static bool Hebrew(string? text) => text is not null && text.Replace(Strings.LanguageHebrew, "", StringComparison.Ordinal).Any(x => x is >= '\u0590' and <= '\u05ff');
        var spoken = peers.Distinct().SelectMany(x => new[] { x.GetName(), x.GetHelpText(), x.GetItemStatus() });
        if (UiLanguages.Current != UiLanguage.Hebrew)
            foreach (var text in Within<TextBlock>(root).Where(x => x.IsVisible).Select(x => x.Text).Concat(spoken).Where(Hebrew).Distinct()) problems.Add($"left in Hebrew: \"{Short(text)}\"");
        if (Window.GetWindow(root) is { } window && (window.FlowDirection != UiText.Flow || !window.Language.GetEquivalentCulture().Equals(UiLanguages.Culture)))
            problems.Add($"the window is {window.FlowDirection} and {window.Language}");
    }

    private static string Short(string text) => text.Length <= 60 ? text : text[..60] + "…";

    // ------------------------------------------------------------------ contrast

    private static void Contrast(UIElement root, List<string> problems)
    {
        foreach (var text in Within<TextBlock>(root).Where(x => x.IsVisible && x.IsEnabled && HasLetters(x.Text)))
        {
            if (text.Foreground is not SolidColorBrush front || Behind(text) is not { } back) continue;
            var large = text.FontSize >= 24 || text.FontSize >= 18.66 && text.FontWeight.ToOpenTypeWeight() >= 700;
            if (App.Theme.IsHighContrastActive)
            {
                // The user chose the colours: right is what Windows pairs, whatever they are on this computer.
                if (!SystemPairs().Contains((front.Color, back))) problems.Add($"not a pair of system colours: \"{Short(text.Text)}\" {front.Color} on {back}");
                continue;
            }
            var ratio = Ratio(Over(front.Color, back), back);
            if (ratio < (large ? 3 : 4.5)) problems.Add($"contrast {ratio:0.00}: \"{Short(text.Text)}\" {front.Color} on {back}");
            if (text.FontSize < 12) problems.Add($"text of {text.FontSize}: \"{Short(text.Text)}\"");
        }
    }

    private static (Color Front, Color Back)[] SystemPairs() =>
    [
        (SystemColors.WindowTextColor, SystemColors.WindowColor), (SystemColors.HotTrackColor, SystemColors.WindowColor), (SystemColors.GrayTextColor, SystemColors.WindowColor),
        (SystemColors.HighlightTextColor, SystemColors.HighlightColor)
    ];

    /// <summary>The colour behind an element: the backgrounds above it, blended, down to an opaque one.</summary>
    private static Color? Behind(DependencyObject element)
    {
        var layers = new List<Color>();
        for (var at = VisualTreeHelper.GetParent(element); at is not null; at = VisualTreeHelper.GetParent(at))
        {
            var brush = at switch { Border x => x.Background, Panel x => x.Background, Control x when at is Window => x.Background, _ => null };
            if (brush is not SolidColorBrush { Color.A: > 0 } solid) continue;
            layers.Add(solid.Color);
            if (solid.Color.A == 255) break;
        }
        if (layers.Count == 0 || layers[^1].A != 255) return null;
        var color = layers[^1];
        for (var i = layers.Count - 2; i >= 0; i--) color = Over(layers[i], color);
        return color;
    }

    private static Color Over(Color front, Color back)
    {
        byte Part(byte f, byte b) => (byte)Math.Round((f * front.A + b * (255 - front.A)) / 255.0);
        return Color.FromRgb(Part(front.R, back.R), Part(front.G, back.G), Part(front.B, back.B));
    }

    /// <summary>The WCAG contrast ratio of two colours.</summary>
    public static double Ratio(Color first, Color second)
    {
        static double Luminance(Color c)
        {
            static double Part(byte v) { var s = v / 255.0; return s <= 0.04045 ? s / 12.92 : Math.Pow((s + 0.055) / 1.055, 2.4); }
            return 0.2126 * Part(c.R) + 0.7152 * Part(c.G) + 0.0722 * Part(c.B);
        }
        double a = Luminance(first), b = Luminance(second);
        return (Math.Max(a, b) + 0.05) / (Math.Min(a, b) + 0.05);
    }

    // ------------------------------------------------------------------ order

    /// <summary>In every panel, the parts that Tab enters one after the other must also stand one after the other:
    /// from top to bottom, and on one line as the language is read.</summary>
    private static void Order(UIElement root, List<string> problems)
    {
        foreach (var panel in Within<Panel>(root).Append(root as Panel).OfType<Panel>().Where(x => x.IsVisible))
        {
            (UIElement Element, Rect Area)? before = null;
            foreach (var child in panel.Children.OfType<UIElement>().Where(x => x.IsVisible && x.RenderSize is { Width: > 0, Height: > 0 } && (IsStop(x) || Within<UIElement>(x).Any(IsStop))))
            {
                // Inside a right-to-left panel X grows from right to left; in a left-to-right one from left to right.
                var area = child.TransformToAncestor(panel).TransformBounds(new Rect(child.RenderSize));
                if (before is { } last)
                {
                    var overlap = Math.Min(area.Bottom, last.Area.Bottom) - Math.Max(area.Top, last.Area.Top);
                    if (area.Bottom <= last.Area.Top + 1) problems.Add($"Tab goes up from {Label(FirstStop(last.Element))} to {Label(FirstStop(child))}");
                    else if (overlap > 0.5 * Math.Min(area.Height, last.Area.Height) && area.Right <= last.Area.Left + 1) problems.Add($"Tab goes back from {Label(FirstStop(last.Element))} to {Label(FirstStop(child))}");
                }
                before = (child, area);
            }
        }
    }

    private static UIElement FirstStop(UIElement element) => IsStop(element) ? element : Within<UIElement>(element).First(IsStop);

    // ------------------------------------------------------------------ keyboard

    private static bool IsStop(UIElement x) => x is not Window && x.IsVisible && x.IsEnabled && x.Focusable && KeyboardNavigation.GetIsTabStop(x) && x is not (ScrollBar or Thumb)
        && KeyboardNavigation.GetTabNavigation(x) != KeyboardNavigationMode.None;

    /// <summary>The arrow to the next icon in a row, and the one back: as the language is read.</summary>
    public static Key NextKey => UiLanguages.RightToLeft ? Key.Left : Key.Right;
    public static Key PreviousKey => UiLanguages.RightToLeft ? Key.Right : Key.Left;

    /// <summary>One real key: down and up, through WPF's input system, to the focused element.</summary>
    public static void Press(Key key)
    {
        if (Keyboard.FocusedElement is not DependencyObject focused || PresentationSource.FromDependencyObject(focused) is not { } source) return;
        foreach (var kind in new[] { Keyboard.PreviewKeyDownEvent, Keyboard.PreviewKeyUpEvent })
        {
            if (source.IsDisposed) return;
            InputManager.Current.ProcessInput(new KeyEventArgs(Keyboard.PrimaryDevice, source, Environment.TickCount, key) { RoutedEvent = kind });
        }
    }

    /// <summary>Presses Tab until the focus comes back to where it started. Everything that takes the focus must be reached
    /// (inside a list, by the arrows), must show the focus and be in sight, and nothing may lose or keep the focus.</summary>
    private static int Walk(Window window, UIElement root, List<string> problems)
    {
        window.Activate();
        var expected = Within<UIElement>(window).Where(IsStop).Where(x => !InsideList(x)).ToList();
        if (expected.Count == 0) { problems.Add("nothing takes the keyboard focus"); return 0; }
        window.MoveFocus(new TraversalRequest(FocusNavigationDirection.First));
        var start = Keyboard.FocusedElement as UIElement;
        if (start is null || start is Window) { problems.Add("the first control does not take the focus"); return 0; }
        var reached = new List<UIElement>();
        var at = start;
        while (reached.Count < MostTabStops)
        {
            reached.Add(at);
            var inRoot = root == at || root.IsAncestorOf(at);
            if (inRoot) Focused(window, at, problems);
            // Without a focus visual the control itself must look different.
            var focused = inRoot && at is FrameworkElement { FocusVisualStyle: null } ? Picture(at) : null;
            if (inRoot && at is ListBoxItem item && ItemsControl.ItemsControlFromItemContainer(item) is { Items.Count: > 1 } list)
            {
                // The icons stand in rows, in Hebrew from right to left: from the last one the way is back.
                var (there, back) = list is not AppIconList ? (Key.Down, Key.Up) : list.ItemContainerGenerator.IndexFromContainer(item) < list.Items.Count - 1 ? (NextKey, PreviousKey) : (PreviousKey, NextKey);
                Press(there);
                if (Keyboard.FocusedElement is not ListBoxItem || Keyboard.FocusedElement == at) problems.Add($"the arrows do not move in the list from {Label(at)}");
                Press(back);
                if (Keyboard.FocusedElement != at) problems.Add($"the arrows do not come back in the list to {Label(at)}");
            }
            Press(Key.Tab);
            var next = Keyboard.FocusedElement as UIElement;
            if (focused is not null && next != at && Changed(focused, Picture(at)) < at.RenderSize.Width) problems.Add($"the focus is not visible on {Label(at)}");
            if (next is null or Window || !next.IsVisible) { problems.Add($"the focus is lost after {Label(at)}"); break; }
            if (next == at && expected.Count > 1) { problems.Add($"the focus is trapped in {Label(at)}"); break; }
            if (next == start) break;
            if (reached.Contains(next)) { problems.Add($"Tab goes in a circle from {Label(at)} to {Label(next)} and does not come back to {Label(start)}"); break; }
            at = next;
        }
        foreach (var missed in expected.Where(x => !reached.Contains(x) && !reached.Any(r => r is ListBox list && list.IsAncestorOf(x) || r is ListBoxItem item && ItemsControl.ItemsControlFromItemContainer(item) == x)))
            problems.Add($"Tab does not reach {Label(missed)}");
        // Backwards the first step from the start must also stay inside the window.
        start.Focus();
        start.MoveFocus(new TraversalRequest(FocusNavigationDirection.Previous));
        if (Keyboard.FocusedElement is not UIElement last || last is Window || expected.Count > 1 && last == start) problems.Add($"Shift+Tab does not leave {Label(start)}");
        return reached.Count(x => root == x || root.IsAncestorOf(x));
    }

    private static byte[] Picture(UIElement element)
    {
        element.UpdateLayout();
        int width = Math.Max(1, (int)Math.Ceiling(element.RenderSize.Width)), height = Math.Max(1, (int)Math.Ceiling(element.RenderSize.Height));
        var drawing = new DrawingVisual();
        using (var context = drawing.RenderOpen()) context.DrawRectangle(new VisualBrush(element) { Stretch = Stretch.None }, null, new Rect(0, 0, width, height));
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(drawing);
        var pixels = new byte[width * height * 4];
        bitmap.CopyPixels(pixels, width * 4, 0);
        return pixels;
    }

    private static int Changed(byte[] first, byte[] second)
    {
        if (first.Length != second.Length) return int.MaxValue;
        var changed = 0;
        for (var i = 0; i < first.Length; i += 4) if (first[i] != second[i] || first[i + 1] != second[i + 1] || first[i + 2] != second[i + 2]) changed++;
        return changed;
    }

    private static bool InsideList(UIElement element) => Ancestors(element).Any(x => x is ListBox);

    private static IEnumerable<DependencyObject> Ancestors(DependencyObject element)
    {
        for (var at = VisualTreeHelper.GetParent(element); at is not null; at = VisualTreeHelper.GetParent(at)) yield return at;
    }

    private static void Focused(Window window, UIElement element, List<string> problems)
    {
        window.UpdateLayout();
        if (UIElementAutomationPeer.CreatePeerForElement(element) is not { } peer || !peer.IsControlElement()) problems.Add($"a screen reader does not see the focused {Label(element)}");
        var size = element.RenderSize;
        if (size.Width < 24 || size.Height < 24) problems.Add($"a target of {size.Width:0}x{size.Height:0}: {Label(element)}");
        // In sight: inside the window and inside every scrolled area (WCAG 2.4.11).
        foreach (var frame in Ancestors(element).OfType<UIElement>().Where(x => x is ScrollContentPresenter || x == window.Content))
        {
            var area = element.TransformToAncestor(frame).TransformBounds(new Rect(size));
            // The ring stands around the control; a scrolled area cuts what leaves its sides.
            if (frame is ScrollContentPresenter && element is FrameworkElement { FocusVisualStyle: not null } && (area.Left < 3 || area.Right > frame.RenderSize.Width - 3)) problems.Add($"the focus ring is cut at the side of {Label(element)}");
            var seen = Rect.Intersect(area, new Rect(frame.RenderSize));
            if (seen.IsEmpty || seen.Height < Math.Min(area.Height, frame.RenderSize.Height) * 0.5 || seen.Width < Math.Min(area.Width, frame.RenderSize.Width) * 0.5)
            {
                problems.Add($"out of sight when focused: {Label(element)}");
                break;
            }
        }
    }

    public static IEnumerable<T> Within<T>(DependencyObject parent) where T : DependencyObject
    {
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++)
        {
            var child = VisualTreeHelper.GetChild(parent, i);
            if (child is T match) yield return match;
            foreach (var inner in Within<T>(child)) yield return inner;
        }
    }
}
