using System.IO;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;

namespace AndroDos.Desktop;

// Ads in apps (docs/ADS.md): one choice for all apps, in the settings, and one for each app, on its page.
public partial class MainWindow
{
    private bool cannotBlockAds;

    private void BindBlockAds(ManagedApp app)
    {
        DetailsPage.BindBlockAds(app, all: !library.Settings.ShowAds, able: !cannotBlockAds);
        if (!smokeRun) _ = AskAboutAdsAsync(app);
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
        if (DetailsPage.CurrentApp is { } shown && shown.Id == app.Id) DetailsPage.BindBlockAds(shown, all: !library.Settings.ShowAds, able: !cannot);
    }

    private void SetBlockAds(bool blocks)
    {
        try
        {
            library.SaveSettings(library.Settings with { ShowAds = !blocks });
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
