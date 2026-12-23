using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.Wpf;
using AndroDos.Core;

namespace AndroDos.Desktop.Views;

public enum SiteDownloadEnd { Done, Cancelled, Failed, Blocked, NoSpace, TooLarge }

/// <summary>One file that a click on a site's page downloads, in a folder of its own in the staging folder (SiteFiles).</summary>
public sealed class SiteDownload
{
    private readonly CoreWebView2DownloadOperation operation;
    private readonly TaskCompletionSource<SiteDownloadEnd> ended = new();
    // All of it is here, but Windows still checks it, or refuses it without a word.
    private readonly DispatcherTimer checking = new() { Interval = TimeSpan.FromMinutes(2) };

    internal SiteDownload(CoreWebView2DownloadOperation operation, SiteRecord site, string page, string file)
    {
        (this.operation, Site, Page, File) = (operation, site, page, file);
        operation.BytesReceivedChanged += (_, _) => Received();
        operation.StateChanged += (_, _) => Changed();
        checking.Tick += (_, _) => End(SiteDownloadEnd.Blocked);
    }

    public SiteRecord Site { get; }
    /// <summary>The page that the user was on.</summary>
    public string Page { get; }
    public string File { get; }
    public string Name => Path.GetFileName(File);
    public long Bytes { get; private set; }
    public long? Total { get; private set; }
    public event Action? Progressed;
    public Task<SiteDownloadEnd> Ended => ended.Task;

    public void Cancel() => End(SiteDownloadEnd.Cancelled);

    private void Received()
    {
        if (ended.Task.IsCompleted) return;
        (Bytes, Total) = (operation.BytesReceived, operation.TotalBytesToReceive is { } all and <= long.MaxValue ? (long)all : null);
        if (Bytes > AppBundles.MaxBundleBytes || Total > AppBundles.MaxBundleBytes) { End(SiteDownloadEnd.TooLarge); return; }
        if (Total is > 0 && Bytes >= Total && !checking.IsEnabled) checking.Start();
        Progressed?.Invoke();
    }

    private void Changed()
    {
        if (operation.State == CoreWebView2DownloadState.Completed) End(SiteDownloadEnd.Done);
        else if (operation.State == CoreWebView2DownloadState.Interrupted) End(operation.InterruptReason switch
        {
            CoreWebView2DownloadInterruptReason.UserCanceled => SiteDownloadEnd.Cancelled,
            CoreWebView2DownloadInterruptReason.FileNoSpace => SiteDownloadEnd.NoSpace,
            CoreWebView2DownloadInterruptReason.FileMalicious or CoreWebView2DownloadInterruptReason.FileBlockedByPolicy
                or CoreWebView2DownloadInterruptReason.FileSecurityCheckFailed => SiteDownloadEnd.Blocked,
            _ => SiteDownloadEnd.Failed
        });
    }

    internal void End(SiteDownloadEnd how)
    {
        checking.Stop();
        if (!ended.TrySetResult(how) || how == SiteDownloadEnd.Done) return;
        try { operation.Cancel(); } catch (Exception e) when (SiteStoreView.IsBrowserFailure(e)) { /* it ended by itself */ }
    }
}

/// <summary>
/// A site's own pages inside the store (AndroDos.Core SiteStore.cs, docs/STORE.md), in a browser with its own data folder. AndroDos does not
/// read the page, gives it nothing and takes one thing from it: an app file that the user's click downloads. Everything that comes from the
/// page, file names too, is a stranger's.
/// </summary>
public partial class SiteStoreView : UserControl
{
    /// <summary>The time from a click to the download it asked for: such sites show a page that waits a few seconds first.</summary>
    private static readonly TimeSpan ClickLasts = TimeSpan.FromSeconds(30);
    private const string BrowserSite = "https://developer.microsoft.com/microsoft-edge/webview2/";
    private static readonly HashSet<string> MenuItems = ["back", "forward", "reload", "undo", "redo", "cut", "copy", "paste", "selectAll", "copyLinkLocation"];

    private SiteRecord? site;
    private SiteBrowser? web;
    private SiteDownload? download;
    private string address = "", shown = "";
    private int turn;
    private ulong inside, errorPage;
    private (ulong Id, string Address)? elsewhere;
    private DateTime clicked, openedOutside;
    private bool pageHasKeys, asking, unaskedRefused;
    private Action? describeFailure;

    public SiteStoreView() => InitializeComponent();

    public event Action? ResultsRequested;
    public event Action<string>? StatusMessage;
    public event Action<SiteDownload>? DownloadStarted;
    /// <summary>Where each site's browser keeps its data, in a folder of its own.</summary>
    public string DataFolder { get; set; } = "";
    public Func<bool> CanDownload { get; set; } = () => false;
    public Func<string, string> NewFile { get; set; } = _ => throw new InvalidOperationException();
    public Func<string, bool> AskDownload { get; set; } = _ => false;
    public Func<string, bool> AskClear { get; set; } = _ => false;
    public Action<Uri> OpenOutside { get; set; } = _ => { };
    /// <summary>For the check of what is shown without WebView2: a folder that has none.</summary>
    internal string? BrowserFolder { get; set; }
    internal CoreWebView2? Page => web?.CoreWebView2;
    internal FrameworkElement? PageArea => web;
    internal bool FailureShown => FailurePanel.IsVisible;
    internal string ShownAddress => shown;
    internal void ForgetClick() => clicked = default;

    internal static bool IsBrowserFailure(Exception e) => e is COMException or InvalidOperationException or ObjectDisposedException or IOException or UnauthorizedAccessException
        or ArgumentException or NotImplementedException or InvalidCastException or DllNotFoundException or BadImageFormatException;

    /// <summary>Opens the site at its own search for the words. Nothing is asked from it before this.</summary>
    public async Task OpenAsync(SiteRecord next, string words)
    {
        Show(next);
        address = next.AddressFor(words);
        await StartAsync();
    }

    /// <summary>The page around the web page, without one.</summary>
    internal void Show(SiteRecord next)
    {
        Leave();
        site = next;
        ShowAddress(next.Home);
        ShowLanguage();
    }

    public void ShowLanguage()
    {
        if (site is null) return;
        SiteTitle.Text = site.Name;
        NoticeText.Text = Strings.SiteNotice(site.Name);
        if (web is not null) AutomationProperties.SetName(web, Strings.SitePageName(site.Name));
        ShowAddress(shown);
        describeFailure?.Invoke();
    }

    public void FocusStart() => ResultsButton.Focus();

    /// <summary>Nothing of the site runs when its page is not on the screen, except until a download ends.</summary>
    public void Leave()
    {
        turn++;
        HideFailure();
        SetLoading(false);
        (pageHasKeys, elsewhere, site) = (false, null, null);
        if (web is not { } old) return;
        web = null;
        old.Visibility = Visibility.Hidden;
        if (download is { Ended.IsCompleted: false } running)
        {
            try { if (old.CoreWebView2 is { } core) core.IsMuted = true; } catch (Exception e) when (IsBrowserFailure(e)) { }
            running.Ended.ContinueWith(_ => Remove(old), TaskScheduler.FromCurrentSynchronizationContext());
        }
        else Remove(old);
    }

    /// <summary>AndroDos closes.</summary>
    public void Shut()
    {
        download?.Cancel();
        Leave();
        foreach (var browser in WebPlace.Children.OfType<SiteBrowser>().ToList()) Remove(browser);
    }

    private void Remove(SiteBrowser old)
    {
        WebPlace.Children.Remove(old);
        try { old.Dispose(); } catch (Exception e) when (IsBrowserFailure(e)) { }
    }

    private async Task StartAsync()
    {
        if (site is not { } current) return;
        var mine = ++turn;
        HideFailure();
        SetLoading(true);
        var browser = web = new SiteBrowser { AllowExternalDrop = false };
        AutomationProperties.SetName(browser, Strings.SitePageName(current.Name));
        browser.GotFocus += (_, _) => pageHasKeys = browser == web;
        browser.LostFocus += (_, _) => { if (browser == web) pageHasKeys = false; };
        WebPlace.Children.Add(browser);
        try
        {
            // The browser gets its window with the page's layout.
            await Dispatcher.InvokeAsync(() => { }, DispatcherPriority.Loaded);
            var options = new CoreWebView2EnvironmentOptions
            {
                Language = UiLanguages.Pick("he", "en-US", "fr"),
                IsCustomCrashReportingEnabled = true,  // no reports to Microsoft about the pages
            };
            var environment = await CoreWebView2Environment.CreateAsync(BrowserFolder, Path.Combine(DataFolder, current.Id), options);
            if (mine != turn) return;
            await browser.EnsureCoreWebView2Async(environment);
            if (mine != turn) return;
            Prepare(browser, browser.CoreWebView2, current);
            clicked = DateTime.UtcNow;
            browser.CoreWebView2.Navigate(address);
        }
        catch (Exception e) when (IsBrowserFailure(e) || e is WebView2RuntimeNotFoundException)
        {
            if (mine != turn) return;
            Discard();
            if (e is WebView2RuntimeNotFoundException) ShowFailure(() => Strings.SiteNoBrowser, () => Strings.SiteNoBrowserText, getBrowser: true);
            else ShowFailure(() => Strings.SiteNotShown, () => Strings.SiteBrowserFailed);
        }
    }

    /// <summary>The browser is gone, or never came.</summary>
    private void Discard()
    {
        if (web is not { } old) return;
        web = null;
        Remove(old);
        ShowHistory();
    }

    private void Prepare(SiteBrowser browser, CoreWebView2 core, SiteRecord current)
    {
        var settings = core.Settings;
        settings.AreHostObjectsAllowed = settings.IsWebMessageEnabled = settings.AreDevToolsEnabled = false;
        settings.IsGeneralAutofillEnabled = settings.IsPasswordAutosaveEnabled = settings.IsStatusBarEnabled = false;
        settings.IsBuiltInErrorPageEnabled = false;
        settings.IsReputationCheckingRequired = true;

        core.NavigationStarting += (_, e) => { if (browser == web) Starting(core, current, e); else e.Cancel = true; };
        core.ContentLoading += (_, e) => { if (browser == web) Loading(core, e); };
        core.NavigationCompleted += (_, e) => { if (browser == web) Completed(current, e); };
        core.SourceChanged += (_, _) => { if (browser == web && current.PlaceOf(core.Source) == SitePlace.Inside) ShowAddress(core.Source); };
        core.HistoryChanged += (_, _) => { if (browser == web) ShowHistory(); };
        core.FrameNavigationStarting += (_, e) =>
        {
            if (e.IsUserInitiated) Click();
            // The checks against robots, and ads, are frames of other sites; what opens another program is not a page.
            if (Uri.TryCreate(e.Uri, UriKind.Absolute, out var uri) && uri.Scheme is not ("https" or "http" or "about" or "data" or "blob")) e.Cancel = true;
        };
        core.NewWindowRequested += (_, e) => { e.Handled = true; if (browser == web) NewWindow(core, current, e.Uri, e.IsUserInitiated); };
        core.DownloadStarting += (_, e) => { e.Handled = true; if (browser == web) Downloading(browser, current, e); else e.Cancel = true; };
        // Only a second download goes on: Downloading decides about each one, and denied here it would end without a word.
        core.PermissionRequested += (_, e) =>
        {
            e.State = e.PermissionKind == CoreWebView2PermissionKind.MultipleAutomaticDownloads ? CoreWebView2PermissionState.Allow : CoreWebView2PermissionState.Deny;
            e.Handled = true;
            e.SavesInProfile = false;
        };
        core.ProcessFailed += (_, e) => { if (browser == web) Failed(e); };
        core.ServerCertificateErrorDetected += (_, e) => e.Action = CoreWebView2ServerCertificateErrorAction.Cancel;
        core.BasicAuthenticationRequested += (_, e) => e.Cancel = true;
        core.ClientCertificateRequested += (_, e) => { e.Handled = true; e.Cancel = true; };
        core.IsDefaultDownloadDialogOpenChanged += (_, _) => { if (core.IsDefaultDownloadDialogOpen) core.CloseDefaultDownloadDialog(); };
        core.ContextMenuRequested += (_, e) =>
        {
            for (var i = e.MenuItems.Count - 1; i >= 0; i--) if (!MenuItems.Contains(e.MenuItems[i].Name)) e.MenuItems.RemoveAt(i);
            if (e.MenuItems.Count == 0) e.Handled = true;
        };
        // An older WebView2 Runtime does not have these; such an address is refused above too.
        Newer(() => core.LaunchingExternalUriScheme += (_, e) => { e.Cancel = true; if (e.IsUserInitiated) Say(Strings.SiteAddressRefused); });
        Newer(() => core.SaveAsUIShowing += (_, e) => e.Cancel = true);
        Newer(() => core.ScreenCaptureStarting += (_, e) => { e.Cancel = true; e.Handled = true; });
    }

    private static void Newer(Action add) { try { add(); } catch (Exception e) when (e is NotImplementedException or InvalidCastException or COMException or NotSupportedException) { } }

    private void Click() => (clicked, unaskedRefused) = (DateTime.UtcNow, false);

    private void Starting(CoreWebView2 core, SiteRecord current, CoreWebView2NavigationStartingEventArgs e)
    {
        if (e is { IsUserInitiated: true, IsRedirected: false }) Click();
        var place = current.PlaceOf(e.Uri);
        if (place == SitePlace.Inside)
        {
            (inside, elsewhere) = (e.NavigationId, null);
            address = e.Uri;
            HideFailure();
            SetLoading(true);
            return;
        }
        // A file may come from another address than the pages. It goes on until it shows which of the two it is (Loading).
        if (place == SitePlace.Files || place == SitePlace.Outside && e.IsRedirected && e.NavigationId == inside)
        {
            elsewhere = (e.NavigationId, e.Uri);
            return;
        }
        e.Cancel = true;
        if (place == SitePlace.Outside && e.IsUserInitiated) Outside(e.Uri);
        else if (e.IsUserInitiated) Say(Strings.SiteAddressRefused);
    }

    /// <summary>Before anything of a page is loaded. A download does not come here.</summary>
    private void Loading(CoreWebView2 core, CoreWebView2ContentLoadingEventArgs e)
    {
        if (e.IsErrorPage) errorPage = e.NavigationId;
        if (elsewhere is not var (id, target) || id != e.NavigationId) return;
        // A page of another site after all: not here.
        (elsewhere, inside) = (null, 0);
        SetLoading(false);
        core.Stop();
        if (core.CanGoBack) core.GoBack(); else core.Navigate(site!.Home);
        if (e.IsErrorPage) Say(Strings.SiteNotShownText(new Uri(target).IdnHost));
        else if (DateTime.UtcNow - clicked < ClickLasts) Outside(target);
    }

    private void Completed(SiteRecord current, CoreWebView2NavigationCompletedEventArgs e)
    {
        if (e.NavigationId != inside) return;
        SetLoading(false);
        // A navigation that became a download ends as a failed one; an error of the site (404, or a check against robots) is its own page.
        if (e.NavigationId == errorPage) ShowFailure(() => Strings.SiteNotShown, () => Strings.SiteNotShownText(current.Name));
        else if (e.IsSuccess) Say(Strings.SiteLoaded(current.Name));
    }

    private void NewWindow(CoreWebView2 core, SiteRecord current, string target, bool asked)
    {
        // Without a click it is an ad.
        if (!asked) return;
        Click();
        switch (current.PlaceOf(target))
        {
            case SitePlace.Inside or SitePlace.Files: core.Navigate(target); break;
            case SitePlace.Outside: Outside(target); break;
            default: Say(Strings.SiteAddressRefused); break;
        }
    }

    /// <summary>Another site opens in the user's own browser: one for a click.</summary>
    private void Outside(string target)
    {
        if (DateTime.UtcNow - openedOutside < TimeSpan.FromSeconds(1) || !Uri.TryCreate(target, UriKind.Absolute, out var uri)) return;
        openedOutside = DateTime.UtcNow;
        OpenOutside(uri);
        Say(Strings.SiteOpenedOutside(uri.IdnHost));
    }

    private void Downloading(SiteBrowser browser, SiteRecord current, CoreWebView2DownloadStartingEventArgs e)
    {
        elsewhere = null;
        SetLoading(false);
        void Refuse(string why) { e.Cancel = true; Say(why); }
        var name = SiteFiles.SafeName(e.ResultFilePath);
        if (name is null || current.PlaceOf(e.DownloadOperation.Uri) == SitePlace.Refused) { Refuse(Strings.SiteFileRefused(current.Name)); return; }
        if (e.DownloadOperation.TotalBytesToReceive > (ulong)AppBundles.MaxBundleBytes) { Refuse(Strings.SiteFileTooLarge(current.Name)); return; }
        if (!CanDownload()) { Refuse(Strings.SiteFileBusy); return; }
        if (DateTime.UtcNow - clicked < ClickLasts)
        {
            clicked = default;  // one file for a click
            Start();
            return;
        }
        // Nothing here shows a click: the user is asked once, and a page that goes on is refused.
        if (asking || unaskedRefused) { e.Cancel = true; return; }
        asking = true;
        var deferral = e.GetDeferral();
        Dispatcher.InvokeAsync(() =>
        {
            try
            {
                var agreed = browser == web && AskDownload(name);
                if (agreed && browser == web && CanDownload()) Start();
                else { e.Cancel = true; unaskedRefused = true; }
            }
            finally { asking = false; deferral.Complete(); }
        });

        void Start()
        {
            try { e.ResultFilePath = NewFile(name); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { Refuse(Strings.SiteDownloadFailed(name)); return; }
            DownloadStarted?.Invoke(download = new SiteDownload(e.DownloadOperation, current, shown, e.ResultFilePath));
        }
    }

    private void Failed(CoreWebView2ProcessFailedEventArgs e)
    {
        if (e.ProcessFailedKind == CoreWebView2ProcessFailedKind.BrowserProcessExited)
        {
            download?.End(SiteDownloadEnd.Failed);
            // Not from inside the browser's own event.
            var gone = web;
            Dispatcher.InvokeAsync(() => { if (gone == web) { Discard(); Stopped(); } });
        }
        else if (e.ProcessFailedKind == CoreWebView2ProcessFailedKind.RenderProcessExited) Stopped();

        void Stopped()
        {
            SetLoading(false);
            ShowFailure(() => Strings.SiteNotShown, () => Strings.SiteStopped);
        }
    }

    private void Say(string text) => StatusMessage?.Invoke(text);

    private void SetLoading(bool loading)
    {
        LoadingBar.Visibility = loading ? Visibility.Visible : Visibility.Hidden;
        ShowHistory();
    }

    private void ShowHistory()
    {
        var core = web?.CoreWebView2;
        BackButton.IsEnabled = core?.CanGoBack == true;
        ForwardButton.IsEnabled = core?.CanGoForward == true;
        ReloadButton.IsEnabled = HomeButton.IsEnabled = ClearButton.IsEnabled = core is not null;
    }

    private void ShowAddress(string now)
    {
        shown = now;
        AddressText.Text = SiteRecord.Readable(now);
        AddressText.ToolTip = AddressText.Text;
        AutomationProperties.SetName(AddressText, Strings.SiteAddress(AddressText.Text));
    }

    internal void ShowFailure(Func<string> title, Func<string> text, bool getBrowser = false)
    {
        var hadKeys = pageHasKeys;
        (describeFailure = () => (FailureTitle.Text, FailureText.Text) = (title(), text()))();
        SetLoading(false);
        GetBrowserButton.Visibility = getBrowser ? Visibility.Visible : Visibility.Collapsed;
        FailurePanel.Visibility = Visibility.Visible;
        // Windows draws the web page over the message.
        if (web is not null) web.Visibility = Visibility.Hidden;
        if (hadKeys && IsVisible) RetryButton.Focus();
    }

    private void HideFailure()
    {
        describeFailure = null;
        var hadFocus = FailurePanel.IsKeyboardFocusWithin;
        FailurePanel.Visibility = Visibility.Collapsed;
        if (web is not null) web.Visibility = Visibility.Visible;
        if (hadFocus) ResultsButton.Focus();
    }

    /// <summary>Whether a key is this page's own: then the window's shortcut with the same key does nothing.</summary>
    public bool TakesKey(KeyEventArgs e)
    {
        var alt = (Keyboard.Modifiers & ModifierKeys.Alt) != 0;
        var ctrl = (Keyboard.Modifiers & ModifierKeys.Control) != 0;
        var key = e.Key == Key.System ? e.SystemKey : e.Key;
        // From the page to the buttons above it, and back.
        if (key == Key.F6)
        {
            if (pageHasKeys) FocusStart(); else web?.Focus();
            return e.Handled = true;
        }
        // Reload, find in the page, and the way back are the browser's own keys there.
        if (pageHasKeys) return key is Key.F5 or Key.Escape || ctrl && key is Key.F or Key.R || alt && key is Key.Left or Key.Right;
        if (key == Key.Escape) { ResultsRequested?.Invoke(); return e.Handled = true; }
        if (key == Key.F5) { Reload(); return e.Handled = true; }
        return false;
    }

    private void OnPage(Action<CoreWebView2> act)
    {
        if (web?.CoreWebView2 is not { } core) return;
        try { act(core); } catch (Exception e) when (IsBrowserFailure(e)) { ShowFailure(() => Strings.SiteNotShown, () => Strings.SiteStopped); }
    }

    private void Reload() => OnPage(core => { Click(); if (FailurePanel.IsVisible) core.Navigate(address); else core.Reload(); });

    private void Results_Click(object sender, RoutedEventArgs e) => ResultsRequested?.Invoke();
    private void Back_Click(object sender, RoutedEventArgs e) => OnPage(core => core.GoBack());
    private void Forward_Click(object sender, RoutedEventArgs e) => OnPage(core => core.GoForward());
    private void Reload_Click(object sender, RoutedEventArgs e) => Reload();
    private void Home_Click(object sender, RoutedEventArgs e) => OnPage(core => { if (site is not null) core.Navigate(site.Home); });
    private void GetBrowser_Click(object sender, RoutedEventArgs e) => OpenOutside(new Uri(BrowserSite));
    private async void Retry_Click(object sender, RoutedEventArgs e) { if (web?.CoreWebView2 is null) await StartAsync(); else Reload(); }

    private async void Clear_Click(object sender, RoutedEventArgs e)
    {
        if (site is not { } current || web is not { CoreWebView2: { } core } browser || !AskClear(current.Name)) return;
        try
        {
            await core.Profile.ClearBrowsingDataAsync();
            Say(Strings.SiteCleared(current.Name));
            if (browser == web) core.Navigate(current.Home);
        }
        catch (Exception error) when (IsBrowserFailure(error)) { Say(Strings.SiteNotCleared(current.Name)); }
    }

    /// <summary>The browser's control. In Hebrew the main window is mirrored, and its child windows with it; a web page turns by itself.</summary>
    private sealed class SiteBrowser : WebView2
    {
        private const int ExtendedStyle = -20;
        private const long MirroredLayout = 0x00400000;

        protected override HandleRef BuildWindowCore(HandleRef parent)
        {
            var window = base.BuildWindowCore(parent);
            var style = GetWindowLongPtr(window.Handle, ExtendedStyle).ToInt64();
            if ((style & MirroredLayout) != 0) SetWindowLongPtr(window.Handle, ExtendedStyle, new IntPtr(style & ~MirroredLayout));
            return window;
        }

        [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")]
        private static extern IntPtr GetWindowLongPtr(IntPtr window, int index);
        [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")]
        private static extern IntPtr SetWindowLongPtr(IntPtr window, int index, IntPtr value);
    }
}
