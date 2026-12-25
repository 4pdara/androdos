using System.IO;
using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;

namespace AndroDos.Desktop;

// Ads in apps (docs/ADS.md): one question to every user, once; the same choice in the settings, and one for each app, on its page.
public partial class MainWindow
{
    private bool cannotBlockAds;
    /// <summary>The question while it is open.</summary>
    private Window? adsQuestion;

    private void BindBlockAds(ManagedApp app)
    {
        DetailsPage.BindBlockAds(app, all: library.Settings.BlockAds == true, able: !cannotBlockAds);
        if (!smokeRun) { _ = AskAboutAdsAsync(app); _ = CountAdsAsync(app); }
    }

    private async Task CountAdsAsync(ManagedApp app)
    {
        var last = await Task.Run(() => AdBlocking.LastRun(library.Paths, app));
        var sites = await Task.Run(() => SiteBlocking.LastRun(library.Paths, app));
        if (DetailsPage.CurrentApp is not { } shown || shown.Id != app.Id) return;
        DetailsPage.ShowRefusedAds(last);
        DetailsPage.ShowRefusedSites(sites);
    }

    /// <summary>Asked of the engine itself, not on the window's thread (as in AskEngineAsync).</summary>
    private async Task AskAboutAdsAsync(ManagedApp app)
    {
        var cannot = await Task.Run(() =>
        {
            try { return library.EngineConfigured() && !library.EngineSupportsAdBlocking(EngineBundle.Open(library.Settings.EngineBundle)); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidOperationException) { return false; }
        });
        if (cannot == cannotBlockAds) return;
        cannotBlockAds = cannot;
        if (DetailsPage.CurrentApp is { } shown && shown.Id == app.Id) DetailsPage.BindBlockAds(shown, all: library.Settings.BlockAds == true, able: !cannot);
    }

    /// <summary>Asked once, when AndroDos is open and nothing else is on the screen. Closed without an answer it comes again at the next start.</summary>
    private async Task AskToBlockAdsAsync()
    {
        if (smokeRun || library.Settings.BlockAds is not null || !prefs.FirstRunCompleted) return;
        var able = await Task.Run(() =>
        {
            try { return library.EngineConfigured() && library.EngineSupportsAdBlocking(EngineBundle.Open(library.Settings.EngineBundle)); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidOperationException or System.ComponentModel.Win32Exception) { return false; }
        });
        // The user went on meanwhile: not over another window, a file that opened AndroDos or an app that runs, nor behind a window that is minimized.
        if (!able || busy || library.Settings.BlockAds is not null || openingFile || filesToOpen.Count > 0 || runningAppIds.Count > 0
            || !IsVisible || WindowState == WindowState.Minimized || AppsPage.Visibility != Visibility.Visible
            || OwnedWindows.OfType<Window>().Any(x => x.IsVisible)) return;
        if (AskToBlockAds() is { } blocks) { SetBlockAds(blocks); RefreshAll(); }
    }

    private bool? AskToBlockAds()
    {
        try { return AppMessageDialog.Choose(this, Strings.AdsQuestionTitle, Strings.AdsQuestionText, Strings.AdsQuestionBlock, Strings.AdsQuestionShow, x => adsQuestion = x); }
        finally { adsQuestion = null; }
    }

    private void SetBlockAds(bool blocks)
    {
        try
        {
            library.SaveSettings(library.Settings with { BlockAds = blocks });
            StatusText.Text = blocks ? Strings.BlockAdsOn : Strings.BlockAdsOff;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.DecisionNotSaved, error.Message);
            RefreshAll();
        }
    }

    // Saved without disabling the page, so the keyboard's focus stays on the switch.
    private async Task SetBlockAdsAsync(ManagedApp app, bool blocks)
    {
        if (busy) { RefreshAll(); return; }
        try
        {
            await library.SetShowsAdsAsync(app.Id, !blocks);
            StatusText.Text = blocks ? Strings.AdsBlockedSaved(app.DisplayName) : Strings.AdsAllowedSaved(app.DisplayName);
        }
        catch (Exception error)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.DecisionNotSaved, error.Message);
        }
        RefreshAll();
    }
}
