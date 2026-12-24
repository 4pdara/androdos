using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using AndroDos.Core;
using AndroDos.Desktop.Models;

namespace AndroDos.Desktop.Views;

/// <summary>The order of the installed apps (Core's AppOrder) and the two ways to show them: cards or icons.</summary>
public partial class AppsView
{
    public static readonly DependencyProperty IconColumnsProperty = DependencyProperty.Register(nameof(IconColumns), typeof(int), typeof(AppsView), new PropertyMetadata(6));

    public int IconColumns { get => (int)GetValue(IconColumnsProperty); set => SetValue(IconColumnsProperty, value); }

    private AppSort sort;
    private AppsLook look;

    /// <summary>The user chose another order, or another way to show the apps.</summary>
    public event Action<AppSort>? SortChanged;
    public event Action<AppsLook>? LookChanged;

    private ItemsControl ShownList => look == AppsLook.Icons ? AppsIconList : AppsItemsControl;

    /// <summary>The apps on the screen, in their order.</summary>
    public IReadOnlyList<string> ShownIds => [.. ShownList.Items.OfType<AppCardItem>().Select(x => x.App.Id)];

    /// <summary>What a screen reader says on the button of the order.</summary>
    public string SortName => SortButton.IsVisible ? AutomationProperties.GetName(SortButton) : "";

    /// <summary>What was kept from the last time; not a choice of the user.</summary>
    public void SetArrangement(AppSort keptSort, AppsLook keptLook)
    {
        (sort, look) = (keptSort, keptLook);
        ShowArrangement();
        foreach (var item in allItems) item.ShowSort(sort);
        ApplyFilter();
    }

    /// <summary>The sizes that were counted in the background. The list moves only if its order changed.</summary>
    public void SetSizes(IReadOnlyDictionary<string, long?> sizes)
    {
        foreach (var item in allItems)
        {
            if (!sizes.TryGetValue(item.App.Id, out var bytes) || item.TotalBytes == bytes) continue;
            item.TotalBytes = bytes;
            item.ShowSort(sort);
        }
        if (sort.Key == AppSortKey.Size) ApplyFilter();
    }

    private void ShowArrangement()
    {
        var text = Strings.SortLabel(AppSortText.Key(sort.Key));
        SortLabel.Text = text;
        SortGlyph.Data = (Geometry)FindResource(sort.Descending ? "IconSortDown" : "IconSortUp");
        AutomationProperties.SetName(SortButton, Strings.SortButtonName(text, AppSortText.Direction(sort)));
        LookCardsRadio.IsChecked = look == AppsLook.Cards;
        LookIconsRadio.IsChecked = look == AppsLook.Icons;
    }

    /// <summary>The same apps in the same order stay as they are, with the focus and the scroll position.</summary>
    private void ShowApps(List<AppCardItem> list)
    {
        ItemsControl hidden = look == AppsLook.Icons ? AppsItemsControl : AppsIconList;
        hidden.Visibility = Visibility.Collapsed;
        hidden.ItemsSource = null;
        if (ShownList.ItemsSource is not IEnumerable<AppCardItem> shown || !shown.SequenceEqual(list)) ShownList.ItemsSource = list;
        ShownList.Visibility = list.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
    }

    private void Choose(AppSort chosen)
    {
        if (chosen == sort) return;
        SetArrangement(chosen, look);
        SortChanged?.Invoke(chosen);
    }

    // Also when a screen reader selects the button without a click.
    private void LookRadio_Checked(object sender, RoutedEventArgs e)
    {
        var chosen = sender == LookIconsRadio ? AppsLook.Icons : AppsLook.Cards;
        if (chosen == look) return;
        SetArrangement(sort, chosen);
        LookChanged?.Invoke(chosen);
    }

    private void SortButton_Click(object sender, RoutedEventArgs e)
    {
        var menu = NewMenu(SortButton);
        void Add(string text, string spoken, string icon, bool current, AppSort choice)
        {
            var entry = MenuEntry(text, icon, current);
            AutomationProperties.SetName(entry, current ? Strings.NamedCurrent(spoken) : spoken);
            entry.Click += (_, _) => Choose(choice);
            menu.Items.Add(entry);
        }
        foreach (var key in Enum.GetValues<AppSortKey>())
            Add(AppSortText.Key(key), Strings.SortByKey(AppSortText.Key(key)), key switch
            {
                AppSortKey.Installed => "IconInstallApk",
                AppSortKey.LastUsed => "IconRefresh",
                AppSortKey.Size => "IconSave",
                _ => "IconFile"
            }, key == sort.Key, key == sort.Key ? sort : AppSort.Of(key));
        menu.Items.Add(new Separator());
        foreach (var descending in sort.Key == AppSortKey.Name ? new[] { false, true } : [true, false])
        {
            var choice = sort with { Descending = descending };
            Add(AppSortText.Direction(choice), Strings.SortOrder(AppSortText.Direction(choice)), descending ? "IconSortDown" : "IconSortUp", choice == sort, choice);
        }
        SortButton.ContextMenu = menu;
        menu.IsOpen = true;
    }

    private void WireIcons()
    {
        AppsIconList.Opened += item => LaunchRequested?.Invoke(((AppCardItem)item).App);
        AppsIconList.MenuRequested += (tile, item, byKeyboard) => OpenIconMenu(tile, (AppCardItem)item, byKeyboard);
    }

    /// <summary>Everything a card has buttons for.</summary>
    private void OpenIconMenu(ListBoxItem tile, AppCardItem item, bool byKeyboard)
    {
        var menu = NewMenu(tile);
        if (!byKeyboard) menu.Placement = PlacementMode.MousePoint;
        void Add(string text, string icon, Action action, string style = "AppMenuItemStyle")
        {
            var entry = MenuEntry(text, icon, false);
            entry.Style = (Style)FindResource(style);
            AutomationProperties.SetName(entry, text);
            entry.Click += (_, _) => action();
            menu.Items.Add(entry);
        }
        Add(Strings.Open, "IconStatusRunning", () => LaunchRequested?.Invoke(item.App));
        if (item.InBackground) Add(Strings.Close, "IconClose", () => BackgroundCloseRequested?.Invoke(item.App));
        if (item.HasUpdate) Add(item.UpdateText, "IconInstallApk", () => UpdateRequested?.Invoke(item.App));
        Add(Strings.AppDetails, "IconInfo", () => DetailsRequested?.Invoke(item.App));
        Add(item.IsPinned ? Strings.UnpinFromTop : Strings.PinTip, "IconPin", () => PinToggled?.Invoke(item.App, !item.IsPinned));
        menu.Items.Add(new Separator());
        AddMarks(menu, item, amongOthers: true);
        menu.Items.Add(new Separator());
        Add(Strings.ReportAProblem, "IconStatusPartial", () => ReportRequested?.Invoke(item.App));
        Add(Strings.CopyFilesToApp, "IconCopy", () => CopyFilesRequested?.Invoke(item.App));
        Add(Strings.OpenAppFilesFolder, "IconFolder", () => OpenFilesRequested?.Invoke(item.App));
        menu.Items.Add(new Separator());
        Add(Strings.ClearCache, "IconRefresh", () => ClearCacheRequested?.Invoke(item.App));
        Add(Strings.ClearAppData, "IconTrash", () => ClearDataRequested?.Invoke(item.App), "DangerMenuItemStyle");
        Add(Strings.RemoveFromLibrary, "IconTrash", () => RemoveRequested?.Invoke(item.App), "DangerMenuItemStyle");
        tile.ContextMenu = menu;
        menu.IsOpen = true;
    }

    private ContextMenu NewMenu(UIElement target)
    {
        var menu = new ContextMenu { Style = (Style)FindResource("AppContextMenuStyle"), PlacementTarget = target, Placement = PlacementMode.Bottom };
        // Windows' own line does not follow the theme.
        var line = new FrameworkElementFactory(typeof(Border));
        line.SetResourceReference(Border.BackgroundProperty, "BorderSubtleBrush");
        line.SetValue(HeightProperty, 1.0);
        line.SetValue(MarginProperty, new Thickness(10, 4, 10, 4));
        var style = new Style(typeof(Separator));
        style.Setters.Add(new Setter(TemplateProperty, new ControlTemplate(typeof(Separator)) { VisualTree = line }));
        // A menu gives its lines the style of this key.
        menu.Resources.Add(MenuItem.SeparatorStyleKey, style);
        return menu;
    }
}
