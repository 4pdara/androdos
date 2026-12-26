using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using Microsoft.Win32;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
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

    public ReportProblemDialog(LibraryService library, ManagedApp? initialApp = null, string? note = null)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        WindowFit.Apply(this);
        this.library = library;
        apps = library.Apps.OrderBy(x => x.DisplayName, StringComparer.CurrentCultureIgnoreCase).ToList();

        if (apps.Count == 0)
        {
            NoAppsPanel.Visibility = Visibility.Visible;
            ReportFormPanel.Visibility = Visibility.Collapsed;
            FooterPrimaryButtons.Visibility = Visibility.Collapsed;
            CloseButton.Content = Strings.Close;
            FocusKeeper.ForDialog(this, () => FocusKeeper.First(NoAppsPanel));
            return;
        }

        syncing = true;
        // Entries of their own: of a list bound to the apps a screen reader reads the whole record, with its hashes, as the choice.
        foreach (var app in apps) AppSelectorCombo.Items.Add(new ComboBoxItem { Content = app.DisplayName, Tag = app });
        var initial = initialApp is not null
            ? apps.FirstOrDefault(x => x.Id == initialApp.Id) ?? apps[0]
            : apps[0];
        AppSelectorCombo.SelectedItem = AppSelectorCombo.Items.OfType<ComboBoxItem>().First(x => ReferenceEquals(x.Tag, initial));
        AppSelectorPanel.Visibility = initialApp is null && apps.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        syncing = false;

        // After a crash everything is filled in: one press on "שלח דוח תקלה" sends it.
        if (note is not null) NoteBox.Text = note;
        LoadDraftForApp(initial);
        FocusKeeper.ForDialog(this, () => note is not null ? SendReportButton : AppSelectorPanel.IsVisible ? AppSelectorCombo : NoteBox);
    }

    private void LoadDraftForApp(ManagedApp app)
    {
        selectedApp = app;
        DialogTitleText.Text = Strings.ReportTitleFor(app.DisplayName);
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
                LogsPreviewText = Strings.ReportPreviewFailed(error.Message)
            };
        }

        var info = app.Identity;
        AppSizeText.Text = FormatHelper.FormatBytes(currentDraft.AppSectionBytes);
        AppDetailsSummaryText.Text =
            Strings.ReportAppLine(info.Package, string.IsNullOrWhiteSpace(info.VersionName) ? info.VersionCode.ToString() : info.VersionName, info.Scheme, info.Internet);

        EnvSizeText.Text = FormatHelper.FormatBytes(currentDraft.EnvSectionBytes);
        EnvDetailsSummaryText.Text =
            Strings.ReportSystemLine(Environment.OSVersion, System.Runtime.InteropServices.RuntimeInformation.OSArchitecture, app.Engine);

        LogsSizeText.Text = FormatHelper.FormatBytes(currentDraft.LogsTotalBytes);
        LogsTitleText.Text = currentDraft.LaunchCount == 0
            ? Strings.ReportLogsNone
            : Strings.ReportLogsSome(currentDraft.CrashCount, currentDraft.LaunchCount);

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
            Title = viaSendButton ? Strings.ReportSaveDialog : Strings.ReportSaveToFile,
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
            if (viaSendButton) OpenGitHubIssue(selectedApp, saved);
            SavedResultText.Text = viaSendButton
                ? Strings.ReportSavedAndPage(Path.GetFileName(saved))
                : Strings.ReportSaved(Path.GetFileName(saved));
            SavedResultBanner.Visibility = Visibility.Visible;
            CloseButton.Content = Strings.Close;
        }
        catch (Exception error)
        {
            AppMessageDialog.ShowError(
                this,
                Strings.ReportNotSaved,
                Strings.ReportNotSavedText,
                error.Message);
        }
    }

    /// <summary>Beta reporting: opens a prefilled issue on the project's GitHub in the browser and shows
    /// the saved ZIP in Explorer. Nothing is uploaded by the app: the user reviews the page, attaches the
    /// file and submits it there (the issue is public). The body holds only what the user saw in the
    /// preview: the app's name, package and version, the Windows version and the redacted note.</summary>
    private void OpenGitHubIssue(ManagedApp app, string savedZip)
    {
        var note = Redactor.ForCurrentUser(library.Paths).Apply(NoteBox.Text ?? string.Empty).Trim();
        if (note.Length > 1500) note = note[..1500] + "…";
        var title = Strings.IssueTitle(app.DisplayName, app.Identity.Package);
        var body = Strings.IssueBody(app.DisplayName, app.Identity.Package, app.Identity.VersionName, Environment.OSVersion.VersionString, note, Path.GetFileName(savedZip));
        var url = "https://github.com/4pdara/androdos/issues/new?labels=beta-report&title=" +
                  Uri.EscapeDataString(title) + "&body=" + Uri.EscapeDataString(body);
        try { Process.Start(new ProcessStartInfo(url) { UseShellExecute = true }); } catch { }
        try { Process.Start(new ProcessStartInfo("explorer.exe") { ArgumentList = { "/select,", savedZip } }); } catch { }
    }

    private void AppSelectorCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (syncing) return;
        if (AppSelectorCombo.SelectedItem is ComboBoxItem { Tag: ManagedApp app })
        {
            LoadDraftForApp(app);
        }
    }

    private void NoteBox_TextChanged(object sender, TextChangedEventArgs e) => RefreshPreview();
    private void SectionCheck_Changed(object sender, RoutedEventArgs e) => RefreshPreview();
    /// <summary>The AndroDos report relay (services/report-relay): stores the reviewed ZIP for 90 days
    /// and opens an issue in the project's private reports repository. Nothing else is sent.</summary>
    internal const string ReportRelay = RelayEndpoints.Report;

    private async void SendReport_Click(object sender, RoutedEventArgs e)
    {
        if (selectedApp is null) return;
        var includeApp = IncludeAppCheck.IsChecked == true;
        var includeEnv = IncludeEnvCheck.IsChecked == true;
        var includeLogs = IncludeLogsCheck.IsChecked == true;
        if (!includeApp && !includeEnv && !includeLogs) return;
        var app = selectedApp;
        var temp = Path.Combine(Path.GetTempPath(), "androdos-report-" + Guid.NewGuid().ToString("N") + ".zip");
        SendReportButton.IsEnabled = false;
        try
        {
            ProblemReportPreviewBuilder.SaveReport(library, app, temp, NoteBox.Text, includeApp, includeEnv, includeLogs);
            var note = Redactor.ForCurrentUser(library.Paths).Apply(NoteBox.Text ?? string.Empty).Trim();
            if (note.Length > 2000) note = note[..2000];
            var meta = System.Text.Json.JsonSerializer.Serialize(new Dictionary<string, string>
            {
                ["appName"] = Trim(app.DisplayName, 120),
                ["appPackage"] = Trim(app.Identity.Package, 200),
                ["appVersion"] = Trim(app.Identity.VersionName ?? "", 60),
                ["windows"] = Trim(Environment.OSVersion.VersionString, 120),
                ["managerVersion"] = Trim(Product.VersionName, 40),
                ["note"] = note,
            });
            using var http = new System.Net.Http.HttpClient { Timeout = TimeSpan.FromSeconds(60) };
            using var form = ReportForm.Create(meta, await File.ReadAllBytesAsync(temp));
            using var response = await http.PostAsync(ReportRelay, form);
            var body = await response.Content.ReadAsStringAsync();
            // 502 with a number: the service has the report, only the notice about it was not opened.
            var id = ReportId(body);
            if (id is null || !response.IsSuccessStatusCode && (int)response.StatusCode != 502)
            {
                Failed(ReportSending.Explain((int)response.StatusCode), "HTTP " + (int)response.StatusCode + ": " + Trim(body, 300));
                return;
            }
            SavedResultText.Text = Strings.ReportSentNumber(id);
            SavedResultBanner.Visibility = Visibility.Visible;
            CloseButton.Content = Strings.Close;
        }
        catch (Exception error)
        {
            Failed(ReportSending.Explain(error), error.Message);
        }
        finally
        {
            try { File.Delete(temp); } catch { }
            SendReportButton.IsEnabled = true;
        }
        void Failed(string reason, string details)
        {
            AppMessageDialog.ShowError(this, Strings.SendFailed,
                Strings.SendFailedText(reason), details);
            SaveLocalZip(viaSendButton: true);
        }
        static string Trim(string value, int max) => value.Length > max ? value[..max] : value;
        static string? ReportId(string body)
        {
            try { return System.Text.Json.JsonDocument.Parse(body).RootElement.TryGetProperty("id", out var id) ? id.GetString() : null; }
            catch (Exception e) when (e is System.Text.Json.JsonException or InvalidOperationException) { return null; }
        }
    }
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
            Title = Strings.DiagnosticsSaveDialog
        };
        if (picker.ShowDialog(this) != true) return;
        try
        {
            var file = library.ExportDiagnostics(picker.FileName);
            AppMessageDialog.ShowInfo(this, Strings.DiagnosticsSaved, Strings.DiagnosticsSavedText(file));
        }
        catch (Exception error)
        {
            AppMessageDialog.ShowError(this, Strings.DiagnosticsFailed, Strings.FileNotSaved, error.Message);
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
