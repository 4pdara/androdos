using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Threading;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;
using AndroDos.Desktop.Views;
using Theme = AndroDos.Desktop.Models.ThemeMode;

namespace AndroDos.Desktop;

/// <summary>The keyboard focus of the window, and the accessibility run of scripts/windows-smoke.py
/// (<c>--accessibility-output FILE.json</c>): every screen and dialog, with made-up apps in an empty library.</summary>
public partial class MainWindow
{
    private FocusKeeper focus = null!;

    private void KeepFocus()
    {
        focus = new FocusKeeper(this, x => x switch { AppCardItem card => card.App.Id, StoreCard card => card.Package, _ => null }) { Ready = () => !busy };
        Loaded += (_, _) => { if (FirstRunOverlay.IsVisible) FocusKeeper.First(FirstRunOverlay)?.Focus(); else NavApps.Focus(); };
    }

    private sealed record AccessibilityResult(IReadOnlyList<ScreenAudit> Screens, IReadOnlyList<string> Focus, IReadOnlyList<string> Announced, double ManyAppsMilliseconds, bool Complete);

    private readonly List<ScreenAudit> audited = [];
    private readonly List<string> focusProblems = [];
    private readonly List<string> announced = [];
    private double manyApps = -1;

    // For a person's eyes, beside the result: the light, dark and high contrast themes.
    private readonly string[] pictures = ["first run", "library after a crash", "apps as icons", "apps as icons with large text", "settings with large text", "store with large text", "library with updates of apps", "a new version", "install, before it is added", "install, another signer, asked by an app", "install, a part of an app", "app details", "the question about ads", "agreeing to a check of sites", "my sites", "my apps", "locking the blocking"];
    private string pictureBase = "";

    /// <summary>Pictures of the settings where the cards of the blocking are.</summary>
    private async Task ShowBlockingAsync(string state)
    {
        foreach (var part in new[] { "SitesStatusText", "SiteListsButton", "LockButton" })
        {
            Named<FrameworkElement>(SettingsPage, part).BringIntoView();
            await SettleAsync();
            Capture($"{pictureBase}.blocking{state}.{part}.png");
        }
    }

    /// <summary>A made-up picture in the webcam's place, for the screens' checks: nothing is saved.</summary>
    private static (int, int, byte[]) SampleCameraPicture()
    {
        const int width = 160, height = 90;
        var pixels = new byte[width * height * 4];
        for (var i = 0; i < width * height; i++) pixels.AsSpan(i * 4, 4).Fill((i % width / 10 + i / width / 10) % 2 == 0 ? (byte)60 : (byte)235);
        return (width, height, pixels);
    }

    private async Task RunAccessibilityAsync(string output)
    {
        pictureBase = output;
        Announcer.Announced += announced.Add;
        var complete = false;
        try
        {
            await AuditAllAsync();
            complete = true;
        }
        catch (Exception e) { File.WriteAllText(output + ".error.txt", e.ToString()); }
        JsonFiles.Save(output, new AccessibilityResult(audited, focusProblems, announced, manyApps, complete));
        Application.Current.Shutdown(complete ? 0 : 1);
    }

    /// <summary>With <c>--accessibility-scan FILE</c>: the name of the screen for a checker outside (tests/AndroDos.Axe), which removes the file when it has read the screen.</summary>
    private async Task ScanFromOutsideAsync(string screen)
    {
        var arguments = Environment.GetCommandLineArgs();
        if (Array.IndexOf(arguments, "--accessibility-scan") is not (> 0 and var at) || at + 1 >= arguments.Length) return;
        var request = arguments[at + 1];
        File.WriteAllText(request + ".part", screen);
        File.Move(request + ".part", request, overwrite: true);
        var watch = System.Diagnostics.Stopwatch.StartNew();
        while (File.Exists(request))
        {
            if (watch.Elapsed > TimeSpan.FromMinutes(1)) throw new TimeoutException("Nobody read the screen: " + screen);
            await Task.Delay(20);
        }
    }

    private static async Task SettleAsync()
    {
        await DrawnAsync();
        while (Announcer.Pending > 0) await Task.Delay(20);
    }

    private static async Task DrawnAsync() => await Application.Current.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ContextIdle);

    /// <summary>One screen: everything in the light theme, and the contrast in the dark and the high contrast themes too.</summary>
    private async Task AuditAsync(string screen, Window window, UIElement root, bool isPage = true)
    {
        await SettleAsync();
        var found = AccessibilityAudit.Run(screen, window, root, isPage);
        await ScanFromOutsideAsync(screen);
        var problems = found.Problems.ToList();
        if (pictures.Contains(screen)) Capture($"{pictureBase}.{screen}.png".Replace(' ', '-'), window);
        foreach (var (name, apply) in new (string, Action)[] { ("dark", () => App.Theme.SetMode(Theme.Dark)), ("high contrast", () => App.Theme.ShowHighContrast(true)) })
        {
            apply();
            await SettleAsync();
            if (pictures.Contains(screen)) Capture($"{pictureBase}.{screen} in {name}.png".Replace(' ', '-'), window);
            problems.AddRange(AccessibilityAudit.ContrastProblems(window, root).Select(x => name + ": " + x));
        }
        App.Theme.ShowHighContrast(false);
        App.Theme.SetMode(Theme.Light);
        await SettleAsync();
        audited.Add(found with { Problems = [.. problems.Distinct()] });
    }

    private async Task ExpectFocusAsync(string when, Func<IInputElement?, bool> right)
    {
        await SettleAsync();
        var at = Keyboard.FocusedElement;
        if (!right(at)) focusProblems.Add($"{when}: the focus is on {(at as FrameworkElement)?.Name} {at?.GetType().Name}");
    }

    private bool Inside(IInputElement? at, UIElement part) => at is UIElement { IsVisible: true } element && element != this && (part == element || part.IsAncestorOf(element));

    /// <summary>Opens a dialog as the user does, checks it, closes it with Esc and checks that the focus came back.</summary>
    private async Task AuditDialogAsync(string screen, UIElement opener, Action open, Func<Window, Task>? prepare = null, Func<IInputElement?, bool>? starts = null)
    {
        opener.Focus();
        await SettleAsync();
        var before = Application.Current.Windows.OfType<Window>().ToHashSet();
        var check = Dispatcher.InvokeAsync(async () =>
        {
            Window? dialog = null;
            for (var i = 0; i < 100 && dialog is null; i++)
            {
                await Task.Delay(30);
                dialog = Application.Current.Windows.OfType<Window>().FirstOrDefault(x => !before.Contains(x) && x.IsLoaded);
            }
            if (dialog is null) { focusProblems.Add(screen + ": the dialog did not open"); return; }
            var closed = false;
            dialog.Closed += (_, _) => closed = true;
            try
            {
                dialog.Activate();
                await SettleAsync();
                var at = Keyboard.FocusedElement as UIElement;
                if (at is null || at is Window || Window.GetWindow(at) != dialog) focusProblems.Add(screen + ": nothing in the dialog has the focus when it opens");
                else if (starts is not null && !starts(at)) focusProblems.Add($"{screen}: the dialog opens with the focus on {(at as FrameworkElement)?.Name} {at.GetType().Name}");
                if (prepare is not null) await prepare(dialog);
                await AuditAsync(screen, dialog, (UIElement)dialog.Content);
                AccessibilityAudit.Press(Key.Escape);
                await SettleAsync();
                if (!closed) focusProblems.Add(screen + ": Esc does not close the dialog");
            }
            finally { if (!closed) dialog.Close(); }
        });
        open();
        await await check;
        await ExpectFocusAsync("after " + screen, x => x == opener);
    }

    private async Task AuditMenuAsync(string screen, Control opener, Key key = Key.Enter)
    {
        opener.Focus();
        AccessibilityAudit.Press(key);
        await SettleAsync();
        if (opener.ContextMenu is not { IsOpen: true } menu) { focusProblems.Add($"{screen}: {key} does not open it"); return; }
        focusProblems.AddRange(AccessibilityAudit.MenuProblems(menu).Select(x => screen + ": " + x));
        AccessibilityAudit.Press(Key.Escape);
        await SettleAsync();
        if (menu.IsOpen) { focusProblems.Add(screen + ": Esc does not close it"); menu.IsOpen = false; }
        await ExpectFocusAsync("after " + screen, x => x == opener);
    }

    private static T Named<T>(DependencyObject root, string name) where T : FrameworkElement =>
        AccessibilityAudit.Within<T>(root).First(x => x.Name == name || System.Windows.Automation.AutomationProperties.GetAutomationId(x) == name);

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    private static extern bool SetCursorPos(int x, int y);

    private async Task AuditAllAsync()
    {
        // The keys are what is checked. A menu that opens under the pointer starts from the entry there, not from its first.
        SetCursorPos(0, 0);
        App.Theme.SetMode(Theme.Light);
        Activate();
        await SettleAsync();

        // The first run covers the window: nothing behind it may take the focus.
        ShowFirstRun();
        await ExpectFocusAsync("first run", x => Inside(x, FirstRunOverlay));
        await AuditAsync("first run", this, FirstRunOverlay);
        CompleteFirstRun();
        ShowAppsPage();
        await ExpectFocusAsync("after the first run", x => Inside(x, AppsPage) || Inside(x, SidebarPanel));
        await AuditAsync("empty library", this, AppsPage);

        // Made-up apps: nothing is run and nothing is sent.
        var sample = new ApkIdentity("org.example.app", 12, "1.2", new string('a', 64), 3, "x86_64", 24, 35, true);
        ManagedApp Sample(int i, string name, AppMark? mark) => new(new string((char)('0' + i), 32), sample with { Package = sample.Package + i }, EngineKind.AndroDos, new string((char)('0' + i), 64), name, DateTimeOffset.UtcNow.AddDays(-i), Mark: mark);
        var samples = new[] { Sample(1, Strings.SampleFirst, AppMark.Works), Sample(2, Strings.SampleSecond, AppMark.Broken), Sample(3, Strings.SampleThird, null), Sample(4, "Markor", AppMark.Partial) };
        JsonFiles.Save(library.Paths.CatalogFile, samples.ToList());
        runningAppIds.Add(samples[0].Id);
        RefreshAll();
        await AuditAsync("library", this, AppsPage);
        await AuditAsync("sidebar", this, SidebarPanel, isPage: false);
        await AuditCardsAsync(samples);
        await AuditArrangementAsync(samples);

        AppsPage.ShowCrashBanner(samples[1], new LaunchFailure(FailureKind.NativeCrash, "NATIVE-C0000005", "libgame.so"), suggestBroken: true);
        await AuditAsync("library after a crash", this, AppsPage);
        Named<Button>(AppsPage, "CrashDismissButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("after closing the crash banner", x => Inside(x, AppsPage));

        AppsPage.ShowCrashBanner(samples[1], null, suggestBroken: true, needsGoogle: true);
        await AuditAsync("library after an app that needs Google", this, AppsPage);
        AppsPage.ClearCrashBanner();

        // Two of them as if they went on after their windows closed (nothing runs).
        (aliveIds, hiddenIds, noticeIds) = ([samples[0].Id, samples[2].Id], [samples[0].Id, samples[2].Id], [samples[2].Id]);
        ShowBackgroundApps();
        if (!AccessibilityAudit.Within<Button>(AppsPage).Any(x => x.Name == "AppTitleButton" && x.DataContext is AppCardItem card && card.App.Id == samples[2].Id
            && System.Windows.Automation.AutomationProperties.GetHelpText(x).Contains(Strings.NewNotification))) focusProblems.Add("a notification's dot is not said");
        await AuditAsync("library with apps in the background", this, AppsPage);
        AccessibilityAudit.Within<Button>(AppsPage).First(x => System.Windows.Automation.AutomationProperties.GetAutomationId(x) == "BackgroundCloseButton" && x.DataContext is AppCardItem card && card.App.Id == samples[2].Id).Focus();
        (aliveIds, hiddenIds, noticeIds) = ([samples[0].Id], [samples[0].Id], [samples[0].Id]);
        ShowBackgroundApps();
        await ExpectFocusAsync("after an app in the background ended", x => Inside(x, AppsPage));

        // The store has newer versions of two of them: said on the apps, beside "Store" and in an app's menu.
        StoreApp Newer(ManagedApp app) => new(app.Identity.Package, app.DisplayName, Strings.SampleSummary, Strings.SampleDeveloper, StoreGroup.Tools, "Apache-2.0", "", "1.3", 13,
            5_000_000, "/x.apk", new string('0', 64), app.Identity.Signers, 24, 35, true, "2026-12-01", null, null, []);
        storeCatalog = new StoreCatalog(1, "", DateTimeOffset.UtcNow, [Newer(samples[2]), Newer(samples[3])]);
        RefreshAll();
        await AuditAsync("library with updates of apps", this, AppsPage);
        await AuditAsync("sidebar with updates of apps", this, SidebarPanel, isPage: false);
        await AuditMenuAsync("the menu of an app with an update", AccessibilityAudit.Within<Button>(AppsPage).First(x => x.Name == "AppMoreButton" && x.DataContext is AppCardItem card && card.App.Id == samples[2].Id));
        if (System.Windows.Automation.AutomationProperties.GetName(NavStore) != Strings.NavStoreWithUpdates(2)) focusProblems.Add("the name of the store's button does not say how many updates there are");
        storeCatalog = null;
        RefreshAll();
        if (StoreUpdatesBadge.IsVisible || System.Windows.Automation.AutomationProperties.GetName(NavStore) != Strings.NavStore) focusProblems.Add("the number of updates stays after the updates are gone");

        ShowDetailsPage(samples[0]);
        DetailsPage.BindKeepRunning(true, able: true);
        DetailsPage.BindBlockAds(samples[0] with { Identity = samples[0].Identity with { Internet = true } }, all: true, able: true);
        DetailsPage.ShowRefusedAds(new(37, false));
        DetailsPage.ShowRefusedSites(new(12, false, true));
        DetailsPage.BindDevices(DeviceAccess.All.ToHashSet(), DeviceAccess.All.ToDictionary(x => x, _ => DeviceDecision.Unasked));
        DetailsPage.BindNotifications(asks: true, requested: true, DeviceDecision.Unasked);
        DetailsPage.BindCameraPicture(true, SampleCameraPicture());
        await AuditAsync("app details", this, DetailsPage);
        await AuditDialogAsync("remove an app", Named<Button>(DetailsPage, "RemoveButton"), () => AppMessageDialog.ConfirmDestructive(this, Strings.SampleRemoveTitle, Strings.SampleRemoveText, Strings.ConfirmRemoveAndDelete),
            starts: x => x is Button { IsCancel: true });
        await AuditDialogAsync("problem report", Named<Button>(DetailsPage, "ReportButton"), () => OpenReportDialog(samples[0]),
            async dialog => { foreach (var x in AccessibilityAudit.Within<Expander>(dialog)) x.IsExpanded = true; await SettleAsync(); });
        await AuditDialogAsync("works report", Named<Button>(DetailsPage, "ReportButton"), () => OpenWorksReportDialog(samples[0]),
            async dialog => { foreach (var x in AccessibilityAudit.Within<Expander>(dialog)) x.IsExpanded = true; await SettleAsync(); },
            starts: x => x is Button { IsCancel: true });
        await AuditDialogAsync("sending marks", Named<Button>(DetailsPage, "ReportButton"), () => AskToSendMarks(samples[0]),
            async dialog => { foreach (var x in AccessibilityAudit.Within<Expander>(dialog)) x.IsExpanded = true; await SettleAsync(); },
            starts: x => x is Button { IsCancel: true });

        (aliveIds, hiddenIds, noticeIds) = ([], [], []);
        ShowBackgroundApps();

        ShowInstallPage();
        await ExpectFocusAsync("install", x => Inside(x, InstallPage) || Inside(x, SidebarPanel));
        await AuditAsync("install", this, InstallPage);
        FocusKeeper.First(InstallPage)?.Focus();
        await InstallPage.InspectFileAsync(Path.Combine(library.Paths.Root, "no such file.apk"));
        await ExpectFocusAsync("install, after an error", x => Inside(x, InstallPage));
        foreach (var x in AccessibilityAudit.Within<Expander>(InstallPage)) x.IsExpanded = true;
        await AuditAsync("install, a file that was refused", this, InstallPage);
        InstallPage.ShowVerifying("app.apk");
        await AuditAsync("install, while a file is checked", this, InstallPage);
        InstallPage.ShowReview("app.apk", sample, null, "5 MB", "x86_64", Strings.SampleApp, () => Strings.SampleBundle);
        await ExpectFocusAsync("install, after the check", x => Inside(x, InstallPage));
        await AuditAsync("install, before it is added", this, InstallPage);
        InstallPage.Reset();

        ShowStorePage();
        await Task.Delay(200);
        await AuditAsync("store, first visit", this, StorePage);
        var offered = Enumerable.Range(1, 70).Select(i => new StoreApp("org.example.store" + i, Strings.SampleAppNumber(i), Strings.SampleSummary, Strings.SampleDeveloper, StoreGroup.Tools, "Apache-2.0", "", "1." + i, i,
            5_000_000, "/x.apk", new string('0', 64), new string('a', 64), 24, 35, true, "2026-12-01", null, null, [])).ToList();
        StorePage.Bind(new StoreCatalog(1, "", DateTimeOffset.UtcNow, offered), [samples[0] with { Identity = offered[1].Identity with { VersionCode = 1 } }, samples[1] with { Identity = offered[3].Identity with { VersionCode = 1 } }], CompatList.Parse(
            "{\"schema\":\"androdos-compat/1\",\"updated\":\"2026-12-21\",\"entries\":[" + string.Join(",", offered.Take(65).Select(x =>
            $"{{\"package\":\"{x.Package}\",\"versionCode\":{{\"min\":{x.VersionCode},\"max\":{x.VersionCode}}},\"signerSha256\":\"{x.Signer}\",\"status\":\"works\",\"source\":\"ci\",\"updated\":\"2026-12-21\"}}")) + "]}"));
        StorePage.ShowStatus(Strings.SampleStoreError);
        ShowDownload(Strings.SampleDownloading, 0.24, canCancel: true);
        StorePage.SetJob(offered[2].Package, Strings.SampleDownloadingShort);
        await AuditAsync("store", this, StorePage);
        if (!StorePage.UpdateAllRendered) focusProblems.Add("the store does not offer to update all the apps");
        await AuditAsync("status bar", this, (UIElement)DownloadPanel.Parent, isPage: false);
        for (var part = 0.25; part <= 0.5; part += 0.01) ShowDownload(Strings.SampleDownloadingPart(UiFormat.Percent(part)), part, canCancel: true);
        await SettleAsync();
        DownloadCancelButton.Focus();
        StorePage.SetJob(offered[2].Package, null);
        EndDownload(Strings.SampleCancelled);
        await ExpectFocusAsync("after a download was cancelled", x => Inside(x, MainPane));
        StorePage.ShowStatus(null);
        Named<Button>(StorePage, "MoreButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("after more apps are shown", x => Inside(x, StorePage) && x is FrameworkElement { DataContext: StoreCard card } && card.Package != offered[0].Package);

        // The sites after the results, whichever of them are offered now; no browser is opened.
        StorePage.Sites = SiteRecord.All;
        Named<TextBox>(StorePage, "SearchBox").Text = Strings.SampleNothing;
        await Task.Delay(400);
        await AuditAsync("store, nothing found", this, StorePage);
        siteOpened = SiteRecord.All[0];
        StorePage.SiteButton(siteOpened)!.Focus();
        SitePage.Show(siteOpened);
        ShowPage(SitePage);
        await ExpectFocusAsync("a site in the store", x => Inside(x, SitePage));
        await AuditAsync("a site in the store", this, SitePage);
        SitePage.ShowFailure(() => Strings.SiteNoBrowser, () => Strings.SiteNoBrowserText, getBrowser: true);
        await AuditAsync("a site without a browser", this, SitePage);
        Named<Button>(SitePage, "ResultsButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("back from a site", x => x == StorePage.SiteButton(SiteRecord.All[0]));
        StorePage.Sites = SiteRecord.Shown;
        ShowInstallPage();
        InstallPage.OriginOf = _ => SignerOrigin.OtherThanDeveloper;
        InstallPage.ShowReview("app.apk", sample, null, "5 MB", "x86_64", Strings.SampleApp, () => null, new SiteFile(SiteRecord.All[0].Name, SiteRecord.Readable(SiteRecord.All[0].Home)));
        await AuditAsync("install, a file from a site", this, InstallPage);
        InstallPage.OriginOf = _ => SignerOrigin.OtherThanInstalled;
        InstallPage.ShowReview("app.apk", sample, null, "5 MB", "x86_64", Strings.SampleApp, () => null, new SiteFile(Strings.SampleApp, null));
        await AuditAsync("install, another signer, asked by an app", this, InstallPage);
        InstallPage.ShowRefused(InstallRefusals.Create(InstallRefusal.PartOnly, "The file is the split config.xxhdpi of com.example.app, not the app."), "split_config.xxhdpi.apk");
        await AuditAsync("install, a part of an app", this, InstallPage);
        InstallPage.Reset();

        ShowSettingsPage();
        await ExpectFocusAsync("settings", x => Inside(x, SettingsPage));
        ShowUpdateOffer(new UpdateOffer("9.9.9-beta.1", "2026-12-22", Strings.SampleNotes, "AndroDos-Setup-9.9.9-beta.1-x64.exe", 193_000_000, new string('0', 64)));
        SettingsPage.ShowEngineError(Strings.SampleEngineError);
        SettingsPage.ShowUpdateStatus(Strings.UpdateNone);
        SettingsPage.ShowMicroGAccount();
        await AuditAsync("settings", this, SettingsPage);
        Named<Button>(SettingsPage, "InstallUpdateButton").Focus();
        SettingsPage.ShowUpdateProgress(0.1);
        await ExpectFocusAsync("while an update is downloaded", x => Inside(x, SettingsPage));
        SettingsPage.ShowUpdateProgress(0.11);
        SettingsPage.ShowUpdateProgress(0.6);
        ShowUpdateOffer(null);
        RefreshAll();

        await AuditDialogAsync("terms", Named<Button>(SettingsPage, "TermsButton"), OpenTermsDialog);
        await AuditDialogAsync("accessibility statement", Named<Button>(SettingsPage, "AccessibilityButton"), OpenAccessibilityDialog);
        await AuditDialogAsync("open source licences", Named<Button>(SettingsPage, "TermsButton"), () => new OpenSourceLicencesDialog { Owner = this }.ShowDialog());
        await AuditDialogAsync("list of changes", Named<Button>(SettingsPage, "ReleaseNotesButton"), OpenReleaseNotes);
        await AuditDialogAsync("changes after an update", Named<Button>(SettingsPage, "ReleaseNotesButton"),
            () => new ReleaseNotesDialog(ReleaseHistory.AfterUpdate(ReleaseHistory.All, null, Product.VersionName, usedBefore: true)) { Owner = this }.ShowDialog());
        await AuditDialogAsync("an error", Named<Button>(SettingsPage, "CheckUpdatesButton"), () => AppMessageDialog.ShowError(this, Strings.UpdateNotInstalled, Strings.SampleUpdateError, "HTTP 503"),
            async dialog => { foreach (var x in AccessibilityAudit.Within<Expander>(dialog)) x.IsExpanded = true; await SettleAsync(); }, starts: x => x is Button { IsDefault: true });
        await AuditDialogAsync("a new version", Named<Button>(SettingsPage, "CheckUpdatesButton"),
            () => UpdateWindow(new UpdateOffer("0.2.0-beta.999", "2026-12-24", string.Join("\n", ReleaseHistory.All[0].Changes.Select(x => "• " + x)), "AndroDos-Setup.exe", 200_000_000, new string('0', 64))).ShowDialog(),
            starts: x => x is Button { IsCancel: true });
        await AuditDialogAsync("a question", Named<Button>(SettingsPage, "CheckUpdatesButton"), () => AppMessageDialog.Confirm(this, Strings.SampleInstallTitle, Strings.SampleInstallText, Strings.Install, Strings.Cancel), starts: x => x is Button { IsDefault: true });
        await AuditDialogAsync("the question about ads", Named<Button>(SettingsPage, "CheckUpdatesButton"), () => AskToBlockAds(), starts: x => x is Button);
        await AuditDialogAsync("agreeing to a check of sites", Named<Button>(SettingsPage, "CheckUpdatesButton"), () => AgreeToCheckSites(), starts: x => x is Button { IsCancel: true });
        await AuditDialogAsync("my sites", Named<Button>(SettingsPage, "SiteListsButton"), () => new SiteListsDialog(new([], ["example.com"], ["example.org"], false)) { Owner = this }.ShowDialog(),
            async dialog => { ((SiteListsDialog)dialog).ShowWrong("example"); await SettleAsync(); }, starts: x => x is TextBox);
        await AuditDialogAsync("my apps", Named<Button>(SettingsPage, "AppListsButton"),
            () => new AppListsDialog(new(true, false, ["com.example.allowed"], ["com.example.game"]), [(Strings.SampleApp, "com.example.app", AppKind.None), ("Browser", "com.example.browser", AppKind.Browser), ("Game", "com.example.game", AppKind.None)]) { Owner = this }.ShowDialog(),
            async dialog => { ((AppListsDialog)dialog).ShowWrong("example"); await SettleAsync(); }, starts: x => x is CheckBox);
        await AuditDialogAsync("locking the blocking", Named<Button>(SettingsPage, "CheckUpdatesButton"), () => AgreeToLock(), starts: x => x is Button { IsCancel: true });
        // Told as the registry would: every change of the theme reads the settings again.
        var real = library.LockedBlocking;
        library.LockedBlocking = () => BlockingLock.Text(new Settings(SiteKinds: "gambling", BlockBrowsers: true, SitesRefused: "example.org"));
        RefreshAll();
        Named<Button>(SettingsPage, "LockButton").BringIntoView();
        await SettleAsync();
        await AuditAsync("settings, the blocking is locked", this, SettingsPage);
        await ShowBlockingAsync(".locked");
        library.LockedBlocking = real;
        RefreshAll();
        await ShowBlockingAsync("");
        await AuditDialogAsync("agreeing to a Google account", Named<Button>(SettingsPage, "CheckUpdatesButton"),
            () => AppMessageDialog.Confirm(this, Strings.MicroGAccountOnTitle, Strings.MicroGAccountOnText, Strings.MicroGAccountAgree, Strings.Cancel), starts: x => x is Button { IsDefault: true });
        await AuditDialogAsync("notifications of closed apps", Named<Button>(SettingsPage, "CheckUpdatesButton"),
            () => AppMessageDialog.Confirm(this, Strings.MicroGPushOnTitle, Strings.MicroGPushOnText, Strings.MicroGPushAgree, Strings.Cancel), starts: x => x is Button { IsDefault: true });
        SettingsPage.ShowUpdateStatus(Strings.UpdateChecking);
        await SettleAsync();

        // The smallest window (760x560), as on a screen at 200%.
        (Width, Height) = (MinWidth, MinHeight);
        await AuditAsync("settings in the smallest window", this, SettingsPage);
        ShowAppsPage();
        await AuditAsync("library in the smallest window", this, AppsPage);
        // Drawn again, the page stays where it was scrolled to.
        var page = AccessibilityAudit.Within<ScrollViewer>(AppsPage).First();
        Named<Button>(AppsPage.CardFor(AppsPage.ShownIds[^1])!, "AppMoreButton").Focus();
        await SettleAsync();
        var scrolled = page.VerticalOffset;
        RefreshAll();
        await SettleAsync();
        if (scrolled < 1 || Math.Abs(page.VerticalOffset - scrolled) > 1) focusProblems.Add($"after a refresh: scrolled to {page.VerticalOffset:0} instead of {scrolled:0}");
        AppsPage.SetArrangement(default, AppsLook.Icons);
        await AuditAsync("apps as icons in the smallest window", this, AppsPage);
        AppsPage.SetArrangement(default, AppsLook.Cards);

        // The largest text of Windows ("Text size" 225%), as far as a screen of 1366x768 leaves room for it.
        (Width, Height) = (1180, 760);
        WindowFit.Shown = 2.25;
        WindowFit.Apply(this, 2.25, new Size(1366, 768));
        await AuditAsync("library with large text", this, AppsPage);
        AppsPage.SetArrangement(default, AppsLook.Icons);
        await AuditAsync("apps as icons with large text", this, AppsPage);
        AppsPage.SetArrangement(default, AppsLook.Cards);
        ShowPage(StorePage);
        await AuditAsync("store with large text", this, StorePage);
        ShowSettingsPage();
        await AuditAsync("settings with large text", this, SettingsPage);
        await AuditDialogAsync("problem report with large text", NavReport, () => OpenReportDialog(null));
        await AuditDialogAsync("a deletion with large text", NavReport, () => AppMessageDialog.ConfirmDestructive(this, Strings.SampleRemoveTitle, string.Join(' ', Enumerable.Repeat(Strings.SampleRemoveText, 12)), Strings.ConfirmRemoveAndDelete));
    }

    /// <summary>What the user does on a card must leave the focus on it, although the cards are drawn again.</summary>
    private async Task AuditCardsAsync(ManagedApp[] samples)
    {
        T On<T>(ManagedApp app, string id) where T : FrameworkElement => Named<T>(AppsPage.CardFor(app.Id)!, id);
        bool OnCard(IInputElement? at, ManagedApp app) => at is FrameworkElement { DataContext: AppCardItem card } && card.App.Id == app.Id;

        On<Button>(samples[2], "AppTitleButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("app details", x => Inside(x, DetailsPage));
        AccessibilityAudit.Press(Key.Escape);
        await ExpectFocusAsync("back from the details", x => OnCard(x, samples[2]) && x is FrameworkElement { Name: "AppTitleButton" });

        var pin = On<ToggleButton>(samples[2], "AppPinButton");
        pin.Focus();
        OnPinToggled(samples[2], true);
        await ExpectFocusAsync("after pinning", x => OnCard(x, samples[2]) && x is ToggleButton);
        RefreshAll();
        await ExpectFocusAsync("after a refresh", x => OnCard(x, samples[2]) && x is ToggleButton);
        On<Button>(samples[3], "AppMarkButton").Focus();
        await SetMarkAsync(samples[3], AppMark.Works);
        await ExpectFocusAsync("after marking", x => OnCard(x, samples[3]) && x is Button);
        await AuditMenuAsync("the mark menu", On<Button>(samples[0], "AppMarkButton"));
        await AuditMenuAsync("the menu of an app", On<Button>(samples[0], "AppMoreButton"));
        AppsPage.FocusSearchBox();
        Named<TextBox>(AppsPage, "SearchBox").Text = Strings.SampleNothing;
        await AuditAsync("library, nothing found", this, AppsPage);
        Named<Button>(AppsPage, "ClearFiltersButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("after clearing the search", x => Inside(x, AppsPage));
    }

    /// <summary>The order of the apps and the icon grid, with the keys a user presses. One of the made-up apps is pinned by now.</summary>
    private async Task AuditArrangementAsync(ManagedApp[] samples)
    {
        void Expect(bool right, string problem) { if (!right) focusProblems.Add(problem); }
        // The made-up apps are "1" to "4", each a day older than the one before; the third is pinned.
        string Shown() => string.Concat(AppsPage.ShownIds.Select(x => x[0]));
        bool OnTile(IInputElement? at, ManagedApp app) => at is ListBoxItem { DataContext: AppCardItem card } && card.App.Id == app.Id;
        var button = Named<Button>(AppsPage, "SortButton");

        await AuditMenuAsync("the menu of the order", button);
        async Task ChooseAsync(Key key, int times, AppSort sort, string order)
        {
            button.Focus();
            AccessibilityAudit.Press(Key.Enter);
            await SettleAsync();
            for (var i = 0; i < times; i++) AccessibilityAudit.Press(key);
            AccessibilityAudit.Press(Key.Enter);
            await ExpectFocusAsync("after choosing an order", x => x == button);
            // The sizes are counted in the background.
            for (var i = 0; i < 100 && Shown() != order; i++) { await Task.Delay(30); await SettleAsync(); }
            Expect(Shown() == order, $"the order {sort}: {Shown()} instead of {order}");
            Expect(prefsStore.Load().AppSort == sort, $"the order {sort} is not kept");
            Expect(System.Windows.Automation.AutomationProperties.GetName(button).Contains(AppSortText.Direction(sort), StringComparison.Ordinal), $"the button does not say {sort}");
        }
        await ChooseAsync(Key.Down, 2, new(AppSortKey.Installed, true), "3124");
        await ChooseAsync(Key.Up, 1, new(AppSortKey.Installed, false), "3421");
        foreach (var (app, size) in samples.Zip([1000, 3000, 500, 2000])) File.WriteAllBytes(library.Paths.Apk(app.Sha256), new byte[size]);
        await ChooseAsync(Key.Down, 4, new(AppSortKey.Size, true), "3241");

        // A removed app leaves the focus on the one that takes its place.
        Named<Button>(AppsPage.CardFor(samples[3].Id)!, "AppMoreButton").Focus();
        JsonFiles.Save(library.Paths.CatalogFile, samples.Take(3).ToList());
        RefreshAll();
        await ExpectFocusAsync("after an app was removed", x => x is FrameworkElement { DataContext: AppCardItem card } && card.App.Id == samples[0].Id);
        JsonFiles.Save(library.Paths.CatalogFile, samples.ToList());
        RefreshAll();

        Named<RadioButton>(AppsPage, "LookIconsRadio").IsChecked = true;
        await SettleAsync();
        Expect(Shown() == "3241" && prefsStore.Load().AppsLook == AppsLook.Icons, "the icons are not shown in the order of the cards, or not kept");
        await AuditAsync("apps as icons", this, AppsPage);
        ListBoxItem Tile(ManagedApp app) => (ListBoxItem)AppsPage.CardFor(app.Id)!;
        Tile(samples[2]).Focus();
        foreach (var (key, app) in new[] { (AccessibilityAudit.NextKey, samples[1]), (AccessibilityAudit.NextKey, samples[3]), (AccessibilityAudit.PreviousKey, samples[1]), (Key.End, samples[0]), (Key.Home, samples[2]) })
        {
            AccessibilityAudit.Press(key);
            await ExpectFocusAsync($"{key} in the icons", x => OnTile(x, app));
        }
        await AuditMenuAsync("the menu of an icon", Tile(samples[0]), Key.Apps);
        Tile(samples[0]).Focus();
        OnPinToggled(samples[0], true);
        await ExpectFocusAsync("after pinning an icon", x => OnTile(x, samples[0]));
        Expect(Shown() == "1324", $"a pinned icon: {Shown()} instead of 1324");
        OnPinToggled(samples[0], false);
        await SettleAsync();
        // Enter opens the app; there is no engine here, so what opens is the message about it.
        await AuditDialogAsync("an app that does not open", Tile(samples[1]), () => AccessibilityAudit.Press(Key.Enter), starts: x => x is Button { IsDefault: true });

        var many = Enumerable.Range(1, 200).Select(i => new AppCardItem(samples[0] with { Id = i.ToString("x32"), DisplayName = Strings.SampleLongName + i }, CompatibilityOf(samples[0]), null, Strings.SampleShortName, i % 6, "5 MB", i < 4, i % 9 == 0)).ToList();
        var time = System.Diagnostics.Stopwatch.StartNew();
        AppsPage.SetData(many, engineConfigured: true);
        UpdateLayout();
        await DrawnAsync();
        manyApps = Math.Round(time.Elapsed.TotalMilliseconds, 1);
        Expect(AppsPage.ShownIds.Count == 200, "200 apps are not all shown");
        Capture($"{pictureBase}.many-apps-as-icons.png");

        foreach (var app in samples) File.Delete(library.Paths.Apk(app.Sha256));
        (prefs.AppSort, prefs.AppsLook) = (default, default);
        prefsStore.Save(prefs);
        AppsPage.SetArrangement(default, default);
        RefreshAll();
        await SettleAsync();
    }
}
