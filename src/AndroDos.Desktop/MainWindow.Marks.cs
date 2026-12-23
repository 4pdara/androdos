using System.IO;
using System.Net.Http;
using System.Windows.Threading;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>
/// The user's marks ("עובד טוב", "עובד חלקית", "לא עובד") and their way to the AndroDos team. The first mark asks once
/// whether marks may be sent; after a yes every mark goes by itself (<see cref="MarkReports"/>), a few seconds after it
/// was made so that a change of mind is not sent, and later when there was no connection.
/// </summary>
public partial class MainWindow
{
    private static readonly TimeSpan MarkSettles = TimeSpan.FromSeconds(4);
    private MarkReports? markReports;
    private DispatcherTimer? marksTimer;

    private MarkReports Marks => markReports ??= new MarkReports(library.Paths);

    private async Task SetMarkAsync(ManagedApp app, AppMark? mark)
    {
        ManagedApp? marked = null;
        await WorkAsync(async () =>
        {
            var updated = await library.SetMarkAsync(app.Id, mark);
            if (mark is not null) marked = updated;
            StatusText.Text = mark is { } chosen
                ? Strings.MarkedAs(app.DisplayName, CompatibilityText.MarkLabel(chosen))
                : Strings.MarkCleared(app.DisplayName);
        }, Strings.MarkNotSaved);
        // Nothing is asked or sent in a check of the program itself.
        if (marked is null || smokeRun) return;
        if (prefs.SendMarks is null) AskToSendMarks(marked);
        else SendMarksSoon(MarkSettles);
    }

    private WorksReport MarkReportOf(ManagedApp app) => WorksReport.Create(app, app.Mark!.Value, WorksReport.WindowsBuild(),
        WorksReportDialog.ManagerVersion(), EngineBundle.VersionOf(library.Settings.EngineBundle), app.Mark == AppMark.Works ? "" : MarkReports.LastFailure(library.Paths, app));

    private void AskToSendMarks(ManagedApp app)
    {
        var dialog = new WorksReportDialog(app, MarkReportOf(app), asks: true) { Owner = this };
        dialog.ShowDialog();
        // Closed without an answer: nothing is sent, and the next mark asks again.
        if (dialog.Agreed is { } agreed) OnSendMarksChanged(agreed);
    }

    /// <summary>One mark by a click, for whoever does not send them all.</summary>
    private void OpenWorksReportDialog(ManagedApp app)
    {
        var current = library.Apps.FirstOrDefault(x => x.Id == app.Id) ?? app;
        if (current.Mark is null) return;
        var dialog = new WorksReportDialog(current, MarkReportOf(current), asks: false) { Owner = this };
        dialog.ShowDialog();
        if (!dialog.Sent) return;
        try { Marks.Remember(current, library.Apps); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        RefreshAll();
    }

    private void OnSendMarksChanged(bool send)
    {
        prefs.SendMarks = send;
        prefsStore.Save(prefs);
        StatusText.Text = send ? Strings.SendMarksOn : Strings.SendMarksOff;
        if (send) SendMarksSoon(TimeSpan.Zero);
        else marksTimer?.Stop();
        RefreshAll();
    }

    /// <summary>What the details page says about the app's mark.</summary>
    private void ShowMarkSending(ManagedApp app)
    {
        if (app.Mark is null) DetailsPage.ShowMarkSending("", false);
        else if (Marks.IsSent(app)) DetailsPage.ShowMarkSending(Strings.MarkSentNote, false);
        else if (prefs.SendMarks != true) DetailsPage.ShowMarkSending(Strings.MarkStaysNote, true);
        else DetailsPage.ShowMarkSending(app.MarkedAt < app.ImportedAt ? Strings.MarkOldNote : Strings.MarkWaitsNote, false);
    }

    private void SendMarksSoon(TimeSpan delay)
    {
        if (smokeRun || prefs.SendMarks != true) return;
        if (marksTimer is null)
        {
            marksTimer = new DispatcherTimer();
            marksTimer.Tick += async (_, _) => { marksTimer.Stop(); await SendMarksAsync(); };
        }
        marksTimer.Stop();
        marksTimer.Interval = delay;
        marksTimer.Start();
    }

    private async Task SendMarksAsync()
    {
        MarkPass pass;
        try
        {
            pass = await Task.Run(() => Marks.SendAsync(() => library.Apps, () => prefs.SendMarks == true, MarkReportOf, async (json, token) =>
            {
                try { return await RelayEndpoints.PostMarkAsync(json, strict: false, token); }
                catch (Exception e) when (e is HttpRequestException or OperationCanceledException) { return MarkPost.Failed; }
            }));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return; }
        if (pass.Sent.Count > 0) StatusText.Text = pass.Sent.Count == 1 ? Strings.MarkSent(pass.Sent[0].DisplayName) : Strings.MarksSent(pass.Sent.Count);
        else if (pass.Waiting > 0 && !pass.TooMany) StatusText.Text = Strings.MarksWait;
        if (pass.Sent.Count > 0 && !busy) RefreshAll();
        // The relay takes a few a minute; without a connection it is tried again while AndroDos is open, and at its next start.
        if (pass.Waiting > 0 && marksTimer is { IsEnabled: false }) SendMarksSoon(pass.TooMany ? TimeSpan.FromSeconds(65) : TimeSpan.FromMinutes(30));
    }
}
