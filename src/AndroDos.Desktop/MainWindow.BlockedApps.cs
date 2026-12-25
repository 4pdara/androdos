using System.IO;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;

namespace AndroDos.Desktop;

// Blocked apps and the lock of the blocking (docs/SITES.md).
public partial class MainWindow
{
    private void SetBlockBrowsers(bool blocks) => SaveSites(library.Settings with { BlockBrowsers = blocks }, blocks ? Strings.BrowsersBlocked : Strings.BrowsersOpened);

    private void OpenAppLists()
    {
        AppKind Kind(ManagedApp app)
        {
            try { return AppBlocking.KindOf(library.Paths.Apk(app.Sha256)); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException or IndexOutOfRangeException or OverflowException) { return AppKind.None; }
        }
        var dialog = new AppListsDialog(AppBlocking.Of(library.Settings), library.Apps.Select(x => (x.DisplayName, x.Identity.Package, Kind(x)))) { Owner = this };
        if (dialog.ShowDialog() == true)
            SaveSites(library.Settings with { AppsAllowed = SiteBlocking.Join(dialog.Allowed), AppsRefused = SiteBlocking.Join(dialog.Refused) }, Strings.AppListsSaved);
    }

    private bool AgreeToLock() => AppMessageDialog.Offer(this, Strings.LockAskTitle, Strings.LockAskText, Strings.LockNow, Strings.Cancel).ShowDialog() == true;

    private async void ChangeLockAsync(bool locks)
    {
        var text = BlockingLock.Text(library.Settings);
        if (locks && text.Length > BlockingLock.Longest)
        {
            AppMessageDialog.ShowError(this, Strings.DecisionNotSaved, Strings.LockTooLong);
            return;
        }
        if (locks && !AgreeToLock()) return;
        await WorkAsync(async () =>
        {
            // What was locked stays as the user's own choice when the lock ends, whatever stands in their file.
            if (!locks) library.SaveSettings(library.Settings);
            var done = await BlockingLock.SetAsync(locks ? text : null);
            StatusText.Text = !done ? Strings.LockNotChanged : locks ? Strings.LockDone : Strings.LockEnded;
            if (!done) AppMessageDialog.ShowError(this, Strings.ActionNotCompleted, Strings.LockNotChanged);
        }, Strings.ActionNotCompleted);
    }
}
