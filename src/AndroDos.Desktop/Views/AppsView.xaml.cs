using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Documents;
using System.Windows.Media;
using System.Windows.Shapes;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Models;

namespace AndroDos.Desktop.Views;

public partial class AppsView : UserControl
{
    public static readonly DependencyProperty GridColumnsProperty = DependencyProperty.Register(
        nameof(GridColumns),
        typeof(int),
        typeof(AppsView),
        new PropertyMetadata(3));

    private IReadOnlyList<AppCardItem> allItems = [];
    private StatusFilterKind activeFilter = StatusFilterKind.All;
    private ManagedApp? crashedApp;
    private (LaunchFailure? Failure, bool SuggestBroken, bool NeedsGoogle) crash;

    public AppsView()
    {
        InitializeComponent();
        WireIcons();
        ShowArrangement();
    }

    public int GridColumns
    {
        get => (int)GetValue(GridColumnsProperty);
        set => SetValue(GridColumnsProperty, value);
    }

    public int DisplayedAppCount => ShownList.Items.Count;

    public event Action? InstallRequested;
    public event Action<string>? ApkFileDropped;
    public event Action<ManagedApp>? LaunchRequested;
    public event Action<ManagedApp>? DetailsRequested;
    /// <summary>Update an app that the store has a newer version of.</summary>
    public event Action<ManagedApp>? UpdateRequested;
    public event Action<ManagedApp>? ReportRequested;
    public event Action<ManagedApp>? RemoveRequested;
    /// <summary>Copy files of this computer into the app's storage, or show that folder in Explorer.</summary>
    public event Action<ManagedApp>? CopyFilesRequested;
    public event Action<ManagedApp>? OpenFilesRequested;
    public event Action<ManagedApp>? ClearCacheRequested;
    public event Action<ManagedApp>? ClearDataRequested;
    public event Action<ManagedApp>? CrashReportRequested;
    public event Action<ManagedApp, bool>? PinToggled;
    public event Action? ConfigureEngineRequested;
    public event Action? OpenFirstRunGuideRequested;
    public event Action<ManagedApp>? RetryWithSoftwareRenderingRequested;
    /// <summary>The user chose a mark (null: clear it).</summary>
    public event Action<ManagedApp, AppMark?>? MarkRequested;
    public event Action<ManagedApp>? WorksReportRequested;
    /// <summary>Marks go to the AndroDos team without a click: no card offers to send one.</summary>
    public bool MarksSentAlone { get; set; }

    /// <summary>How many cards show the mark control (the smoke run checks it renders).</summary>
    public int RenderedMarkButtons => CountMarkButtons(AppsItemsControl);

    /// <summary>The card shown for an app (its outer border) or its icon, or null when it is not displayed.</summary>
    public FrameworkElement? CardFor(string appId)
    {
        foreach (var item in ShownList.Items)
        {
            if (item is not AppCardItem card || card.App.Id != appId) continue;
            if (ShownList.ItemContainerGenerator.ContainerFromItem(item) is ListBoxItem tile) return tile;
            if (ShownList.ItemContainerGenerator.ContainerFromItem(item) is not ContentPresenter container) return null;
            return VisualTreeHelper.GetChildrenCount(container) > 0 ? VisualTreeHelper.GetChild(container, 0) as FrameworkElement : null;
        }
        return null;
    }

    /// <summary>Back from the details: the focus returns to the card they were opened from.</summary>
    public bool FocusCard(string appId)
    {
        UpdateLayout();
        // The name of the app, the first control of its card.
        return CardFor(appId) is { IsVisible: true } card && (card is ListBoxItem ? card : FocusKeeper.First(card))?.Focus() == true;
    }

    private static int CountMarkButtons(DependencyObject root)
    {
        var count = 0;
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
        {
            var child = VisualTreeHelper.GetChild(root, i);
            if (child is Button button && System.Windows.Automation.AutomationProperties.GetAutomationId(button) == "AppMarkButton"
                && button.IsVisible) count++;
            count += CountMarkButtons(child);
        }
        return count;
    }

    public void FocusSearchBox()
    {
        if (SearchBox.IsEnabled)
        {
            SearchBox.Focus();
            SearchBox.SelectAll();
        }
    }

    public void SetData(IReadOnlyList<AppCardItem> items, bool engineConfigured)
    {
        allItems = items;
        foreach (var item in items) item.ShowSort(sort);
        EngineNotConfiguredBanner.Visibility = engineConfigured ? Visibility.Collapsed : Visibility.Visible;
        UpdateCounts();
        ApplyFilter();
    }

    /// <param name="failure">Why the app failed; null when the engine exited cleanly but the app never drew a window.</param>
    /// <param name="suggestBroken">Offer "לסמן 'לא עובד'" (the user's mark is not already "לא עובד").
    /// Only a suggestion: nothing is marked unless the user presses it.</param>
    /// <param name="needsGoogle">The app closed itself at once for want of Google's services: another way of drawing does not help.</param>
    public void ShowCrashBanner(ManagedApp app, LaunchFailure? failure, bool suggestBroken = false, bool needsGoogle = false)
    {
        crashedApp = app;
        crash = (failure, suggestBroken, needsGoogle);
        CrashBannerTitle.Text = needsGoogle
            ? Strings.NeedsGoogleTitle(app.DisplayName)
            : failure is null
            ? Strings.ClosedNoWindowTitle(app.DisplayName)
            : Strings.CrashTitle(app.DisplayName);
        CrashRetryButton.Visibility = needsGoogle ? Visibility.Collapsed : Visibility.Visible;
        CrashBannerBody.Text = needsGoogle ? Strings.NeedsGoogleAdvice : (failure is null ? "" : Strings.CrashReason(failure.Text, failure.Code)) + (suggestBroken
            ? Strings.CrashAdviceMark
            : Strings.CrashAdvice);
        CrashMarkBrokenButton.Visibility = suggestBroken ? Visibility.Visible : Visibility.Collapsed;
        CrashBanner.Visibility = Visibility.Visible;
    }

    /// <summary>The user opens or ends an app that runs in the background.</summary>
    public event Action<ManagedApp>? BackgroundOpenRequested;
    public event Action<ManagedApp>? BackgroundCloseRequested;

    /// <summary>The badges of the apps that run, the dots of those with a notification, and the list of those in the background (without a window).</summary>
    public void ShowRunning(Func<string, bool> runs, IReadOnlySet<string> background, IReadOnlySet<string> notices)
    {
        foreach (var item in allItems)
        {
            item.IsRunning = runs(item.App.Id);
            item.InBackground = background.Contains(item.App.Id);
            item.HasNotice = notices.Contains(item.App.Id);
        }
        var listed = allItems.Where(x => x.InBackground).OrderBy(x => x.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToList();
        // The same apps keep their row, and with it the focus.
        if (BackgroundList.ItemsSource is not IEnumerable<AppCardItem> shown || !shown.SequenceEqual(listed)) BackgroundList.ItemsSource = listed;
        BackgroundStrip.Visibility = listed.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
    }

    /// <summary>For the smoke run: the apps in the list of what runs in the background.</summary>
    public string BackgroundText => BackgroundStrip.IsVisible ? string.Join(", ", BackgroundList.Items.OfType<AppCardItem>().Select(x => x.DisplayName)) : "";
    public FrameworkElement BackgroundStripElement => BackgroundStrip;

    private void BackgroundOpen_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is AppCardItem item) BackgroundOpenRequested?.Invoke(item.App);
    }

    private void BackgroundClose_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is AppCardItem item) BackgroundCloseRequested?.Invoke(item.App);
    }

    public void ClearCrashBanner()
    {
        crashedApp = null;
        CrashBanner.Visibility = Visibility.Collapsed;
    }

    /// <summary>The language changed: what was written here by code, again. The cards are drawn again with the library.</summary>
    public void ShowLanguage()
    {
        ShowArrangement();
        ChooseColumns(ActualWidth);
        if (crashedApp is { } crashed) ShowCrashBanner(crashed, crash.Failure, crash.SuggestBroken, crash.NeedsGoogle);
    }

    private void UpdateCounts()
    {
        var total = allItems.Count;
        var works = allItems.Count(x => x.Status == CompatibilityStatus.Works);
        var partial = allItems.Count(x => x.Status == CompatibilityStatus.Partial);
        var broken = allItems.Count(x => x.Status == CompatibilityStatus.Broken);
        var untested = allItems.Count(x => x.Status == CompatibilityStatus.NotTested);

        CountAllText.Text = $" ({total})";
        CountWorksText.Text = $" ({works})";
        CountPartialText.Text = $" ({partial})";
        CountBrokenText.Text = $" ({broken})";
        CountUntestedText.Text = $" ({untested})";
        foreach (var (chip, words, count) in new[] { (ChipAll, Strings.FilterAll, total), (ChipWorks, Strings.FilterWorks, works), (ChipPartial, Strings.FilterPartial, partial), (ChipBroken, Strings.FilterBroken, broken), (ChipUntested, Strings.FilterUntested, untested) })
            System.Windows.Automation.AutomationProperties.SetName(chip, Strings.FilterChipName(words, count));

        var hasApps = total > 0;
        SearchBox.IsEnabled = hasApps;
        FilterChipsPanel.IsEnabled = hasApps;
        ArrangePanel.IsEnabled = hasApps;
    }

    private void ApplyFilter()
    {
        var query = (SearchBox.Text ?? string.Empty).Trim();
        ClearSearchButton.Visibility = string.IsNullOrEmpty(query) ? Visibility.Collapsed : Visibility.Visible;

        if (allItems.Count == 0)
        {
            ShowApps([]);
            HomeDropZone.Visibility = Visibility.Collapsed;
            EmptySearchPanel.Visibility = Visibility.Collapsed;
            EmptyLibraryPanel.Visibility = Visibility.Visible;
            return;
        }

        EmptyLibraryPanel.Visibility = Visibility.Collapsed;
        HomeDropZone.Visibility = Visibility.Visible;

        IEnumerable<AppCardItem> filtered = allItems;
        if (activeFilter != StatusFilterKind.All)
        {
            var requiredStatus = activeFilter switch
            {
                StatusFilterKind.Works => CompatibilityStatus.Works,
                StatusFilterKind.Partial => CompatibilityStatus.Partial,
                StatusFilterKind.Broken => CompatibilityStatus.Broken,
                _ => CompatibilityStatus.NotTested
            };
            filtered = filtered.Where(x => x.Status == requiredStatus);
        }

        if (!string.IsNullOrEmpty(query))
        {
            filtered = filtered.Where(x =>
                x.DisplayName.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                x.Package.Contains(query, StringComparison.OrdinalIgnoreCase));
        }

        var list = AppOrder.Sort(filtered, sort, x => x.Facts);
        ShowApps(list);
        if (list.Count == 0)
        {
            EmptySearchTitle.Text = string.IsNullOrEmpty(query)
                ? Strings.NoAppsInFilter
                : Strings.NoAppsForQuery(query);
            EmptySearchSubtitle.Text = activeFilter == StatusFilterKind.All
                ? Strings.NoAppsForQueryText
                : Strings.FilterActive(FilterLabel(activeFilter));
            EmptySearchPanel.Visibility = Visibility.Visible;
        }
        else
        {
            EmptySearchPanel.Visibility = Visibility.Collapsed;
        }
    }

    private static string FilterLabel(StatusFilterKind kind) => kind switch
    {
        StatusFilterKind.Works => Strings.FilterWorks,
        StatusFilterKind.Partial => Strings.FilterPartial,
        StatusFilterKind.Broken => Strings.FilterBroken,
        StatusFilterKind.NotTested => Strings.FilterUntested,
        _ => Strings.FilterAll
    };

    private void OnViewSizeChanged(object sender, SizeChangedEventArgs e)
    {
        var width = e.NewSize.Width;
        ChooseColumns(width);
        // Without the page's margins and the scroll bar.
        IconColumns = IconGrid.Columns(width - 66, 124);
    }

    /// <summary>As many cards beside each other as have room for their words, up to three.</summary>
    private void ChooseColumns(double width)
    {
        if (width <= 0) return;
        if (cardLanguage != UiLanguages.Current) (cardLanguage, cardWidth) = (UiLanguages.Current, NeededCardWidth());
        // The page's margins and the scroll bar, without the margin outside the first and the last card.
        var next = Math.Clamp((int)((width - 51) / cardWidth), 1, 3);
        if (GridColumns != next) GridColumns = next;
    }

    private UiLanguage? cardLanguage;
    private double cardWidth;

    /// <summary>What a card takes with the longest mark and with its buttons, in the language of now: the same parts as in the
    /// card's template, measured.</summary>
    private double NeededCardWidth()
    {
        // The font comes from the window, so the parts are measured inside a panel that has it.
        var panel = new Canvas();
        TextElement.SetFontFamily(panel, FontFamily);
        double Width(FrameworkElement part)
        {
            panel.Children.Add(part);
            part.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            return part.DesiredSize.Width;
        }
        Style Named(string key) => (Style)FindResource(key);
        StackPanel Row(double before, UIElement last) => new() { Orientation = Orientation.Horizontal, Children = { new Border { Width = before }, last } };

        var marks = new[] { StatusPillKind.Works, StatusPillKind.Partial, StatusPillKind.Broken, StatusPillKind.NotTested }.Max(x => Width(new StatusPill { Kind = x }));
        // The icon and its margin; the arrow of the mark's menu; the margin after it.
        var top = 60 + marks + 19 + 6;
        var buttons = Width(new Button { Style = Named("PrimarySmallButtonStyle"), Content = Strings.Open })
            + Width(new ToggleButton { Style = Named("CardPinToggleStyle"), Content = new Border { Width = 15 } }) + 4
            + Width(new Button { Style = Named("CardActionButtonStyle"), Content = Row(19, new TextBlock { Text = Strings.ReportShort, FontSize = 12.5, FontWeight = FontWeights.SemiBold }) }) + 4
            + Width(new Button { Style = Named("CardActionButtonStyle"), Content = new Border { Width = 16 } });
        // The card's padding, border and margin.
        return Math.Ceiling(Math.Max(top, buttons)) + 24 + 2 + 14;
    }

    private void SearchBox_TextChanged(object sender, TextChangedEventArgs e) => ApplyFilter();

    private void ClearSearchButton_Click(object sender, RoutedEventArgs e)
    {
        SearchBox.Text = string.Empty;
        SearchBox.Focus();
    }

    private void FilterChip_Checked(object sender, RoutedEventArgs e)
    {
        if (!IsLoaded) return;
        activeFilter = sender == ChipWorks ? StatusFilterKind.Works
            : sender == ChipPartial ? StatusFilterKind.Partial
            : sender == ChipBroken ? StatusFilterKind.Broken
            : sender == ChipUntested ? StatusFilterKind.NotTested
            : StatusFilterKind.All;
        ApplyFilter();
    }

    private void ClearFiltersButton_Click(object sender, RoutedEventArgs e)
    {
        SearchBox.Text = string.Empty;
        activeFilter = StatusFilterKind.All;
        ChipAll.IsChecked = true;
        ApplyFilter();
    }

    private void InstallApkButton_Click(object sender, RoutedEventArgs e) => InstallRequested?.Invoke();

    private void OpenFirstRunGuide_Click(object sender, RoutedEventArgs e) => OpenFirstRunGuideRequested?.Invoke();

    private void ConfigureEngineButton_Click(object sender, RoutedEventArgs e) => ConfigureEngineRequested?.Invoke();

    private void LaunchButton_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is ManagedApp app) LaunchRequested?.Invoke(app);
    }

    private void DetailsButton_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is ManagedApp app) DetailsRequested?.Invoke(app);
    }

    private void ReportButton_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is ManagedApp app) ReportRequested?.Invoke(app);
    }

    private void PinToggle_Click(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is AppCardItem item)
        {
            var nextPinned = !item.IsPinned;
            item.IsPinned = nextPinned;
            PinToggled?.Invoke(item.App, nextPinned);
            ApplyFilter();
        }
    }

    private void MoreButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button button && button.ContextMenu is ContextMenu menu)
        {
            menu.PlacementTarget = button;
            menu.Placement = PlacementMode.Bottom;
            menu.Tag = button.Tag;
            menu.IsOpen = true;
        }
    }

    private void MoreUpdateMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) UpdateRequested?.Invoke(app);
    }

    private void MoreDetailsMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) DetailsRequested?.Invoke(app);
    }

    private void MoreCopyFilesMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) CopyFilesRequested?.Invoke(app);
    }

    private void MoreOpenFilesMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) OpenFilesRequested?.Invoke(app);
    }

    private void MoreClearCacheMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) ClearCacheRequested?.Invoke(app);
    }

    private void MoreClearDataMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) ClearDataRequested?.Invoke(app);
    }

    private void MoreRemoveMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) RemoveRequested?.Invoke(app);
    }

    private static ManagedApp? GetContextApp(object sender)
    {
        if (sender is MenuItem item && item.Parent is ContextMenu menu)
        {
            return menu.Tag as ManagedApp;
        }
        return null;
    }

    private void CrashReportButton_Click(object sender, RoutedEventArgs e)
    {
        if (crashedApp is not null) CrashReportRequested?.Invoke(crashedApp);
    }

    private void CrashRetrySoftwareButton_Click(object sender, RoutedEventArgs e)
    {
        if (crashedApp is not null) RetryWithSoftwareRenderingRequested?.Invoke(crashedApp);
    }

    private void CrashDismissButton_Click(object sender, RoutedEventArgs e) => ClearCrashBanner();

    private void CrashMarkBrokenButton_Click(object sender, RoutedEventArgs e)
    {
        if (crashedApp is not null) MarkRequested?.Invoke(crashedApp, AppMark.Broken);
        ClearCrashBanner();
    }

    /// <summary>The mark menu of one card: the three marks (the current one checked), clear, and
    /// sending the mark when marks are not sent by themselves.</summary>
    private void MarkButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: AppCardItem item } button) return;
        var menu = new ContextMenu { Style = (Style)FindResource("AppContextMenuStyle"), PlacementTarget = button, Placement = PlacementMode.Bottom };
        AddMarks(menu, item, amongOthers: false);
        button.ContextMenu = menu;
        menu.IsOpen = true;
    }

    /// <param name="amongOthers">The menu has other actions too: each mark says that it is one.</param>
    private void AddMarks(ContextMenu menu, AppCardItem item, bool amongOthers)
    {
        foreach (var mark in new[] { AppMark.Works, AppMark.Partial, AppMark.Broken })
        {
            var current = item.UserMark == mark;
            var label = CompatibilityText.MarkLabel(mark);
            var text = amongOthers ? Strings.MarkMenu(label) : label;
            var entry = MenuEntry(text, mark switch
            {
                AppMark.Works => "IconStatusWorks",
                AppMark.Partial => "IconStatusPartial",
                _ => "IconStatusBroken"
            }, current);
            var name = amongOthers ? text : Strings.MarkAsNamed(item.DisplayName, label);
            System.Windows.Automation.AutomationProperties.SetName(entry, current ? Strings.NamedCurrentMark(name) : name);
            entry.Click += (_, _) => MarkRequested?.Invoke(item.App, mark);
            menu.Items.Add(entry);
        }
        var clear = MenuEntry(Strings.ClearMark, "IconClose", false);
        clear.IsEnabled = item.UserMark is not null;
        System.Windows.Automation.AutomationProperties.SetName(clear, Strings.ClearMarkNamed(item.DisplayName));
        clear.Click += (_, _) => MarkRequested?.Invoke(item.App, null);
        menu.Items.Add(clear);
        if (item.UserMark is not null && !MarksSentAlone)
        {
            var report = MenuEntry(Strings.SendWorksMenu, "IconUploadTray", false);
            System.Windows.Automation.AutomationProperties.SetName(report, Strings.SendWorksNamed(item.DisplayName));
            report.Click += (_, _) => WorksReportRequested?.Invoke(item.App);
            menu.Items.Add(report);
        }
    }

    private MenuItem MenuEntry(string text, string icon, bool current)
    {
        var item = new MenuItem { Style = (Style)FindResource("AppMenuItemStyle") };
        var row = new StackPanel { Orientation = Orientation.Horizontal };
        Path Glyph(string key) => new()
        {
            Data = (Geometry)FindResource(key), Width = 24, Height = 24, StrokeThickness = 2,
            StrokeStartLineCap = PenLineCap.Round, StrokeEndLineCap = PenLineCap.Round, StrokeLineJoin = PenLineJoin.Round
        };
        Viewbox Box(Path path, double size) => new() { Width = size, Height = size, Margin = new Thickness(0, 0, 8, 0), FlowDirection = FlowDirection.LeftToRight, Child = path };
        var glyph = Glyph(icon);
        glyph.SetBinding(Shape.StrokeProperty, new System.Windows.Data.Binding(nameof(MenuItem.Foreground)) { Source = item });
        row.Children.Add(Box(glyph, 15));
        row.Children.Add(new TextBlock { Text = text, VerticalAlignment = VerticalAlignment.Center });
        if (current)
        {
            var check = Glyph("IconCheck");
            check.SetBinding(Shape.StrokeProperty, new System.Windows.Data.Binding(nameof(MenuItem.Foreground)) { Source = item });
            var box = Box(check, 13);
            box.Margin = new Thickness(10, 0, 0, 0);
            row.Children.Add(box);
            row.Children.Add(new TextBlock { Text = " " + Strings.MenuCurrent, VerticalAlignment = VerticalAlignment.Center, FontWeight = FontWeights.Normal });
        }
        item.Header = row;
        return item;
    }

    private void DropZone_DragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private void DropZone_Drop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is string[] files && files.Length == 1)
        {
            e.Handled = true;
            ApkFileDropped?.Invoke(files[0]);
        }
    }
}
