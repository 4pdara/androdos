using System.IO;
using System.Net.Http;
using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;
using AndroDos.Desktop.Views;

namespace AndroDos.Desktop;

/// <summary>The store (AndroDos.Core Store.cs, docs/STORE.md). Nothing is requested before the user opened it once;
/// then the list is refreshed at most once a day, when they enter it.</summary>
public partial class MainWindow
{
    private StoreService? store;
    private StoreCatalog? storeCatalog;
    private bool storeBusy;
    private readonly Queue<StoreCard> storeQueue = new();
    private CancellationTokenSource? storeDownload;
    private CancellationTokenSource storeIcons = new();
    private StoreService Store => store ??= new StoreService(library.Paths);

    /// <summary>Whether the engine runs apps with ARM code only; without a usable engine they are not offered.</summary>
    private bool TranslatesArm()
    {
        try { return InstallPage.EngineRunsArm64(); }
        catch (Exception e) when (e is IOException or InvalidDataException or InvalidOperationException or UnauthorizedAccessException or ArgumentException) { return false; }
    }

    private readonly Dictionary<string, System.Windows.Media.ImageSource> storeIconsOfApps = new(StringComparer.Ordinal);
    private bool storeCatalogAsked;

    /// <summary>The store's kept icon for an app whose own file has none that can be shown. The kept catalog is read once,
    /// in the background, and the library is shown again when it is there; nothing is requested.</summary>
    private System.Windows.Media.ImageSource? StoreIconOf(ManagedApp app)
    {
        if (storeIconsOfApps.TryGetValue(app.Sha256, out var known)) return known;
        if (storeCatalog is { } catalog)
            return Store.KeptIcon(catalog, app.Identity) is { } file && StoreView.LoadIcon(file) is { } icon ? storeIconsOfApps[app.Sha256] = icon : null;
        if (!storeCatalogAsked && !smokeRun)
        {
            storeCatalogAsked = true;
            _ = ReadKeptCatalogAsync();
        }
        return null;
    }

    private async Task ReadKeptCatalogAsync()
    {
        storeCatalog ??= await Task.Run(Store.Load);
        if (storeCatalog is not null && !busy) RefreshAll();
    }

    private void WireStore()
    {
        iconLoader.Otherwise = StoreIconOf;
        StorePage.RefreshRequested += async () => await RefreshStoreAsync(force: true);
        StorePage.ActionRequested += async card => await StoreActionAsync(card);
        StorePage.IconsWanted += cards => _ = LoadStoreIconsAsync(cards);
    }

    private void CancelDownload_Click(object sender, RoutedEventArgs e) => storeDownload?.Cancel();

    /// <summary>The store's download in the status bar, under every screen.</summary>
    private void ShowDownload(string text, double part, bool canCancel = false)
    {
        // Another message (an app that closed) still shows next to it.
        if (DownloadPanel.Visibility != Visibility.Visible) StatusText.Text = "";
        DownloadPanel.Visibility = Visibility.Visible;
        Announcer.Progress(DownloadText, text, part);
        DownloadBar.Value = part;
        DownloadCancelButton.Visibility = canCancel ? Visibility.Visible : Visibility.Collapsed;
        StorePage.SetBusy(true);
    }

    private void EndDownload(string? message)
    {
        DownloadPanel.Visibility = Visibility.Collapsed;
        Announcer.EndProgress(DownloadText);
        StorePage.SetBusy(false);
        if (!string.IsNullOrEmpty(message)) StatusText.Text = message;
        else if (StatusText.Text.Length == 0) StatusText.Text = "מוכן";
    }

    /// <summary>The download is inside the window's visible area.</summary>
    private bool DownloadInSight => DownloadBar.IsVisible && DownloadCancelButton.IsVisible && DownloadPanel.ActualHeight > 0
        && DownloadPanel.TransformToAncestor(this).TransformBounds(new Rect(DownloadPanel.RenderSize)) is var area && area.Top >= 0 && area.Bottom <= ActualHeight;

    private async void ShowStorePage()
    {
        NavStore.IsChecked = true;
        ShowPage(StorePage);
        storeCatalog ??= await Task.Run(Store.Load);
        StorePage.Bind(storeCatalog, library.Apps, compatList, TranslatesArm());
        if (storeCatalog is not null) await RefreshStoreAsync(force: false);
    }

    private async Task RefreshStoreAsync(bool force)
    {
        if (storeBusy || smokeRun) return;
        if (!force && storeCatalog is { } kept && DateTimeOffset.UtcNow - kept.Fetched < StoreService.Interval) return;
        storeBusy = true;
        string? message = null;
        try
        {
            StorePage.ShowStatus(null);
            ShowDownload("מביא את רשימת האפליקציות מ־F-Droid…", 0);
            storeCatalog = await Store.RefreshAsync(DateTimeOffset.UtcNow, force,
                new Progress<double>(part => { if (storeBusy) ShowDownload(part < 1 ? $"מביא את רשימת האפליקציות מ־F-Droid… {part:P0}" : "בודק ומסדר את הרשימה…", part); }));
        }
        catch (Exception e) when (IsStoreFailure(e))
        {
            message = (e is InvalidDataException ? "הרשימה שהתקבלה לא תואמת לחתימה של F-Droid, ולכן לא נעשה בה שימוש." : "לא הצלחנו להגיע ל־F-Droid. בדוק את החיבור לאינטרנט ונסה שוב.")
                + (storeCatalog is null ? "" : " מוצגת הרשימה הקודמת.");
        }
        finally
        {
            storeBusy = false;
            EndDownload(null);
            StorePage.ShowStatus(message);
            StorePage.Bind(storeCatalog, library.Apps, compatList, TranslatesArm());
        }
        await InstallQueuedAsync();
    }

    private async Task StoreActionAsync(StoreCard card)
    {
        if (card is { Action: StoreAction.Open, Installed: { } installed }) { await LaunchAppAsync(installed); return; }
        var app = card.App;
        if (StorePage.JobOf(app.Package) is not null) return;
        var update = card.Action == StoreAction.Update;
        var lines = new List<string> { $"גרסה {app.Version}, {FormatHelper.FormatBytes(app.Bytes)}, מ־F-Droid. רישיון: {(app.License.Length > 0 ? app.License : "לא צוין")}." };
        if (app.Internet) lines.Add("האפליקציה מבקשת גישה לאינטרנט.");
        lines.AddRange(app.Notes.Select(StoreNotes.Explain).OfType<string>().Select(x => "F-Droid מציין: " + x));
        if (card.PillKind == Models.StatusPillKind.NotTested) lines.Add("האפליקציה עוד לא נבדקה ב־AndroDos, וייתכן שלא תעבוד.");
        if (app.Translated) lines.Add(FormatHelper.TranslatedNote);
        if (storeBusy) lines.Add("הורדה אחרת כבר פעילה. האפליקציה תיכנס לתור ותותקן אחריה.");
        if (!AppMessageDialog.Confirm(this, (update ? "לעדכן את " : "להתקין את ") + app.Name + "?", string.Join("\n", lines), update ? "עדכן" : "התקן", "ביטול")) return;
        storeQueue.Enqueue(card);
        StorePage.SetJob(app.Package, "ממתין בתור");
        await InstallQueuedAsync();
    }

    /// <summary>One app after the other; each app's own button and the status bar show how far it is.</summary>
    private async Task InstallQueuedAsync()
    {
        while (!storeBusy && storeQueue.TryDequeue(out var card)) await InstallFromStoreAsync(card);
    }

    private async Task InstallFromStoreAsync(StoreCard card)
    {
        var app = card.App;
        var update = card.Action == StoreAction.Update;
        storeBusy = true;
        // The last report can arrive after the download ended: it must not undo the next step's text.
        var downloading = true;
        string? file = null, message = null;
        (string Text, string Detail)? failure = null;
        using var download = storeDownload = new CancellationTokenSource();
        void Show(double part)
        {
            if (!storeBusy || download.IsCancellationRequested) return;
            var waiting = storeQueue.Count switch { 0 => "", 1 => " (עוד אחת ממתינה בתור)", var n => $" (עוד {n} ממתינות בתור)" };
            ShowDownload($"מוריד את {app.Name}… {part:P0} מתוך {FormatHelper.FormatBytes(app.Bytes)}{waiting}", part, canCancel: true);
            StorePage.SetJob(app.Package, $"מוריד… {part:P0}");
        }
        try
        {
            Show(0);
            file = await Store.DownloadAsync(app, new Progress<double>(part => { if (downloading) Show(part); }), download.Token);
            downloading = false;
            ShowDownload($"בודק ומתקין את {app.Name}…", 1);
            StorePage.SetJob(app.Package, "מתקין…");
            var added = await library.ImportAsync(file, EngineKind.AndroDos, card.Installed?.DisplayName ?? app.Name);
            message = $"{added.DisplayName} {(update ? "עודכנה" : "הותקנה")}. היא נמצאת במסך \"אפליקציות\".";
        }
        catch (OperationCanceledException) when (download.IsCancellationRequested) { message = $"ההורדה של {app.Name} בוטלה."; }
        catch (Exception e) when (IsStoreFailure(e) || e is InvalidOperationException)
        {
            failure = (e switch
            {
                InvalidOperationException => "מנוע ההרצה עוד לא מוגדר. אפשר להגדיר אותו בהגדרות.",
                InvalidDataException => "הקובץ לא עבר את הבדיקה, ולכן לא הותקן.",
                HttpRequestException { StatusCode: >= System.Net.HttpStatusCode.InternalServerError } => "השרת של F-Droid לא זמין כרגע. נסה שוב בעוד כמה דקות.",
                _ => "ההורדה נכשלה. בדוק את החיבור לאינטרנט ואת המקום הפנוי בדיסק, ונסה שוב.",
            }, e.Message);
        }
        finally
        {
            storeDownload = null;
            downloading = false;
            storeBusy = failure is not null;
            if (file is not null) try { File.Delete(file); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            StorePage.SetJob(app.Package, null);
            RefreshAll();
            EndDownload(message);
            StorePage.Bind(storeCatalog, library.Apps, compatList, TranslatesArm());
        }
        // Still busy while the message is open: the next app starts after it.
        if (failure is { } f) AppMessageDialog.ShowError(this, $"{app.Name}: {(update ? "העדכון לא הותקן" : "האפליקציה לא הותקנה")}", f.Text, f.Detail);
        storeBusy = false;
    }

    private async Task LoadStoreIconsAsync(IReadOnlyList<StoreCard> cards)
    {
        storeIcons.Cancel();
        storeIcons = new();
        if (smokeRun) return;
        var token = storeIcons.Token;
        try
        {
            await Parallel.ForEachAsync(cards, new ParallelOptions { MaxDegreeOfParallelism = 4, CancellationToken = token }, async (card, cancel) =>
            {
                if (await Store.IconAsync(card.App, cancel) is { } path && StoreView.LoadIcon(path) is { } image)
                    await Dispatcher.InvokeAsync(() => card.Icon = image);
            });
        }
        catch (OperationCanceledException) { }
    }

    private static bool IsStoreFailure(Exception e) => e is HttpRequestException or IOException or InvalidDataException or OperationCanceledException or UnauthorizedAccessException;
}

/// <summary>F-Droid's anti-features, in Hebrew (f-droid.org/docs/Anti-Features).</summary>
public static class StoreNotes
{
    public static string? Explain(string name) => name switch
    {
        "Ads" => "יש בה פרסומות.",
        "Tracking" => "היא עוקבת אחרי הפעילות שלך או מדווחת עליה.",
        "NonFreeNet" => "היא תלויה בשירות רשת לא חופשי.",
        "TetheredNet" => "היא תלויה בשרת מסוים שאי אפשר להחליף.",
        "NonFreeAdd" => "היא מציעה תוספות לא חופשיות.",
        "NonFreeDep" => "היא צריכה אפליקציה לא חופשית אחרת.",
        "NonFreeAssets" => "חלק מהתוכן שלה לא חופשי.",
        "NoSourceSince" => "קוד המקור שלה כבר לא מתפרסם.",
        "KnownVuln" => "ידועה בה פרצת אבטחה.",
        "NSFW" => "יש בה תוכן שלא מתאים לכולם.",
        "UpstreamNonFree" => "המקור שלה כולל חלקים לא חופשיים.",
        "DisabledAlgorithm" => "היא חתומה בשיטה ישנה.",
        _ => null,
    };
}
