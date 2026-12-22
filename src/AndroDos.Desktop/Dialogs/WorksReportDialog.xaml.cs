using System.Net.Http;
using System.Reflection;
using System.Text;
using System.Windows;
using System.Windows.Input;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

/// <summary>
/// The "works" report: after the user marked an app "עובד טוב" or "עובד חלקית", shows exactly what would
/// be sent (each field, then the JSON body as is) and sends it to the relay (POST /v1/works) only on an
/// explicit click. No logs, files, user or machine identifiers (AndroDos.Core <see cref="WorksReport"/>).
/// </summary>
public partial class WorksReportDialog : Window
{
    public sealed record FieldRow(string Label, string Value)
    {
        /// <summary>The row as a screen reader says it.</summary>
        public override string ToString() => Label + ": " + (Value.Length == 0 ? "ריק" : Value);
    }

    private readonly WorksReport report;
    private bool sent;

    public WorksReportDialog(ManagedApp app, AppMark mark, string engineVersion)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        report = WorksReport.Create(app, mark, WorksReport.WindowsBuild(), ManagerVersion(), engineVersion);
        DialogTitleText.Text = $"דיווח שהאפליקציה עובדת — {app.DisplayName}";
        FieldsList.ItemsSource = Rows(report);
        PayloadTextBox.Text = report.ToJson();
        WindowFit.Apply(this);
        // Not on the button that sends: a second Enter must not send what nobody read.
        System.Windows.Automation.AutomationProperties.SetHelpText(CloseButton, DialogCaption.Text);
        FocusKeeper.ForDialog(this, () => CloseButton);
    }

    /// <summary>For the smoke run: what the dialog shows.</summary>
    public int FieldCount => FieldsList.Items.Count;
    public string Payload => PayloadTextBox.Text;

    public static string ManagerVersion()
    {
        return Product.VersionName;
    }

    public static IReadOnlyList<FieldRow> Rows(WorksReport report) =>
    [
        new("שם האפליקציה", report.AppLabel),
        new("מזהה חבילה", report.AppPackage),
        new("מספר גרסה (versionCode)", report.VersionCode),
        new("שם גרסה (versionName)", report.VersionName),
        new("טביעת אצבע של החותם (SHA-256)", report.SignerSha256),
        new("הסימון שלך", report.Mark == "works" ? "works (עובד טוב)" : "partial (עובד חלקית)"),
        new("גרסת Windows", report.Windows),
        new("גרסת מנהל AndroDos", report.ManagerVersion),
        new("גרסת מנוע AndroDos", report.EngineVersion),
    ];

    private async void Send_Click(object sender, RoutedEventArgs e)
    {
        if (sent) return;
        SendButton.IsEnabled = false;
        try
        {
            using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(30) };
            http.DefaultRequestHeaders.UserAgent.ParseAdd("AndroDos");
            using var body = new StringContent(PayloadTextBox.Text, Encoding.UTF8, "application/json");
            using var response = await http.PostAsync(RelayEndpoints.Works, body);
            if (!response.IsSuccessStatusCode)
            {
                var text = await response.Content.ReadAsStringAsync();
                throw new InvalidOperationException("HTTP " + (int)response.StatusCode + (text.Length > 200 ? "" : ": " + text));
            }
            sent = true;
            ShowResult(true, "תודה! הדיווח נשלח לצוות AndroDos. הוא יעזור לעדכן את רשימת התאימות.");
            CloseButton.Content = "סגור";
            CloseButton.ClearValue(System.Windows.Automation.AutomationProperties.HelpTextProperty);
            CloseButton.Focus();
        }
        catch (Exception error) when (error is HttpRequestException or TaskCanceledException or InvalidOperationException)
        {
            ShowResult(false, "השליחה לא הצליחה, ושום דבר לא נשמר. אפשר לנסות שוב מאוחר יותר. פרטים: " + error.Message);
            SendButton.IsEnabled = true;
        }
    }

    private void ShowResult(bool success, string message)
    {
        var prefix = success ? "StatusWorks" : "StatusBroken";
        ResultBanner.SetResourceReference(System.Windows.Controls.Border.BackgroundProperty, prefix + "BgBrush");
        ResultBanner.SetResourceReference(System.Windows.Controls.Border.BorderBrushProperty, prefix + "BorderBrush");
        ResultText.SetResourceReference(System.Windows.Controls.TextBlock.ForegroundProperty, prefix + "FgBrush");
        ResultIcon.SetResourceReference(System.Windows.Shapes.Shape.StrokeProperty, prefix + "FgBrush");
        ResultIcon.Data = (System.Windows.Media.Geometry)FindResource(success ? "IconStatusWorks" : "IconStatusBroken");
        ResultText.Text = message;
        ResultBanner.Visibility = Visibility.Visible;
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
