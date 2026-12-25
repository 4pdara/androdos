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
/// then the list is refreshed at most once a day, when they enter it or by itself (MainWindow.StoreUpdates.cs).</summary>
public partial class MainWindow
{
    private StoreService? store;
    private StoreCatalog? storeCatalog;
    private bool storeBusy;
    private readonly Queue<StoreCard> storeQueue = new();
    private CancellationTokenSource? storeDownload;
    private CancellationTokenSource storeIcons = new();
    private StoreService Store => store ??= new StoreService(library.Paths);

    /// <summary>The ARM code the engine runs in apps that have no other; without a usable engine they are not offered.</summary>
    private ArmCode TranslatesArm()
    {
        try { return InstallPage.EngineTranslates(); }
        catch (Exception e) when (e is IOException or InvalidDataException or InvalidOperationException or UnauthorizedAccessException or ArgumentException) { return ArmCode.None; }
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
        if (storeCatalog is not null) ShowAppUpdates();
    }

    private void WireStore()
    {
        iconLoader.Otherwise = StoreIconOf;
        StorePage.RefreshRequested += async () => await RefreshStoreAsync(force: true);
        StorePage.ActionRequested += async card => await StoreActionAsync(card);
        StorePage.UpdateAllRequested += async () => await UpdateAllAppsAsync();
        AppsPage.UpdateRequested += async app => await UpdateAppAsync(app);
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
        else if (StatusText.Text.Length == 0) StatusText.Text = Strings.Ready;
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

    private static string AllSources => string.Join(", ", StoreSource.All.Select(x => x.Name));

    private async Task RefreshStoreAsync(bool force)
    {
        if (storeBusy || smokeRun) return;
        if (!force && storeCatalog is { Missing.Count: 0 } kept && DateTimeOffset.UtcNow - kept.Fetched < StoreService.Interval) return;
        storeBusy = true;
        string? message = null;
        try
        {
            StorePage.ShowStatus(null);
            ShowDownload(Strings.StoreFetching, 0);
            storeCatalog = await Store.RefreshAsync(DateTimeOffset.UtcNow, force,
                new Progress<double>(part => { if (storeBusy) ShowDownload(part < 1 ? Strings.StoreFetchingPart(UiFormat.Percent(part)) : Strings.StoreSorting, part); }));
            // The other sources' apps are there: one line says which source is missing or old.
            if (storeCatalog.Failed is [var (source, error), ..])
            {
                message = error is InvalidDataException ? Strings.StoreBadSignature(source.Name) : Strings.StoreNoConnection(source.Name);
                message = storeCatalog.Missing.Contains(source) ? Strings.StoreErrorOthers(message) : Strings.StoreErrorOldList(message);
            }
        }
        catch (Exception e) when (IsStoreFailure(e))
        {
            message = e is InvalidDataException ? Strings.StoreBadSignature(AllSources) : Strings.StoreNoConnection(AllSources);
            if (storeCatalog is not null) message = Strings.StoreErrorOldList(message);
        }
        finally
        {
            storeBusy = false;
            EndDownload(null);
            StorePage.ShowStatus(message);
            StorePage.Bind(storeCatalog, library.Apps, compatList, TranslatesArm());
            ShowAppUpdates();
        }
        await InstallQueuedAsync();
    }

    private async Task StoreActionAsync(StoreCard card)
    {
        if (card is { Action: StoreAction.Open, Installed: { } installed }) { await LaunchAppAsync(installed); return; }
        var app = card.App;
        if (StorePage.JobOf(app.Package) is not null) return;
        var update = card.Action == StoreAction.Update;
        var lines = new List<string> { Strings.StoreAppLine(card.SourceName, app.Version, FormatHelper.FormatBytes(app.Bytes), app.License) };
        if (app.Internet) lines.Add(Strings.StoreAsksInternet);
        lines.AddRange(app.Notes.Select(StoreNotes.Explain).OfType<string>().Select(x => Strings.StoreSourceNotes(card.SourceName, x)));
        if (card.PillKind == Models.StatusPillKind.NotTested) lines.Add(Strings.StoreNotTested);
        if (app.Translated) lines.Add(FormatHelper.TranslatedNote);
        if (storeBusy) lines.Add(Strings.StoreWillWait);
        if (!AppMessageDialog.Confirm(this, update ? Strings.StoreUpdateTitle(app.ShownName) : Strings.StoreInstallTitle(app.ShownName), string.Join("\n", lines), update ? Strings.Update : Strings.Install, Strings.Cancel)) return;
        storeQueue.Enqueue(card);
        StorePage.SetJob(app.Package, Strings.StoreWaiting);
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
            ShowDownload(Strings.StoreDownloading(app.ShownName, UiFormat.Percent(part), FormatHelper.FormatBytes(app.Bytes), storeQueue.Count), part, canCancel: true);
            StorePage.SetJob(app.Package, Strings.StoreDownloadingShort(UiFormat.Percent(part)));
        }
        try
        {
            Show(0);
            file = await Store.DownloadAsync(app, new Progress<double>(part => { if (downloading) Show(part); }), download.Token);
            downloading = false;
            ShowDownload(Strings.StoreInstalling(app.ShownName), 1);
            StorePage.SetJob(app.Package, Strings.StoreInstallingShort);
            var added = await library.ImportAsync(file, EngineKind.AndroDos, card.Installed?.DisplayName ?? app.ShownName);
            await EndBackgroundRunAsync(added);  // of the version before this one
            message = update ? Strings.StoreUpdated(added.DisplayName) : Strings.StoreInstalled(added.DisplayName);
        }
        catch (OperationCanceledException) when (download.IsCancellationRequested) { message = Strings.StoreCancelled(app.ShownName); }
        catch (Exception e) when (IsStoreFailure(e) || e is InvalidOperationException)
        {
            failure = (e switch
            {
                InvalidOperationException => Strings.StoreNoEngine,
                InvalidDataException => Strings.StoreFileFailed,
                HttpRequestException { StatusCode: >= System.Net.HttpStatusCode.InternalServerError } => Strings.StoreServerDown(card.SourceName),
                _ => Strings.DownloadFailed,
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
        if (failure is { } f) AppMessageDialog.ShowError(this, update ? Strings.StoreNotUpdated(app.ShownName) : Strings.StoreNotInstalled(app.ShownName), f.Text, f.Detail);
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

/// <summary>The anti-features of F-Droid (f-droid.org/docs/Anti-Features) and of IzzyOnDroid, in the user's language.</summary>
public static class StoreNotes
{
    public static string? Explain(string name) => name switch
    {
        "Ads" => Strings.AntiAds,
        "Tracking" => Strings.AntiTracking,
        "NonFreeNet" => Strings.AntiNonFreeNet,
        "TetheredNet" => Strings.AntiTetheredNet,
        "NonFreeAdd" => Strings.AntiNonFreeAdd,
        "NonFreeDep" => Strings.AntiNonFreeDep,
        "NonFreeAssets" => Strings.AntiNonFreeAssets,
        "SourceArchived" => Strings.AntiSourceArchived,
        "NonFreeComp" => Strings.AntiNonFreeComp,
        "ApplicationDebuggable" => Strings.AntiDebuggable,
        "NoSourceSince" => Strings.AntiNoSource,
        "KnownVuln" => Strings.AntiVulnerability,
        "NSFW" => Strings.AntiNsfw,
        "UpstreamNonFree" => Strings.AntiUpstreamNonFree,
        "DisabledAlgorithm" => Strings.AntiOldSignature,
        _ => null,
    };
}
