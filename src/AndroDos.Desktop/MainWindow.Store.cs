using System.IO;
using System.Net.Http;
using System.Windows;
using AndroDos.Core;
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
    private CancellationTokenSource storeIcons = new();
    private StoreService Store => store ??= new StoreService(library.Paths);

    private void WireStore()
    {
        StorePage.RefreshRequested += async () => await RefreshStoreAsync(force: true);
        StorePage.ActionRequested += async card => await StoreActionAsync(card);
        StorePage.IconsWanted += cards => _ = LoadStoreIconsAsync(cards);
    }

    private async void ShowStorePage()
    {
        NavStore.IsChecked = true;
        ShowPage(StorePage);
        storeCatalog ??= await Task.Run(Store.Load);
        StorePage.Bind(storeCatalog, library.Apps, compatList);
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
            StorePage.ShowProgress("מביא את רשימת האפליקציות מ־F-Droid…", 0);
            storeCatalog = await Store.RefreshAsync(DateTimeOffset.UtcNow, force,
                new Progress<double>(part => { if (storeBusy) StorePage.ShowProgress(part < 1 ? $"מביא את רשימת האפליקציות מ־F-Droid… {part:P0}" : "בודק ומסדר את הרשימה…", part); }));
        }
        catch (Exception e) when (IsStoreFailure(e))
        {
            message = (e is InvalidDataException ? "הרשימה שהתקבלה לא תואמת לחתימה של F-Droid, ולכן לא נעשה בה שימוש." : "לא הצלחנו להגיע ל־F-Droid. בדוק את החיבור לאינטרנט ונסה שוב.")
                + (storeCatalog is null ? "" : " מוצגת הרשימה הקודמת.");
        }
        finally
        {
            storeBusy = false;
            StorePage.EndProgress(message);
            StorePage.Bind(storeCatalog, library.Apps, compatList);
        }
    }

    private async Task StoreActionAsync(StoreCard card)
    {
        if (card is { Action: StoreAction.Open, Installed: { } installed }) { await LaunchAppAsync(installed); return; }
        if (storeBusy) return;
        var app = card.App;
        var update = card.Action == StoreAction.Update;
        var lines = new List<string> { $"גרסה {app.Version}, {FormatHelper.FormatBytes(app.Bytes)}, מ־F-Droid. רישיון: {(app.License.Length > 0 ? app.License : "לא צוין")}." };
        if (app.Internet) lines.Add("האפליקציה מבקשת גישה לאינטרנט.");
        lines.AddRange(app.Notes.Select(StoreNotes.Explain).OfType<string>().Select(x => "F-Droid מציין: " + x));
        if (card.PillKind == Models.StatusPillKind.NotTested) lines.Add("האפליקציה עוד לא נבדקה ב־AndroDos, וייתכן שלא תעבוד.");
        if (!AppMessageDialog.Confirm(this, (update ? "לעדכן את " : "להתקין את ") + app.Name + "?", string.Join("\n", lines), update ? "עדכן" : "התקן", "ביטול")) return;
        storeBusy = true;
        string? file = null;
        try
        {
            StorePage.ShowProgress($"מוריד את {app.Name}…", 0);
            file = await Store.DownloadAsync(app, new Progress<double>(part => { if (storeBusy) StorePage.ShowProgress($"מוריד את {app.Name}… {part:P0}", part); }));
            StorePage.ShowProgress($"בודק ומתקין את {app.Name}…", 1);
            var added = await library.ImportAsync(file, EngineKind.AndroDos, card.Installed?.DisplayName ?? app.Name);
            storeBusy = false;
            RefreshAll();
            StorePage.EndProgress($"{added.DisplayName} {(update ? "עודכנה" : "הותקנה")}. היא נמצאת במסך \"אפליקציות\".");
        }
        catch (Exception e) when (IsStoreFailure(e) || e is InvalidOperationException)
        {
            storeBusy = false;
            StorePage.EndProgress();
            AppMessageDialog.ShowError(this, update ? "העדכון לא הותקן" : "האפליקציה לא הותקנה", e switch
            {
                InvalidOperationException => "מנוע ההרצה עוד לא מוגדר. אפשר להגדיר אותו בהגדרות.",
                InvalidDataException => "הקובץ לא עבר את הבדיקה, ולכן לא הותקן.",
                _ => "ההורדה נכשלה. בדוק את החיבור לאינטרנט ואת המקום הפנוי בדיסק, ונסה שוב.",
            }, e.Message);
        }
        finally
        {
            storeBusy = false;
            if (file is not null) try { File.Delete(file); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            StorePage.Bind(storeCatalog, library.Apps, compatList);
        }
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
