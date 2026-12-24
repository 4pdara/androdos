using System.IO;
using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;

namespace AndroDos.Desktop;

// Blocked sites by kind (docs/SITES.md): the settings' switches and the user's own lists.
public partial class MainWindow
{
    /// <summary>Asked of the engine itself, not on the window's thread.</summary>
    private async Task AskAboutSitesAsync()
    {
        var able = await Task.Run(() =>
        {
            try { return !library.EngineConfigured() || library.EngineSupportsSiteBlocking(EngineBundle.Open(library.Settings.EngineBundle)); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidOperationException) { return true; }
        });
        if (able == SettingsPage.SitesAble) return;
        SettingsPage.SitesAble = able;
        SettingsPage.BindSites(SiteBlocking.Of(library.Settings));
    }

    private void SetSiteKind(string kind, bool blocks)
    {
        var sites = SiteBlocking.Of(library.Settings);
        // Asked when the first kind that Cloudflare answers for is turned on: the other one sends nothing more.
        if (blocks && SiteBlocking.AsksService(kind) && !sites.Kinds.Any(SiteBlocking.AsksService) && !AgreeToCheckSites()) { RefreshAll(); return; }
        if (kind == Models.SiteKindRow.YouTube) SaveSites(library.Settings with { SafeYouTube = blocks }, Strings.SitesOn);
        else SaveSites(library.Settings with { SiteKinds = SiteBlocking.Join(SiteBlocking.Kinds.Where(x => x == kind ? blocks : sites.Kinds.Contains(x))) },
            blocks ? Strings.SiteKindBlocked(kind) : Strings.SiteKindOpened(kind));
    }

    /// <summary>What leaves the computer is told before it does, and Enter alone does not agree to it.</summary>
    private bool AgreeToCheckSites()
    {
        var question = AppMessageDialog.Offer(this, Strings.SitesAskTitle, Strings.SitesAskText, Strings.SitesAgree, Strings.Cancel);
        return question.ShowDialog() == true;
    }

    private void OpenSiteLists()
    {
        var dialog = new SiteListsDialog(SiteBlocking.Of(library.Settings)) { Owner = this };
        if (dialog.ShowDialog() == true)
            SaveSites(library.Settings with { SitesAllowed = SiteBlocking.Join(dialog.Allowed), SitesRefused = SiteBlocking.Join(dialog.Refused) }, Strings.SiteListsSaved);
    }

    private void SaveSites(Settings settings, string said)
    {
        try
        {
            library.SaveSettings(settings);
            StatusText.Text = said;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            StatusText.Text = Strings.ActionNotCompleted;
            AppMessageDialog.ShowError(this, Strings.DecisionNotSaved, error.Message);
        }
        RefreshAll();
    }
}
