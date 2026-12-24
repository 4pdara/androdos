using System.Diagnostics;
using System.IO;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;
using AndroDos.Desktop.Views;

namespace AndroDos.Desktop;

/// <summary>The sites in the store (SiteStoreView, docs/STORE.md): opened by the user's click after the results. A file from one goes to the
/// same page as a file the user chose, and is deleted when that page has no more use for it.</summary>
public partial class MainWindow
{
    private SiteRecord? siteOpened;

    private void WireSites()
    {
        SiteFiles.CleanUp(library.Paths);
        StorePage.SiteRequested += async (site, words) => await OpenSiteAsync(site, words);
        SitePage.DataFolder = Path.Combine(library.Paths.Root, "web");
        SitePage.ResultsRequested += LeaveSite;
        SitePage.StatusMessage += text => StatusText.Text = text;
        SitePage.CanDownload = () => !storeBusy && !busy;
        SitePage.NewFile = name => SiteFiles.NewFile(library.Paths, name);
        SitePage.AskDownload = name => AppMessageDialog.Confirm(this, Strings.SiteFileAskTitle(siteOpened!.Name), Strings.SiteFileAskText(name), Strings.SiteFileDownload, Strings.Cancel);
        SitePage.AskClear = name => AppMessageDialog.Confirm(this, Strings.SiteClearTitle(name), Strings.SiteClearText, Strings.SiteClear, Strings.Cancel);
        SitePage.OpenOutside = OpenInBrowser;
        SitePage.DownloadStarted += async download => await TakeSiteFileAsync(download);
        InstallPage.FileLeft += file => { if (SiteFiles.IsOurs(library.Paths, file)) _ = DeleteSiteFileAsync(file); };
        InstallPage.FileLeft += AnswerAsker;
        InstallPage.OriginOf = identity => SignerCheck.Compare(identity.Signers, SignerCheck.KnownFor(identity.Package, storeCatalog, compatList),
            library.Apps.FirstOrDefault(x => x.Identity.Package == identity.Package)?.Identity.Signers);
    }

    private async Task OpenSiteAsync(SiteRecord site, string words)
    {
        siteOpened = site;
        NavStore.IsChecked = true;
        ShowPage(SitePage);
        focus.Prefer(() => { SitePage.FocusStart(); return true; });
        await SitePage.OpenAsync(site, words);
    }

    /// <summary>Back to the results as they were left: the words, the filters and the place in the list.</summary>
    private void LeaveSite()
    {
        ShowPage(StorePage);
        if (siteOpened is { } site) focus.Prefer(() => StorePage.SiteButton(site)?.Focus() == true);
    }

    /// <summary>Only https, and never a program: the address comes from a page.</summary>
    private static void OpenInBrowser(Uri address)
    {
        if (address.Scheme != Uri.UriSchemeHttps) return;
        try { Process.Start(new ProcessStartInfo(address.AbsoluteUri) { UseShellExecute = true }); }
        catch (Exception e) when (e is System.ComponentModel.Win32Exception or InvalidOperationException) { }
    }

    private async Task TakeSiteFileAsync(SiteDownload download)
    {
        storeBusy = true;
        SiteDownloadEnd end;
        using (var cancel = storeDownload = new CancellationTokenSource())
        using (cancel.Token.Register(download.Cancel))
        {
            void Show()
            {
                var part = download.Total is > 0 and var total ? Math.Min(1, (double)download.Bytes / total) : 0;
                var done = download.Total is > 0 and var all ? Strings.SiteDownloadPart(UiFormat.Percent(part), FormatHelper.FormatBytes(all)) : FormatHelper.FormatBytes(download.Bytes);
                ShowDownload(Strings.SiteDownloading(download.Name, download.Site.Name, done), part, canCancel: true);
            }
            download.Progressed += Show;
            Show();
            end = await download.Ended;
            storeDownload = null;
        }
        storeBusy = false;
        if (end == SiteDownloadEnd.Done && !File.Exists(download.File)) end = SiteDownloadEnd.Failed;
        EndDownload(end switch
        {
            SiteDownloadEnd.Done => null,
            SiteDownloadEnd.Cancelled => Strings.SiteDownloadCancelled(download.Name),
            SiteDownloadEnd.Blocked => Strings.SiteDownloadBlocked(download.Name),
            SiteDownloadEnd.NoSpace => Strings.SiteDownloadNoSpace(download.Name),
            SiteDownloadEnd.TooLarge => Strings.SiteFileTooLarge(download.Site.Name),
            _ => Strings.SiteDownloadFailed(download.Name)
        });
        if (end != SiteDownloadEnd.Done) _ = DeleteSiteFileAsync(download.File);
        else
        {
            // Another app may be installed just now.
            while (busy) await Task.Delay(200);
            ShowInstallPage();
            await InstallPage.InspectFileAsync(download.File, from: new SiteFile(download.Site.Name, SiteRecord.Readable(download.Page)));
        }
        await InstallQueuedAsync();
    }

    /// <summary>The browser, or a check that still reads it, may hold the file for a moment. What stays goes at the next start.</summary>
    private async Task DeleteSiteFileAsync(string file)
    {
        for (var i = 0; i < 20; i++)
        {
            SiteFiles.Delete(library.Paths, file);
            if (!Directory.Exists(Path.GetDirectoryName(file))) return;
            await Task.Delay(500);
        }
    }

    private void CloseSites()
    {
        if (InstallPage.CurrentFile is { } asked) AnswerAsker(asked);
        SitePage.Shut();
        SiteFiles.CleanUp(library.Paths);
    }
}
