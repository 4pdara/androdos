using System.ComponentModel;
using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Views;

public enum StoreAction { Install, Update, Open }

/// <summary>One app in the store, as its card shows it.</summary>
public sealed class StoreCard(StoreApp app, ManagedApp? installed, CompatEntry? tested, bool testedThisVersion) : INotifyPropertyChanged
{
    private ImageSource? icon;
    private string? job;
    public event PropertyChangedEventHandler? PropertyChanged;

    public StoreApp App => app;
    public ManagedApp? Installed => installed;
    public string Name => app.ShownName;
    public string Package => app.Package;
    public string Summary => app.ShownSummary;
    public string Version => app.Version;
    public string Size => FormatHelper.FormatBytes(app.Bytes);
    public string SourceName => StoreSource.Of(app).Name;
    public string SourceText => " • " + SourceName;
    public string AuthorLine => string.Join(" • ", new[] { app.Author, app.License }.Where(x => x.Length > 0));
    public string MonogramLetter => StringInfo.GetNextTextElement(app.ShownName).ToUpperInvariant();
    public int PaletteIndex => app.Package.Sum(c => c) % 6;

    /// <summary>The list tests exact versions: a newer one says so instead of claiming it was tested.</summary>
    public StatusPillKind PillKind => !testedThisVersion ? tested is null ? StatusPillKind.NotTested : StatusPillKind.Info
        : tested!.Status == CompatStatus.Works ? StatusPillKind.Works : StatusPillKind.Partial;
    public string PillText => !testedThisVersion ? tested is null ? Strings.StatusUntested : Strings.PillOlderTested
        : tested!.Status == CompatStatus.Works ? Strings.StatusTestedWorks : Strings.StatusPartial;

    public StoreAction Action => installed is null ? StoreAction.Install : app.VersionCode > installed.Identity.VersionCode && app.Signer == installed.Identity.Signers ? StoreAction.Update : StoreAction.Open;
    public bool IsInstalled => installed is not null;
    public string InstalledText => Action == StoreAction.Update ? Strings.PillUpdate : Strings.PillInstalled;
    /// <summary>What is being done with this app now ("ממתין בתור", "מוריד… 24%"), or null: its button does something.</summary>
    public string? Job
    {
        get => job;
        set
        {
            if (job == value) return;
            job = value;
            foreach (var name in new[] { nameof(Job), nameof(IsIdle), nameof(ActionText), nameof(ActionName) }) PropertyChanged?.Invoke(this, new(name));
        }
    }
    public bool IsIdle => job is null;
    /// <summary>The card of an app outside the store's list: the test of exactly this version, else of another one.</summary>
    public static StoreCard Of(StoreApp app, ManagedApp? installed, CompatList? list)
    {
        var exact = list?.Match(app.Identity);
        return new(app, installed, exact ?? list?.Entries.Where(x => x.Package == app.Package && x.Signer == app.Signer).OrderByDescending(x => x.Updated, StringComparer.Ordinal).FirstOrDefault(), exact is not null);
    }
    public string ActionText => job ?? Action switch { StoreAction.Install => Strings.ButtonInstall, StoreAction.Update => Strings.ButtonUpdate, _ => Strings.Open };
    public string ActionName => $"{ActionText}: {app.ShownName}";
    /// <summary>What the card shows besides the name, for a screen reader that stands on its button.</summary>
    public string Details => string.Join(", ", new[] { PillText, IsInstalled ? InstalledText : "", Summary, AuthorLine, Strings.VersionNamed(Version), Size, SourceName }.Where(x => x.Length > 0));
    public override string ToString() => Name;
    public string ActionId => "Store-" + app.Package;

    public bool HasIcon => icon is not null;
    public ImageSource? Icon
    {
        get => icon;
        set
        {
            icon = value;
            PropertyChanged?.Invoke(this, new(nameof(Icon)));
            PropertyChanged?.Invoke(this, new(nameof(HasIcon)));
        }
    }
}

/// <summary>The store page. It shows what it is given and asks the window for everything else.</summary>
public partial class StoreView : UserControl
{
    private const int PageSize = 60;
    public static readonly DependencyProperty GridColumnsProperty = DependencyProperty.Register(nameof(GridColumns), typeof(int), typeof(StoreView), new PropertyMetadata(3));
    private readonly DispatcherTimer searching = new() { Interval = TimeSpan.FromMilliseconds(250) };
    private StoreCatalog? catalog;
    private IReadOnlyList<ManagedApp> library = [];
    private CompatList? tested;
    private readonly Dictionary<string, string> jobs = new(StringComparer.Ordinal);
    private int shown = PageSize;

    public StoreView()
    {
        InitializeComponent();
        searching.Tick += (_, _) => { searching.Stop(); Search(); };
    }

    public int GridColumns { get => (int)GetValue(GridColumnsProperty); set => SetValue(GridColumnsProperty, value); }
    public event Action? RefreshRequested;
    public event Action<StoreCard>? ActionRequested;
    /// <summary>Every app that has an update.</summary>
    public event Action? UpdateAllRequested;
    public event Action<IReadOnlyList<StoreCard>>? IconsWanted;
    /// <summary>A site was chosen for the typed words (none: its home page).</summary>
    public event Action<SiteRecord, string>? SiteRequested;
    public int RenderedCards => Cards.Items.Count;
    public bool UpdateAllRendered => UpdateAllButton.IsVisible;
    public bool WelcomeRendered => WelcomePanel.IsVisible && StartStoreButton.IsVisible;

    /// <param name="translates">The ARM code the engine runs; apps that have no other, and need more, are not offered.</param>
    public void Bind(StoreCatalog? next, IReadOnlyList<ManagedApp> apps, CompatList? compatibility, ArmCode translates = ArmCode.None)
    {
        if (next is not null) next = next with { Apps = [.. next.Apps.Where(x => x.Arm <= translates)] };
        if (next is not null) next = next with { Apps = StoreService.OnePerApp(next.Apps, apps, compatibility) };
        (catalog, library, tested) = (next, apps, compatibility);
        WelcomePanel.Visibility = next is null ? Visibility.Visible : Visibility.Collapsed;
        CatalogPanel.Visibility = Filters.Visibility = next is null ? Visibility.Collapsed : Visibility.Visible;
        if (next is not null) Render();
        Dispatcher.InvokeAsync(PlaceHead, DispatcherPriority.Loaded);
    }

    /// <summary>The store is fetching something: its list is not asked for again meanwhile (the main window shows how far it is).</summary>
    public void SetBusy(bool busy) => StartStoreButton.IsEnabled = RefreshButton.IsEnabled = !busy;

    /// <summary>A message about the list itself, under it (null: none).</summary>
    public void ShowStatus(string? text)
    {
        StatusText.Text = text ?? "";
        StatusStrip.Visibility = string.IsNullOrEmpty(text) ? Visibility.Collapsed : Visibility.Visible;
    }

    /// <summary>What an app's own button says while it waits, downloads and is installed (null: nothing).</summary>
    public void SetJob(string package, string? text)
    {
        if (text is null) jobs.Remove(package); else jobs[package] = text;
        foreach (var card in Cards.Items.OfType<StoreCard>().Where(x => x.Package == package)) card.Job = text;
        if (catalog is not null) ShowWaitingUpdates(StoreService.Updates(catalog, library).Select(x => x.Offered.Package));
    }

    /// <summary>Nothing is left to ask for when all of them wait, download or are installed already.</summary>
    private void ShowWaitingUpdates(IEnumerable<string> packages) => UpdateAllButton.IsEnabled = packages.Any(x => !jobs.ContainsKey(x));

    public string? JobOf(string package) => jobs.GetValueOrDefault(package);

    /// <summary>Whether the search box can be seen now, wherever the list is scrolled.</summary>
    public bool SearchInSight => SearchBox.IsVisible && SearchBox.TranslatePoint(new Point(), this).Y is var top && top >= 0 && top + SearchBox.ActualHeight <= ActualHeight;

    public void ScrollTo(double part) => Scroller.ScrollToVerticalOffset(Scroller.ScrollableHeight * part);

    /// <summary>Another list: from its beginning.</summary>
    private void Search()
    {
        shown = PageSize;
        Render();
        Scroller.ScrollToTop();
    }

    /// <summary>The title, the search and the filters stay above the list while it is scrolled. In a low window, or with
    /// enlarged text, they would leave the list no room: there they scroll with it.</summary>
    private void PlaceHead()
    {
        var pinned = HeadPlace.Child == Head;
        var stay = catalog is not null && Head.ActualHeight > 0 && Head.ActualHeight <= ActualHeight * (pinned ? 0.45 : 0.4);
        if (stay == pinned) return;
        var focused = Head.IsKeyboardFocusWithin ? System.Windows.Input.Keyboard.FocusedElement : null;
        if (stay) { ScrolledPage.Children.Remove(Head); HeadPlace.Child = Head; }
        else { HeadPlace.Child = null; ScrolledPage.Children.Insert(0, Head); }
        HeadPlace.Visibility = stay ? Visibility.Visible : Visibility.Collapsed;
        ScrolledPage.Margin = new Thickness(24, stay ? 14 : 20, 24, 24);
        focused?.Focus();
    }

    /// <summary>The switch and the sources share a line only while the words of both fit in it; with a large text of Windows they do not.</summary>
    private void SourceRow_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        double Whole(TextBlock text)
        {
            var one = new TextBlock { Text = text.Text, FontFamily = text.FontFamily, FontSize = text.FontSize, FontWeight = text.FontWeight };
            one.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            return one.DesiredSize.Width + 10;
        }
        var under = TestedOnlySwitch.DesiredSize.Width + Whole(TestedOnlyText) + Whole(SourceText) + RefreshButton.DesiredSize.Width + 16 > SourceRow.ActualWidth;
        if (Grid.GetRow(SourcePart) == (under ? 1 : 0)) return;
        Grid.SetRow(SourcePart, under ? 1 : 0);
        Grid.SetColumn(SourcePart, under ? 0 : 2);
        Grid.SetColumnSpan(SourcePart, under ? 3 : 1);
        SourcePart.HorizontalAlignment = under ? HorizontalAlignment.Left : HorizontalAlignment.Stretch;
        SourcePart.Margin = new Thickness(0, under ? 10 : 0, 0, 0);
    }

    private void Head_SizeChanged(object sender, SizeChangedEventArgs e) => Dispatcher.InvokeAsync(PlaceHead, DispatcherPriority.Loaded);

    private void Render()
    {
        if (catalog is null) return;
        var words = SearchBox.Text.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        StoreGroup? group = new[] { GroupAll, GroupCommunication, GroupTools, GroupMedia, GroupNavigation, GroupGames }
            .Where(x => x.IsChecked == true).Select(x => Enum.TryParse<StoreGroup>(x.Tag as string, out var value) ? value : (StoreGroup?)null).FirstOrDefault();
        var installed = library.GroupBy(x => x.Identity.Package).ToDictionary(x => x.Key, x => x.First(), StringComparer.Ordinal);
        var known = (tested?.Entries ?? []).GroupBy(x => (x.Package, x.Signer)).ToDictionary(x => x.Key, x => x.OrderByDescending(e => e.Updated, StringComparer.Ordinal).First());
        var onlyTested = TestedOnlySwitch.IsChecked == true;
        var compare = CultureInfo.InvariantCulture.CompareInfo;
        bool Has(string text, string word) => compare.IndexOf(text, word, CompareOptions.IgnoreCase | CompareOptions.IgnoreNonSpace) >= 0;
        var found = catalog.Apps
            .Where(x => (group is null || x.Group == group) && (!onlyTested || known.ContainsKey((x.Package, x.Signer)))
                && words.All(w => Has(x.ShownName, w) || Has(x.Name, w) || x.EnglishName is { } english && Has(english, w) || Has(x.Author, w) || Has(x.Package, w) || Has(x.ShownSummary, w)))
            .Select(x => (App: x, Exact: tested?.Match(x.Identity)))
            .OrderByDescending(x => words.Length > 0 && Has(x.App.ShownName, words[0]))
            .ThenByDescending(x => installed.TryGetValue(x.App.Package, out var own) && own.Identity.Signers == x.App.Signer && x.App.VersionCode > own.Identity.VersionCode)
            .ThenByDescending(x => x.Exact is not null).ThenByDescending(x => x.App.Updated, StringComparer.Ordinal).ThenBy(x => x.App.ShownName, StringComparer.CurrentCultureIgnoreCase)
            .ToList();
        var cards = found.Take(shown).Select(x => new StoreCard(x.App, installed.GetValueOrDefault(x.App.Package),
            x.Exact ?? known.GetValueOrDefault((x.App.Package, x.App.Signer)), x.Exact is not null) { Job = JobOf(x.App.Package) }).ToList();
        Cards.ItemsSource = cards;
        ResultsTitle.Text = found.Count == 0 ? "" : words.Length == 0 && group is null && onlyTested ? Strings.StoreRecommended(found.Count) : Strings.StoreAppCount(found.Count);
        EmptyText.Visibility = found.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        Cards.Visibility = found.Count == 0 ? Visibility.Collapsed : Visibility.Visible;  // an empty list is nothing to a screen reader
        EmptyText.Text = onlyTested ? Strings.StoreNoneTested : Strings.StoreNone;
        MoreButton.Visibility = found.Count > shown ? Visibility.Visible : Visibility.Collapsed;
        var updates = StoreService.Updates(catalog, library);
        UpdatesPanel.Visibility = updates.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        // One app has its own button, in its card, which comes first.
        UpdateAllButton.Visibility = updates.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        ShowWaitingUpdates(updates.Select(x => x.Offered.Package));
        UpdatesTitle.Text = Strings.StoreUpdatesTitle(updates.Count);
        UpdatesText.Text = string.Join("\n", updates.Select(x => Strings.StoreUpdateLine(x.Offered.ShownName, x.Installed.Identity.VersionName, x.Offered.Version)));
        SourceText.Text = Strings.StoreSourceLine(string.Join(", ", StoreSource.All.Except(catalog.Missing).Select(x => x.Name)), FormatHelper.FormatDate(catalog.Fetched));
        ShowSites(string.Join(' ', words), found.Count == 0);
        IconsWanted?.Invoke(cards);
    }

    /// <summary>The sites in the row after the results.</summary>
    public IReadOnlyList<SiteRecord> Sites { get; set; } = SiteRecord.Shown;

    /// <summary>One row after the results. It stands out only when nothing was found.</summary>
    private void ShowSites(string words, bool nothingFound)
    {
        SitesRow.Visibility = Sites.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        if (Sites.Count == 0) return;
        SitesText.Text = words.Length > 0 ? Strings.SitesSearch(words.Length > 60 ? words[..(char.IsHighSurrogate(words[59]) ? 59 : 60)] + "…" : words) : Strings.SitesMore;
        SitesNote.Text = Strings.SitesNote + (Sites.Count > 1 ? " " + Strings.SitesSecond(Sites[^1].Name, Sites[0].Name) : "");
        if (nothingFound) SitesRow.SetResourceReference(StyleProperty, "CardBorderStyle"); else SitesRow.ClearValue(StyleProperty);
        // The same buttons for every search, so the focus stays on them.
        if (!SiteButtons.Children.OfType<Button>().Select(x => x.Tag).SequenceEqual(Sites))
        {
            SiteButtons.Children.Clear();
            foreach (var site in Sites)
            {
                var button = new Button { Content = site.Name, Tag = site, Margin = new Thickness(0, 0, 8, 8) };
                System.Windows.Automation.AutomationProperties.SetAutomationId(button, "Site-" + site.Id);
                button.Click += (_, _) => SiteRequested?.Invoke(site, SearchBox.Text);
                SiteButtons.Children.Add(button);
            }
        }
        foreach (var button in SiteButtons.Children.OfType<Button>())
        {
            var name = ((SiteRecord)button.Tag).Name;
            button.SetResourceReference(StyleProperty, nothingFound && button == SiteButtons.Children[0] ? "PrimarySmallButtonStyle" : "SecondarySmallButtonStyle");
            System.Windows.Automation.AutomationProperties.SetName(button, words.Length > 0 ? Strings.SiteSearchName(words, name) : Strings.SiteOpenName(name));
        }
    }

    public Button? SiteButton(SiteRecord site) => SiteButtons.Children.OfType<Button>().FirstOrDefault(x => Equals(x.Tag, site));

    /// <summary>A decoded, frozen icon from a checked file, or null when it is not a usable picture.</summary>
    public static ImageSource? LoadIcon(string file)
    {
        try
        {
            var image = new BitmapImage();
            image.BeginInit();
            image.CacheOption = BitmapCacheOption.OnLoad;
            image.DecodePixelWidth = 96;
            image.UriSource = new Uri(file);
            image.EndInit();
            image.Freeze();
            return image;
        }
        catch (Exception e) when (e is NotSupportedException or System.IO.IOException or ArgumentException or InvalidOperationException or System.Runtime.InteropServices.COMException) { return null; }
    }

    private void OnViewSizeChanged(object sender, SizeChangedEventArgs e)
    {
        GridColumns = ActualWidth < 560 ? 1 : ActualWidth < 860 ? 2 : 3;
        Dispatcher.InvokeAsync(PlaceHead, DispatcherPriority.Loaded);
    }

    private void Search_TextChanged(object sender, TextChangedEventArgs e) { searching.Stop(); searching.Start(); }
    private void Group_Checked(object sender, RoutedEventArgs e) { if (IsInitialized) Search(); }
    private void Tested_Changed(object sender, RoutedEventArgs e) { if (IsInitialized) Search(); }
    private void More_Click(object sender, RoutedEventArgs e)
    {
        var next = Cards.Items.Count;
        shown += PageSize;
        Render();
        // On to the first of the new apps, not back to the top of the list.
        Cards.UpdateLayout();
        if (next < Cards.Items.Count && FocusKeeper.First(Cards.ItemContainerGenerator.ContainerFromIndex(next)) is { } first) first.Focus();
    }
    private void Refresh_Click(object sender, RoutedEventArgs e) => RefreshRequested?.Invoke();
    private void UpdateAll_Click(object sender, RoutedEventArgs e) => UpdateAllRequested?.Invoke();
    private void Action_Click(object sender, RoutedEventArgs e) { if (sender is Button { Tag: StoreCard card }) ActionRequested?.Invoke(card); }
}
