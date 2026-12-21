using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using AndroDos.Core;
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

    public AppsView()
    {
        InitializeComponent();
    }

    public int GridColumns
    {
        get => (int)GetValue(GridColumnsProperty);
        set => SetValue(GridColumnsProperty, value);
    }

    public int DisplayedAppCount => AppsItemsControl.Items.Count;

    public event Action? InstallRequested;
    public event Action<string>? ApkFileDropped;
    public event Action<ManagedApp>? LaunchRequested;
    public event Action<ManagedApp>? DetailsRequested;
    public event Action<ManagedApp>? ReportRequested;
    public event Action<ManagedApp>? RemoveRequested;
    public event Action<ManagedApp, bool>? PinToggled;
    public event Action? ConfigureEngineRequested;
    public event Action? OpenFirstRunGuideRequested;
    public event Action<ManagedApp>? RetryWithSoftwareRenderingRequested;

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
        EngineNotConfiguredBanner.Visibility = engineConfigured ? Visibility.Collapsed : Visibility.Visible;
        UpdateCounts();
        ApplyFilter();
    }

    public void ShowCrashBanner(ManagedApp app, int exitCode)
    {
        crashedApp = app;
        CrashBannerTitle.Text = $"האפליקציה \"{app.DisplayName}\" נסגרה באופן לא צפוי (קוד יציאה: {exitCode})";
        CrashBanner.Visibility = Visibility.Visible;
    }

    public void ClearCrashBanner()
    {
        crashedApp = null;
        CrashBanner.Visibility = Visibility.Collapsed;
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

        var hasApps = total > 0;
        SearchBox.IsEnabled = hasApps;
        FilterChipsPanel.IsEnabled = hasApps;
    }

    private void ApplyFilter()
    {
        var query = (SearchBox.Text ?? string.Empty).Trim();
        ClearSearchButton.Visibility = string.IsNullOrEmpty(query) ? Visibility.Collapsed : Visibility.Visible;

        if (allItems.Count == 0)
        {
            AppsItemsControl.ItemsSource = null;
            AppsItemsControl.Visibility = Visibility.Collapsed;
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

        var list = filtered
            .OrderByDescending(x => x.IsPinned)
            .ThenBy(x => x.DisplayName, StringComparer.CurrentCultureIgnoreCase)
            .ToList();

        AppsItemsControl.ItemsSource = list;
        if (list.Count == 0)
        {
            AppsItemsControl.Visibility = Visibility.Collapsed;
            EmptySearchTitle.Text = string.IsNullOrEmpty(query)
                ? "אין אפליקציות במצב התאימות שנבחר"
                : $"לא נמצאו אפליקציות התואמות ל־\"{query}\"";
            EmptySearchSubtitle.Text = activeFilter == StatusFilterKind.All
                ? "אפשר לנקות את שדה החיפוש כדי להציג את כל האפליקציות."
                : $"סינון פעיל: \"{FilterLabel(activeFilter)}\". אפשר לנקות את החיפוש והסינון כדי להציג את כל האפליקציות.";
            EmptySearchPanel.Visibility = Visibility.Visible;
        }
        else
        {
            EmptySearchPanel.Visibility = Visibility.Collapsed;
            AppsItemsControl.Visibility = Visibility.Visible;
        }
    }

    private static string FilterLabel(StatusFilterKind kind) => kind switch
    {
        StatusFilterKind.Works => "עובד",
        StatusFilterKind.Partial => "חלקי",
        StatusFilterKind.Broken => "לא עובד",
        StatusFilterKind.NotTested => "לא נבדק עדיין",
        _ => "הכל"
    };

    private void OnViewSizeChanged(object sender, SizeChangedEventArgs e)
    {
        var width = e.NewSize.Width;
        var nextColumns = width >= 760 ? 3 : width >= 500 ? 2 : 1;
        if (GridColumns != nextColumns) GridColumns = nextColumns;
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

    private void MoreDetailsMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (GetContextApp(sender) is ManagedApp app) DetailsRequested?.Invoke(app);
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
        if (crashedApp is not null) ReportRequested?.Invoke(crashedApp);
    }

    private void CrashRetrySoftwareButton_Click(object sender, RoutedEventArgs e)
    {
        if (crashedApp is not null) RetryWithSoftwareRenderingRequested?.Invoke(crashedApp);
    }

    private void CrashDismissButton_Click(object sender, RoutedEventArgs e) => ClearCrashBanner();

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
