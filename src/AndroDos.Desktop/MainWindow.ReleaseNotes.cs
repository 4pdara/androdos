using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;

namespace AndroDos.Desktop;

/// <summary>The list of changes (AndroDos.Core ReleaseHistory.cs): once after each update, and from the settings.</summary>
public partial class MainWindow
{
    private void ShowReleaseNotesAfterUpdate()
    {
        if (smokeRun || prefs.LastSeenVersion == Product.VersionName) return;
        // Earlier betas did not keep the version: a finished first run or an app in the library tells of an earlier one.
        var updated = ReleaseHistory.AfterUpdate(ReleaseHistory.All, prefs.LastSeenVersion, Product.VersionName,
            usedBefore: prefs.LastSeenVersion is not null || prefs.FirstRunCompleted || library.Apps.Count > 0);
        prefs.LastSeenVersion = Product.VersionName;
        prefsStore.Save(prefs);
        if (updated.Count > 0) new ReleaseNotesDialog(updated) { Owner = this }.ShowDialog();
    }

    private void OpenReleaseNotes() => new ReleaseNotesDialog { Owner = this }.ShowDialog();

    /// <summary>What the smoke run saw of the list of changes.</summary>
    private sealed record ReleaseNotesShown(bool ButtonInSettings, IReadOnlyList<string> AfterUpdate, bool AllOffered, IReadOnlyList<string> All, int Changes, bool LightRendered, bool DarkRendered);

    private async Task<ReleaseNotesShown> CaptureReleaseNotesAsync(string smokeOutput)
    {
        ShowSettingsPage();
        SettingsPage.BringReleaseNotesIntoView();
        await Task.Delay(200);
        var button = SettingsPage.ReleaseNotesButtonShown;
        Capture(smokeOutput + ".settings-changes.png");
        var updated = ReleaseHistory.AfterUpdate(ReleaseHistory.All, null, Product.VersionName, usedBefore: true);
        var dialog = new ReleaseNotesDialog(updated) { Owner = this };
        dialog.Show();
        await Task.Delay(400);
        var after = dialog.ShownVersions;
        var offered = dialog.AllVersionsOffered;
        var light = CaptureWindow(dialog, smokeOutput + ".changes.light.png");
        dialog.ShowAll();
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
        await Task.Delay(300);
        var dark = CaptureWindow(dialog, smokeOutput + ".changes.dark.png") && App.Theme.IsEffectiveDark;
        var shown = new ReleaseNotesShown(button, after, offered, dialog.ShownVersions, dialog.ShownChanges, light, dark);
        dialog.Close();
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
        await Task.Delay(150);
        return shown;
    }
}
