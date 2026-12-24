using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Automation;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;
using AndroDos.Desktop.Views;

namespace AndroDos.Desktop;

/// <summary>Updates of installed apps, told outside the store too: a number beside "Store" and a mark on the app.
/// The store's lists are fetched by themselves once a day only for someone who opened the store before, and not when the
/// user turned automatic updates off or Windows says that the connection is metered. What is compared stays on this
/// computer; an update is downloaded and installed only on the user's click.</summary>
public partial class MainWindow
{
    private static readonly TimeSpan AppUpdatesRetry = TimeSpan.FromHours(4);
    private IReadOnlyDictionary<string, StoreApp> appUpdates = new Dictionary<string, StoreApp>();
    private DateTimeOffset appUpdatesTried = DateTimeOffset.MinValue;

    /// <summary>The updates of the installed apps in the kept lists, by the app's id, and their number beside "Store".</summary>
    private void CountAppUpdates()
    {
        appUpdates = storeCatalog is null ? new Dictionary<string, StoreApp>()
            : StoreService.Updates(storeCatalog, library.Apps, TranslatesArm()).ToDictionary(x => x.Installed.Id, x => x.Offered, StringComparer.Ordinal);
        StoreUpdatesBadge.Visibility = appUpdates.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        StoreUpdatesCount.Text = appUpdates.Count.ToString(System.Globalization.CultureInfo.CurrentCulture);
        AutomationProperties.SetName(NavStore, appUpdates.Count > 0 ? Strings.NavStoreWithUpdates(appUpdates.Count) : Strings.NavStore);
    }

    /// <summary>After the lists changed. While something else is being done the library is drawn again at its end.</summary>
    private void ShowAppUpdates()
    {
        if (busy) CountAppUpdates(); else RefreshAll();
    }

    /// <summary>In the background; a failure is silent and tried again some hours later.</summary>
    private async Task LookForAppUpdatesAsync()
    {
        if (smokeRun || storeBusy || !prefs.FirstRunCompleted) return;
        // No kept list: the store was never opened, and nothing is requested.
        if (storeCatalog is null)
        {
            storeCatalogAsked = true;
            await ReadKeptCatalogAsync();
        }
        var now = DateTimeOffset.UtcNow;
        if (!prefs.AutoUpdatesEnabled || storeBusy || storeCatalog is not { } kept || now - appUpdatesTried < AppUpdatesRetry && now >= appUpdatesTried
            || kept.Missing.Count == 0 && now >= kept.Fetched && now - kept.Fetched < StoreService.Interval || Metered()) return;
        appUpdatesTried = now;
        storeBusy = true;
        StorePage.SetBusy(true);
        var before = appUpdates.Values.Select(x => (x.Package, x.VersionCode)).ToHashSet();
        try { storeCatalog = await Store.RefreshAsync(now); }
        catch (Exception e) when (IsStoreFailure(e)) { }
        finally
        {
            storeBusy = false;
            StorePage.SetBusy(false);
        }
        if (StorePage.IsVisible) StorePage.Bind(storeCatalog, library.Apps, compatList, TranslatesArm());
        ShowAppUpdates();
        if (appUpdates.Values.Any(x => !before.Contains((x.Package, x.VersionCode))) && !DownloadPanel.IsVisible) StatusText.Text = Strings.AppUpdatesFound(appUpdates.Count);
        await InstallQueuedAsync();
    }

    /// <summary>From the app's own menu: the same question and the same queue as in the store.</summary>
    private async Task UpdateAppAsync(ManagedApp app)
    {
        if (appUpdates.TryGetValue(app.Id, out var offered)) await StoreActionAsync(StoreCard.Of(offered, app, compatList));
    }

    private async Task UpdateAllAppsAsync()
    {
        const int Named = 12;
        var updates = StoreService.Updates(storeCatalog, library.Apps, TranslatesArm()).Where(x => StorePage.JobOf(x.Offered.Package) is null)
            .OrderBy(x => x.Offered.ShownName, StringComparer.CurrentCultureIgnoreCase).ToList();
        if (updates.Count == 0) return;
        var lines = updates.Take(Named).Select(x => Strings.StoreUpdateLine(x.Offered.ShownName, x.Installed.Identity.VersionName, x.Offered.Version)).ToList();
        if (updates.Count > Named) lines.Add(Strings.UpdateAllMore(updates.Count - Named));
        // What the store says about an app before it is installed is said here too.
        lines.AddRange(updates.SelectMany(x => x.Offered.Notes.Select(StoreNotes.Explain).OfType<string>().Select(note => $"{x.Offered.ShownName}: {Strings.StoreSourceNotes(StoreSource.Of(x.Offered).Name, note)}")));
        lines.Add(Strings.UpdateAllSize(FormatHelper.FormatBytes(updates.Sum(x => x.Offered.Bytes))));
        if (!AppMessageDialog.Confirm(this, Strings.UpdateAllTitle(updates.Count), string.Join("\n", lines), Strings.UpdateAll, Strings.Cancel)) return;
        foreach (var (installed, offered) in updates.Where(x => StorePage.JobOf(x.Offered.Package) is null))
        {
            storeQueue.Enqueue(StoreCard.Of(offered, installed, compatList));
            StorePage.SetJob(offered.Package, Strings.StoreWaiting);
        }
        await InstallQueuedAsync();
    }

    /// <summary>Windows says that this connection costs by use, or is close to its limit: the lists (about 40 MB) wait
    /// until the user enters the store. An answer that cannot be read counts as no.</summary>
    private static bool Metered()
    {
        try
        {
            if (Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("DCB00C01-570F-4A9B-8D69-199FDBA5723B"))!) is not INetworkCostManager manager) return false;
            manager.GetCost(out var cost, IntPtr.Zero);
            return (cost & 0xFFFF) is not (0 or 1);  // NLM_CONNECTION_COST_UNKNOWN, _UNRESTRICTED
        }
        catch (Exception e) when (e is COMException or InvalidCastException or NotSupportedException) { return false; }
    }

    [ComImport, Guid("DCB00008-570F-4A9B-8D69-199FDBA5723B"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface INetworkCostManager
    {
        void GetCost(out uint cost, IntPtr destination);
    }
}
