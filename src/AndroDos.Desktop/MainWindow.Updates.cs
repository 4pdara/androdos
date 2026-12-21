using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Views;

namespace AndroDos.Desktop;

/// <summary>In-app updates (AndroDos.Core Updates.cs, services/report-relay "Updates"): a check at most once a day
/// (unless the user turned it off) or on the user's click; downloading and installing only on the user's click.
/// Only a version signed with the owner's key is offered, and only the exact file it names is run.</summary>
public partial class MainWindow
{
    private static readonly TimeSpan UpdateCheckInterval = TimeSpan.FromDays(1);
    private UpdateClient? updates;
    private UpdateOffer? updateOffer;
    private bool updateBusy;

    private UpdateClient Updates => updates ??= new UpdateClient(UpdateSource.FromEnvironment(), Path.Combine(library.Paths.Root, "updates"));

    /// <summary>In the background at start. Failures are silent: the next start tries again.</summary>
    private async void StartUpdateCheck()
    {
        var now = DateTimeOffset.UtcNow;
        if (!smokeRun) await Task.Run(() => Updates.RemoveInstalled(Product.VersionName));
        if (smokeRun || !prefs.AutoUpdatesEnabled || !prefs.FirstRunCompleted) return;
        if (prefs.LastUpdateCheckUtc is { } last && now >= last && now - last < UpdateCheckInterval) return;
        await CheckForUpdatesAsync(asked: false);
    }

    private async Task CheckForUpdatesAsync(bool asked)
    {
        if (updateBusy) return;
        updateBusy = true;
        if (asked) SettingsPage.ShowUpdateStatus("בודק אם יש גרסה חדשה…");
        try
        {
            var offer = await Updates.CheckAsync(Product.VersionName);
            prefs.LastUpdateCheckUtc = DateTimeOffset.UtcNow;
            prefsStore.Save(prefs);
            ShowUpdateOffer(offer);
            if (offer is null) SettingsPage.ShowUpdateStatus("זו הגרסה העדכנית ביותר.");
            else if (!asked) StatusText.Text = $"גרסה חדשה זמינה: {Product.Display(offer.Version)}.";
        }
        catch (Exception e) when (e is HttpRequestException or IOException or InvalidDataException or OperationCanceledException or UnauthorizedAccessException)
        {
            // A manifest that is not signed by AndroDos is never offered; the check just fails.
            if (asked) SettingsPage.ShowUpdateStatus(e is InvalidDataException
                ? "התשובה משרת העדכונים לא תקינה, ולכן לא הוצע עדכון. אפשר לנסות שוב מאוחר יותר."
                : "לא הצלחנו להגיע לשרת העדכונים. בדוק את החיבור לאינטרנט ונסה שוב.");
        }
        finally { updateBusy = false; }
    }

    private void ShowUpdateOffer(UpdateOffer? offer)
    {
        updateOffer = offer;
        SidebarUpdateButton.Visibility = offer is null ? Visibility.Collapsed : Visibility.Visible;
        if (offer is not null) SidebarUpdateText.Text = "עדכון לגרסה " + Product.Display(offer.Version);
        SettingsPage.ShowUpdateOffer(offer);
    }

    private void SidebarUpdate_Click(object sender, RoutedEventArgs e)
    {
        ShowSettingsPage();
        Dispatcher.InvokeAsync(SettingsPage.BringUpdatesIntoView, System.Windows.Threading.DispatcherPriority.Loaded);
    }

    private async Task InstallUpdateAsync()
    {
        if (updateBusy || updateOffer is not { } offer) return;
        if (AppsAreRunning())
        {
            AppMessageDialog.ShowInfo(this, "יש אפליקציות פתוחות", "העדכון מחליף גם את המנוע שמריץ אותן. סגור את כל האפליקציות שפתחת ב־AndroDos ונסה שוב.");
            return;
        }
        if (!AppMessageDialog.Confirm(this, "עדכון לגרסה " + Product.Display(offer.Version),
                $"יורד קובץ של {Services.FormatHelper.FormatBytes(offer.Bytes)}. בסוף ההורדה AndroDos ייסגר, יתעדכן וייפתח שוב. האפליקציות והנתונים שלך נשארים כמו שהם.",
                "הורד ועדכן", "לא עכשיו")) return;
        updateBusy = true;
        try
        {
            SettingsPage.ShowUpdateProgress(0);
            var file = await Updates.DownloadAsync(offer, new Progress<double>(SettingsPage.ShowUpdateProgress));
            if (AppsAreRunning()) throw new InvalidOperationException("נפתחה אפליקציה בזמן ההורדה. סגור אותה ונסה שוב; הקובץ כבר ירד.");
            SettingsPage.ShowUpdateStatus("מתקין את העדכון…");
            await Task.Run(() => UpdateClient.StartSetup(file, offer).Dispose());
            Application.Current.Shutdown(0);
        }
        catch (Exception e) when (e is HttpRequestException or IOException or InvalidDataException or InvalidOperationException
                                      or OperationCanceledException or UnauthorizedAccessException or System.ComponentModel.Win32Exception)
        {
            SettingsPage.ShowUpdateOffer(offer);
            SettingsPage.ShowUpdateStatus("העדכון לא הותקן. הגרסה הנוכחית ממשיכה לעבוד.");
            AppMessageDialog.ShowError(this, "העדכון לא הותקן", e switch
            {
                InvalidDataException => "הקובץ שירד אינו זהה לקובץ שחתום על ידי AndroDos, ולכן לא הופעל. אפשר לנסות שוב.",
                InvalidOperationException => e.Message,
                _ => "ההורדה או ההתקנה נקטעה. בדוק את החיבור לאינטרנט ואת המקום הפנוי בדיסק, ונסה שוב.",
            }, e.Message);
        }
        finally { updateBusy = false; }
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
