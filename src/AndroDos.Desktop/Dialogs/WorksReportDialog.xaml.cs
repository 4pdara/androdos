using System.Net.Http;
using System.Windows;
using System.Windows.Input;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

/// <summary>
/// What a mark sends to the relay (POST /v1/works): each field, then the JSON body as is. No logs, files, user or
/// machine identifiers (AndroDos.Core <see cref="WorksReport"/>). Asked once, after the first mark, whether marks
/// may be sent by themselves (<see cref="Agreed"/>; the sending is the caller's); later, for a user who said no,
/// it sends the one mark they ask to send.
/// </summary>
public partial class WorksReportDialog : Window
{
    public sealed record FieldRow(string Label, string Value)
    {
        /// <summary>The row as a screen reader says it.</summary>
        public override string ToString() => Label + ": " + (Value.Length == 0 ? Strings.FieldEmpty : Value);
    }

    private readonly WorksReport report;
    private readonly bool asks;

    /// <summary>The mark was sent from here.</summary>
    public bool Sent { get; private set; }
    /// <summary>The answer about every mark; null when the window was closed without one.</summary>
    public bool? Agreed { get; private set; }

    public WorksReportDialog(ManagedApp app, WorksReport report, bool asks)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        this.report = report;
        this.asks = asks;
        if (asks)
        {
            Title = "AndroDos — " + Strings.MarksAskTitle;
            DialogTitleText.Text = Strings.MarksAskTitle;
            DialogCaption.Text = Strings.MarksAskIntro;
            SendButton.Content = Strings.MarksAskYes;
            SendButton.ToolTip = Strings.MarksAskYesTip;
            System.Windows.Automation.AutomationProperties.SetName(SendButton, Strings.MarksAskYes);
            CloseButton.Content = Strings.MarksAskNo;
            // The exact body is one click away: here it is an example, and the question comes first.
            JsonExpander.IsExpanded = false;
        }
        else DialogTitleText.Text = Strings.WorksTitleFor(app.DisplayName);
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
        new(Strings.FieldAppName, report.AppLabel),
        new(Strings.FieldPackage, report.AppPackage),
        new(Strings.FieldVersionCode, report.VersionCode),
        new(Strings.FieldVersionName, report.VersionName),
        new(Strings.FieldSigner, report.SignerSha256),
        new(Strings.SourceYourMark, report.Mark switch { "works" => Strings.FieldMarkWorks, "partial" => Strings.FieldMarkPartial, _ => Strings.FieldMarkBroken }),
        new(Strings.FieldWindows, report.Windows),
        new(Strings.FieldManager, report.ManagerVersion),
        new(Strings.FieldEngine, report.EngineVersion),
        .. report.Failure.Length == 0 ? Array.Empty<FieldRow>() : [new(Strings.FieldFailure, report.Failure)],
    ];

    private async void Send_Click(object sender, RoutedEventArgs e)
    {
        if (asks) { Agreed = true; Close(); return; }
        if (Sent) return;
        SendButton.IsEnabled = false;
        try
        {
            await RelayEndpoints.PostMarkAsync(PayloadTextBox.Text, strict: true, CancellationToken.None);
            Sent = true;
            ShowResult(true, Strings.WorksThanks);
            CloseButton.Content = Strings.Close;
            CloseButton.ClearValue(System.Windows.Automation.AutomationProperties.HelpTextProperty);
            CloseButton.Focus();
        }
        catch (Exception error) when (error is HttpRequestException or TaskCanceledException or InvalidOperationException)
        {
            ShowResult(false, Strings.WorksSendFailed(error.Message));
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

    private void Answer_Click(object sender, RoutedEventArgs e)
    {
        if (asks) Agreed = false;
        Close();
    }

    private void Window_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            e.Handled = true;
            Close();
        }
    }
}
