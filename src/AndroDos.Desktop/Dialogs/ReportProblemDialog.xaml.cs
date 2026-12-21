using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Microsoft.Win32;
using AndroDos.Core;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

public partial class ReportProblemDialog : Window
{
    private readonly LibraryService library;
    private readonly IReadOnlyList<ManagedApp> apps;
    private ManagedApp? selectedApp;
    private ProblemReportDraft? currentDraft;
    private string? lastSavedPath;
    private bool syncing;

    public ReportProblemDialog(LibraryService library, ManagedApp? initialApp = null)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        this.library = library;
        apps = library.Apps.OrderBy(x => x.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToList();

        if (apps.Count == 0)
        {
            NoAppsPanel.Visibility = Visibility.Visible;
            ReportFormPanel.Visibility = Visibility.Collapsed;
            FooterPrimaryButtons.Visibility = Visibility.Collapsed;
            CloseButton.Content = "סגור";
            return;
        }

        syncing = true;
        AppSelectorCombo.ItemsSource = apps;
        var initial = initialApp is not null
            ? apps.FirstOrDefault(x => x.Id == initialApp.Id) ?? apps[0]
            : apps[0];
        AppSelectorCombo.SelectedItem = initial;
        AppSelectorPanel.Visibility = initialApp is null && apps.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        syncing = false;

        LoadDraftForApp(initial);
    }

    private void LoadDraftForApp(ManagedApp app)
    {
        selectedApp = app;
        DialogTitleText.Text = $"דיווח תקלה — {app.DisplayName}";
        SavedResultBanner.Visibility = Visibility.Collapsed;
        lastSavedPath = null;

        try
        {
            currentDraft = ProblemReportPreviewBuilder.BuildDraft(library.Paths, app, NoteBox.Text);
        }
        catch (Exception error)
        {
            currentDraft = new ProblemReportDraft
            {
                AppSectionJson = "{}",
                EnvSectionJson = "{}",
                LogsPreviewText = "לא ניתן לטעון תצוגה מקדימה: " + error.Message
            };
        }

        var info = app.Identity;
        AppSizeText.Text = FormatHelper.FormatBytes(currentDraft.AppSectionBytes);
        AppDetailsSummaryText.Text =
            $"מזהה חבילה ({info.Package}), גרסה {(string.IsNullOrWhiteSpace(info.VersionName) ? info.VersionCode.ToString() : info.VersionName)}, שיטת חתימה v{info.Scheme}, וגישת רשת ({(info.Internet ? "מבוקשת" : "לא מבוקשת")}).";

        EnvSizeText.Text = FormatHelper.FormatBytes(currentDraft.EnvSectionBytes);
        EnvDetailsSummaryText.Text =
            $"{Environment.OSVersion}, ארכיטקטורה {System.Runtime.InteropServices.RuntimeInformation.OSArchitecture}, מנוע {app.Engine}.";

        LogsSizeText.Text = FormatHelper.FormatBytes(currentDraft.LogsTotalBytes);
        LogsTitleText.Text = currentDraft.LaunchCount == 0
            ? "יומן מנוקה (אין עדיין הרצות מוקלטות לאפליקציה זו)"
            : $"יומן מנוקה מ־{currentDraft.LaunchCount} ההרצות האחרונות ({currentDraft.CrashCount} הסתיימו בשגיאה)";

        RefreshPreview();
    }

    private void RefreshPreview()
    {
        if (currentDraft is null) return;
        var includeApp = IncludeAppCheck.IsChecked == true;
        var includeEnv = IncludeEnvCheck.IsChecked == true;
        var includeLogs = IncludeLogsCheck.IsChecked == true;
        var anyChecked = includeApp || includeEnv || includeLogs;

        SendReportButton.IsEnabled = anyChecked;
        SaveZipButton.IsEnabled = anyChecked;

        var redactedNote = Redactor.ForCurrentUser(library.Paths).Apply(NoteBox.Text ?? string.Empty);
        PreviewTextBox.Text = ProblemReportPreviewBuilder.BuildCombinedPreview(
            currentDraft, includeApp, includeEnv, includeLogs, redactedNote);
    }

    private void SaveLocalZip(bool viaSendButton)
    {
        if (selectedApp is null) return;
        var includeApp = IncludeAppCheck.IsChecked == true;
        var includeEnv = IncludeEnvCheck.IsChecked == true;
        var includeLogs = IncludeLogsCheck.IsChecked == true;
        if (!includeApp && !includeEnv && !includeLogs) return;

        var picker = new SaveFileDialog
        {
            Filter = "Problem report (*.zip)|*.zip",
            Title = viaSendButton ? "שמירת דוח תקלה מקומי (.zip)" : "שמור דוח תקלה לקובץ (.zip)",
            FileName = $"androdos-report-{selectedApp.Identity.Package}-{DateTime.Now:yyyyMMdd-HHmm}.zip"
        };
        if (picker.ShowDialog(this) != true) return;

        try
        {
            var saved = ProblemReportPreviewBuilder.SaveReport(
                library,
                selectedApp,
                picker.FileName,
                NoteBox.Text,
                includeApp,
                includeEnv,
                includeLogs);

            lastSavedPath = saved;
            SavedResultText.Text = viaSendButton
                ? $"שליחה אוטומטית עדיין לא מחוברת בגרסת הבטא — שום מידע לא הועלה לרשת. הדוח נשמר מקומית ב־{Path.GetFileName(saved)} ואפשר לעבור עליו ולשלוח אותו ידנית למפתחים."
                : $"דוח התקלה נשמר בהצלחה בקובץ {Path.GetFileName(saved)} ללא שליחה לרשת.";
            SavedResultBanner.Visibility = Visibility.Visible;
            CloseButton.Content = "סגור";
        }
        catch (Exception error)
        {
            AppMessageDialog.ShowError(
                this,
                "לא ניתן לשמור את דוח התקלה",
                "אירעה שגיאה בעת יצירת קובץ ה־ZIP.",
                error.Message);
        }
    }

    private void AppSelectorCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (syncing) return;
        if (AppSelectorCombo.SelectedItem is ManagedApp app)
        {
            LoadDraftForApp(app);
        }
    }

    private void NoteBox_TextChanged(object sender, TextChangedEventArgs e) => RefreshPreview();
    private void SectionCheck_Changed(object sender, RoutedEventArgs e) => RefreshPreview();
    private void SendReport_Click(object sender, RoutedEventArgs e) => SaveLocalZip(viaSendButton: true);
    private void SaveZip_Click(object sender, RoutedEventArgs e) => SaveLocalZip(viaSendButton: false);

    private void RevealSavedFile_Click(object sender, RoutedEventArgs e)
    {
        if (string.IsNullOrWhiteSpace(lastSavedPath) || !File.Exists(lastSavedPath)) return;
        try
        {
            Process.Start(new ProcessStartInfo("explorer.exe")
            {
                ArgumentList = { "/select,", lastSavedPath },
                UseShellExecute = false
            });
        }
        catch
        {
            // Ignore explorer launch errors.
        }
    }

    private void ExportSystemDiagnostics_Click(object sender, RoutedEventArgs e)
    {
        var picker = new SaveFileDialog
        {
            Filter = "JSON report (*.json)|*.json",
            FileName = "androdos-diagnostics.json",
            Title = "שמור דוח אבחון מערכת"
        };
        if (picker.ShowDialog(this) != true) return;
        try
        {
            var file = library.ExportDiagnostics(picker.FileName);
            AppMessageDialog.ShowInfo(this, "דוח האבחון נשמר", $"הדוח נשמר במחשב שלך:\n{file}");
        }
        catch (Exception error)
        {
            AppMessageDialog.ShowError(this, "שגיאה בשמירת דוח אבחון", "לא ניתן לשמור את הקובץ.", error.Message);
        }
    }

    private void OpenPrivacyPolicy_Click(object sender, RoutedEventArgs e)
    {
        var dialog = new LegalDocumentDialog(LegalTexts.PrivacyTitle, LegalTexts.PrivacyBody) { Owner = this };
        dialog.ShowDialog();
    }

    private void Close_Click(object sender, RoutedEventArgs e) => Close();

    private void Window_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            e.Handled = true;
            Close();
        }
    }
}
