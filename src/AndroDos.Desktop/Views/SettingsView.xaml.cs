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
    public event Action<bool>? MicroGChanged;
    public event Action<bool>? GoogleChanged;
    public event Action? UpdateCheckRequested;
    public event Action? UpdateInstallRequested;
    public event Action? ReleaseNotesRequested;
    public event Action<bool>? CompatibilityListChanged;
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
                EngineStatusPill.CustomText = "מוגדר";
                ClearEngineError();
            }
            else if (string.IsNullOrWhiteSpace(currentEngineFolder))
            {
                EngineStatusPill.Kind = StatusPillKind.NotTested;
                EngineStatusPill.CustomText = "לא הוגדר";
                ClearEngineError();
            }
            else
            {
                EngineStatusPill.Kind = StatusPillKind.Broken;
                EngineStatusPill.CustomText = "חבילה לא שלמה";
                ShowEngineError("התיקייה שנבחרה אינה חבילת מנוע שלמה. ודאו שהיא כוללת AndroDos.Engine.exe, runtime\\, framework.jar ו־framework.jar.sha256.");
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
            StorageUsageText.Text = string.IsNullOrEmpty(freeSpace)
                ? $"{FormatHelper.FormatBytes(dataBytes)} בשימוש על ידי {appCount} אפליקציות"
                : $"{FormatHelper.FormatBytes(dataBytes)} בשימוש על ידי {appCount} אפליקציות • {freeSpace}";

            DefaultStorageSwitch.IsChecked = prefs.DefaultStoragePermission;
            DefaultNetworkSwitch.IsChecked = prefs.DefaultNetworkPermission;

            LanguageCombo.SelectedIndex = prefs.Language switch
            {
                "en" => 1,
                "fr" => 2,
                _ => 0
            };

            AutoUpdatesSwitch.IsChecked = prefs.AutoUpdatesEnabled;
            UpdatesCaptionText.Text = $"הגרסה שלך: {Product.DisplayVersion}. " + (prefs.AutoUpdatesEnabled
                ? "התוכנה בודקת פעם ביום אם יש גרסה חדשה. ההתקנה תמיד רק באישור שלך."
                : "הבדיקה האוטומטית כבויה. אפשר לבדוק בלחיצה.");

            MicroGSwitch.IsChecked = library.Settings.MicroG && library.MicroG.Installed;
            MicroGStatusText.Text = MicroGSwitch.IsChecked == true ? $"פעיל, גרסה {Core.MicroG.Version}." : "כבוי. לא הורד דבר.";
            GooglePanel.Visibility = library.Google.Offered ? Visibility.Visible : Visibility.Collapsed;
            GoogleSwitch.IsChecked = library.Settings.Google && library.Google.Installed;
            GoogleStatusText.Text = GoogleSwitch.IsChecked == true ? "פעיל." : "כבוי.";

            CompatListSwitch.IsChecked = prefs.CompatibilityListEnabled;
            var compat = new CompatCache(library.Paths);
            var list = compat.Load();
            CompatListStatusText.Text = !prefs.CompatibilityListEnabled
                ? "ההורדה כבויה. לא נשלחות בקשות לשרת."
                : list is null
                    ? "עדיין לא הורדה רשימה."
                    : $"הרשימה עודכנה ב־{list.Updated} ({list.Entries.Count} רשומות)" +
                      (compat.Current.LastSuccessUtc is { } at ? $", הורדה ב־{FormatHelper.FormatHebrewDate(at)}." : ".");
        }
        finally
        {
            syncing = false;
        }
    }

    public bool CompatListSwitchRendered => CompatListSwitch.IsVisible;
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
            Title = "בחר את תיקיית חבילת מנוע AndroDos"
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
            StatusMessage?.Invoke("לא ניתן לפתוח את התיקייה: " + error.Message);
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

    private void CompatListSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        CompatibilityListChanged?.Invoke(CompatListSwitch.IsChecked == true);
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

    private void GoogleSwitch_Changed(object sender, RoutedEventArgs e)
    {
        if (!syncing) GoogleChanged?.Invoke(GoogleSwitch.IsChecked == true);
    }
    public void ShowGoogleStatus(string text) => GoogleStatusText.Text = text;

    public bool MicroGSwitchRendered => MicroGSwitch.IsVisible;
    public bool MicroGSwitchOn => MicroGSwitch.IsChecked == true;
    public void BringMicroGIntoView() => MicroGLabel.BringIntoView(new Rect(0, -60, 10, 260));
    public void ShowMicroGProgress(double part) => Announcer.Progress(MicroGStatusText, $"מוריד את microG… {part:P0}", part);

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
        UpdateOfferTitle.Text = $"גרסה {Product.Display(offer.Version)} זמינה";
        UpdateOfferNotes.Text = offer.Notes;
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
        Announcer.Progress(UpdateStatusText, $"מוריד את העדכון… {part:P0}", part);
    }

    private void ExportDiagnostics_Click(object sender, RoutedEventArgs e) => ExportDiagnosticsRequested?.Invoke();
    private void OpenAccessibility_Click(object sender, RoutedEventArgs e) => AccessibilityRequested?.Invoke();
    private void OpenPrivacy_Click(object sender, RoutedEventArgs e) => PrivacyRequested?.Invoke();
    private void OpenTerms_Click(object sender, RoutedEventArgs e) => TermsRequested?.Invoke();
}
