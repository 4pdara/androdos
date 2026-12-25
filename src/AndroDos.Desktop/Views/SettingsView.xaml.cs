using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using Microsoft.Win32;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Models;
using ThemeMode = AndroDos.Desktop.Models.ThemeMode;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Views;

public partial class SettingsView : UserControl
{
    private bool syncing;
    private string currentEngineFolder = string.Empty;
    private string currentDataRoot = string.Empty;
    private string currentLogsPath = string.Empty;

    public SettingsView()
    {
        InitializeComponent();
    }

    public event Action<string>? EngineFolderSelected;
    public event Action<ThemeMode>? ThemeChanged;
    public event Action<GraphicsPreference>? GraphicsChanged;
    public event Action<bool>? AutoUpdatesChanged;
    public event Action<bool>? CloseToClockChanged;
    public event Action<bool>? MicroGChanged;
    public event Action<bool>? MicroGAccountChanged;
    public event Action<bool>? MicroGPushChanged;
    public event Action<bool>? BlockAdsChanged;
    public event Action<bool>? GoogleChanged;
    /// <summary>A kind of <see cref="SiteBlocking.Kinds"/>, or "youtube", and whether it is now to be blocked.</summary>
    public event Action<string, bool>? SiteKindChanged;
    public event Action? SiteListsRequested;
    public event Action<bool>? BlockBrowsersChanged;
    public event Action? AppListsRequested;
    /// <summary>True: lock the blocking; false: unlock it.</summary>
    public event Action<bool>? LockRequested;
    public event Action? UpdateCheckRequested;
    public event Action? UpdateInstallRequested;
    public event Action? ReleaseNotesRequested;
    public event Action<bool>? CompatibilityListChanged;
    public event Action<bool>? SendMarksChanged;
    public event Action<string>? LanguageChanged;
    public event Action<bool, bool>? DefaultPermissionsChanged;
    public event Action? ExportDiagnosticsRequested;
    public event Action? AccessibilityRequested;
    public event Action? PrivacyRequested;
    public event Action? TermsRequested;
    public event Action<string>? StatusMessage;

    public void BindState(
        LibraryService library,
        DesktopPreferences prefs,
        bool isHighContrast)
    {
        syncing = true;
        try
        {
            currentEngineFolder = library.Settings.EngineBundle;
            currentDataRoot = library.Paths.DataRoot;
            currentLogsPath = library.Paths.Logs;

            var configured = library.EngineConfigured();
            EnginePathBox.Text = currentEngineFolder;
            OpenEngineFolderButton.IsEnabled = !string.IsNullOrWhiteSpace(currentEngineFolder) && Directory.Exists(currentEngineFolder);

            if (configured)
            {
                EngineStatusPill.Kind = StatusPillKind.Works;
                EngineStatusPill.CustomText = Strings.EngineSet;
                ClearEngineError();
            }
            else if (string.IsNullOrWhiteSpace(currentEngineFolder))
            {
                EngineStatusPill.Kind = StatusPillKind.NotTested;
                EngineStatusPill.CustomText = Strings.EngineNotSet;
                ClearEngineError();
            }
            else
            {
                EngineStatusPill.Kind = StatusPillKind.Broken;
                EngineStatusPill.CustomText = Strings.EngineIncomplete;
                ShowEngineError(Strings.EngineIncompleteText);
            }

            GpuAutoRadio.IsChecked = prefs.Graphics == GraphicsPreference.GpuAuto;
            SoftwareCpuRadio.IsChecked = prefs.Graphics == GraphicsPreference.SoftwareCpu;

            ThemeSystemRadio.IsChecked = prefs.Theme == ThemeMode.System;
            ThemeLightRadio.IsChecked = prefs.Theme == ThemeMode.Light;
            ThemeDarkRadio.IsChecked = prefs.Theme == ThemeMode.Dark;
            HighContrastActiveBanner.Visibility = isHighContrast ? Visibility.Visible : Visibility.Collapsed;

            StoragePathBox.Text = currentDataRoot;
            var appCount = library.Apps.Count;
            var dataBytes = FormatHelper.GetDirectorySizeBytes(currentDataRoot);
            var freeSpace = FormatHelper.GetDriveFreeSpaceSummary(currentDataRoot);
            StorageUsageText.Text = Strings.StorageUsed(FormatHelper.FormatBytes(dataBytes), appCount) + (string.IsNullOrEmpty(freeSpace) ? "" : " • " + freeSpace);

            DefaultStorageSwitch.IsChecked = prefs.DefaultStoragePermission;
            DefaultNetworkSwitch.IsChecked = prefs.DefaultNetworkPermission;

            LanguageCombo.SelectedIndex = (int)UiLanguages.Current;

            CloseToClockSwitch.IsChecked = prefs.CloseToClock;
            CloseToClockText.Text = prefs.CloseToClock ? Strings.CloseToClockOn : Strings.CloseToClockOff;
            AutoUpdatesSwitch.IsChecked = prefs.AutoUpdatesEnabled;
            UpdatesCaptionText.Text = Strings.YourVersion(Product.DisplayVersion, prefs.AutoUpdatesEnabled ? Strings.UpdatesAutoText : Strings.UpdatesManualText);

            BlockAdsSwitch.IsChecked = library.Settings.BlockAds == true;
            BlockAdsStatusText.Text = library.Settings.BlockAds == true ? Strings.BlockAdsOn : Strings.BlockAdsOff;
            BindBlocking(library.Settings, library.LockedBlocking() is not null);
            MicroGSwitch.IsChecked = library.Settings.MicroG && library.MicroG.Installed;
            MicroGStatusText.Text = MicroGSwitch.IsChecked == true ? Strings.MicroGOnVersion(Core.MicroG.Version) : Strings.MicroGOff;
            MicroGAccountPanel.Visibility = MicroGSwitch.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;
            MicroGAccountSwitch.IsChecked = library.Settings.MicroGAccount;
            MicroGAccountStatusText.Text = library.Settings.MicroGAccount ? Strings.MicroGAccountOn : Strings.MicroGAccountOff;
            MicroGPushPanel.Visibility = MicroGSwitch.IsChecked == true && library.Settings.MicroGAccount ? Visibility.Visible : Visibility.Collapsed;
            MicroGPushSwitch.IsChecked = library.Settings.WakesApps;
            MicroGPushStatusText.Text = library.Settings.WakesApps ? Strings.MicroGPushOn : Strings.MicroGPushOff;
            GooglePanel.Visibility = library.Google.Offered ? Visibility.Visible : Visibility.Collapsed;
            GoogleSwitch.IsChecked = library.Settings.Google && library.Google.Installed;
            GoogleStatusText.Text = GoogleSwitch.IsChecked == true ? Strings.GoogleOn : Strings.GoogleOff;

            SendMarksSwitch.IsChecked = prefs.SendMarks == true;
            CompatListSwitch.IsChecked = prefs.CompatibilityListEnabled;
            var compat = new CompatCache(library.Paths);
            var list = compat.Load();
            CompatListStatusText.Text = !prefs.CompatibilityListEnabled
                ? Strings.CompatListIsOff
                : list is null
                    ? Strings.CompatListNoneYet
                    : compat.Current.LastSuccessUtc is { } at
                        ? Strings.CompatListStateAnd(UiFormat.Day(list.Updated), list.Entries.Count, FormatHelper.FormatDate(at))
                        : Strings.CompatListState(UiFormat.Day(list.Updated), list.Entries.Count);
        }
        finally
        {
            syncing = false;
        }
    }

    public bool CompatListSwitchRendered => CompatListSwitch.IsVisible;
    /// <summary>For the smoke run: "off" until the user agreed.</summary>
    public string SendMarksState => !SendMarksSwitch.IsVisible ? "" : SendMarksSwitch.IsChecked == true ? "on" : "off";
    public void BringCompatListIntoView() => CompatListLabel.BringIntoView(new Rect(0, -60, 10, 260));

    public void ShowEngineError(string message)
    {
        TextBoxHelper.SetIsError(EnginePathBox, true);
        EngineErrorText.Text = message;
        // The field and the button that fixes it say what is wrong.
        AutomationProperties.SetHelpText(EnginePathBox, EnginePathBox.Text.Length > 0 ? message : TextBoxHelper.GetPlaceholder(EnginePathBox) + ". " + message);
        AutomationProperties.SetHelpText(ChooseEngineButton, message);
        EngineErrorPanel.Visibility = Visibility.Visible;
    }

    public void ClearEngineError()
    {
        TextBoxHelper.SetIsError(EnginePathBox, false);
        EngineErrorText.Text = string.Empty;
        EnginePathBox.ClearValue(AutomationProperties.HelpTextProperty);
        ChooseEngineButton.ClearValue(AutomationProperties.HelpTextProperty);
        EngineErrorPanel.Visibility = Visibility.Collapsed;
    }

    private void ChooseEngine_Click(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFolderDialog
        {
            Title = Strings.ChooseEngineDialog
        };
        if (picker.ShowDialog(Window.GetWindow(this)) == true)
        {
            EngineFolderSelected?.Invoke(picker.FolderName);
        }
    }

    private void OpenEngineFolder_Click(object sender, RoutedEventArgs e) => OpenFolder(currentEngineFolder);
    private void OpenStorageFolder_Click(object sender, RoutedEventArgs e) => OpenFolder(currentDataRoot);
    private void OpenLogsFolder_Click(object sender, RoutedEventArgs e) => OpenFolder(currentLogsPath);

    private void OpenFolder(string path)
    {
        if (string.IsNullOrWhiteSpace(path)) return;
        try
        {
            Directory.CreateDirectory(path);
            Process.Start(new ProcessStartInfo(path) { UseShellExecute = true });
        }
        catch (Exception error)
        {
            StatusMessage?.Invoke(Strings.FolderNotOpenedReason(error.Message));
        }
    }

    private void GraphicsRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        var mode = sender == SoftwareCpuRadio ? GraphicsPreference.SoftwareCpu : GraphicsPreference.GpuAuto;
        GraphicsChanged?.Invoke(mode);
    }

    private void ThemeRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        var mode = sender == ThemeSystemRadio ? ThemeMode.System
            : sender == ThemeDarkRadio ? ThemeMode.Dark
            : ThemeMode.Light;
        ThemeChanged?.Invoke(mode);
    }

    private void DefaultPermissionSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        DefaultPermissionsChanged?.Invoke(
            DefaultStorageSwitch.IsChecked == true,
            DefaultNetworkSwitch.IsChecked == true);
    }

    private void LanguageCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (syncing) return;
        if (LanguageCombo.SelectedItem is ComboBoxItem item && item.Tag is string lang)
        {
            LanguageChanged?.Invoke(lang);
        }
    }

    private void AutoUpdatesSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        AutoUpdatesChanged?.Invoke(AutoUpdatesSwitch.IsChecked == true);
    }

    private void CloseToClockSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        CloseToClockText.Text = CloseToClockSwitch.IsChecked == true ? Strings.CloseToClockOn : Strings.CloseToClockOff;
        CloseToClockChanged?.Invoke(CloseToClockSwitch.IsChecked == true);
    }

    private void CompatListSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        CompatibilityListChanged?.Invoke(CompatListSwitch.IsChecked == true);
    }

    private void SendMarksSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        SendMarksChanged?.Invoke(SendMarksSwitch.IsChecked == true);
    }

    private void CheckUpdates_Click(object sender, RoutedEventArgs e)
    {
        UpdateCheckRequested?.Invoke();
    }

    private void ReleaseNotes_Click(object sender, RoutedEventArgs e) => ReleaseNotesRequested?.Invoke();
    public bool ReleaseNotesButtonShown => ReleaseNotesButton.IsVisible;
    public void BringReleaseNotesIntoView() => ReleaseNotesButton.BringIntoView(new Rect(0, -260, 10, 330));

    private void MicroGSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (!syncing) MicroGChanged?.Invoke(MicroGSwitch.IsChecked == true);
    }

    // The rows stay: a list made anew would take the focus from the switch that was just used.
    private readonly List<Models.SiteKindRow> siteRows = [.. SiteBlocking.Kinds.Append(Models.SiteKindRow.YouTube).Select(x => new Models.SiteKindRow(x))];
    /// <summary>Whether the installed engine can block sites; until it was asked, it can.</summary>
    public bool SitesAble { get; set; } = true;

    private bool blockingLocked;

    public void BindBlocking(Settings settings, bool locked)
    {
        blockingLocked = locked;
        BindSites(SiteBlocking.Of(settings));
        var apps = AppBlocking.Of(settings);
        BlockBrowsersSwitch.IsChecked = apps.Browsers;
        AppListsText.Text = Strings.AppListsCount(apps.Allowed.Count, apps.Refused.Count);
        BlockBrowsersSwitch.IsEnabled = AppListsButton.IsEnabled = !locked;
        var some = SiteBlocking.Of(settings).Any || apps.Any;
        LockStatusText.Text = locked ? Strings.LockOn : some ? Strings.LockOff : Strings.LockNothing;
        LockButton.Content = locked ? Strings.LockEnd : Strings.LockNow;
        LockButton.IsEnabled = locked || some;
    }

    private void BlockBrowsersSwitch_Click(object sender, RoutedEventArgs e) => BlockBrowsersChanged?.Invoke(BlockBrowsersSwitch.IsChecked == true);
    private void AppLists_Click(object sender, RoutedEventArgs e) => AppListsRequested?.Invoke();
    private void Lock_Click(object sender, RoutedEventArgs e) => LockRequested?.Invoke(!blockingLocked);

    public void BindSites(BlockedSites sites)
    {
        var able = SitesAble && !blockingLocked;
        SiteKindsList.ItemsSource ??= siteRows;
        foreach (var row in siteRows) row.Set(row.Kind == Models.SiteKindRow.YouTube ? sites.SafeYouTube : sites.Kinds.Contains(row.Kind), able);
        SitesStatusText.Text = !SitesAble ? Strings.SitesOldEngine : sites.Any ? Strings.SitesOn : Strings.SitesOff;
        SiteListsText.Text = Strings.SiteListsCount(sites.Allowed.Count, sites.Refused.Count);
        SiteListsButton.IsEnabled = able;
    }

    private void SiteKindSwitch_Click(object sender, RoutedEventArgs e)
    {
        if (sender is CheckBox { DataContext: Models.SiteKindRow row } box) SiteKindChanged?.Invoke(row.Kind, box.IsChecked == true);
    }

    private void SiteLists_Click(object sender, RoutedEventArgs e) => SiteListsRequested?.Invoke();

    private void BlockAdsSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        BlockAdsStatusText.Text = BlockAdsSwitch.IsChecked == true ? Strings.BlockAdsOn : Strings.BlockAdsOff;
        BlockAdsChanged?.Invoke(BlockAdsSwitch.IsChecked == true);
    }

    private void MicroGPushSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (!syncing) MicroGPushChanged?.Invoke(MicroGPushSwitch.IsChecked == true);
    }

    private void MicroGAccountSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (!syncing) MicroGAccountChanged?.Invoke(MicroGAccountSwitch.IsChecked == true);
    }

    private void GoogleSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (!syncing) GoogleChanged?.Invoke(GoogleSwitch.IsChecked == true);
    }
    public void ShowGoogleStatus(string text) => GoogleStatusText.Text = text;

    public bool MicroGSwitchRendered => MicroGSwitch.IsVisible;
    /// <summary>For the accessibility walk: the part that is there only while microG is on.</summary>
    public void ShowMicroGAccount() => MicroGAccountPanel.Visibility = MicroGPushPanel.Visibility = Visibility.Visible;
    public bool MicroGAccountRendered => MicroGAccountSwitch.IsVisible || MicroGPushSwitch.IsVisible;
    public bool MicroGSwitchOn => MicroGSwitch.IsChecked == true;
    public void BringMicroGIntoView() => MicroGLabel.BringIntoView(new Rect(0, -60, 10, 260));
    public void ShowMicroGProgress(double part) => Announcer.Progress(MicroGStatusText, Strings.MicroGDownloading(UiFormat.Percent(part)), part);

    private void InstallUpdate_Click(object sender, RoutedEventArgs e) => UpdateInstallRequested?.Invoke();

    public bool UpdateOfferRendered => UpdateOfferPanel.IsVisible && InstallUpdateButton.IsVisible;
    public void FocusUpdate() { BringUpdatesIntoView(); InstallUpdateButton.Focus(); }
    public void BringUpdatesIntoView() => UpdateOfferPanel.BringIntoView(new Rect(0, -90, 10, 330));

    public void ShowUpdateOffer(UpdateOffer? offer)
    {
        UpdateOfferPanel.Visibility = offer is null ? Visibility.Collapsed : Visibility.Visible;
        UpdateProgress.Visibility = Visibility.Collapsed;
        InstallUpdateButton.Visibility = Visibility.Visible;
        CheckUpdatesButton.IsEnabled = true;
        UpdateStatusText.Visibility = Visibility.Collapsed;
        if (offer is null) return;
        UpdateOfferTitle.Text = Strings.UpdateAvailable(Product.Display(offer.Version));
        UpdateOfferNotes.Text = offer.NotesToShow;
    }

    public void ShowUpdateStatus(string text)
    {
        Announcer.EndProgress(UpdateStatusText);
        UpdateStatusText.Text = text;
        UpdateStatusText.Visibility = Visibility.Visible;
    }

    public void ShowUpdateProgress(double part)
    {
        InstallUpdateButton.Visibility = Visibility.Collapsed;
        CheckUpdatesButton.IsEnabled = false;
        UpdateProgress.Visibility = Visibility.Visible;
        UpdateProgress.Value = part;
        UpdateStatusText.Visibility = Visibility.Visible;
        Announcer.Progress(UpdateStatusText, Strings.UpdateDownloading(UiFormat.Percent(part)), part);
    }

    private void ExportDiagnostics_Click(object sender, RoutedEventArgs e) => ExportDiagnosticsRequested?.Invoke();
    private void OpenAccessibility_Click(object sender, RoutedEventArgs e) => AccessibilityRequested?.Invoke();
    private void OpenPrivacy_Click(object sender, RoutedEventArgs e) => PrivacyRequested?.Invoke();
    private void OpenTerms_Click(object sender, RoutedEventArgs e) => TermsRequested?.Invoke();
}
