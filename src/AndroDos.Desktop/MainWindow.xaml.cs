using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Models;
using ThemeMode = AndroDos.Desktop.Models.ThemeMode;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

public partial class MainWindow : Window
{
    private readonly LibraryService library;
    private readonly DesktopPreferencesStore prefsStore;
    private readonly ApkIconLoader iconLoader = new();
    private readonly HashSet<string> runningAppIds = new(StringComparer.Ordinal);
    private readonly DesktopPreferences prefs;
    private readonly CompatCache compatCache;
    private CompatList? compatList;
    private readonly bool smokeRun;
    private bool busy;

    public MainWindow(string? root, string? smokeOutput, string? accessibilityOutput = null, (string Output, string Address)? siteCheck = null)
    {
        InitializeComponent();
        if (!Product.IsBeta) BetaPill.Visibility = Visibility.Collapsed;
        Icon = ThemeManager.CreateWindowIcon();

        var paths = new AppPaths(root);
        library = new LibraryService(paths)
        {
            DrawsWithCpu = app => prefs?.DrawsWithCpu(app) == true,
            InterfaceLanguage = () => prefs?.ChosenLanguage,
            LinkProgram = smokeOutput is null && accessibilityOutput is null && siteCheck is null ? Environment.ProcessPath : null
        };
        // The engine installer's program folder is found without asking (docs/INSTALLER.md);
        // a folder the user chose in Settings is kept.
        if (!library.EngineConfigured() && EngineBundle.FindInstalled() is { } installed)
            library.SaveSettings(library.Settings with { EngineBundle = installed.Root });
        prefsStore = new DesktopPreferencesStore(paths);
        prefs = prefsStore.Load();
        smokeRun = smokeOutput is not null || accessibilityOutput is not null || siteCheck is not null;
        // The compatibility list from the last download (a user's own mark always wins over it).
        compatCache = new CompatCache(paths);
        compatList = prefs.CompatibilityListEnabled ? compatCache.Load() : null;

        // Sync initial theme (honouring Windows High Contrast automatically).
        App.Theme.Initialize(prefs.Theme);
        App.Theme.ThemeChanged += OnThemeChanged;

        VersionText.Text = Strings.VersionLine(Product.DisplayVersion);

        library.Status += value =>
        {
            // At once when it can be: a step that waits its turn would come after the result ("X was installed") and take its place.
            if (Dispatcher.CheckAccess()) StatusText.Text = value;
            else Dispatcher.InvokeAsync(() => StatusText.Text = value);
        };

        WindowFit.Apply(this);
        KeepFocus();
        WireEvents();
        RefreshAll();

        // Show First Run only for interactive first launches (never blocking automated smoke runs).
        if (!smokeRun && !prefs.FirstRunCompleted && library.Apps.Count == 0)
        {
            ShowFirstRun();
        }
        else
        {
            ShowAppsPage();
        }

        Closed += (_, _) =>
        {
            App.Theme.ThemeChanged -= OnThemeChanged;
            CloseSites();
            library.Dispose();
        };

        if (smokeOutput is not null)
        {
            ContentRendered += async (_, _) => await RunSmokeCaptureAsync(smokeOutput);
        }
        else if (accessibilityOutput is not null)
        {
            ContentRendered += async (_, _) => await RunAccessibilityAsync(accessibilityOutput);
        }
        else if (siteCheck is { } check)
        {
            ContentRendered += async (_, _) => await RunSiteCheckAsync(check.Output, check.Address);
        }
        else
        {
            StartCompatListRefresh();
            WireOpenedFiles();
            _ = Task.Run(FileMenus.ShowLanguage);
            Loaded += (_, _) => StartUpdateCheck();
            // After the window is on the screen: the dialog is centred on it.
            Loaded += (_, _) => Dispatcher.InvokeAsync(async () => { ShowReleaseNotesAfterUpdate(); await AskToBlockAdsAsync(); }, System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            Loaded += async (_, _) => await FinishRemovalsAsync();
            Loaded += async (_, _) => await KeepSystemAsync();
            _ = Task.Run(() => library.SyncLinks());  // of an app that ended when no AndroDos was open
            SendMarksSoon(TimeSpan.FromSeconds(20));
            Loaded += async (_, _) => await NameAppsAsync();
            Loaded += async (_, _) => { await TakeLastUseFromLogsAsync(); await Task.Run(() => LogPrivacy.DeleteOld(library.Paths, DateTimeOffset.UtcNow)); };
        }
    }

    /// <summary>Downloads the compatibility list in the background when it is due (at most once a day),
    /// the user has not turned it off, and the first-run screens are done. Failures are silent and keep
    /// the cached list. Never in smoke runs (no network in UI checks).</summary>
    private void StartCompatListRefresh()
    {
        if (smokeRun || !prefs.CompatibilityListEnabled || !prefs.FirstRunCompleted || !compatCache.Due(DateTimeOffset.UtcNow)) return;
        _ = Task.Run(async () =>
        {
            try
            {
                if (!await compatCache.RefreshAsync(RelayEndpoints.DownloadCompatAsync, DateTimeOffset.UtcNow)) return;
                await Dispatcher.InvokeAsync(() =>
                {
                    if (!prefs.CompatibilityListEnabled) return;
                    compatList = compatCache.Load();
                    if (!busy) RefreshAll();
                });
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException) { /* Silent: the cache stays. */ }
        });
    }

    private EffectiveCompatibility CompatibilityOf(ManagedApp app) => Compatibility.Resolve(app, compatList);

    private void WireEvents()
    {
        // A screen reader (or any UI Automation client) selects a navigation item without a click:
        // the page follows the selection, however it was made.
        NavApps.Checked += (_, _) => FollowSelection(NavApps, ShowAppsPage, AppsPage, DetailsPage);
        NavStore.Checked += (_, _) => FollowSelection(NavStore, ShowStorePage, StorePage, SitePage);
        NavInstall.Checked += (_, _) => FollowSelection(NavInstall, ShowInstallPage, InstallPage);
        NavSettings.Checked += (_, _) => FollowSelection(NavSettings, ShowSettingsPage, SettingsPage);

        // Apps page events
        AppsPage.InstallRequested += async () =>
        {
            ShowInstallPage();
            await InstallPage.PromptAndInspectAsync();
        };
        AppsPage.ApkFileDropped += async file =>
        {
            ShowInstallPage();
            await InstallPage.InspectFileAsync(file);
        };
        WireStore();
        WireSites();
        AppsPage.LaunchRequested += async app => await LaunchAppAsync(app);
        AppsPage.DetailsRequested += ShowDetailsPage;
        AppsPage.ReportRequested += OpenReportDialog;
        AppsPage.CrashReportRequested += app => OpenReportDialog(app, crashNotes.GetValueOrDefault(app.Id));
        AppsPage.CopyFilesRequested += async app => await CopyFilesToAppAsync(app);
        AppsPage.OpenFilesRequested += OpenAppFiles;
        AppsPage.ClearCacheRequested += async app => await ClearCacheAsync(app);
        AppsPage.ClearDataRequested += async app => await ClearAppDataAsync(app);
        AppsPage.RemoveRequested += async app => await RemoveAppAsync(app);
        AppsPage.PinToggled += OnPinToggled;
        WireArrangement();
        WireBackground();
        WireClosing();
        AppsPage.ConfigureEngineRequested += ShowSettingsPage;
        AppsPage.OpenFirstRunGuideRequested += ShowFirstRun;
        AppsPage.RetryWithSoftwareRenderingRequested += async app =>
        {
            SetAppGraphicsOverride(app, AppGraphicsOverride.SoftwareCpu);
            AppsPage.ClearCrashBanner();
            await LaunchAppAsync(app);
        };
        AppsPage.MarkRequested += async (app, mark) => await SetMarkAsync(app, mark);
        AppsPage.WorksReportRequested += OpenWorksReportDialog;

        // Install page events
        InstallPage.InstallConfirmed += async (file, displayName) => await CommitInstallAsync(file, displayName);
        InstallPage.Blocked = () => AppBlocking.Of(library.Settings);
        InstallPage.EngineTranslates = () => library.EngineConfigured() ? library.EngineTranslates(EngineBundle.Open(library.Settings.EngineBundle)) : ArmCode.None;
        InstallPage.Cancelled += ShowAppsPage;
        InstallPage.ConfigureEngineRequested += ShowSettingsPage;
        InstallPage.StatusMessage += msg => StatusText.Text = msg;

        // App Details page events
        DetailsPage.BackRequested += LeaveDetails;
        DetailsPage.LaunchRequested += async app => await LaunchAppAsync(app);
        DetailsPage.PinToggled += OnPinToggled;
        DetailsPage.ReportRequested += OpenReportDialog;
        DetailsPage.CopyFilesRequested += async app => await CopyFilesToAppAsync(app);
        DetailsPage.OpenFilesRequested += OpenAppFiles;
        DetailsPage.RemoveRequested += async app => await RemoveAppAsync(app);
        DetailsPage.ClearDataRequested += async app => await ClearAppDataAsync(app);
        DetailsPage.ClearCacheRequested += async app => await ClearCacheAsync(app);
        DetailsPage.GraphicsOverrideChanged += SetAppGraphicsOverride;
        DetailsPage.StatusMessage += msg => StatusText.Text = msg;
        DetailsPage.MarkRequested += async (app, mark) => await SetMarkAsync(app, mark);
        DetailsPage.WorksReportRequested += OpenWorksReportDialog;
        DetailsPage.WindowModeRequested += async (app, mode) => await SetWindowModeAsync(app, mode);
        DetailsPage.WindowResetRequested += ResetWindowPlacement;
        DetailsPage.DeviceDecisionRequested += SetDeviceDecision;
        DetailsPage.CameraPictureRequested += SetCameraPicture;
        DetailsPage.NotificationDecisionRequested += SetNotificationDecision;
        // The engine's question may have been answered while the manager was behind the app's window.
        Activated += (_, _) => { if (!smokeRun && DetailsPage.IsVisible) DetailsPage.RefreshDevices(); };

        // Settings page events
        SettingsPage.EngineFolderSelected += OnEngineFolderSelected;
        SettingsPage.ThemeChanged += OnUserThemeSelected;
        SettingsPage.GraphicsChanged += OnGraphicsPreferenceChanged;
        SettingsPage.AutoUpdatesChanged += OnAutoUpdatesChanged;
        SettingsPage.MicroGChanged += async enabled => await SetMicroGAsync(enabled);
        SettingsPage.MicroGAccountChanged += async enabled => await SetMicroGAccountAsync(enabled);
        SettingsPage.MicroGPushChanged += async enabled => await SetMicroGPushAsync(enabled);
        SettingsPage.BlockAdsChanged += SetBlockAds;
        SettingsPage.SiteKindChanged += SetSiteKind;
        SettingsPage.SiteListsRequested += OpenSiteLists;
        SettingsPage.BlockBrowsersChanged += SetBlockBrowsers;
        SettingsPage.AppListsRequested += OpenAppLists;
        SettingsPage.LockRequested += ChangeLockAsync;
        DetailsPage.BlockAdsRequested += async (app, blocks) => await SetBlockAdsAsync(app, blocks);
        SettingsPage.GoogleChanged += async enabled => await SetGoogleAsync(enabled);
        SettingsPage.UpdateCheckRequested += async () => await CheckForUpdatesAsync(asked: true);
        SettingsPage.ReleaseNotesRequested += OpenReleaseNotes;
        SettingsPage.UpdateInstallRequested += async () => await InstallUpdateAsync();
        SettingsPage.CompatibilityListChanged += OnCompatibilityListChanged;
        SettingsPage.SendMarksChanged += OnSendMarksChanged;
        SettingsPage.LanguageChanged += OnLanguageChanged;
        SettingsPage.DefaultPermissionsChanged += OnDefaultPermissionsChanged;
        SettingsPage.ExportDiagnosticsRequested += ExportDiagnostics;
        SettingsPage.AccessibilityRequested += OpenAccessibilityDialog;
        SettingsPage.PrivacyRequested += OpenPrivacyDialog;
        SettingsPage.TermsRequested += OpenTermsDialog;
        SettingsPage.StatusMessage += msg => StatusText.Text = msg;

        // First Run overlay events
        FirstRunOverlay.ThemeChanged += OnUserThemeSelected;
        FirstRunOverlay.AutoUpdatesChanged += OnAutoUpdatesChanged;
        FirstRunOverlay.LanguageChanged += OnLanguageChanged;
        FirstRunOverlay.PickFirstApkRequested += async () =>
        {
            CompleteFirstRun();
            if (filesToOpen.Count > 0) return; // The file that opened AndroDos is shown now.
            ShowInstallPage();
            await InstallPage.PromptAndInspectAsync();
        };
        FirstRunOverlay.ContinueHomeRequested += () =>
        {
            CompleteFirstRun();
            ShowAppsPage();
            _ = AskToBlockAdsAsync();
        };
        FirstRunOverlay.AccessibilityRequested += OpenAccessibilityDialog;
        FirstRunOverlay.PrivacyRequested += OpenPrivacyDialog;
        FirstRunOverlay.TermsRequested += OpenTermsDialog;
    }

    private void OnThemeChanged()
    {
        SettingsPage.BindState(library, prefs, App.Theme.IsHighContrastActive);
    }

    /// <summary>What an earlier removal could not delete because it was in use.</summary>
    private async Task FinishRemovalsAsync()
    {
        try { await Task.Run(() => library.FinishRemovalsAsync()); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or TimeoutException or System.Text.Json.JsonException) { /* tried again at the next start */ }
    }

    /// <summary>Apps added under their installation file's name get the name they give themselves.</summary>
    private async Task NameAppsAsync()
    {
        try { if (await Task.Run(() => library.NameAppsAsync()) > 0 && !busy) RefreshAll(); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or TimeoutException or System.Text.Json.JsonException) { /* the names stay as they are */ }
    }

    private void RefreshAll()
    {
        var configured = library.EngineConfigured();
        var pinnedSet = new HashSet<string>(prefs.PinnedAppIds, StringComparer.Ordinal);
        CountAppUpdates();

        // The user's own mark, else the compatibility list, else "לא נבדק עדיין".
        var cards = library.Apps.Select(app =>
        {
            var apkPath = library.Paths.Apk(app.Sha256);
            var icon = iconLoader.TryLoadIcon(app, library.Paths);
            var letter = ApkIconLoader.GetMonogramLetter(app.DisplayName, app.Identity.Package);
            var paletteIndex = ApkIconLoader.GetPaletteIndex(app.Identity.Package);
            var sizeText = FormatHelper.GetFileSizeText(apkPath);
            return new AppCardItem(
                app,
                CompatibilityOf(app),
                icon,
                letter,
                paletteIndex,
                sizeText,
                pinnedSet.Contains(app.Id),
                IsOpen(app.Id))
            {
                InBackground = hiddenIds.Contains(app.Id),
                HasNotice = noticeIds.Contains(app.Id),
                LastUsed = prefs.AppSettings.GetValueOrDefault(app.Id)?.LastUsed,
                UpdateVersion = appUpdates.GetValueOrDefault(app.Id)?.Version,
                TotalBytes = appSizes.GetValueOrDefault(app.Id).Bytes
            };
        }).ToList();

        AppsPage.SetData(cards, configured);
        knownApps = [.. cards.Select(x => x.App)];
        AppsPage.ShowRunning(Runs, hiddenIds, noticeIds);
        MeasureSizes();
        InstallPage.SetEngineConfigured(configured);
        SettingsPage.BindState(library, prefs, App.Theme.IsHighContrastActive);
        FirstRunOverlay.BindPreferences(prefs);

        AppsPage.MarksSentAlone = prefs.SendMarks == true;

        // Update sidebar System Status card
        SysEngineValue.Text = configured ? Strings.EngineSet : Strings.EngineNotSet;
        SysGraphicsValue.Text = prefs.Graphics == GraphicsPreference.SoftwareCpu ? Strings.GraphicsSoftwareShort : Strings.GraphicsAutoShort;
        SysUpdatesValue.Text = prefs.AutoUpdatesEnabled ? Strings.UpdatesAutoShort : Strings.UpdatesManualShort;
        var microG = library.Settings.MicroG && library.MicroG.Installed;
        var google = library.Settings.Google && library.Google.Installed;
        SysGoogleValue.Text = google ? Strings.GoogleOnShort : microG ? Strings.MicroGIsOn : Strings.GoogleOffShort;
        GoogleNoticeText.Text = google ? Strings.NoticeWithGoogle : microG ? Strings.NoticeWithMicroG : Strings.WithoutGoogle;

        // Refresh Details page if currently displaying an app
        if (DetailsPage.Visibility == Visibility.Visible && DetailsPage.CurrentApp is ManagedApp shown)
        {
            var latest = library.Apps.FirstOrDefault(x => x.Id == shown.Id);
            if (latest is not null)
            {
                DetailsPage.BindApp(
                    latest,
                    library.Paths,
                    iconLoader,
                    pinnedSet.Contains(latest.Id),
                    IsOpen(latest.Id),
                    GetAppGraphicsOverride(latest.Id),
                    CompatibilityOf(latest),
                    library.HasWindowPlacement(latest));
                BindKeepRunning(latest);
                BindBlockAds(latest);
                ShowMarkSending(latest);
            }
            else
            {
                ShowAppsPage();
            }
        }
    }

    private void ShowFirstRun()
    {
        FirstRunOverlay.BindPreferences(prefs);
        FirstRunOverlay.Visibility = Visibility.Visible;
        CoverPages(true);
    }

    /// <summary>The first-run screen covers the window: Tab and a screen reader must not go behind it.</summary>
    private void CoverPages(bool covered)
    {
        foreach (var part in new UIElement[] { SidebarPanel, MainPane })
        {
            part.Visibility = covered ? Visibility.Hidden : Visibility.Visible;
        }
        focus?.Restore();
    }

    private void CompleteFirstRun()
    {
        prefs.FirstRunCompleted = true;
        prefsStore.Save(prefs);
        FirstRunOverlay.Visibility = Visibility.Collapsed;
        CoverPages(false);
        StartCompatListRefresh();
        Dispatcher.InvokeAsync(OpenNextFileAsync, System.Windows.Threading.DispatcherPriority.ApplicationIdle);
    }

    private void ShowPage(UIElement activePage)
    {
        if (FirstRunOverlay.Visibility == Visibility.Visible) { FirstRunOverlay.Visibility = Visibility.Collapsed; CoverPages(false); }
        AppsPage.Visibility = Visibility.Collapsed;
        InstallPage.Visibility = Visibility.Collapsed;
        DetailsPage.Visibility = Visibility.Collapsed;
        SettingsPage.Visibility = Visibility.Collapsed;
        StorePage.Visibility = Visibility.Collapsed;
        SitePage.Visibility = Visibility.Collapsed;
        if (activePage != SitePage) SitePage.Leave();
        activePage.Visibility = Visibility.Visible;
    }

    // After the current action: a page shown by code has selected its item itself and is already visible.
    private void FollowSelection(System.Windows.Controls.RadioButton item, Action show, params UIElement[] pages) => Dispatcher.InvokeAsync(() =>
    {
        if (item.IsChecked == true && pages.All(page => page.Visibility != Visibility.Visible)) show();
    });

    private void ShowAppsPage()
    {
        NavApps.IsChecked = true;
        ShowPage(AppsPage);
    }

    private void LeaveDetails()
    {
        var app = DetailsPage.CurrentApp;
        ShowAppsPage();
        if (app is not null) focus.Prefer(() => AppsPage.FocusCard(app.Id));
    }

    private void ShowInstallPage()
    {
        NavInstall.IsChecked = true;
        InstallPage.SetEngineConfigured(library.EngineConfigured());
        ShowPage(InstallPage);
    }

    private void ShowDetailsPage(ManagedApp app)
    {
        NavApps.IsChecked = true;
        var pinned = prefs.PinnedAppIds.Contains(app.Id);
        DetailsPage.BindApp(
            app,
            library.Paths,
            iconLoader,
            pinned,
            IsOpen(app.Id),
            GetAppGraphicsOverride(app.Id),
            CompatibilityOf(app),
            library.HasWindowPlacement(app));
        BindKeepRunning(app);
        BindBlockAds(app);
        ShowMarkSending(app);
        ShowPage(DetailsPage);
    }

    private void ShowSettingsPage()
    {
        NavSettings.IsChecked = true;
        SettingsPage.BindState(library, prefs, App.Theme.IsHighContrastActive);
        ShowPage(SettingsPage);
        if (!smokeRun) _ = AskAboutSitesAsync();
    }

    private async Task WorkAsync(Func<Task> action, string errorTitle)
    {
        if (busy) return;
        busy = true;
        SidebarPanel.IsEnabled = false;
        MainPane.IsEnabled = false;
        BusyBar.Visibility = Visibility.Visible;
        try
        {
            await action();
            RefreshAll();
        }
        catch (Exception error)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            if (aside) ComeForward();
            var refusal = BundleMessages.Describe(error, string.Empty);
            AppMessageDialog.ShowError(this, refusal?.Title ?? errorTitle, refusal?.Summary ?? error.Message);
        }
        finally
        {
            busy = false;
            SidebarPanel.IsEnabled = true;
            MainPane.IsEnabled = true;
            BusyBar.Visibility = Visibility.Collapsed;
            focus.Restore();
            if (filesToOpen.Count > 0) _ = Dispatcher.InvokeAsync(OpenNextFileAsync, System.Windows.Threading.DispatcherPriority.ApplicationIdle);
        }
    }

    private async Task CommitInstallAsync(string filePath, string? displayName)
    {
        if (!library.EngineConfigured())
        {
            ShowSettingsPage();
            StatusText.Text = Strings.ChooseEngineToInstall;
            return;
        }

        var thenOpen = InstallPage.ThenOpen;
        ManagedApp? added = null;
        await WorkAsync(async () =>
        {
            InstallPage.MarkInstalling();
            // Bundles: the splits for the density the engine gives apps on this PC
            // (its primary monitor's scale; Windows 100% = Android mdpi).
            library.BundleOptions = BundleOptions.ForThisPc();
            ManagedApp installed;
            try { installed = await library.ImportAsync(filePath, EngineKind.AndroDos, displayName, replaceSame: false); }
            catch (AlreadyInstalledException there)
            {
                if (aside) ComeForward();
                var (name, version) = (Strings.AlreadyInstalledTitle(there.App.DisplayName), there.App.Identity.VersionName);
                var agreed = there.SameFile
                    ? AppMessageDialog.Confirm(this, name, Strings.AlreadyInstalledText(version), Strings.OpenInstalled, Strings.Close)
                    : AppMessageDialog.Confirm(this, name, Strings.AlreadyInstalledOtherText(version), Strings.ReplaceInstalled, Strings.Cancel);
                if (there.SameFile || !agreed)
                {
                    if (there.SameFile && AppInstalls.AskerOf(library.Paths, library.Apps, filePath) is not null) AppInstalls.Installed(filePath, there.App.Identity.Package);
                    thenOpen = agreed;
                    added = agreed ? there.App : null;
                    InstallPage.Reset();
                    ShowAppsPage();
                    StatusText.Text = name;
                    return;
                }
                installed = await library.ImportAsync(filePath, EngineKind.AndroDos, displayName);
            }
            added = installed;
            if (AppInstalls.AskerOf(library.Paths, library.Apps, filePath) is not null) AppInstalls.Installed(filePath, installed.Identity.Package);
            await EndBackgroundRunAsync(installed);  // of the version before this one
            InstallPage.Reset();
            ShowAppsPage();
            StatusText.Text = Strings.AppAddedStatus(installed.DisplayName, CompatibilityText.Label(CompatibilityOf(installed)));
        }, Strings.AppNotInstalled);
        if (thenOpen && added is not null) await LaunchAppAsync(added);
    }

    private async Task LaunchAppAsync(ManagedApp app)
    {
        // Its window, open or closed to the background: the app that runs goes on.
        if (!closingIds.Contains(app.Id) && AppBackground.Open(library.Paths, app))
        {
            PreferencesOf(app).LastUsed = DateTimeOffset.UtcNow;
            prefsStore.Save(prefs);
            return;
        }
        await WorkAsync(async () =>
        {
            var launch = await library.LaunchAsync(app);
            runningAppIds.Add(app.Id);
            PreferencesOf(app).LastUsed = DateTimeOffset.UtcNow;
            prefsStore.Save(prefs);
            AppsPage.ClearCrashBanner();
            lastLaunch = launch;
            _ = BringForwardAsync(launch);
            _ = SayClosedAsync(app, launch);
            _ = TrackLaunchCompletionAsync(app, launch);
        }, Strings.AppNotOpened(app.DisplayName));
    }

    private AppLaunch? lastLaunch;
    private readonly HashSet<string> closingIds = new(StringComparer.Ordinal);  // no screen left, the engine is ending

    /// <summary>For the user an app is closed once its last window is; its engine may take a moment more.</summary>
    private async Task SayClosedAsync(ManagedApp app, AppLaunch launch)
    {
        await launch.Window.Closed;
        if (launch.Completion.IsCompleted || !runningAppIds.Contains(app.Id)) return;
        closingIds.Add(app.Id);
        ShowBackgroundApps();
        StatusText.Text = Strings.ClosedStatus(app.DisplayName);
        await launch.Completion;
        closingIds.Remove(app.Id);
    }

    /// <summary>The app that was opened last also gets the keyboard; one opened before it comes up without it. An open
    /// dialog of this window goes first.</summary>
    private async Task BringForwardAsync(AppLaunch launch)
    {
        var window = await launch.Window.Ready;
        if (OwnedWindows.Count > 0) return;
        await AppWindow.BringForwardAsync(window, takeKeyboard: ReferenceEquals(launch, lastLaunch));
    }

    private async Task TrackLaunchCompletionAsync(ManagedApp app, AppLaunch launch)
    {
        var exitCode = await launch.Completion;
        // From the exit code and the engine's run log: a crash, or a clean exit without a first frame.
        var outcome = await Task.Run(() => LaunchOutcomes.Read(library.Paths, launch.Log, exitCode));
        var cause = outcome is LaunchOutcome.Crashed or LaunchOutcome.NoWindow
            ? await Task.Run(() => CrashSummary.Read(library.Paths, launch.Log)) : null;
        var failure = outcome == LaunchOutcome.Crashed ? await Task.Run(() => LaunchFailure.Read(library.Paths, launch.Log, exitCode)) : null;
        await Dispatcher.InvokeAsync(() =>
        {
            runningAppIds.Remove(app.Id);
            LookForBackgroundApps();
            // What went wrong is said in this window.
            if (aside && outcome is (LaunchOutcome.Crashed or LaunchOutcome.NoWindow or LaunchOutcome.NeedsGoogle)) ComeForward();
            staleSizes.Add(app.Id);
            RefreshAll();
            // A suggestion only: the user's mark changes only if they press "לסמן 'לא עובד'".
            var current = library.Apps.FirstOrDefault(x => x.Id == app.Id);
            var suggestBroken = current is not null && current.Mark != AppMark.Broken;
            // The report the crash banner offers opens with this written in it.
            if (outcome is LaunchOutcome.Crashed or LaunchOutcome.NoWindow)
            {
                var what = outcome == LaunchOutcome.Crashed ? Strings.CrashDetail(failure!.Text, failure.Code) : Strings.ClosedNoWindow;
                crashNotes[app.Id] = cause is null ? what : Strings.CrashNote(what, cause);
            }
            if (outcome == LaunchOutcome.Crashed)
            {
                AppsPage.ShowCrashBanner(current ?? app, failure, suggestBroken);
                StatusText.Text = Strings.CrashStatus(app.DisplayName, failure!.Text);
            }
            else if (outcome == LaunchOutcome.NoWindow)
            {
                AppsPage.ShowCrashBanner(current ?? app, null, suggestBroken);
                StatusText.Text = Strings.ClosedNoWindowStatus(app.DisplayName);
            }
            else if (outcome == LaunchOutcome.NeedsGoogle)
            {
                crashNotes[app.Id] = Strings.NeedsGoogleTitle(app.DisplayName);
                AppsPage.ShowCrashBanner(current ?? app, null, suggestBroken, needsGoogle: true);
                StatusText.Text = Strings.NeedsGoogleTitle(app.DisplayName);
            }
            // This run may have only opened the window of an app that was running.
            else if (!Runs(app.Id))
            {
                StatusText.Text = Strings.ClosedStatus(app.DisplayName);
            }
        });
    }

    private async Task RemoveAppAsync(ManagedApp app)
    {
        LookForBackgroundApps();
        var hidden = hiddenIds.Contains(app.Id);
        if (!hidden && IsOpen(app.Id)) { AppMessageDialog.ShowError(this, Strings.AppIsOpen(app.DisplayName), Strings.AppIsOpenText); return; }
        var confirmed = AppMessageDialog.ConfirmDestructive(
            this,
            Strings.RemoveTitle(app.DisplayName),
            Strings.RemoveText(app.DisplayName) + (hidden ? "\n\n" + Strings.ClosedFirstNote : ""),
            Strings.ConfirmRemoveAndDelete);
        if (!confirmed) return;

        await WorkAsync(async () =>
        {
            await EndBackgroundRunAsync(app);
            StatusText.Text = Strings.Removing(app.DisplayName);
            var clean = await library.RemoveFromLibraryAsync(app.Id);
            prefs.PinnedAppIds.Remove(app.Id);
            prefs.AppSettings.Remove(app.Id);
            prefsStore.Save(prefs);
            if (DetailsPage.Visibility == Visibility.Visible && DetailsPage.CurrentApp?.Id == app.Id)
            {
                ShowAppsPage();
            }
            StatusText.Text = clean ? Strings.Removed(app.DisplayName)
                : Strings.RemovedPartly(app.DisplayName, library.Paths.Data(app));
        }, Strings.RemoveFailed);
    }

    private async Task ClearAppDataAsync(ManagedApp app)
    {
        LookForBackgroundApps();
        // Deleting under an open app would break it, and it would write part of its data again.
        if (!hiddenIds.Contains(app.Id) && IsOpen(app.Id)) { AppMessageDialog.ShowError(this, Strings.AppIsOpen(app.DisplayName), Strings.AppIsOpenClearText); return; }
        var confirmed = AppMessageDialog.ConfirmDestructive(
            this,
            Strings.ClearTitle(app.DisplayName),
            Strings.ClearText(app.DisplayName) + (hiddenIds.Contains(app.Id) ? "\n\n" + Strings.ClosedFirstNote : ""),
            Strings.ClearConfirm);
        if (!confirmed) return;

        await WorkAsync(async () =>
        {
            await EndBackgroundRunAsync(app);
            staleSizes.Add(app.Id);
            var clean = await Task.Run(() => FileTree.DeleteContents(library.Paths.Data(app)));
            DetailsPage.RefreshDataUsage();
            StatusText.Text = clean ? Strings.Cleared(app.DisplayName) : Strings.ClearedPartly(app.DisplayName);
        }, Strings.ClearFailed);
    }

    /// <summary>As on a phone: no question, and an open app stays open.</summary>
    private Task ClearCacheAsync(ManagedApp app) => WorkAsync(async () =>
    {
        staleSizes.Add(app.Id);
        var (bytes, all) = await Task.Run(() => AppFiles.ClearCache(library.Paths, app));
        DetailsPage.RefreshDataUsage();
        var size = FormatHelper.FormatBytes(bytes);
        StatusText.Text = all ? Strings.CacheCleared(app.DisplayName, size) : Strings.CacheClearedPartly(app.DisplayName, size);
    }, Strings.CacheNotCleared);

    // The window mode is saved without disabling the page, so keyboard focus stays on the choice.
    private async Task SetWindowModeAsync(ManagedApp app, AppWindowMode mode)
    {
        if (busy) { RefreshAll(); return; }
        try
        {
            await library.SetWindowModeAsync(app.Id, mode);
            StatusText.Text = Strings.WindowModeSaved(app.DisplayName, WindowModeLabel(mode));
        }
        catch (Exception error)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.WindowModeNotSaved, error.Message);
        }
        RefreshAll();
    }

    // The decision about a device is the engine's file (Core.DeviceAccess); a running app sees it at its next use.
    private void SetDeviceDecision(ManagedApp app, AppDevice device, DeviceDecision decision)
    {
        var name = device switch { AppDevice.Microphone => Strings.TheMicrophone, AppDevice.Location => Strings.TheLocation, AppDevice.Camera => Strings.TheCamera, _ => Strings.TheBluetooth };
        try
        {
            DeviceAccess.Set(library.Paths, app, device, decision);
            StatusText.Text = decision switch
            {
                DeviceDecision.Allowed => Strings.DeviceAllowed(name, app.DisplayName),
                DeviceDecision.Denied => Strings.DeviceBlocked(name, app.DisplayName),
                _ => Strings.DeviceAsks(name, app.DisplayName)
            };
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.DecisionNotSaved, error.Message);
            DetailsPage.RefreshDevices();
        }
    }

    private async void SetCameraPicture(ManagedApp app, bool choose)
    {
        try
        {
            if (choose)
            {
                var picker = new Microsoft.Win32.OpenFileDialog { Title = Strings.CameraPictureDialog, Filter = Strings.CameraPictureFilter };
                if (picker.ShowDialog(this) != true) return;
                var file = picker.FileName;
                await Task.Run(() =>
                {
                    var (width, height, pixels) = PictureFile.Load(file);
                    CameraPicture.Set(library.Paths, app, width, height, pixels);
                });
            }
            else CameraPicture.Clear(library.Paths, app);
            StatusText.Text = choose ? Strings.CameraPictureIsSet(app.DisplayName) : Strings.CameraPictureCleared(app.DisplayName);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.CameraPictureFailed, error is InvalidDataException ? Strings.CameraPictureUnreadable : error.Message);
        }
        DetailsPage.RefreshDevices();
    }

    private void SetNotificationDecision(ManagedApp app, DeviceDecision decision)
    {
        try
        {
            AppNotifications.Set(library.Paths, app, decision);
            StatusText.Text = decision switch
            {
                DeviceDecision.Allowed => Strings.NotificationsAllowed(app.DisplayName),
                DeviceDecision.Denied => Strings.NotificationsBlocked(app.DisplayName),
                _ => Strings.NotificationsAsk(app.DisplayName)
            };
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.DecisionNotSaved, error.Message);
            DetailsPage.RefreshDevices();
        }
    }

    private void ResetWindowPlacement(ManagedApp app)
    {
        try
        {
            StatusText.Text = library.ResetWindowPlacement(app)
                ? Strings.WindowSizeForgotten(app.DisplayName, WindowModeLabel(app.WindowMode))
                : Strings.WindowSizeNone;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.WindowSizeNotReset, error.Message);
        }
        RefreshAll();
    }

    private static string WindowModeLabel(AppWindowMode mode) => mode switch
    {
        AppWindowMode.Phone => Strings.WindowPhone,
        AppWindowMode.Tablet => Strings.WindowTablet,
        AppWindowMode.Regular => Strings.WindowRegular,
        AppWindowMode.FullScreen => Strings.WindowFull,
        _ => Strings.WindowAuto
    };

    private void OnCompatibilityListChanged(bool enabled)
    {
        prefs.CompatibilityListEnabled = enabled;
        prefsStore.Save(prefs);
        if (enabled)
        {
            compatList = compatCache.Load();
            StartCompatListRefresh();
            StatusText.Text = Strings.CompatListOn;
        }
        else
        {
            // Off: no requests, and the downloaded list is deleted.
            try { compatCache.Clear(); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            compatList = null;
            StatusText.Text = Strings.CompatListOff;
        }
        RefreshAll();
    }

    private readonly Dictionary<string, string> crashNotes = [];

    private void OpenReportDialog(ManagedApp? app) => OpenReportDialog(app, null);

    private void OpenReportDialog(ManagedApp? app, string? note)
    {
        var dialog = new ReportProblemDialog(library, app, note) { Owner = this };
        dialog.ShowDialog();
    }

    /// <summary>Copies files the user chooses into the Download folder of the app's own storage, where the
    /// app's file lists and media lists show them. Nothing is replaced: a taken name gets a number.</summary>
    private async Task CopyFilesToAppAsync(ManagedApp app)
    {
        var picker = new Microsoft.Win32.OpenFileDialog
        {
            Title = Strings.CopyFilesDialog(app.DisplayName),
            Filter = Strings.AllFilesFilter,
            Multiselect = true
        };
        if (picker.ShowDialog(this) != true) return;
        var files = picker.FileNames;
        await WorkAsync(async () =>
        {
            StatusText.Text = Strings.CopyingFiles(files.Length);
            staleSizes.Add(app.Id);
            await Task.Run(() => AppFiles.CopyIn(library.Paths, app, files));
            StatusText.Text = Strings.CopiedFiles(files.Length, app.DisplayName);
        }, Strings.CopyFailed);
    }

    private void OpenAppFiles(ManagedApp app)
    {
        try
        {
            var folder = AppFiles.Folder(library.Paths, app);
            Process.Start(new ProcessStartInfo("explorer.exe") { ArgumentList = { folder }, UseShellExecute = false });
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or System.ComponentModel.Win32Exception)
        {
            AppMessageDialog.ShowError(this, Strings.FolderNotOpened, Strings.FilesFolderNotOpened, error.Message);
        }
    }

    private void OnPinToggled(ManagedApp app, bool isPinned)
    {
        if (isPinned)
        {
            if (!prefs.PinnedAppIds.Contains(app.Id)) prefs.PinnedAppIds.Add(app.Id);
        }
        else
        {
            prefs.PinnedAppIds.Remove(app.Id);
        }
        prefsStore.Save(prefs);
        StatusText.Text = isPinned
            ? Strings.Pinned(app.DisplayName)
            : Strings.Unpinned(app.DisplayName);
        RefreshAll();
    }

    private AppGraphicsOverride GetAppGraphicsOverride(string appId) =>
        prefs.AppSettings.TryGetValue(appId, out var entry) ? entry.Graphics : AppGraphicsOverride.SystemDefault;

    private void SetAppGraphicsOverride(ManagedApp app, AppGraphicsOverride mode)
    {
        PreferencesOf(app).Graphics = mode;
        prefsStore.Save(prefs);
        StatusText.Text = Strings.AppGraphicsSaved;
    }

    private void OnEngineFolderSelected(string folder)
    {
        try
        {
            var bundle = EngineBundle.Open(folder);
            library.SaveSettings(library.Settings with { EngineBundle = bundle.Root });
            SettingsPage.ClearEngineError();
            StatusText.Text = Strings.EngineSetDone;
            RefreshAll();
        }
        catch (Exception error) when (error is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            SettingsPage.ShowEngineError(error.Message);
            StatusText.Text = Strings.EngineNotValid;
        }
    }

    private void OnUserThemeSelected(ThemeMode mode)
    {
        prefs.Theme = mode;
        prefsStore.Save(prefs);
        App.Theme.SetMode(mode);

        // Keep Core's Settings.Dark aligned for backwards compatibility with older configs.
        var darkFlag = mode == AndroDos.Desktop.Models.ThemeMode.Dark || (mode == AndroDos.Desktop.Models.ThemeMode.System && ThemeManager.IsWindowsDarkMode());
        if (library.Settings.Dark != darkFlag)
        {
            library.SaveSettings(library.Settings with { Dark = darkFlag });
        }

        StatusText.Text = App.Theme.IsHighContrastActive
            ? Strings.HighContrastNow
            : mode switch
            {
                AndroDos.Desktop.Models.ThemeMode.Dark => Strings.ThemeNowDark,
                AndroDos.Desktop.Models.ThemeMode.Light => Strings.ThemeNowLight,
                _ => Strings.ThemeNowWindows
            };
    }

    private void OnGraphicsPreferenceChanged(GraphicsPreference mode)
    {
        prefs.Graphics = mode;
        prefsStore.Save(prefs);
        SysGraphicsValue.Text = mode == GraphicsPreference.SoftwareCpu ? Strings.GraphicsSoftwareShort : Strings.GraphicsAutoShort;
        StatusText.Text = Strings.GraphicsSaved;
    }

    private void OnAutoUpdatesChanged(bool enabled)
    {
        prefs.AutoUpdatesEnabled = enabled;
        prefsStore.Save(prefs);
        SysUpdatesValue.Text = enabled ? Strings.UpdatesAutoShort : Strings.UpdatesManualShort;
    }

    private void OnLanguageChanged(string language)
    {
        prefs.Language = language;
        prefsStore.Save(prefs);
        // After the list of languages closed: everything, the list too, is written again.
        Dispatcher.InvokeAsync(() => ShowLanguage(UiLanguages.Choose(language, UiLanguages.Windows)), System.Windows.Threading.DispatcherPriority.Input);
    }

    /// <summary>At once and without a restart: XAML follows by its bindings (UiText), and what code wrote is written again.</summary>
    private void ShowLanguage(UiLanguage language)
    {
        if (UiLanguages.Current == language) return;
        UiLanguages.Use(language);
        VersionText.Text = Strings.VersionLine(Product.DisplayVersion);
        FitSidebar();
        FirstRunOverlay.ShowLanguage();
        AppsPage.ShowLanguage();
        InstallPage.ShowLanguage();
        SitePage.ShowLanguage();
        StorePage.ShowStatus(null);
        StorePage.Bind(storeCatalog, library.Apps, compatList, TranslatesArm());
        if (!updateBusy) ShowUpdateOffer(updateOffer);
        RefreshAll();
        if (!smokeRun) FileMenus.ShowLanguage();
        StatusText.Text = Strings.LanguageNow;
    }

    private void OnDefaultPermissionsChanged(bool storage, bool network)
    {
        prefs.DefaultStoragePermission = storage;
        prefs.DefaultNetworkPermission = network;
        prefsStore.Save(prefs);
    }

    private void ExportDiagnostics()
    {
        var picker = new SaveFileDialog
        {
            Filter = "JSON report (*.json)|*.json",
            FileName = "androdos-diagnostics.json",
            Title = Strings.DiagnosticsLocalDialog
        };
        if (picker.ShowDialog(this) != true) return;

        try
        {
            var file = library.ExportDiagnostics(picker.FileName);
            StatusText.Text = Strings.DiagnosticsLocalSaved;
            AppMessageDialog.ShowInfo(this, Strings.DiagnosticsSaved, Strings.DiagnosticsLocalSavedText(file));
        }
        catch (Exception error)
        {
            AppMessageDialog.ShowError(this, Strings.DiagnosticsLocalFailed, Strings.DiagnosticsLocalFailedText, error.Message);
        }
    }

    private void OpenAccessibilityDialog() => ShowLegalDialog(LegalTexts.AccessibilityTitle, LegalTexts.AccessibilityBody);
    private void OpenPrivacyDialog() => ShowLegalDialog(LegalTexts.PrivacyTitle, LegalTexts.PrivacyBody);
    private void OpenTermsDialog() => ShowLegalDialog(LegalTexts.TermsTitle, LegalTexts.TermsBody, licences: true);

    private void ShowLegalDialog(string title, string body, bool licences = false)
    {
        var dialog = new LegalDocumentDialog(title, body, licences) { Owner = this };
        dialog.ShowDialog();
    }

    private void NavApps_Click(object sender, RoutedEventArgs e) => ShowAppsPage();
    private void NavStore_Click(object sender, RoutedEventArgs e) => ShowStorePage();
    private void NavInstall_Click(object sender, RoutedEventArgs e) => ShowInstallPage();
    private void NavSettings_Click(object sender, RoutedEventArgs e) => ShowSettingsPage();
    private void NavReport_Click(object sender, RoutedEventArgs e) => OpenReportDialog(DetailsPage.Visibility == Visibility.Visible ? DetailsPage.CurrentApp : null);
    private void SidebarAccessibility_Click(object sender, RoutedEventArgs e) => OpenAccessibilityDialog();
    private void SidebarPrivacy_Click(object sender, RoutedEventArgs e) => OpenPrivacyDialog();

    private void Window_SizeChanged(object sender, SizeChangedEventArgs e) => FitSidebar();

    private void FitSidebar()
    {
        // Compact sidebar width automatically at narrow logical widths / 200% DPI scaling. English and French words are
        // longer: narrower than this, every row of the system status would take two lines and push the navigation away.
        var compact = UiLanguages.RightToLeft ? 206.0 : 232.0;
        var targetWidth = ActualWidth < 860 ? compact : 246.0;
        if (Math.Abs(SidebarColumn.Width.Value - targetWidth) > 0.5)
        {
            SidebarColumn.Width = new GridLength(targetWidth);
        }
    }

    private void Window_DragOver(object sender, DragEventArgs e)
    {
        e.Effects = !busy && e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private async void Window_Drop(object sender, DragEventArgs e)
    {
        if (busy || e.Data.GetData(DataFormats.FileDrop) is not string[] files || files.Length != 1) return;
        e.Handled = true;
        if (FirstRunOverlay.Visibility == Visibility.Visible) CompleteFirstRun();
        ShowInstallPage();
        await InstallPage.InspectFileAsync(files[0]);
    }

    private async void Window_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (busy || FirstRunOverlay.Visibility == Visibility.Visible) return;
        // Esc closes an open list first.
        if (e.Key == Key.Escape && Keyboard.FocusedElement is System.Windows.Controls.ComboBoxItem or System.Windows.Controls.ComboBox { IsDropDownOpen: true }) return;

        if (SitePage.IsVisible && SitePage.TakesKey(e)) return;

        // After a shortcut the focus is on the item of the page it opened: a screen reader says which one.
        var ctrl = (Keyboard.Modifiers & ModifierKeys.Control) == ModifierKeys.Control;
        var alt = (Keyboard.Modifiers & ModifierKeys.Alt) == ModifierKeys.Alt;

        if (ctrl && e.Key == Key.O)
        {
            e.Handled = true;
            ShowInstallPage();
            NavInstall.Focus();
            await InstallPage.PromptAndInspectAsync();
        }
        else if (ctrl && e.Key == Key.F)
        {
            e.Handled = true;
            ShowAppsPage();
            await Dispatcher.InvokeAsync(AppsPage.FocusSearchBox);
        }
        else if (ctrl && e.Key == Key.OemComma)
        {
            e.Handled = true;
            ShowSettingsPage();
            NavSettings.Focus();
        }
        else if (ctrl && e.Key is Key.D1 or Key.NumPad1)
        {
            e.Handled = true;
            ShowAppsPage();
            NavApps.Focus();
        }
        else if (ctrl && e.Key is Key.D2 or Key.NumPad2)
        {
            e.Handled = true;
            ShowInstallPage();
            NavInstall.Focus();
        }
        else if (ctrl && e.Key is Key.D4 or Key.NumPad4)
        {
            e.Handled = true;
            ShowStorePage();
            NavStore.Focus();
        }
        else if (ctrl && e.Key is Key.D3 or Key.NumPad3)
        {
            e.Handled = true;
            ShowSettingsPage();
            NavSettings.Focus();
        }
        else if (ctrl && e.Key == Key.R)
        {
            e.Handled = true;
            OpenReportDialog(DetailsPage.Visibility == Visibility.Visible ? DetailsPage.CurrentApp : null);
        }
        else if (e.Key == Key.F5)
        {
            e.Handled = true;
            staleSizes.UnionWith(appSizes.Keys);
            RefreshAll();
        }
        else if ((alt && e.Key == Key.System && e.SystemKey == (UiLanguages.RightToLeft ? Key.Right : Key.Left)) || (e.Key == Key.Escape && DetailsPage.Visibility == Visibility.Visible))
        {
            if (DetailsPage.Visibility == Visibility.Visible)
            {
                e.Handled = true;
                LeaveDetails();
            }
        }
    }

    private async Task RunSmokeCaptureAsync(string smokeOutput)
    {
        try
        {
            await Task.Delay(500);
            ShowAppsPage();
            Capture(smokeOutput);
            var markButtons = AppsPage.RenderedMarkButtons;
            var arrangement = await CaptureArrangementAsync(smokeOutput);

            ShowSettingsPage();
            await Task.Delay(150);
            Capture(smokeOutput + ".settings.png");
            var wheelMouse = await WheelAsync(SettingsPage, -120, 1);
            var wheelTouchpad = await WheelAsync(SettingsPage, -12, 10);
            var compatSwitchRendered = SettingsPage.CompatListSwitchRendered;
            var sendMarks = SettingsPage.SendMarksState;
            SettingsPage.BringCompatListIntoView();
            await Task.Delay(150);
            Capture(smokeOutput + ".settings-compat.png");

            SettingsPage.BringMicroGIntoView();
            await Task.Delay(150);
            Capture(smokeOutput + ".settings-microg.png");
            var microGSwitchOff = SettingsPage.MicroGSwitchRendered && !SettingsPage.MicroGSwitchOn && !library.MicroG.Installed;
            var microGAccountHidden = !SettingsPage.MicroGAccountRendered && !library.Settings.MicroGAccount;
            SettingsPage.ShowMicroGAccount();
            await Task.Delay(150);
            var microGAccountRendered = SettingsPage.MicroGAccountRendered;
            Capture(smokeOutput + ".settings-microg-account.png");

            // The store before the first visit, and with a made-up catalog (nothing is requested).
            ShowStorePage();
            await Task.Delay(400);
            var storeWelcome = StorePage.WelcomeRendered;
            Capture(smokeOutput + ".store-welcome.png");
            var samples = Enumerable.Range(1, 9).Select(i => new StoreApp("org.example.app" + i, i == 1 ? "Markor" : Strings.SampleStoreApp(i), Strings.SampleStoreSummary,
                Strings.SampleDeveloper, StoreGroup.Tools, "Apache-2.0", "", "1." + i, i, 5_000_000 * i, "/x.apk", new string('0', 64), new string('a', 64), 24, 35, true, "2026-12-0" + i, null, null, [])).ToList();
            var sampleList = CompatList.Parse("{\"schema\":\"androdos-compat/1\",\"updated\":\"2026-12-21\",\"entries\":[" + string.Join(",", samples.Take(7).Select(x =>
                $"{{\"package\":\"{x.Package}\",\"versionCode\":{{\"min\":{(x.VersionCode == 7 ? 6 : x.VersionCode)},\"max\":{(x.VersionCode == 7 ? 6 : x.VersionCode)}}},\"signerSha256\":\"{x.Signer}\",\"status\":\"{(x.VersionCode == 3 ? "partial" : "works")}\",\"source\":\"ci\",\"updated\":\"2026-12-21\"}}")) + "]}");
            ManagedApp Owned(StoreApp x, long version) => new(new string('1', 32), x.Identity with { VersionCode = version, VersionName = "1.0" }, EngineKind.AndroDos, new string('0', 64), x.Name, DateTimeOffset.UtcNow);
            StorePage.Bind(new StoreCatalog(1, "", DateTimeOffset.UtcNow, samples), [Owned(samples[0], 1), Owned(samples[1], 1)], sampleList);
            await Task.Delay(200);
            Capture(smokeOutput + ".store.png");
            var storeCards = StorePage.RenderedCards;
            // A download is in sight in the status bar wherever the list is scrolled and on every screen, and on the app's own button.
            ShowDownload(Strings.SampleStoreDownloading, 0.24, canCancel: true);
            StorePage.SetJob(samples[2].Package, Strings.SampleDownloadingShort);
            await Task.Delay(200);
            var storeProgressInSight = DownloadInSight;
            Capture(smokeOutput + ".store-download.png");
            StorePage.ScrollTo(1);
            await Task.Delay(100);
            storeProgressInSight &= DownloadInSight;
            var storeSearchInSight = StorePage.SearchInSight;
            Capture(smokeOutput + ".store-scrolled.png");
            StorePage.ScrollTo(0);
            ShowAppsPage();
            await Task.Delay(200);
            storeProgressInSight &= DownloadInSight;
            Capture(smokeOutput + ".library-download.png");
            NavStore.IsChecked = true;
            ShowPage(StorePage);
            await Task.Delay(200);
            StorePage.SetJob(samples[2].Package, null);
            EndDownload(null);
            storeProgressInSight &= !DownloadPanel.IsVisible;
            var storeContrast = ButtonTextContrast();
            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
            await Task.Delay(150);
            Capture(smokeOutput + ".store.dark.png");
            storeContrast = Math.Min(storeContrast, ButtonTextContrast());
            var tipContrast = await ToolTipContrastAsync(smokeOutput + ".tooltip.dark.png");
            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
            tipContrast = Math.Min(tipContrast, await ToolTipContrastAsync(smokeOutput + ".tooltip.light.png"));
            ShowSettingsPage();

            // The update card and the sidebar's button, with a made-up offer (nothing is requested).
            ShowUpdateOffer(new UpdateOffer("9.9.9-beta.1", "2026-12-22", Strings.SampleUpdateNotes,
                "AndroDos-Setup-9.9.9-beta.1-x64.exe", 193_000_000, new string('0', 64)));
            SettingsPage.BringUpdatesIntoView();
            await Task.Delay(150);
            Capture(smokeOutput + ".settings-update.png");
            var updateOfferRendered = SettingsPage.UpdateOfferRendered && SidebarUpdateButton.IsVisible;
            var buttonContrast = ButtonTextContrast();
            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
            await Task.Delay(150);
            Capture(smokeOutput + ".settings-update.dark.png");
            buttonContrast = Math.Min(buttonContrast, ButtonTextContrast());
            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
            ShowUpdateOffer(null);

            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
            ShowAppsPage();
            await Task.Delay(150);
            Capture(smokeOutput + ".dark.png");
            var darkApplied = App.Theme.IsEffectiveDark;

            // An app the user marked "עובד טוב" or "עובד חלקית" (the smoke marks one with the CLI):
            // its card in both themes, its details with the mark choices, and the "works" report dialog.
            var marked = library.Apps.FirstOrDefault(x => x.Mark is AppMark.Works or AppMark.Partial);
            var markedCard = marked is null ? null : new
            {
                Mark = marked.Mark!.Value.ToString(),
                StatusText = CompatibilityText.Label(CompatibilityOf(marked)),
                CardDarkRendered = CaptureElement(AppsPage.CardFor(marked.Id), smokeOutput + ".card.dark.png"),
                CardLightRendered = false,
                DetailsMarkChoicesRendered = false,
                DetailsCheckedMark = "",
                WorksDialogLightRendered = false,
                WorksDialogDarkRendered = false,
                WorksDialogFields = 0,
                WorksDialogPayload = "",
                WindowModeChoicesRendered = false,
                WindowModeChecked = "",
                WindowResetEnabled = false,
                WindowModeCardLightRendered = false,
                WindowModeCardDarkRendered = false,
                DevicesUnrequested = "",
                Notifications = "",
                NotificationsAsked = "",
                KeepRunning = "",
                InBackground = "",
                BackgroundRendered = false,
                Devices = "",
                DevicesCardRendered = false,
                PictureFiles = "",
            };

            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
            ShowAppsPage();
            await Task.Delay(150);
            Capture(smokeOutput + ".light.png");

            if (marked is not null && markedCard is not null)
            {
                var cardLight = CaptureElement(AppsPage.CardFor(marked.Id), smokeOutput + ".card.light.png");
                ShowDetailsPage(marked);
                await Task.Delay(150);
                DetailsPage.BringMarkChoicesIntoView();
                await Task.Delay(150);
                Capture(smokeOutput + ".details.png");
                var detailsRendered = DetailsPage.MarkChoicesRendered;
                var detailsChecked = DetailsPage.CheckedMarkText;
                // The window mode card (the smoke sets the mode with the CLI and leaves a kept size).
                DetailsPage.BringWindowModeIntoView();
                await Task.Delay(150);
                Capture(smokeOutput + ".details-window.png");
                var windowRendered = DetailsPage.WindowModeChoicesRendered;
                var windowChecked = DetailsPage.CheckedWindowModeText;
                var windowReset = DetailsPage.WindowResetEnabled;
                var windowLight = CaptureElement(DetailsPage.WindowModeCardElement, smokeOutput + ".window-mode.light.png");
                // The devices the user decides about (made-up decisions: nothing is saved).
                DetailsPage.BringPermissionsIntoView();
                var devicesUnrequested = DetailsPage.DeviceChoicesText;
                var notifications = DetailsPage.NotificationChoicesText;
                DetailsPage.BindNotifications(asks: true, requested: true, DeviceDecision.Unasked);
                DetailsPage.BindDevices(DeviceAccess.All.ToHashSet(), new Dictionary<AppDevice, DeviceDecision>
                    { [AppDevice.Microphone] = DeviceDecision.Allowed, [AppDevice.Location] = DeviceDecision.Denied, [AppDevice.Camera] = DeviceDecision.Unasked, [AppDevice.Bluetooth] = DeviceDecision.Allowed });
                DetailsPage.BindCameraPicture(true, SampleCameraPicture());
                await Task.Delay(150);
                var devices = DetailsPage.DeviceChoicesText;
                var notificationsAsked = DetailsPage.NotificationChoicesText;
                var devicesLight = CaptureElement(DetailsPage.PermissionsCardElement, smokeOutput + ".devices.light.png");
                App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
                await Task.Delay(200);
                // Each card is captured where it is in sight: the devices card is further down.
                DetailsPage.BringWindowModeIntoView();
                await Task.Delay(150);
                var windowDark = CaptureElement(DetailsPage.WindowModeCardElement, smokeOutput + ".window-mode.dark.png") && App.Theme.IsEffectiveDark;
                DetailsPage.BringPermissionsIntoView();
                await Task.Delay(150);
                var devicesDark = CaptureElement(DetailsPage.PermissionsCardElement, smokeOutput + ".devices.dark.png");
                DetailsPage.RefreshDevices();
                App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
                await Task.Delay(150);
                var (keepRunning, inBackground, backgroundRendered) = await CaptureBackgroundAsync(marked, smokeOutput);

                var dialog = new WorksReportDialog(marked, MarkReportOf(marked), asks: true) { Owner = this };
                dialog.Show();
                await Task.Delay(400);
                var dialogLight = CaptureWindow(dialog, smokeOutput + ".works-dialog.light.png");
                App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
                await Task.Delay(300);
                var dialogDark = CaptureWindow(dialog, smokeOutput + ".works-dialog.dark.png") && App.Theme.IsEffectiveDark;
                var fields = dialog.FieldCount;
                var payload = dialog.Payload;
                dialog.Close();
                App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
                ShowAppsPage();
                await Task.Delay(100);
                // The banner after a crash and the report it opens (a made-up failure: nothing ran, nothing is sent).
                var failure = new LaunchFailure(FailureKind.NativeCrash, "NATIVE-C0000005", "libgame.so");
                AppsPage.ShowCrashBanner(marked, failure, suggestBroken: true);
                await Task.Delay(150);
                Capture(smokeOutput + ".crash.png");
                var report = new ReportProblemDialog(library, marked, failure.Text) { Owner = this };
                report.Show();
                await Task.Delay(400);
                CaptureWindow(report, smokeOutput + ".report-dialog.png");
                report.Close();
                AppsPage.ClearCrashBanner();
                await Task.Delay(100);
                markedCard = markedCard with
                {
                    CardLightRendered = cardLight,
                    DetailsMarkChoicesRendered = detailsRendered,
                    DetailsCheckedMark = detailsChecked,
                    WorksDialogLightRendered = dialogLight,
                    WorksDialogDarkRendered = dialogDark,
                    WorksDialogFields = fields,
                    WorksDialogPayload = payload,
                    WindowModeChoicesRendered = windowRendered,
                    WindowModeChecked = windowChecked,
                    WindowResetEnabled = windowReset,
                    WindowModeCardLightRendered = windowLight,
                    WindowModeCardDarkRendered = windowDark,
                    DevicesUnrequested = devicesUnrequested,
                    Notifications = notifications,
                    NotificationsAsked = notificationsAsked,
                    KeepRunning = keepRunning,
                    InBackground = inBackground,
                    BackgroundRendered = backgroundRendered,
                    Devices = devices,
                    DevicesCardRendered = devicesLight && devicesDark,
                    PictureFiles = PictureFile.SelfCheck(smokeOutput + ".picture.tmp"),
                };
            }

            var licences = await CaptureLicencesAsync(smokeOutput);
            var releaseNotes = await CaptureReleaseNotesAsync(smokeOutput);
            var version = VersionText.Text;
            var languages = await CaptureLanguagesAsync(smokeOutput);
            JsonFiles.Save(smokeOutput + ".json", new
            {
                WindowRendered = true,
                Licences = licences,
                ReleaseNotes = releaseNotes,
                LibraryCount = AppsPage.DisplayedAppCount,
                SettingsRendered = true,
                LightThemeRendered = !App.Theme.IsEffectiveDark,
                DarkThemeRendered = darkApplied,
                MarkButtonsRendered = markButtons,
                Arrangement = arrangement,
                CompatListSwitchRendered = compatSwitchRendered,
                SendMarks = sendMarks,
                UpdateOfferRendered = updateOfferRendered,
                MicroGOffByDefault = microGSwitchOff,
                MicroGAccountHidden = microGAccountHidden,
                MicroGAccountRendered = microGAccountRendered,
                LowestButtonTextContrast = Math.Round(Math.Min(buttonContrast, storeContrast), 2),
                LowestToolTipContrast = Math.Round(tipContrast, 2),
                StoreWelcomeRendered = storeWelcome,
                StoreCards = storeCards,
                StoreSearchInSight = storeSearchInSight,
                StoreProgressInSight = storeProgressInSight,
                WheelMouse = Math.Round(wheelMouse, 2),
                WheelTouchpad = Math.Round(wheelTouchpad, 2),
                Version = version,
                Language = UiLanguages.CurrentCode,
                Languages = languages,
                MarkedAppCount = library.Apps.Count(x => x.Mark is not null),
                MarkedCard = markedCard,
            });
            Application.Current.Shutdown(0);
        }
        catch (Exception e)
        {
            File.WriteAllText(smokeOutput + ".error.txt", e.ToString());
            Application.Current.Shutdown(1);
        }
    }

    /// <summary>How far a page moves for some wheel messages of one size (then back to its top).</summary>
    private async Task<double> WheelAsync(System.Windows.Controls.UserControl page, int delta, int times)
    {
        var viewer = Within<System.Windows.Controls.ScrollViewer>(page).First();
        for (var i = 0; i < times; i++)
        {
            viewer.RaiseEvent(new System.Windows.Input.MouseWheelEventArgs(System.Windows.Input.Mouse.PrimaryDevice, Environment.TickCount, delta) { RoutedEvent = UIElement.MouseWheelEvent });
            await Task.Delay(30);
        }
        var moved = viewer.VerticalOffset;
        viewer.ScrollToTop();
        await Task.Delay(50);
        return moved;
    }

    private async Task<double> ToolTipContrastAsync(string path)
    {
        var tip = new System.Windows.Controls.ToolTip { Content = "org.videolan.vlc", PlacementTarget = this, IsOpen = true };
        await Task.Delay(250);
        double lowest = 0;
        foreach (var text in Within<System.Windows.Controls.TextBlock>(tip))
            if (text.Foreground is SolidColorBrush front && tip.Background is SolidColorBrush { Color.A: 255 } back) lowest = Contrast(front.Color, back.Color);
        var bitmap = new RenderTargetBitmap(Math.Max(1, (int)Math.Ceiling(tip.ActualWidth)), Math.Max(1, (int)Math.Ceiling(tip.ActualHeight)), 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(tip);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using (var file = File.Create(path)) encoder.Save(file);
        tip.IsOpen = false;
        return lowest;
    }

    private static double Contrast(Color first, Color second)
    {
        static double Luminance(Color c)
        {
            static double Part(byte v) { var s = v / 255.0; return s <= 0.04045 ? s / 12.92 : Math.Pow((s + 0.055) / 1.055, 2.4); }
            return 0.2126 * Part(c.R) + 0.7152 * Part(c.G) + 0.0722 * Part(c.B);
        }
        double a = Luminance(first), b = Luminance(second);
        return (Math.Max(a, b) + 0.05) / (Math.Min(a, b) + 0.05);
    }

    private static IEnumerable<T> Within<T>(DependencyObject parent) where T : DependencyObject
    {
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++)
        {
            var child = VisualTreeHelper.GetChild(parent, i);
            if (child is T match) yield return match;
            foreach (var inner in Within<T>(child)) yield return inner;
        }
    }

    /// <summary>The lowest WCAG contrast ratio of text against its button's own background, over the visible,
    /// enabled buttons of this window that have an opaque background.</summary>
    private double ButtonTextContrast()
    {
        UpdateLayout();
        var lowest = 21.0;
        foreach (var button in Within<System.Windows.Controls.Button>(this).Where(x => x.IsVisible && x.IsEnabled && x.Background is SolidColorBrush { Color.A: 255 }))
            foreach (var text in Within<System.Windows.Controls.TextBlock>(button).Where(x => x.IsVisible && x.Foreground is SolidColorBrush))
                lowest = Math.Min(lowest, Contrast(((SolidColorBrush)text.Foreground).Color, ((SolidColorBrush)button.Background).Color));
        return lowest;
    }

    /// <summary>One element of this window (an app card), cropped from the window's own rendering so
    /// the right-to-left layout is drawn once, as on screen.</summary>
    private bool CaptureElement(FrameworkElement? element, string path)
    {
        if (element is null || !element.IsVisible) return false;
        UpdateLayout();
        var bounds = element.TransformToAncestor(this).TransformBounds(new Rect(element.RenderSize));
        var bitmap = new RenderTargetBitmap(Math.Max(1, (int)ActualWidth), Math.Max(1, (int)ActualHeight), 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(this);
        var x = Math.Clamp((int)Math.Floor(bounds.X) - 4, 0, bitmap.PixelWidth - 1);
        var y = Math.Clamp((int)Math.Floor(bounds.Y) - 4, 0, bitmap.PixelHeight - 1);
        var width = Math.Clamp((int)Math.Ceiling(bounds.Width) + 8, 1, bitmap.PixelWidth - x);
        var height = Math.Clamp((int)Math.Ceiling(bounds.Height) + 8, 1, bitmap.PixelHeight - y);
        Save(new CroppedBitmap(bitmap, new Int32Rect(x, y, width, height)), path);
        return width > 100 && height > 60;
    }

    /// <summary>A dialog window's client area, rendered like <see cref="Capture"/>.</summary>
    private static bool CaptureWindow(Window window, string path)
    {
        window.UpdateLayout();
        var surface = (FrameworkElement)window.Content;
        var bitmap = new RenderTargetBitmap(Math.Max(1, (int)window.ActualWidth), Math.Max(1, (int)window.ActualHeight), 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(window);
        var width = Math.Clamp((int)surface.ActualWidth, 1, bitmap.PixelWidth);
        var height = Math.Clamp((int)surface.ActualHeight, 1, bitmap.PixelHeight);
        Save(new CroppedBitmap(bitmap, new Int32Rect(0, 0, width, height)), path);
        return width > 300 && height > 300;
    }

    private static void Save(BitmapSource source, string path)
    {
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(source));
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        using var output = File.Create(path);
        png.Save(output);
    }

    private void Capture(string path, Window? other = null)
    {
        var window = other ?? this;
        window.UpdateLayout();
        var surface = (FrameworkElement)window.Content;
        // Render at the Window root so WPF applies the inherited RTL transform
        // once. Rendering its content directly mirrors all text in the bitmap.
        var pixelWidth = Math.Max(1, (int)window.ActualWidth);
        var pixelHeight = Math.Max(1, (int)window.ActualHeight);
        var bitmap = new RenderTargetBitmap(pixelWidth, pixelHeight, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(window);
        var cropWidth = Math.Clamp((int)surface.ActualWidth, 1, bitmap.PixelWidth);
        var cropHeight = Math.Clamp((int)surface.ActualHeight, 1, bitmap.PixelHeight);
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(new CroppedBitmap(
            bitmap,
            new Int32Rect(0, 0, cropWidth, cropHeight))));
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        using var output = File.Create(path);
        png.Save(output);
    }
}
