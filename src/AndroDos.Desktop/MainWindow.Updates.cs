using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Views;

namespace AndroDos.Desktop;

/// <summary>In-app updates (AndroDos.Core Updates.cs, services/report-relay "Updates"): a check at most once a day
/// (unless the user turned it off) or on the user's click; a window tells of a new version by itself (UpdateNotice); downloading and installing only on the user's click.
/// Only a version signed with the owner's key is offered, and only the exact file it names is run.</summary>
public partial class MainWindow
{
    private static readonly TimeSpan UpdateCheckInterval = TimeSpan.FromDays(1);
    private UpdateClient? updates;
    private UpdateOffer? updateOffer;
    private bool updateBusy;
    private bool updateOfferKept;  // found by an earlier check, not by one since AndroDos opened

    private UpdateClient Updates => updates ??= new UpdateClient(UpdateSource.FromEnvironment(), Path.Combine(library.Paths.Root, "updates"));

    /// <summary>In the background at start, and while AndroDos stays open. Failures are silent: the next time tries again.</summary>
    private async void StartUpdateCheck()
    {
        if (smokeRun) return;
        await Task.Run(() => Updates.RemoveInstalled(Product.VersionName));
        var timer = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMinutes(30) };
        timer.Tick += async (_, _) => { await LookForUpdateAsync(); await LookForAppUpdatesAsync(); };
        timer.Start();
        Activated += (_, _) => TellOfUpdateSoon();
        await LookForUpdateAsync();
        await LookForAppUpdatesAsync();
    }

    private async Task LookForUpdateAsync()
    {
        if (!prefs.AutoUpdatesEnabled || !prefs.FirstRunCompleted) return;
        if (updateOffer is null && !updateBusy && await Task.Run(() => Updates.Last(Product.VersionName)) is { } kept && updateOffer is null)
        {
            ShowUpdateOffer(kept);
            updateOfferKept = true;
        }
        var now = DateTimeOffset.UtcNow;
        if (prefs.LastUpdateCheckUtc is not { } last || now < last || now - last >= UpdateCheckInterval) await CheckForUpdatesAsync(asked: false);
        TellOfUpdateSoon();
    }

    private void TellOfUpdateSoon() => Dispatcher.InvokeAsync(TellOfUpdate, System.Windows.Threading.DispatcherPriority.ApplicationIdle);

    /// <summary>The window that tells of a new version by itself. Never over another dialog, the first run, a download
    /// or a minimised window: then it comes when AndroDos is in front again. Behind other programs' windows it only
    /// makes the taskbar button flash, as Windows does.</summary>
    private void TellOfUpdate()
    {
        if (updateOffer is not { } offer || updateBusy || openingFile || filesToOpen.Count > 0 || !prefs.AutoUpdatesEnabled || !IsVisible || !IsEnabled || WindowState == WindowState.Minimized
            || OwnedWindows.Count > 0 || FirstRunOverlay.IsVisible || DownloadPanel.IsVisible || !UpdateNotice.Due(offer.Version, prefs.UpdateShownVersion, prefs.UpdateShownUtc, DateTimeOffset.UtcNow)) return;
        prefs.UpdateShownVersion = offer.Version;
        prefs.UpdateShownUtc = DateTimeOffset.UtcNow;
        prefsStore.Save(prefs);
        if (UpdateWindow(offer).ShowDialog() == true) _ = InstallUpdateAsync(confirmed: true);
    }

    private AppMessageDialog UpdateWindow(UpdateOffer offer) => AppMessageDialog.Offer(this, Strings.UpdateAvailable(Product.Display(offer.Version)),
        offer.NotesToShow.Trim() + "\n\n" + Strings.UpdateConfirmText(Services.FormatHelper.FormatBytes(offer.Bytes)), Strings.DownloadAndUpdate, Strings.NotNow);

    private async Task CheckForUpdatesAsync(bool asked)
    {
        if (updateBusy) return;
        updateBusy = true;
        if (asked) SettingsPage.ShowUpdateStatus(Strings.UpdateChecking);
        try
        {
            var offer = await Updates.CheckAsync(Product.VersionName);
            prefs.LastUpdateCheckUtc = DateTimeOffset.UtcNow;
            prefsStore.Save(prefs);
            ShowUpdateOffer(offer);
            if (offer is null) SettingsPage.ShowUpdateStatus(Strings.UpdateNone);
            else if (!asked) StatusText.Text = Strings.UpdateFound(Product.Display(offer.Version));
        }
        catch (Exception e) when (e is HttpRequestException or IOException or InvalidDataException or OperationCanceledException or UnauthorizedAccessException)
        {
            // A manifest that is not signed by AndroDos is never offered; the check just fails.
            if (asked) SettingsPage.ShowUpdateStatus(e is InvalidDataException
                ? Strings.UpdateBadAnswer
                : Strings.UpdateNoConnection);
        }
        finally { updateBusy = false; }
    }

    private void ShowUpdateOffer(UpdateOffer? offer)
    {
        updateOffer = offer;
        updateOfferKept = false;
        SidebarUpdateButton.Visibility = offer is null ? Visibility.Collapsed : Visibility.Visible;
        if (offer is not null) SidebarUpdateText.Text = Strings.UpdateTo(Product.Display(offer.Version));
        SettingsPage.ShowUpdateOffer(offer);
    }

    private void SidebarUpdate_Click(object sender, RoutedEventArgs e)
    {
        ShowSettingsPage();
        Dispatcher.InvokeAsync(SettingsPage.FocusUpdate, System.Windows.Threading.DispatcherPriority.Loaded);
    }

    /// <param name="confirmed">The user already chose it in the window that told of the version.</param>
    private async Task InstallUpdateAsync(bool confirmed = false)
    {
        if (updateBusy || updateOffer is not { } offer) return;
        if (!await CloseAppsForUpdateAsync()) { _ = KeepSystemAsync(); return; }
        if (confirmed)
        {
            ShowSettingsPage();
            _ = Dispatcher.InvokeAsync(SettingsPage.FocusUpdate, System.Windows.Threading.DispatcherPriority.Loaded);
        }
        else if (!AppMessageDialog.Confirm(this, Strings.UpdateTo(Product.Display(offer.Version)),
                Strings.UpdateConfirmText(Services.FormatHelper.FormatBytes(offer.Bytes)),
                Strings.DownloadAndUpdate, Strings.NotNow)) { _ = KeepSystemAsync(); return; }
        updateBusy = true;
        try
        {
            SettingsPage.ShowUpdateProgress(0);
            // The server keeps only the newest Setup, and this offer may be from days ago.
            if (updateOfferKept && await Updates.CheckAsync(Product.VersionName) is { } newest)
            {
                ShowUpdateOffer(offer = newest);
                SettingsPage.ShowUpdateProgress(0);
            }
            var file = await Updates.DownloadAsync(offer, new Progress<double>(SettingsPage.ShowUpdateProgress));
            if (AppsAreRunning()) throw new InvalidOperationException(Strings.UpdateAppOpened);
            SettingsPage.ShowUpdateStatus(Strings.UpdateInstalling);
            await Task.Run(() => UpdateClient.StartSetup(file, offer).Dispose());
            leaving = true;
            Application.Current.Shutdown(0);
        }
        catch (Exception e) when (e is HttpRequestException or IOException or InvalidDataException or InvalidOperationException
                                      or OperationCanceledException or UnauthorizedAccessException or System.ComponentModel.Win32Exception)
        {
            SettingsPage.ShowUpdateOffer(offer);
            SettingsPage.ShowUpdateStatus(Strings.UpdateKeptOld);
            AppMessageDialog.ShowError(this, Strings.UpdateNotInstalled, e switch
            {
                InvalidDataException => Strings.UpdateWrongFile,
                InvalidOperationException => e.Message,
                _ => Strings.UpdateInterrupted,
            }, e.Message);
        }
        finally { updateBusy = false; }
        _ = KeepSystemAsync();  // the update was not installed
    }

    // Also apps that an earlier manager window started: their engine's files would be in use.
    private bool AppsAreRunning()
    {
        if (runningAppIds.Count > 0) return true;
        var engines = Process.GetProcessesByName("AndroDos.Engine");
        foreach (var engine in engines) engine.Dispose();
        return engines.Length > 0;
    }
}
