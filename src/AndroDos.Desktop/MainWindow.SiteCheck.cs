using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Web.WebView2.Core;
using AndroDos.Core;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>The check of the sites in the store for scripts/windows-smoke.py (<c>--site-output FILE.json --site-address http://127.0.0.1:PORT/</c>):
/// the real browser with a small server on this computer. No site is contacted; what would open in the user's own browser is written down.</summary>
public partial class MainWindow
{
    private sealed record SiteCheckResult
    {
        public List<string> Outside { get; } = [];
        public List<string> Said { get; } = [];
        public List<string> Asked { get; } = [];
        public string RowText { get; set; } = "";
        public string ButtonName { get; set; } = "";
        public string FirstAddress { get; set; } = "";
        public string BrowserVersion { get; set; } = "";
        public bool DataBeforeClick { get; set; }
        public string AfterForeignLink { get; set; } = "";
        public string AfterForeignRedirect { get; set; } = "";
        public string AfterPopup { get; set; } = "";
        public int StagedAfterRefusals { get; set; }
        public string Permission { get; set; } = "";
        public string ProgressSaid { get; set; } = "";
        public string Package { get; set; } = "";
        public string Origin { get; set; } = "";
        public string OriginFrom { get; set; } = "";
        public int StagedWhileReviewed { get; set; }
        public int StagedAfterLeaving { get; set; }
        public string RedirectedPackage { get; set; } = "";
        public string RefusedFile { get; set; } = "";
        public int StagedAfterRefusedFile { get; set; }
        public string MousePlace { get; set; } = "none";
        public bool WordsKept { get; set; }
        public bool NoBrowserShown { get; set; }
        public int StagedAtEnd { get; set; }
        public bool Complete { get; set; }
    }

    private async Task RunSiteCheckAsync(string output, string address)
    {
        var result = new SiteCheckResult();
        try { await CheckSiteAsync(output, SiteRecord.Local(address), result); result.Complete = true; }
        catch (Exception e) { File.WriteAllText(output + ".error.txt", e.ToString()); }
        JsonFiles.Save(output, result);
        Application.Current.Shutdown(result.Complete ? 0 : 1);
    }

    private static async Task UntilAsync(string what, Func<bool> done, int seconds = 30)
    {
        for (var i = 0; i < seconds * 20; i++)
        {
            if (done()) return;
            await Task.Delay(50);
        }
        throw new TimeoutException("Waited for: " + what);
    }

    private int StagedSiteFiles => Directory.EnumerateDirectories(library.Paths.Staging, "site-*").Count();

    private async Task CheckSiteAsync(string output, SiteRecord site, SiteCheckResult result)
    {
        SitePage.OpenOutside = uri => result.Outside.Add(uri.AbsoluteUri);
        SitePage.AskDownload = name => { result.Asked.Add(name); return false; };
        SitePage.StatusMessage += result.Said.Add;
        InstallPage.StatusMessage += result.Said.Add;
        CoreWebView2 Page() => SitePage.Page ?? throw new InvalidOperationException("The browser is not there.");
        // A click as the page gets it from a user; a script's own click is not one.
        async Task RunAsync(string script, bool asUser) => await Page().CallDevToolsProtocolMethodAsync("Runtime.evaluate", JsonSerializer.Serialize(new { expression = script, userGesture = asUser }));
        Task ClickAsync(string id) => RunAsync($"document.getElementById('{id}').click()", asUser: true);
        async Task OpenAsync()
        {
            StorePage.SiteButton(site)!.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
            var before = result.Said.Count;
            await UntilAsync("the page of the site", () => result.Said.Skip(before).Contains(Strings.SiteLoaded(site.Name)), 60);
        }
        async Task SaidAsync(string text, Func<Task> act)
        {
            var before = result.Said.Count;
            await act();
            await UntilAsync(text, () => result.Said.Skip(before).Contains(text));
        }

        // The row after the results, with a made-up list in which nothing is found.
        StorePage.Sites = [site];
        ShowStorePage();
        await Task.Delay(500);
        StorePage.Bind(new StoreCatalog(1, "", DateTimeOffset.UtcNow, []), [], null);
        var words = AccessibilityAudit.Within<TextBox>(StorePage).First(x => x.Name == "SearchBox");
        words.Text = "clock & <b>";
        await UntilAsync("the row of the sites", () => Named<TextBlock>(StorePage, "SitesText").Text == Strings.SitesSearch(words.Text));
        result.RowText = Named<TextBlock>(StorePage, "SitesText").Text;
        result.ButtonName = System.Windows.Automation.AutomationProperties.GetName(StorePage.SiteButton(site)!);
        Capture(output + ".results.png");
        result.DataBeforeClick = Directory.Exists(SitePage.DataFolder);

        await OpenAsync();
        result.FirstAddress = SitePage.ShownAddress;
        result.BrowserVersion = Page().Environment.BrowserVersionString;
        Capture(output + ".around.png");
        await using (var picture = File.Create(output + ".page.png")) await Page().CapturePreviewAsync(CoreWebView2CapturePreviewImageFormat.Png, picture);
        result.MousePlace = await MousePlaceAsync(RunAsync);

        // Another site: not here, but in the user's browser, once for a click and never without one.
        await ClickAsync("foreign");
        await UntilAsync("the other site in the user's browser", () => result.Outside.Count == 1);
        await Task.Delay(1100);
        result.AfterForeignLink = Page().Source;
        await RunAsync("location.href = 'https://unasked.invalid/'", asUser: false);
        await RunAsync("window.open('https://popup.invalid/')", asUser: false);
        await Task.Delay(500);
        await ClickAsync("away");
        await UntilAsync("the other site after a redirect", () => result.Outside.Count == 2);
        await UntilAsync("the page again", () => SiteIs(Page().Source, site));
        result.AfterForeignRedirect = SitePage.ShownAddress;
        await Task.Delay(1100);
        await ClickAsync("window");
        await UntilAsync("a link for a new window, in this one", () => Page().Source.EndsWith("/second", StringComparison.Ordinal));
        result.AfterPopup = SitePage.ShownAddress;
        await UntilAsync("the second page", () => result.Said[^1] == Strings.SiteLoaded(site.Name));
        await SaidAsync(Strings.SiteAddressRefused, () => ClickAsync("program"));

        // Not an app; an app without a click.
        await SaidAsync(Strings.SiteFileRefused(site.Name), () => ClickAsync("exe"));
        await SaidAsync(Strings.SiteFileRefused(site.Name), () => ClickAsync("double"));
        await Page().CallDevToolsProtocolMethodAsync("Runtime.evaluate", JsonSerializer.Serialize(new { expression = "navigator.permissions.query({name:'geolocation'}).then(() => new Promise(done => navigator.geolocation.getCurrentPosition(() => done('given'), e => done('denied ' + e.code)))).then(x => document.title = x)", userGesture = true }));
        await UntilAsync("the answer about the location", () => Page().DocumentTitle.StartsWith("denied", StringComparison.Ordinal) || Page().DocumentTitle == "given");
        result.Permission = Page().DocumentTitle;
        // For some seconds after a click the browser itself calls what the page starts the user's.
        for (var i = 0; ; i++)
        {
            var active = await Page().CallDevToolsProtocolMethodAsync("Runtime.evaluate", JsonSerializer.Serialize(new { expression = "String(navigator.userActivation.isActive)" }));
            if (JsonDocument.Parse(active).RootElement.GetProperty("result").GetProperty("value").GetString() == "false") break;
            if (i == 100) throw new TimeoutException("Waited for: the browser to forget the click");
            await Task.Delay(200);
        }
        SitePage.ForgetClick();
        await RunAsync("location.href = '/app.apk'", asUser: false);
        await UntilAsync("the question about a file without a click", () => result.Asked.Count == 1);
        await Task.Delay(300);
        result.StagedAfterRefusals = StagedSiteFiles;

        // An app: downloaded, checked, and on the page before the installation.
        await ClickAsync("apk");
        await UntilAsync("the download in the status bar", () => DownloadPanel.IsVisible || InstallPage.IsVisible);
        result.ProgressSaid = DownloadText.Text;
        await UntilAsync("the page before the installation", () => InstallPage.IsVisible && InstallPage.VerifiedDigest is not null, 60);
        await Task.Delay(300);
        result.Package = Named<TextBlock>(InstallPage, "SummaryPackageText").Text;
        result.Origin = Named<TextBlock>(InstallPage, "OriginText").Text;
        result.OriginFrom = Named<TextBlock>(InstallPage, "OriginFromText").Text;
        result.StagedWhileReviewed = StagedSiteFiles;
        Capture(output + ".install.png");
        InstallPage.Reset();
        await UntilAsync("the file deleted", () => StagedSiteFiles == 0);
        result.StagedAfterLeaving = StagedSiteFiles;

        // The same file from another address, as such sites do, and one that is not what its name says.
        ShowPage(StorePage);
        result.WordsKept = words.Text == "clock & <b>";
        await OpenAsync();
        await ClickAsync("moved");
        await UntilAsync("the file from another address", () => InstallPage.IsVisible && InstallPage.VerifiedDigest is not null, 60);
        await Task.Delay(300);
        result.RedirectedPackage = Named<TextBlock>(InstallPage, "SummaryPackageText").Text;
        ShowPage(StorePage);
        await OpenAsync();
        await ClickAsync("broken");
        await UntilAsync("the refusal of a damaged file", () => InstallPage.IsVisible && Named<FrameworkElement>(InstallPage, "VerificationErrorPanel").IsVisible, 60);
        result.RefusedFile = Named<TextBlock>(InstallPage, "VerificationErrorTitle").Text;
        await UntilAsync("the damaged file deleted", () => StagedSiteFiles == 0);
        result.StagedAfterRefusedFile = StagedSiteFiles;

        // A computer without WebView2: a message and a button, with a folder that has no browser in it.
        ShowPage(StorePage);
        SitePage.BrowserFolder = Directory.CreateDirectory(Path.Combine(library.Paths.Root, "no browser")).FullName;
        StorePage.SiteButton(site)!.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
        await UntilAsync("the message about the missing browser", () => SitePage.FailureShown);
        result.NoBrowserShown = Named<TextBlock>(SitePage, "FailureTitle").Text == Strings.SiteNoBrowser && Named<Button>(SitePage, "GetBrowserButton").IsVisible;
        Capture(output + ".no-browser.png");
        ShowAppsPage();
        result.StagedAtEnd = StagedSiteFiles;
    }

    private static bool SiteIs(string address, SiteRecord site) => site.PlaceOf(address) == SitePlace.Inside;

    [DllImport("user32.dll")]
    private static extern void mouse_event(uint flags, int x, int y, uint data, nuint extra);

    /// <summary>A real click on the left part of the page: in Hebrew the window is mirrored, and the page must not be.
    /// "none": Windows did not bring the window to the front, so the click did not come to it.</summary>
    private async Task<string> MousePlaceAsync(Func<string, bool, Task> run)
    {
        await run("document.title = 'none'; addEventListener('mousedown', e => document.title = e.clientX < innerWidth / 2 ? 'left' : 'right')", false);
        if (SitePage.PageArea is not { } area) return "none";
        Activate();
        await Task.Delay(300);
        if (!IsActive) return "none";
        // The physical left end, whichever way the window is written.
        var (one, other) = (area.PointToScreen(new Point(0, 0)), area.PointToScreen(new Point(area.ActualWidth, area.ActualHeight)));
        SetCursorPos((int)(Math.Min(one.X, other.X) + Math.Abs(one.X - other.X) * 0.2), (int)(Math.Max(one.Y, other.Y) - 12));
        await Task.Delay(100);
        mouse_event(0x0002, 0, 0, 0, 0);
        mouse_event(0x0004, 0, 0, 0, 0);
        await Task.Delay(500);
        return SitePage.Page?.DocumentTitle is "left" or "right" ? SitePage.Page.DocumentTitle : "none";
    }
}
