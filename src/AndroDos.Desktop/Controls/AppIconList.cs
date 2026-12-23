using System.Windows;
using System.Windows.Automation;
using System.Windows.Automation.Peers;
using System.Windows.Automation.Provider;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;
using AndroDos.Core;

namespace AndroDos.Desktop.Controls;

/// <summary>
/// The installed apps as icons, like the home screen of a phone: one click or Enter opens an app; its other actions
/// are in the menu of the right mouse button, the menu key or Shift+F10. One stop on the way of Tab; the arrows move
/// between the icons as they stand on the screen, and typing goes to a name. For a screen reader: a list whose items can
/// also be invoked.
/// </summary>
public sealed class AppIconList : ListBox
{
    public static readonly DependencyProperty ColumnsProperty = DependencyProperty.Register(nameof(Columns), typeof(int), typeof(AppIconList), new PropertyMetadata(6));

    public int Columns { get => (int)GetValue(ColumnsProperty); set => SetValue(ColumnsProperty, value); }

    public event Action<object>? Opened;
    /// <summary>The user asked for the menu of an item (true: with the keyboard).</summary>
    public event Action<ListBoxItem, object, bool>? MenuRequested;

    protected override DependencyObject GetContainerForItemOverride() => new AppIconTile();
    protected override bool IsItemItsOwnContainerOverride(object item) => item is AppIconTile;
    protected override AutomationPeer OnCreateAutomationPeer() => new ListPeer(this);

    // After the click or the key is done: opening an app disables the page.
    internal void Open(object item) => Dispatcher.InvokeAsync(() => Opened?.Invoke(item), DispatcherPriority.Input);
    internal void AskMenu(AppIconTile tile, bool byKeyboard) => MenuRequested?.Invoke(tile, tile.Content, byKeyboard);

    protected override void OnKeyDown(KeyEventArgs e)
    {
        var index = Keyboard.FocusedElement is AppIconTile tile ? ItemContainerGenerator.IndexFromContainer(tile) : -1;
        if (index < 0 || Keyboard.Modifiers != ModifierKeys.None) { base.OnKeyDown(e); return; }
        if (e.Key == Key.Enter)
        {
            e.Handled = true;
            if (!e.IsRepeat) Open(Items[index]);
            return;
        }
        var left = FlowDirection == FlowDirection.RightToLeft ? GridStep.Next : GridStep.Previous;
        GridStep? step = e.Key switch
        {
            Key.Left => left,
            Key.Right => left == GridStep.Next ? GridStep.Previous : GridStep.Next,
            Key.Down => GridStep.Down,
            Key.Up => GridStep.Up,
            Key.Home => GridStep.First,
            Key.End => GridStep.Last,
            _ => null
        };
        if (step is null)
        {
            // Page Up and Page Down scroll the page, which the list itself does not.
            if (e.Key is not (Key.PageUp or Key.PageDown)) base.OnKeyDown(e);
            return;
        }
        var next = IconGrid.Move(index, Items.Count, Columns, step.Value);
        if (next == index || ItemContainerGenerator.ContainerFromIndex(next) is not AppIconTile target) return;
        SelectedIndex = next;
        e.Handled = target.Focus();
    }

    private sealed class ListPeer(AppIconList owner) : ListBoxAutomationPeer(owner)
    {
        protected override ItemAutomationPeer CreateItemAutomationPeer(object item) => new TilePeer(item, this);
    }

    private sealed class TilePeer(object item, ListPeer list) : ListBoxItemAutomationPeer(item, list), IInvokeProvider
    {
        public override object GetPattern(PatternInterface pattern) => pattern == PatternInterface.Invoke ? this : base.GetPattern(pattern);
        public void Invoke()
        {
            if (!IsEnabled()) throw new ElementNotEnabledException();
            ((AppIconList)ItemsControlAutomationPeer.Owner).Open(Item);
        }
    }
}

public sealed class AppIconTile : ListBoxItem
{
    private bool pressed;

    private AppIconList? List => ItemsControl.ItemsControlFromItemContainer(this) as AppIconList;

    protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
    {
        // The habit of the desktop, a double click, opens the app once.
        pressed = e.ClickCount == 1;
        base.OnMouseLeftButtonDown(e);
    }

    protected override void OnMouseLeave(MouseEventArgs e)
    {
        pressed = false;
        base.OnMouseLeave(e);
    }

    protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
    {
        base.OnMouseLeftButtonUp(e);
        if (pressed && IsMouseOver) List?.Open(Content);
        pressed = false;
    }

    protected override void OnContextMenuOpening(ContextMenuEventArgs e)
    {
        base.OnContextMenuOpening(e);
        if (List is not { } list) return;
        e.Handled = true;
        // Without a place of the mouse: the menu key or Shift+F10.
        list.AskMenu(this, e.CursorLeft < 0 && e.CursorTop < 0);
    }
}

/// <summary>A picture that says nothing the text beside it does not: a screen reader passes over it.</summary>
public sealed class Decoration : Image
{
    protected override AutomationPeer? OnCreateAutomationPeer() => null;
}
