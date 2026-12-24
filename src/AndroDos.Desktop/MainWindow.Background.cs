using System.IO;
using System.Windows;
using System.Windows.Threading;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;

namespace AndroDos.Desktop;

/// <summary>Apps that go on after their window closed (Core's <see cref="AppBackground"/>): shown, opened and ended from
/// here, also those that an earlier window of AndroDos started. Their engines are asked every two seconds.</summary>
public partial class MainWindow
{
    private static readonly TimeSpan EndLimit = TimeSpan.FromSeconds(25);  // the engine ends an app that does not answer after ten
    private readonly DispatcherTimer backgroundTimer = new(DispatcherPriority.Background) { Interval = TimeSpan.FromSeconds(2) };
    // Running by their engines' own events, those of them without a window, and those with a notification that waits.
    private HashSet<string> aliveIds = new(StringComparer.Ordinal), hiddenIds = new(StringComparer.Ordinal), noticeIds = new(StringComparer.Ordinal);
    private IReadOnlyList<ManagedApp> knownApps = [];
    private bool oldEngine;  // it cannot keep an app in the background

    private bool Runs(string id) => runningAppIds.Contains(id) || aliveIds.Contains(id);
    private bool IsOpen(string id) => Runs(id) && !closingIds.Contains(id);

    private void WireBackground()
    {
        AppsPage.BackgroundOpenRequested += async app => await LaunchAppAsync(app);
        AppsPage.BackgroundCloseRequested += CloseBackgroundApp;
        DetailsPage.BackgroundCloseRequested += CloseBackgroundApp;
        DetailsPage.KeepRunningRequested += SetKeepRunning;
        if (smokeRun) return;  // made-up apps
        backgroundTimer.Tick += (_, _) => LookForBackgroundApps();
        backgroundTimer.Start();
        Activated += (_, _) => LookForBackgroundApps();
        Closed += (_, _) => backgroundTimer.Stop();
    }

    private void LookForBackgroundApps()
    {
        var alive = knownApps.Where(x => AppBackground.IsRunning(library.Paths, x)).Select(x => x.Id).ToHashSet(StringComparer.Ordinal);
        var hidden = knownApps.Where(x => alive.Contains(x.Id) && AppBackground.IsHidden(library.Paths, x)).Select(x => x.Id).ToHashSet(StringComparer.Ordinal);
        // One that never came to a window is listed too, so that its user can close it.
        foreach (var stuck in knownApps.Where(x => AppBackground.IsStuck(library.Paths, x))) { alive.Add(stuck.Id); hidden.Add(stuck.Id); }
        var notices = knownApps.Where(x => alive.Contains(x.Id) && AppBackground.HasNotice(library.Paths, x)).Select(x => x.Id).ToHashSet(StringComparer.Ordinal);
        if (alive.SetEquals(aliveIds) && hidden.SetEquals(hiddenIds) && notices.SetEquals(noticeIds)) return;
        (aliveIds, hiddenIds, noticeIds) = (alive, hidden, notices);
        ShowBackgroundApps();
    }

    /// <summary>The badges and the list of what runs in the background; the cards stay as they are.</summary>
    private void ShowBackgroundApps()
    {
        AppsPage.ShowRunning(IsOpen, hiddenIds, noticeIds);
        if (DetailsPage.CurrentApp is { } shown) DetailsPage.ShowRunning(IsOpen(shown.Id), hiddenIds.Contains(shown.Id), noticeIds.Contains(shown.Id));
    }

    private void BindKeepRunning(ManagedApp app)
    {
        bool? keeps;
        try { keeps = AppBackground.Read(library.Paths, app); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { keeps = null; }
        DetailsPage.BindKeepRunning(keeps, able: !oldEngine);
        DetailsPage.ShowRunning(IsOpen(app.Id), hiddenIds.Contains(app.Id), noticeIds.Contains(app.Id));
        if (!smokeRun) _ = AskEngineAsync(app);
    }

    /// <summary>What the engine can do is asked of itself, once for each engine: not on the window's thread.</summary>
    private async Task AskEngineAsync(ManagedApp app)
    {
        var old = await Task.Run(() =>
        {
            // An engine that is not set up yet is not an old one.
            try { return library.EngineConfigured() && !library.EngineSupportsBackground(EngineBundle.Open(library.Settings.EngineBundle)); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidOperationException) { return false; }
        });
        if (old == oldEngine) return;
        oldEngine = old;
        if (DetailsPage.CurrentApp?.Id == app.Id) BindKeepRunning(app);
    }

    // The engine reads the choice each time a window is closed: it holds for an app that is open now, too.
    private void SetKeepRunning(ManagedApp app, bool keeps)
    {
        try
        {
            AppBackground.Set(library.Paths, app, keeps);
            StatusText.Text = keeps ? Strings.KeepRunningSaved(app.DisplayName) : Strings.ClosesWithWindowSaved(app.DisplayName);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.DecisionNotSaved, error.Message);
            BindKeepRunning(app);
        }
    }

    private async void CloseBackgroundApp(ManagedApp app)
    {
        StatusText.Text = Strings.ClosingApp(app.DisplayName);
        var ended = await EndAsync(app);
        LookForBackgroundApps();
        if (ended) StatusText.Text = Strings.ClosedStatus(app.DisplayName);
        else AppMessageDialog.ShowError(this, Strings.AppNotClosed(app.DisplayName), Strings.AppNotClosedText);
        focus.Restore();  // the row and its button are gone
    }

    /// <summary>Ends a running app and waits until its engine ended, too: only then are its files free.</summary>
    private async Task<bool> EndAsync(ManagedApp app)
    {
        // One that cannot be asked (its code does not run yet, or never will) is ended at once.
        if (!AppBackground.Close(library.Paths, app)) AppBackground.End(library.Paths, app);
        var insist = DateTime.UtcNow + EndLimit / 2;
        for (var until = DateTime.UtcNow + EndLimit; DateTime.UtcNow < until; await Task.Delay(200))
        {
            if (!AppBackground.HasEngine(library.Paths, app)) return true;
            if (DateTime.UtcNow < insist) continue;
            AppBackground.End(library.Paths, app);
            insist = until;
        }
        return false;
    }

    /// <summary>Before the app's files change: one in the background is closed, one with a window is left alone.</summary>
    private async Task EndBackgroundRunAsync(ManagedApp app)
    {
        if (!closingIds.Contains(app.Id) && !AppBackground.IsHidden(library.Paths, app)) return;
        StatusText.Text = Strings.ClosingApp(app.DisplayName);
        if (!await EndAsync(app)) throw new InvalidOperationException(Strings.AppNotClosed(app.DisplayName) + ". " + Strings.AppNotClosedText);
        LookForBackgroundApps();
    }

    /// <summary>True when no app runs. Those that do, with a window or without, are named and closed when the user agrees.</summary>
    private async Task<bool> CloseAppsForUpdateAsync()
    {
        if (!await AppsUseTheSystemAsync()) return true;
        LookForBackgroundApps();
        var running = await Task.Run(() => knownApps.Where(x => AppBackground.HasEngine(library.Paths, x)).ToList());
        if (running.Count == 0)
        {
            AppMessageDialog.ShowInfo(this, Strings.UpdateAppsOpen, Strings.UpdateAppsOpenText);
            return false;
        }
        if (!AppMessageDialog.Confirm(this, Strings.UpdateAppsOpen, Strings.UpdateBackgroundText(string.Join("\n", running.Select(x => x.DisplayName))),
                Strings.CloseThemAndGoOn, Strings.NotNow)) return false;
        await Task.WhenAll(running.Select(EndAsync));
        // What served them (Google's apps, in engines of their own) ends a moment later, or stays for messages.
        await AppsUseTheSystemAsync();
        for (var i = 0; i < 50 && AppsAreRunning(); i++) await Task.Delay(200);
        LookForBackgroundApps();
        if (!AppsAreRunning()) return true;
        AppMessageDialog.ShowInfo(this, Strings.UpdateAppsOpen, Strings.UpdateAppsOpenText);
        return false;
    }

    /// <summary>For the smoke run: the choice as the user changes it, then the app as if it ran in the background (nothing runs).</summary>
    private async Task<(string Choice, string Listed, bool Rendered)> CaptureBackgroundAsync(ManagedApp app, string output)
    {
        async Task<bool> PictureAsync(FrameworkElement element, string suffix)
        {
            element.BringIntoView();
            await Task.Delay(200);
            return CaptureElement(element, output + suffix);
        }
        var said = new List<string> { DetailsPage.KeepRunningState };
        DetailsPage.ToggleKeepRunning();
        said.Add($"{DetailsPage.KeepRunningState}={AppBackground.Read(library.Paths, app)}");
        (aliveIds, hiddenIds, noticeIds) = ([app.Id], [app.Id], [app.Id]);
        ShowBackgroundApps();
        var rendered = await PictureAsync(DetailsPage.BackgroundCardElement, ".background.light.png");
        said.Add(DetailsPage.KeepRunningState);
        App.Theme.SetMode(Models.ThemeMode.Dark);
        rendered &= await PictureAsync(DetailsPage.BackgroundCardElement, ".background.dark.png");
        ShowAppsPage();
        rendered &= await PictureAsync(AppsPage.BackgroundStripElement, ".background-apps.dark.png");
        App.Theme.SetMode(Models.ThemeMode.Light);
        rendered &= await PictureAsync(AppsPage.BackgroundStripElement, ".background-apps.light.png");
        Capture(output + ".background-apps.png");
        var card = AppsPage.CardFor(app.Id);
        rendered &= card is not null && await PictureAsync(card, ".notice-card.light.png");
        var listed = AppsPage.BackgroundText;
        (aliveIds, hiddenIds, noticeIds) = ([], [], []);
        ShowBackgroundApps();
        listed += "|" + AppsPage.BackgroundText;
        ShowDetailsPage(app);
        await Task.Delay(150);
        DetailsPage.ToggleKeepRunning();
        said.Add($"{DetailsPage.KeepRunningState}={AppBackground.Read(library.Paths, app)}");
        DetailsPage.BindKeepRunning(false, able: false);
        said.Add(DetailsPage.KeepRunningState);
        BindKeepRunning(app);
        return (string.Join(" ", said), listed, rendered);
    }
}
