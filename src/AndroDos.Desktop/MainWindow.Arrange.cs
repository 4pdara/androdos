using System.IO;
using AndroDos.Core;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>The order of the installed apps and the way they are shown: kept in desktop-ui.json, with what the order needs
/// (when each app was last opened, and how much it takes on the disk).</summary>
public partial class MainWindow
{
    /// <summary>The size of each app that was counted, with the APK it was counted for.</summary>
    private readonly Dictionary<string, (string Sha256, long? Bytes)> appSizes = new(StringComparer.Ordinal);
    /// <summary>Apps whose data may have changed since. The size known until then stays until the new one is there.</summary>
    private readonly HashSet<string> staleSizes = new(StringComparer.Ordinal);
    private bool measuringSizes;

    private void WireArrangement()
    {
        AppsPage.SetArrangement(prefs.AppSort, prefs.AppsLook);
        AppsPage.SortChanged += sort =>
        {
            prefs.AppSort = sort;
            prefsStore.Save(prefs);
            StatusText.Text = AppSortText.Changed(sort);
            MeasureSizes();
        };
        AppsPage.LookChanged += look =>
        {
            prefs.AppsLook = look;
            prefsStore.Save(prefs);
            StatusText.Text = look == AppsLook.Icons ? Strings.LookIconsShown : Strings.LookCardsShown;
        };
    }

    private PerAppPreferences PreferencesOf(ManagedApp app)
    {
        if (!prefs.AppSettings.TryGetValue(app.Id, out var entry)) prefs.AppSettings[app.Id] = entry = new PerAppPreferences();
        return entry;
    }

    /// <summary>Counts the sizes that are missing or old, in the background, and only while the list is ordered by size:
    /// the list is on the screen meanwhile, and moves when they are there.</summary>
    private async void MeasureSizes()
    {
        if (measuringSizes) return;
        measuringSizes = true;
        try
        {
            while (prefs.AppSort.Key == AppSortKey.Size)
            {
                var wanted = library.Apps.Where(x => staleSizes.Contains(x.Id) || !appSizes.TryGetValue(x.Id, out var known) || known.Sha256 != x.Sha256).ToList();
                if (wanted.Count == 0) break;
                foreach (var app in wanted) staleSizes.Remove(app.Id);
                foreach (var (app, bytes) in await Task.Run(() => wanted.Select(x => (x, AppSizes.Total(library.Paths, x))).ToList())) appSizes[app.Id] = (app.Sha256, bytes);
                AppsPage.SetSizes(appSizes.ToDictionary(x => x.Key, x => x.Value.Bytes));
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or System.Text.Json.JsonException) { /* unknown sizes are last */ }
        finally { measuringSizes = false; }
    }

    /// <summary>Once: when each app was last opened, from the logs of the versions that did not keep it.</summary>
    private async Task TakeLastUseFromLogsAsync()
    {
        if (prefs.LastUseTakenFromLogs) return;
        try
        {
            var used = await Task.Run(() => AppUse.FromLogs(library.Paths));
            foreach (var app in library.Apps)
                if (used.TryGetValue(app.Id, out var time) && !(PreferencesOf(app).LastUsed > time)) PreferencesOf(app).LastUsed = time;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException or System.Text.Json.JsonException) { return; }
        prefs.LastUseTakenFromLogs = true;
        prefsStore.Save(prefs);
        if (prefs.AppSort.Key == AppSortKey.LastUsed && !busy) RefreshAll();
    }

    /// <summary>What the smoke run saw of the order and the icon grid (nothing is kept).</summary>
    private sealed record ArrangementShown(string SortName, int Icons, bool IconRendered, bool SortNoteShown, bool BackToCards);

    private async Task<ArrangementShown> CaptureArrangementAsync(string smokeOutput)
    {
        var name = AppsPage.SortName;
        var first = library.Apps.Count > 0 ? library.Apps[0].Id : null;
        AppsPage.SetArrangement(AppSort.Of(AppSortKey.Installed), AppsLook.Cards);
        await Task.Delay(150);
        var note = first is null || AccessibilityAudit.Within<System.Windows.Controls.TextBlock>(AppsPage.CardFor(first)!).Any(x => x.IsVisible && x.Text.Contains(Strings.InstalledOn("").Trim(), StringComparison.Ordinal));
        Capture(smokeOutput + ".sorted.png");
        AppsPage.SetArrangement(default, AppsLook.Icons);
        await Task.Delay(150);
        var icons = AppsPage.DisplayedAppCount;
        var rendered = first is null || CaptureElement(AppsPage.CardFor(first), smokeOutput + ".icon.light.png");
        Capture(smokeOutput + ".icons.png");
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
        await Task.Delay(150);
        Capture(smokeOutput + ".icons.dark.png");
        rendered &= first is null || CaptureElement(AppsPage.CardFor(first), smokeOutput + ".icon.dark.png");
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
        AppsPage.SetArrangement(default, AppsLook.Cards);
        await Task.Delay(150);
        return new(name, icons, rendered, note, AppsPage.DisplayedAppCount == library.Apps.Count);
    }
}
