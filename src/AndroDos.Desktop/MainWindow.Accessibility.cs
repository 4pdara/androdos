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

    private sealed record AccessibilityResult(IReadOnlyList<ScreenAudit> Screens, IReadOnlyList<string> Focus, IReadOnlyList<string> Announced, bool Complete);

    private readonly List<ScreenAudit> audited = [];
    private readonly List<string> focusProblems = [];
    private readonly List<string> announced = [];

    // For a person's eyes, beside the result: the light, dark and high contrast themes.
    private readonly string[] pictures = ["first run", "library after a crash", "settings with large text"];
    private string pictureBase = "";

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
        JsonFiles.Save(output, new AccessibilityResult(audited, focusProblems, announced, complete));
        Application.Current.Shutdown(complete ? 0 : 1);
    }

    private static async Task SettleAsync() => await Application.Current.Dispatcher.InvokeAsync(() => { }, DispatcherPriority.ContextIdle);

    /// <summary>One screen: everything in the light theme, and the contrast in the dark and the high contrast themes too.</summary>
    private async Task AuditAsync(string screen, Window window, UIElement root, bool isPage = true)
    {
        await SettleAsync();
        var found = AccessibilityAudit.Run(screen, window, root, isPage);
        var problems = found.Problems.ToList();
        if (pictures.Contains(screen)) Capture($"{pictureBase}.{screen}.png".Replace(' ', '-'));
        foreach (var (name, apply) in new (string, Action)[] { ("dark", () => App.Theme.SetMode(Theme.Dark)), ("high contrast", () => App.Theme.ShowHighContrast(true)) })
        {
            apply();
            await SettleAsync();
            if (pictures.Contains(screen)) Capture($"{pictureBase}.{screen} in {name}.png".Replace(' ', '-'));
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

    private async Task AuditMenuAsync(string screen, Button opener)
    {
        opener.Focus();
        AccessibilityAudit.Press(Key.Enter);
        await SettleAsync();
        if (opener.ContextMenu is not { IsOpen: true } menu) { focusProblems.Add(screen + ": Enter does not open it"); return; }
        focusProblems.AddRange(AccessibilityAudit.MenuProblems(menu).Select(x => screen + ": " + x));
        AccessibilityAudit.Press(Key.Escape);
        await SettleAsync();
        if (menu.IsOpen) { focusProblems.Add(screen + ": Esc does not close it"); menu.IsOpen = false; }
        await ExpectFocusAsync("after " + screen, x => x == opener);
    }

    private static T Named<T>(DependencyObject root, string name) where T : FrameworkElement =>
        AccessibilityAudit.Within<T>(root).First(x => x.Name == name || System.Windows.Automation.AutomationProperties.GetAutomationId(x) == name);

    private async Task AuditAllAsync()
    {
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
        ManagedApp Sample(int i, string name, AppMark? mark) => new(new string((char)('0' + i), 32), sample with { Package = sample.Package + i }, EngineKind.AndroDos, new string((char)('0' + i), 64), name, DateTimeOffset.UtcNow, Mark: mark);
        var samples = new[] { Sample(1, "ראשונה", AppMark.Works), Sample(2, "שנייה", AppMark.Broken), Sample(3, "שלישית", null), Sample(4, "Markor", AppMark.Partial) };
        JsonFiles.Save(library.Paths.CatalogFile, samples.ToList());
        runningAppIds.Add(samples[0].Id);
        RefreshAll();
        await AuditAsync("library", this, AppsPage);
        await AuditAsync("sidebar", this, SidebarPanel, isPage: false);
        await AuditCardsAsync(samples);

        AppsPage.ShowCrashBanner(samples[1], new LaunchFailure(FailureKind.NativeCrash, "NATIVE-C0000005", "libgame.so"), suggestBroken: true);
        AppsPage.ShowWorksPrompt(samples[0], AppMark.Works);
        await AuditAsync("library after a crash", this, AppsPage);
        Named<Button>(AppsPage, "CrashDismissButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("after closing the crash banner", x => Inside(x, AppsPage));
        AppsPage.ClearWorksPrompt();

        ShowDetailsPage(samples[0]);
        DetailsPage.BindDevices(DeviceAccess.All.ToHashSet(), DeviceAccess.All.ToDictionary(x => x, _ => DeviceDecision.Unasked));
        DetailsPage.BindNotifications(asks: true, requested: true, DeviceDecision.Unasked);
        await AuditAsync("app details", this, DetailsPage);
        await AuditDialogAsync("remove an app", Named<Button>(DetailsPage, "RemoveButton"), () => AppMessageDialog.ConfirmDestructive(this, "הסרת \"ראשונה\"", "להסיר את האפליקציה ולמחוק את הנתונים שלה?", "כן, הסר ומחק"),
            starts: x => x is Button { IsCancel: true });
        await AuditDialogAsync("problem report", Named<Button>(DetailsPage, "ReportButton"), () => OpenReportDialog(samples[0]),
            async dialog => { foreach (var x in AccessibilityAudit.Within<Expander>(dialog)) x.IsExpanded = true; await SettleAsync(); });
        await AuditDialogAsync("works report", Named<Button>(DetailsPage, "ReportButton"), () => OpenWorksReportDialog(samples[0]),
            async dialog => { foreach (var x in AccessibilityAudit.Within<Expander>(dialog)) x.IsExpanded = true; await SettleAsync(); },
            starts: x => x is Button { IsCancel: true });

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
        InstallPage.ShowReview("app.apk", sample, null, "5 MB", "x86_64", "אפליקציה", "חבילה של 3 חלקים");
        await ExpectFocusAsync("install, after the check", x => Inside(x, InstallPage));
        await AuditAsync("install, before it is added", this, InstallPage);
        InstallPage.Reset();

        ShowStorePage();
        await Task.Delay(200);
        await AuditAsync("store, first visit", this, StorePage);
        var offered = Enumerable.Range(1, 70).Select(i => new StoreApp("org.example.store" + i, "אפליקציה " + i, "תיאור קצר של האפליקציה.", "מפתח לדוגמה", StoreGroup.Tools, "Apache-2.0", "", "1." + i, i,
            5_000_000, "/x.apk", new string('0', 64), new string('a', 64), 24, 35, true, "2026-12-01", null, null, [])).ToList();
        StorePage.Bind(new StoreCatalog(1, "", DateTimeOffset.UtcNow, offered), [samples[0] with { Identity = offered[1].Identity with { VersionCode = 1 } }], CompatList.Parse(
            "{\"schema\":\"androdos-compat/1\",\"updated\":\"2026-12-21\",\"entries\":[" + string.Join(",", offered.Take(65).Select(x =>
            $"{{\"package\":\"{x.Package}\",\"versionCode\":{{\"min\":{x.VersionCode},\"max\":{x.VersionCode}}},\"signerSha256\":\"{x.Signer}\",\"status\":\"works\",\"source\":\"ci\",\"updated\":\"2026-12-21\"}}")) + "]}"));
        StorePage.ShowStatus("לא הצלחנו להגיע ל־F-Droid. מוצגת הרשימה הקודמת.");
        ShowDownload("מוריד את אפליקציה 3… 24% מתוך 14 MB", 0.24, canCancel: true);
        StorePage.SetJob(offered[2].Package, "מוריד… 24%");
        await AuditAsync("store", this, StorePage);
        await AuditAsync("status bar", this, (UIElement)DownloadPanel.Parent, isPage: false);
        for (var part = 0.25; part <= 0.5; part += 0.01) ShowDownload($"מוריד את אפליקציה 3… {part:P0} מתוך 14 MB", part, canCancel: true);
        await SettleAsync();
        DownloadCancelButton.Focus();
        StorePage.SetJob(offered[2].Package, null);
        EndDownload("ההורדה של אפליקציה 3 בוטלה.");
        await ExpectFocusAsync("after a download was cancelled", x => Inside(x, MainPane));
        StorePage.ShowStatus(null);
        Named<Button>(StorePage, "MoreButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("after more apps are shown", x => Inside(x, StorePage) && x is FrameworkElement { DataContext: StoreCard card } && card.Package != offered[0].Package);

        ShowSettingsPage();
        await ExpectFocusAsync("settings", x => Inside(x, SettingsPage));
        ShowUpdateOffer(new UpdateOffer("9.9.9-beta.1", "2026-12-22", "דוגמה לבדיקה:\n• שיפור ראשון", "AndroDos-Setup-9.9.9-beta.1-x64.exe", 193_000_000, new string('0', 64)));
        SettingsPage.ShowEngineError("התיקייה שנבחרה אינה חבילת מנוע שלמה.");
        SettingsPage.ShowUpdateStatus("זו הגרסה העדכנית ביותר.");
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
        await AuditDialogAsync("an error", Named<Button>(SettingsPage, "CheckUpdatesButton"), () => AppMessageDialog.ShowError(this, "העדכון לא הותקן", "ההורדה נקטעה. אפשר לנסות שוב.", "HTTP 503"),
            async dialog => { foreach (var x in AccessibilityAudit.Within<Expander>(dialog)) x.IsExpanded = true; await SettleAsync(); }, starts: x => x is Button { IsDefault: true });
        await AuditDialogAsync("a question", Named<Button>(SettingsPage, "CheckUpdatesButton"), () => AppMessageDialog.Confirm(this, "להתקין?", "גרסה 1.2, מ־F-Droid.", "התקן", "ביטול"), starts: x => x is Button { IsDefault: true });
        SettingsPage.ShowUpdateStatus("בודק אם יש גרסה חדשה…");
        await SettleAsync();

        // The smallest window (760x560), as on a screen at 200%.
        (Width, Height) = (MinWidth, MinHeight);
        await AuditAsync("settings in the smallest window", this, SettingsPage);
        ShowAppsPage();
        await AuditAsync("library in the smallest window", this, AppsPage);

        // The largest text of Windows ("Text size" 225%), as far as a screen of 1366x768 leaves room for it.
        (Width, Height) = (1180, 760);
        WindowFit.Shown = 2.25;
        WindowFit.Apply(this, 2.25, new Size(1366, 768));
        await AuditAsync("library with large text", this, AppsPage);
        ShowSettingsPage();
        await AuditAsync("settings with large text", this, SettingsPage);
        await AuditDialogAsync("problem report with large text", NavReport, () => OpenReportDialog(samples[0]));
        await AuditDialogAsync("a deletion with large text", NavReport, () => AppMessageDialog.ConfirmDestructive(this, "הסרת \"ראשונה\"", string.Join(' ', Enumerable.Repeat("להסיר את האפליקציה ולמחוק את הנתונים שלה?", 12)), "כן, הסר ומחק"));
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
        AppsPage.ClearWorksPrompt();
        await AuditMenuAsync("the mark menu", On<Button>(samples[0], "AppMarkButton"));
        await AuditMenuAsync("the menu of an app", On<Button>(samples[0], "AppMoreButton"));
        AppsPage.FocusSearchBox();
        Named<TextBox>(AppsPage, "SearchBox").Text = "אין כזו";
        await AuditAsync("library, nothing found", this, AppsPage);
        Named<Button>(AppsPage, "ClearFiltersButton").Focus();
        AccessibilityAudit.Press(Key.Enter);
        await ExpectFocusAsync("after clearing the search", x => Inside(x, AppsPage));
    }
}
