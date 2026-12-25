using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using AndroDos.Core;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Views;

public partial class AppDetailsView : UserControl
{
    private ManagedApp? currentApp;
    private string currentDataPath = string.Empty;
    private AppPaths? currentPaths;
    private bool syncing;

    public AppDetailsView()
    {
        InitializeComponent();
    }

    public ManagedApp? CurrentApp => currentApp;

    public event Action? BackRequested;
    public event Action<ManagedApp>? LaunchRequested;
    public event Action<ManagedApp, bool>? PinToggled;
    public event Action<ManagedApp>? ReportRequested;
    public event Action<ManagedApp>? RemoveRequested;
    public event Action<ManagedApp>? CopyFilesRequested;
    public event Action<ManagedApp>? OpenFilesRequested;
    public event Action<ManagedApp>? ClearDataRequested;
    public event Action<ManagedApp>? ClearCacheRequested;
    public event Action<ManagedApp, AppGraphicsOverride>? GraphicsOverrideChanged;
    public event Action<string>? StatusMessage;
    /// <summary>The user chose a mark (null: clear it).</summary>
    public event Action<ManagedApp, AppMark?>? MarkRequested;
    public event Action<ManagedApp>? WorksReportRequested;

    /// <summary>What happened to the mark: sent, waits, or only here (then a button offers to send this one).</summary>
    public void ShowMarkSending(string note, bool offer)
    {
        MarkSendingText.Text = note;
        MarkSendingText.Visibility = note.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        SendWorksReportButton.Visibility = offer ? Visibility.Visible : Visibility.Collapsed;
    }
    /// <summary>The user chose a window mode.</summary>
    public event Action<ManagedApp, AppWindowMode>? WindowModeRequested;
    /// <summary>The user asked to forget the window size and position kept from earlier runs.</summary>
    public event Action<ManagedApp>? WindowResetRequested;
    /// <summary>The user decided about the microphone, location, camera or Bluetooth for the app.</summary>
    public event Action<ManagedApp, AppDevice, DeviceDecision>? DeviceDecisionRequested;
    /// <summary>The user wants a picture in the webcam's place, or no longer (false).</summary>
    public event Action<ManagedApp, bool>? CameraPictureRequested;
    /// <summary>The user decided about the app's notifications.</summary>
    public event Action<ManagedApp, DeviceDecision>? NotificationDecisionRequested;

    public void BindApp(
        ManagedApp app,
        AppPaths paths,
        ApkIconLoader iconLoader,
        bool isPinned,
        bool isRunning,
        AppGraphicsOverride graphicsOverride,
        EffectiveCompatibility compatibility,
        bool windowPlacementSaved = false)
    {
        currentApp = app;
        syncing = true;
        try
        {
            var info = app.Identity;
            var apkPath = paths.Apk(app.Sha256);
            currentDataPath = paths.Data(app);
            currentPaths = paths;

            AppNameTitle.Text = app.DisplayName;
            System.Windows.Automation.AutomationProperties.SetName(CopyNameButton, app.DisplayName);
            var status = CompatibilityText.StatusOf(compatibility);
            StatusBadge.Kind = CompatibilityText.PillOf(status);
            StatusBadge.CustomText = CompatibilityText.Label(compatibility);
            MarkWorksRadio.IsChecked = app.Mark == AppMark.Works;
            MarkPartialRadio.IsChecked = app.Mark == AppMark.Partial;
            MarkBrokenRadio.IsChecked = app.Mark == AppMark.Broken;
            MarkNoneRadio.IsChecked = app.Mark is null;
            RunningBadge.Visibility = isRunning ? Visibility.Visible : Visibility.Collapsed;

            PackageIdMeta.Text = info.Package;
            VersionMeta.Text = string.IsNullOrWhiteSpace(info.VersionName)
                ? info.VersionCode.ToString()
                : $"{info.VersionName} ({info.VersionCode})";
            var apkSize = FormatHelper.GetFileSizeText(apkPath);
            SizeMeta.Text = apkSize;
            InstalledDateMeta.Text = app.FirstImportedAt is null
                ? Strings.InstalledOn(FormatHelper.FormatDate(app.InstalledAt))
                : Strings.InstalledAndUpdatedOn(FormatHelper.FormatDate(app.InstalledAt), FormatHelper.FormatDate(app.ImportedAt));

            var icon = iconLoader.TryLoadIcon(app, paths);
            if (icon is not null)
            {
                AppIconImage.Source = icon;
                AppIconBorder.Visibility = Visibility.Visible;
                AppTileBorder.Visibility = Visibility.Collapsed;
            }
            else
            {
                AppIconBorder.Visibility = Visibility.Collapsed;
                AppTileBorder.Visibility = Visibility.Visible;
                AppTileLetter.Text = ApkIconLoader.GetMonogramLetter(app.DisplayName, info.Package);
                var paletteIndex = ApkIconLoader.GetPaletteIndex(info.Package);
                AppTileBorder.SetResourceReference(Border.BackgroundProperty, $"Tile{paletteIndex}BgBrush");
                AppTileBorder.SetResourceReference(Border.BorderBrushProperty, $"Tile{paletteIndex}BorderBrush");
                AppTileLetter.SetResourceReference(TextBlock.ForegroundProperty, $"Tile{paletteIndex}FgBrush");
            }

            UpdatePinVisual(isPinned);

            var explanation = compatibility.Origin switch
            {
                CompatOrigin.User => Strings.CompatYours(CompatibilityText.Label(compatibility)),
                CompatOrigin.List when compatibility.Entry?.Source == CompatSource.Ci =>
                    Strings.CompatTested(UiFormat.Day(compatibility.Entry.Updated), CompatibilityText.Label(compatibility)),
                CompatOrigin.List =>
                    Strings.CompatReports(UiFormat.Day(compatibility.Entry?.Updated), CompatibilityText.Label(compatibility)),
                _ => Strings.CompatNone
            };
            CompatibilityExplanationText.Text = InstallRefusals.IsTranslated(info.Abis)
                ? explanation + " " + FormatHelper.TranslatedNote
                : explanation;

            if (info.Internet)
            {
                NetworkPermCaption.Text = Strings.NetworkAskedText;
                NetworkPermPill.Kind = StatusPillKind.Info;
                NetworkPermPill.CustomText = Strings.NetworkOnByManifest;
            }
            else
            {
                NetworkPermCaption.Text = Strings.NetworkNotAskedText;
                NetworkPermPill.Kind = StatusPillKind.Works;
                NetworkPermPill.CustomText = Strings.Blocked;
            }

            BindWindowMode(app.WindowMode, windowPlacementSaved);
            RefreshDevices();

            GraphicsOverrideCombo.SelectedIndex = graphicsOverride switch
            {
                AppGraphicsOverride.GpuAuto => 1,
                AppGraphicsOverride.SoftwareCpu => 2,
                _ => 0
            };

            var dataBytes = AppSizes.Data(currentDataPath, 5000);
            DataFolderLabel.Text = Strings.DataFolderText(apkSize, FormatHelper.FormatBytes(dataBytes));
            DataFolderPathText.Text = currentDataPath;

            KvPackageText.Text = info.Package;
            KvSdkText.Text = $"SDK {info.MinSdk} / SDK {info.TargetSdk}";
            KvAbiText.Text = FormatHelper.DescribeAbis(info.Abis);
            KvSignatureEngineText.Text = Strings.SchemeAndEngine(info.Scheme == 1 ? Strings.SchemeJar : $"APK Signature Scheme v{info.Scheme}", app.Engine);

            SignerShaText.Text = FormatHelper.FormatSha256(info.Signers);
            ApkShaText.Text = FormatHelper.FormatSha256(app.Sha256);
        }
        finally
        {
            syncing = false;
        }
    }

    /// <summary>Reads the decisions again: the engine's question may have been answered meanwhile.</summary>
    public void RefreshDevices()
    {
        if (currentApp is not { } app || currentPaths is not { } paths) return;
        try
        {
            var permissions = ApkFiles.ReadManifest(paths.Apk(app.Sha256)).Permissions;
            var requested = DeviceAccess.Requested(permissions);
            BindDevices(requested, DeviceAccess.Read(paths, app));
            BindCameraPicture(requested.Contains(AppDevice.Camera), CameraPicture.Read(paths, app));
            BindNotifications(AppNotifications.Asks(app), permissions.Contains(AppNotifications.Permission), AppNotifications.Read(paths, app));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            BindDevices(null, null);
            BindCameraPicture(false, null);
            BindNotifications(false, false, null);
        }
    }

    /// <summary>The app's notifications. Asks: an app for Android 13 or newer, which shows none before its user
    /// agreed, and none at all when its manifest does not request them. Without a decision nothing can be chosen.</summary>
    public void BindNotifications(bool asks, bool requested, DeviceDecision? decision)
    {
        var before = syncing;
        syncing = true;
        try
        {
            var open = decision is not null && (requested || !asks);
            NotificationsAskRadio.IsChecked = open && decision == DeviceDecision.Unasked;
            NotificationsAllowedRadio.IsChecked = open && decision == DeviceDecision.Allowed;
            NotificationsDeniedRadio.IsChecked = open && decision == DeviceDecision.Denied;
            NotificationsAskRadio.Visibility = asks ? Visibility.Visible : Visibility.Collapsed;
            NotificationAccessChoices.Visibility = open ? Visibility.Visible : Visibility.Collapsed;
            NotificationAccessCaption.Text = decision is null ? Strings.DecisionNotRead
                : !open ? Strings.NotificationsNotAsked
                : NotificationExplanation(decision.Value);
        }
        finally { syncing = before; }
    }

    /// <summary>The user chose whether the app keeps running after its window closed.</summary>
    public event Action<ManagedApp, bool>? KeepRunningRequested;
    /// <summary>The user ends the app that runs in the background.</summary>
    public event Action<ManagedApp>? BackgroundCloseRequested;

    /// <param name="keeps">The choice; null when it could not be read, and then nothing can be chosen.</param>
    /// <param name="able">The installed engine can keep an app in the background.</param>
    public void BindKeepRunning(bool? keeps, bool able)
    {
        var before = syncing;
        syncing = true;
        try
        {
            KeepRunningSwitch.IsChecked = able && keeps == true;
            KeepRunningSwitch.IsEnabled = able && keeps is not null;
            KeepRunningText.Text = !able ? Strings.KeepRunningOldEngine : keeps is null ? Strings.DecisionNotRead
                : keeps.Value ? Strings.KeepRunningOnText : Strings.KeepRunningOffText;
        }
        finally { syncing = before; }
    }

    /// <summary>The user chose whether ads are blocked in this app.</summary>
    public event Action<ManagedApp, bool>? BlockAdsRequested;

    /// <param name="all">Ads are blocked in the apps at all (the settings).</param>
    /// <param name="able">The installed engine can block them.</param>
    public void BindBlockAds(ManagedApp app, bool all, bool able)
    {
        var before = syncing;
        syncing = true;
        try
        {
            RefusedAdsText.Visibility = RefusedSitesCard.Visibility = Visibility.Collapsed;
            var can = able && all && app.Identity.Internet;
            BlockAdsHereSwitch.IsEnabled = can;
            BlockAdsHereSwitch.IsChecked = can && app.ShowsAds != true;
            BlockAdsHereText.Text = !app.Identity.Internet ? Strings.BlockAdsNoInternet : !able ? Strings.BlockAdsOldEngine : !all ? Strings.BlockAdsAllOffText
                : app.ShowsAds == true ? Strings.BlockAdsHereOffText : Strings.BlockAdsHereOnText;
        }
        finally { syncing = before; }
    }

    /// <summary>What the last run said, so that the user can see whether the blocking is what changed the app.</summary>
    public void ShowRefusedAds(AdBlocking.Refusals? last)
    {
        RefusedAdsText.Visibility = last is null ? Visibility.Collapsed : Visibility.Visible;
        RefusedAdsText.Text = last switch { null => "", { Count: 0 } => Strings.RefusedAdsNone, { More: true } => Strings.RefusedAdsMore(last.Count), _ => Strings.RefusedAds(last.Count) };
    }

    /// <summary>A count alone: which sites they were is written nowhere.</summary>
    public void ShowRefusedSites(SiteBlocking.Refusals? last)
    {
        RefusedSitesCard.Visibility = last is null ? Visibility.Collapsed : Visibility.Visible;
        RefusedSitesText.Text = last is null ? "" : (last.Count == 0 ? Strings.RefusedSitesNone : Strings.RefusedSites(last.Count, last.More)) + (last.NoAnswer ? " " + Strings.RefusedSitesNoAnswer : "");
    }

    private void BlockAdsHereSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var blocks = BlockAdsHereSwitch.IsChecked == true;
        BlockAdsHereText.Text = blocks ? Strings.BlockAdsHereOnText : Strings.BlockAdsHereOffText;
        BlockAdsRequested?.Invoke(currentApp, blocks);
    }

    public void ShowRunning(bool runs, bool inBackground, bool hasNotice)
    {
        NoticeDot.Visibility = NoticeText.Visibility = hasNotice ? Visibility.Visible : Visibility.Collapsed;
        RunningBadge.Visibility = runs ? Visibility.Visible : Visibility.Collapsed;
        RunningBadge.Kind = inBackground ? StatusPillKind.Background : StatusPillKind.Running;
        BackgroundNowRow.Visibility = inBackground ? Visibility.Visible : Visibility.Collapsed;
        System.Windows.Automation.AutomationProperties.SetName(BackgroundCloseButton, Strings.CloseNamed(currentApp?.DisplayName));
    }

    private void KeepRunningSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var keeps = KeepRunningSwitch.IsChecked == true;
        KeepRunningText.Text = keeps ? Strings.KeepRunningOnText : Strings.KeepRunningOffText;
        KeepRunningRequested?.Invoke(currentApp, keeps);
    }

    private void BackgroundClose_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is { } app) BackgroundCloseRequested?.Invoke(app);
    }

    /// <summary>For the smoke run: the switch as it stands on the screen, and whether Close is offered.</summary>
    public string KeepRunningState => !KeepRunningSwitch.IsVisible ? "" : (KeepRunningSwitch.IsChecked == true ? "on" : "off")
        + (KeepRunningSwitch.IsEnabled ? "" : ",disabled") + (BackgroundCloseButton.IsVisible ? ",close" : "");
    public void ToggleKeepRunning() => KeepRunningSwitch.IsChecked = KeepRunningSwitch.IsChecked != true;
    public FrameworkElement BackgroundCardElement => BackgroundCard;
    public void BringBackgroundIntoView() => BackgroundCard.BringIntoView();

    private static string NotificationExplanation(DeviceDecision decision) => decision switch
    {
        DeviceDecision.Allowed => Strings.NotificationsAllowedText,
        DeviceDecision.Denied => Strings.NotificationsBlockedText,
        _ => Strings.NotificationsAskText
    };

    private void NotificationRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var decision = sender == NotificationsAllowedRadio ? DeviceDecision.Allowed
            : sender == NotificationsDeniedRadio ? DeviceDecision.Denied : DeviceDecision.Unasked;
        NotificationAccessCaption.Text = NotificationExplanation(decision);
        NotificationDecisionRequested?.Invoke(currentApp, decision);
    }

    /// <summary>For the smoke run: the choices on screen and the chosen one.</summary>
    public string NotificationChoicesText => !NotificationAccessChoices.IsVisible ? "" : (NotificationsAskRadio.IsVisible ? "ask/" : "") + "allowed/denied=" +
        (NotificationsAllowedRadio.IsChecked == true ? "allowed" : NotificationsDeniedRadio.IsChecked == true ? "denied" : NotificationsAskRadio.IsChecked == true ? "ask" : "none");

    /// <summary>The four devices: what the app asks for and what the user decided. Without the facts (a file that
    /// cannot be read) nothing can be chosen.</summary>
    public void BindDevices(IReadOnlySet<AppDevice>? requested, IReadOnlyDictionary<AppDevice, DeviceDecision>? decisions)
    {
        var before = syncing;
        syncing = true;
        try
        {
            foreach (var device in DeviceAccess.All)
            {
                var row = DeviceRow(device);
                var known = requested is not null && decisions is not null;
                var wanted = known && requested!.Contains(device);
                var decision = known ? decisions![device] : DeviceDecision.Unasked;
                row.Ask.IsChecked = wanted && decision == DeviceDecision.Unasked;
                row.Allowed.IsChecked = wanted && decision == DeviceDecision.Allowed;
                row.Denied.IsChecked = wanted && decision == DeviceDecision.Denied;
                row.Choices.Visibility = wanted ? Visibility.Visible : Visibility.Collapsed;
                row.Caption.Text = !known ? Strings.DecisionNotRead
                    : !wanted ? Strings.DeviceNotAsked
                    : DeviceExplanation(decision);
            }
        }
        finally { syncing = before; }
    }

    /// <summary>The picture in the webcam's place, for an app that asks for the camera.</summary>
    public void BindCameraPicture(bool camera, (int Width, int Height, byte[] Bgrx)? picture)
    {
        CameraPicturePanel.Visibility = camera ? Visibility.Visible : Visibility.Collapsed;
        CameraPictureText.Text = picture is null ? Strings.CameraPictureNone : Strings.CameraPictureSet;
        CameraPictureImage.Source = picture is { } shown ? PictureFile.Shown(shown.Width, shown.Height, shown.Bgrx) : null;
        CameraPictureFrame.Visibility = CameraPictureClearButton.Visibility = picture is null ? Visibility.Collapsed : Visibility.Visible;
    }

    private void CameraPictureChoose_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) CameraPictureRequested?.Invoke(currentApp, true);
    }

    private void CameraPictureClear_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is null) return;
        CameraPictureChooseButton.Focus();  // the pressed button goes
        CameraPictureRequested?.Invoke(currentApp, false);
    }

    private static string DeviceExplanation(DeviceDecision decision) => decision switch
    {
        DeviceDecision.Allowed => Strings.DeviceAllowedText,
        DeviceDecision.Denied => Strings.DeviceBlockedText,
        _ => Strings.DeviceAskText
    };

    private (RadioButton Ask, RadioButton Allowed, RadioButton Denied, WrapPanel Choices, TextBlock Caption) DeviceRow(AppDevice device) => device switch
    {
        AppDevice.Microphone => (MicrophoneAskRadio, MicrophoneAllowedRadio, MicrophoneDeniedRadio, MicrophoneAccessChoices, MicrophoneAccessCaption),
        AppDevice.Location => (LocationAskRadio, LocationAllowedRadio, LocationDeniedRadio, LocationAccessChoices, LocationAccessCaption),
        AppDevice.Camera => (CameraAskRadio, CameraAllowedRadio, CameraDeniedRadio, CameraAccessChoices, CameraAccessCaption),
        _ => (BluetoothAskRadio, BluetoothAllowedRadio, BluetoothDeniedRadio, BluetoothAccessChoices, BluetoothAccessCaption)
    };

    private void DeviceRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        foreach (var device in DeviceAccess.All)
        {
            var row = DeviceRow(device);
            var decision = sender == row.Ask ? DeviceDecision.Unasked : sender == row.Allowed ? DeviceDecision.Allowed
                : sender == row.Denied ? DeviceDecision.Denied : (DeviceDecision?)null;
            if (decision is null) continue;
            row.Caption.Text = DeviceExplanation(decision.Value);
            DeviceDecisionRequested?.Invoke(currentApp, device, decision.Value);
        }
    }

    /// <summary>For the smoke run: the chosen decision of each device whose choices are on screen.</summary>
    public string DeviceChoicesText => string.Join(' ', DeviceAccess.All.Select(x => (Device: x, Row: DeviceRow(x))).Where(x => x.Row.Choices.IsVisible)
        .Select(x => DeviceAccess.EngineName(x.Device) + "=" + (x.Row.Allowed.IsChecked == true ? "allowed" : x.Row.Denied.IsChecked == true ? "denied"
            : x.Row.Ask.IsChecked == true ? "ask" : "none")));
    public FrameworkElement PermissionsCardElement => PermissionsCard;
    public void BringPermissionsIntoView() => PermissionsCard.BringIntoView();

    private void BindWindowMode(AppWindowMode mode, bool placementSaved)
    {
        WindowAutoRadio.IsChecked = mode == AppWindowMode.Automatic;
        WindowPhoneRadio.IsChecked = mode == AppWindowMode.Phone;
        WindowTabletRadio.IsChecked = mode == AppWindowMode.Tablet;
        WindowRegularRadio.IsChecked = mode == AppWindowMode.Regular;
        WindowFullScreenRadio.IsChecked = mode == AppWindowMode.FullScreen;
        WindowModeExplanationText.Text = WindowModeExplanation(mode);
        WindowPlacementText.Text = placementSaved
            ? Strings.WindowKept
            : Strings.WindowNotKept;
        ResetWindowButton.IsEnabled = placementSaved;
    }

    public static string WindowModeExplanation(AppWindowMode mode) => mode switch
    {
        AppWindowMode.Phone => Strings.WindowPhoneText,
        AppWindowMode.Tablet => Strings.WindowTabletText,
        AppWindowMode.Regular => Strings.WindowRegularText,
        AppWindowMode.FullScreen => Strings.WindowFullText,
        _ => Strings.WindowAutoText
    };

    /// <summary>For the smoke run: the window mode choices and the reset control are on screen.</summary>
    public bool WindowModeChoicesRendered => WindowModeChoicesPanel.IsVisible && WindowAutoRadio.IsVisible && WindowPhoneRadio.IsVisible
        && WindowTabletRadio.IsVisible && WindowRegularRadio.IsVisible && WindowFullScreenRadio.IsVisible && ResetWindowButton.IsVisible;
    public string CheckedWindowModeText => WindowAutoRadio.IsChecked == true ? "Automatic"
        : WindowPhoneRadio.IsChecked == true ? "Phone"
        : WindowTabletRadio.IsChecked == true ? "Tablet"
        : WindowRegularRadio.IsChecked == true ? "Regular"
        : WindowFullScreenRadio.IsChecked == true ? "FullScreen" : "";
    public bool WindowResetEnabled => ResetWindowButton.IsEnabled;
    public FrameworkElement WindowModeCardElement => WindowModeCard;
    public void BringWindowModeIntoView() => WindowModeCard.BringIntoView();

    /// <summary>For the smoke run: the mark choices are on screen.</summary>
    public bool MarkChoicesRendered => MarkChoicesPanel.IsVisible && MarkWorksRadio.IsVisible && MarkPartialRadio.IsVisible
        && MarkBrokenRadio.IsVisible && MarkNoneRadio.IsVisible;
    public string CheckedMarkText => MarkWorksRadio.IsChecked == true ? "Works"
        : MarkPartialRadio.IsChecked == true ? "Partial"
        : MarkBrokenRadio.IsChecked == true ? "Broken"
        : MarkNoneRadio.IsChecked == true ? "None" : "";
    public void BringMarkChoicesIntoView() => MarkGroupLabel.BringIntoView(new Rect(0, -120, 10, 320));

    public void SetRunningState(bool isRunning)
    {
        RunningBadge.Visibility = isRunning ? Visibility.Visible : Visibility.Collapsed;
    }

    public void RefreshDataUsage()
    {
        if (currentApp is null || string.IsNullOrWhiteSpace(currentDataPath)) return;
        var dataBytes = AppSizes.Data(currentDataPath, 5000);
        DataFolderLabel.Text = Strings.DataFolderText(SizeMeta.Text, FormatHelper.FormatBytes(dataBytes));
    }

    private void UpdatePinVisual(bool isPinned)
    {
        PinToggle.IsChecked = isPinned;
        PinToggleLabel.Text = isPinned ? Strings.PinnedToTop : Strings.PinTip;
    }

    private void OnViewSizeChanged(object sender, SizeChangedEventArgs e)
    {
        TechKvGrid.Columns = e.NewSize.Width < 560 ? 1 : 2;
    }

    private void BackButton_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();

    private void Launch_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) LaunchRequested?.Invoke(currentApp);
    }

    private void PinToggle_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is null) return;
        var pinned = PinToggle.IsChecked == true;
        UpdatePinVisual(pinned);
        PinToggled?.Invoke(currentApp, pinned);
    }

    private void Report_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) ReportRequested?.Invoke(currentApp);
    }

    private void MarkRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        AppMark? mark = sender == MarkWorksRadio ? AppMark.Works
            : sender == MarkPartialRadio ? AppMark.Partial
            : sender == MarkBrokenRadio ? AppMark.Broken
            : null;
        if (mark == currentApp.Mark) return;
        MarkRequested?.Invoke(currentApp, mark);
    }

    private void WindowModeRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var mode = sender == WindowPhoneRadio ? AppWindowMode.Phone
            : sender == WindowTabletRadio ? AppWindowMode.Tablet
            : sender == WindowRegularRadio ? AppWindowMode.Regular
            : sender == WindowFullScreenRadio ? AppWindowMode.FullScreen
            : AppWindowMode.Automatic;
        if (mode == currentApp.WindowMode) return;
        WindowModeExplanationText.Text = WindowModeExplanation(mode);
        WindowModeRequested?.Invoke(currentApp, mode);
    }

    private void ResetWindow_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) WindowResetRequested?.Invoke(currentApp);
    }

    private void SendWorksReport_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) WorksReportRequested?.Invoke(currentApp);
    }

    private void Remove_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) RemoveRequested?.Invoke(currentApp);
    }

    private void GraphicsOverrideCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var next = GraphicsOverrideCombo.SelectedIndex switch
        {
            1 => AppGraphicsOverride.GpuAuto,
            2 => AppGraphicsOverride.SoftwareCpu,
            _ => AppGraphicsOverride.SystemDefault
        };
        GraphicsOverrideChanged?.Invoke(currentApp, next);
    }

    private void OpenDataFolder_Click(object sender, RoutedEventArgs e)
    {
        if (string.IsNullOrWhiteSpace(currentDataPath)) return;
        try
        {
            Directory.CreateDirectory(currentDataPath);
            Process.Start(new ProcessStartInfo(currentDataPath) { UseShellExecute = true });
        }
        catch (Exception error)
        {
            StatusMessage?.Invoke(Strings.DataFolderNotOpened(error.Message));
        }
    }

    private void CopyFiles_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) CopyFilesRequested?.Invoke(currentApp);
    }

    private void OpenFiles_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) OpenFilesRequested?.Invoke(currentApp);
    }

    private void ClearCache_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) ClearCacheRequested?.Invoke(currentApp);
    }

    private void ClearAppData_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) ClearDataRequested?.Invoke(currentApp);
    }

    private void CopyName_Click(object sender, RoutedEventArgs e) => Copy(AppNameTitle.Text, Strings.AppNameCopied);
    private void CopySignerHash_Click(object sender, RoutedEventArgs e) => Copy(SignerShaText.Text, Strings.SignerCopied);
    private void CopyApkHash_Click(object sender, RoutedEventArgs e) => Copy(ApkShaText.Text, Strings.ApkDigestCopied);

    private void Copy(string text, string done)
    {
        if (string.IsNullOrWhiteSpace(text)) return;
        try { Clipboard.SetText(text); }
        catch (System.Runtime.InteropServices.ExternalException) { StatusMessage?.Invoke(Strings.NotCopied); return; }  // another program holds the clipboard
        StatusMessage?.Invoke(done);
    }
}
