using System.ComponentModel;
using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using AndroDos.Core;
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
    public string Name => app.Name;
    public string Package => app.Package;
    public string Summary => app.Summary;
    public string Version => app.Version;
    public string Size => FormatHelper.FormatBytes(app.Bytes);
    public string AuthorLine => string.Join(" • ", new[] { app.Author, app.License }.Where(x => x.Length > 0));
    public string MonogramLetter => StringInfo.GetNextTextElement(app.Name).ToUpperInvariant();
    public int PaletteIndex => app.Package.Sum(c => c) % 6;

    /// <summary>The list tests exact versions: a newer one says so instead of claiming it was tested.</summary>
    public StatusPillKind PillKind => !testedThisVersion ? tested is null ? StatusPillKind.NotTested : StatusPillKind.Info
        : tested!.Status == CompatStatus.Works ? StatusPillKind.Works : StatusPillKind.Partial;
    public string PillText => !testedThisVersion ? tested is null ? "לא נבדק עדיין" : "גרסה קודמת נבדקה"
        : tested!.Status == CompatStatus.Works ? "נבדק ועובד" : "עובד חלקית";

    public StoreAction Action => installed is null ? StoreAction.Install : app.VersionCode > installed.Identity.VersionCode && app.Signer == installed.Identity.Signers ? StoreAction.Update : StoreAction.Open;
    public bool IsInstalled => installed is not null;
    public string InstalledText => Action == StoreAction.Update ? "עדכון זמין" : "מותקן";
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
    public string ActionText => job ?? Action switch { StoreAction.Install => "התקנה", StoreAction.Update => "עדכון", _ => "פתח" };
    public string ActionName => $"{ActionText}: {app.Name}";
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
        searching.Tick += (_, _) => { searching.Stop(); shown = PageSize; Render(); };
    }

    public int GridColumns { get => (int)GetValue(GridColumnsProperty); set => SetValue(GridColumnsProperty, value); }
    public event Action? RefreshRequested;
    public event Action<StoreCard>? ActionRequested;
    public event Action<IReadOnlyList<StoreCard>>? IconsWanted;
    public event Action? CancelRequested;
    public int RenderedCards => Cards.Items.Count;
    public bool WelcomeRendered => WelcomePanel.IsVisible && StartStoreButton.IsVisible;

    public void Bind(StoreCatalog? next, IReadOnlyList<ManagedApp> apps, CompatList? compatibility)
    {
        (catalog, library, tested) = (next, apps, compatibility);
        WelcomePanel.Visibility = next is null ? Visibility.Visible : Visibility.Collapsed;
        CatalogPanel.Visibility = next is null ? Visibility.Collapsed : Visibility.Visible;
        if (next is not null) Render();
    }

    public void ShowProgress(string text, double part, bool canCancel = false)
    {
        ProgressPanel.Visibility = Visibility.Visible;
        Progress.Value = part;
        CancelButton.Visibility = canCancel ? Visibility.Visible : Visibility.Collapsed;
        ShowStatus(text);
        StartStoreButton.IsEnabled = RefreshButton.IsEnabled = false;
    }

    public void EndProgress(string? text = null)
    {
        ProgressPanel.Visibility = CancelButton.Visibility = Visibility.Collapsed;
        StartStoreButton.IsEnabled = RefreshButton.IsEnabled = true;
        ShowStatus(text);
    }

    /// <summary>What an app's own button says while it waits, downloads and is installed (null: nothing).</summary>
    public void SetJob(string package, string? text)
    {
        if (text is null) jobs.Remove(package); else jobs[package] = text;
        foreach (var card in Cards.Items.OfType<StoreCard>().Where(x => x.Package == package)) card.Job = text;
    }

    public string? JobOf(string package) => jobs.GetValueOrDefault(package);

    /// <summary>The status strip is inside the page's visible area, wherever the list is scrolled.</summary>
    public bool StatusInSight => StatusStrip.IsVisible && StatusStrip.ActualHeight > 0
        && StatusStrip.TransformToAncestor(this).TransformBounds(new Rect(StatusStrip.RenderSize)) is var area && area.Top >= 0 && area.Bottom <= ActualHeight + 0.5;

    public void ScrollTo(double part) => Scroller.ScrollToVerticalOffset(Scroller.ScrollableHeight * part);

    private void ShowStatus(string? text)
    {
        StatusText.Text = text ?? "";
        StatusStrip.Visibility = string.IsNullOrEmpty(text) ? Visibility.Collapsed : Visibility.Visible;
    }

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
                && words.All(w => Has(x.Name, w) || Has(x.Author, w) || Has(x.Package, w) || Has(x.Summary, w)))
            .Select(x => (App: x, Exact: tested?.Match(x.Identity)))
            .OrderByDescending(x => words.Length > 0 && Has(x.App.Name, words[0]))
            .ThenByDescending(x => installed.TryGetValue(x.App.Package, out var own) && own.Identity.Signers == x.App.Signer && x.App.VersionCode > own.Identity.VersionCode)
            .ThenByDescending(x => x.Exact is not null).ThenByDescending(x => x.App.Updated, StringComparer.Ordinal).ThenBy(x => x.App.Name, StringComparer.CurrentCultureIgnoreCase)
            .ToList();
        var cards = found.Take(shown).Select(x => new StoreCard(x.App, installed.GetValueOrDefault(x.App.Package),
            x.Exact ?? known.GetValueOrDefault((x.App.Package, x.App.Signer)), x.Exact is not null) { Job = JobOf(x.App.Package) }).ToList();
        Cards.ItemsSource = cards;
        ResultsTitle.Text = found.Count == 0 ? "" : words.Length == 0 && group is null && onlyTested ? $"מומלצות ({found.Count})" : $"{found.Count:N0} אפליקציות";
        EmptyText.Visibility = found.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        EmptyText.Text = onlyTested ? "לא נמצאו אפליקציות שנבדקו. אפשר לכבות את הסינון ולחפש בכל האפליקציות; ייתכן שחלקן לא יעבדו." : "לא נמצאו אפליקציות.";
        MoreButton.Visibility = found.Count > shown ? Visibility.Visible : Visibility.Collapsed;
        var updates = StoreService.Updates(catalog, library);
        UpdatesPanel.Visibility = updates.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        UpdatesTitle.Text = $"עדכונים זמינים ({updates.Count})";
        UpdatesText.Text = string.Join("\n", updates.Select(x => $"{x.Offered.Name}: מגרסה {x.Installed.Identity.VersionName} לגרסה {x.Offered.Version}"));
        SourceText.Text = $"מקור: F-Droid • עודכן ב־{FormatHelper.FormatHebrewDate(catalog.Fetched)}";
        IconsWanted?.Invoke(cards);
    }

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

    private void OnViewSizeChanged(object sender, SizeChangedEventArgs e) => GridColumns = ActualWidth < 560 ? 1 : ActualWidth < 860 ? 2 : 3;
    private void Search_TextChanged(object sender, TextChangedEventArgs e) { searching.Stop(); searching.Start(); }
    private void Group_Checked(object sender, RoutedEventArgs e) { if (IsInitialized) { shown = PageSize; Render(); } }
    private void Tested_Changed(object sender, RoutedEventArgs e) { if (IsInitialized) { shown = PageSize; Render(); } }
    private void More_Click(object sender, RoutedEventArgs e) { shown += PageSize; Render(); }
    private void Refresh_Click(object sender, RoutedEventArgs e) => RefreshRequested?.Invoke();
    private void Cancel_Click(object sender, RoutedEventArgs e) => CancelRequested?.Invoke();
    private void Action_Click(object sender, RoutedEventArgs e) { if (sender is Button { Tag: StoreCard card }) ActionRequested?.Invoke(card); }
}
