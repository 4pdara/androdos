using System.IO;
using System.Net.Http;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>microG (AndroDos.Core MicroG.cs): only when the user turns it on, after saying what it does and where it
/// comes from. A Google account and push need a second agreement, because microG then registers this computer with Google.
/// Turning either off removes the accounts from this computer; each app's own data stays with the app.</summary>
public partial class MainWindow
{
    private bool microGBusy;

    private async Task SetMicroGAsync(bool enabled)
    {
        if (microGBusy) return;
        microGBusy = true;
        try
        {
            if (!enabled)
            {
                if (MicroGInUse()) return;
                if (library.MicroG.HasData && !AppMessageDialog.ConfirmDestructive(this, Strings.MicroGTurnOffTitle,
                        Strings.MicroGTurnOffText, Strings.GoogleTurnOff)) return;
                library.SaveSettings(library.Settings with { MicroG = false, MicroGAccount = false });
                StatusText.Text = await Task.Run(library.MicroG.Remove) ? Strings.MicroGOffDone : Strings.MicroGOffPartly;
                return;
            }
            if (library.Settings.Google)
            {
                AppMessageDialog.ShowInfo(this, Strings.GoogleIsOn, Strings.MicroGNotWithGoogle);
                return;
            }
            if (!library.EngineConfigured() || !library.EngineSupportsMicroG(EngineBundle.Open(library.Settings.EngineBundle)))
            {
                AppMessageDialog.ShowInfo(this, Strings.NewerEngineNeeded, Strings.MicroGOldEngine);
                return;
            }
            if (!AppMessageDialog.Confirm(this, Strings.MicroGTurnOnTitle,
                    Strings.MicroGTurnOnText(FormatHelper.FormatBytes(MicroG.TotalBytes)), Strings.DownloadAndTurnOn, Strings.Cancel)) return;
            SettingsPage.ShowMicroGProgress(0);
            await library.MicroG.InstallAsync(new Progress<double>(SettingsPage.ShowMicroGProgress));
            library.SaveSettings(library.Settings with { MicroG = true, MicroGAccount = false });
            StatusText.Text = Strings.MicroGOnDone;
        }
        catch (Exception e) when (e is IOException or HttpRequestException or InvalidDataException or UnauthorizedAccessException or OperationCanceledException or InvalidOperationException)
        {
            AppMessageDialog.ShowError(this, Strings.MicroGNotTurnedOn, e is InvalidDataException
                ? Strings.MicroGWrongFile
                : Strings.DownloadFailed, e.Message);
        }
        finally
        {
            microGBusy = false;
            RefreshAll();
        }
    }

    /// <summary>microG's process works with the settings it started with, and ends half a minute after the last app.</summary>
    private bool MicroGInUse()
    {
        if (!AppsAreRunning()) return false;
        AppMessageDialog.ShowInfo(this, Strings.GoogleCloseFirst, Strings.MicroGInUse);
        return true;
    }

    private async Task SetMicroGAccountAsync(bool enabled)
    {
        if (microGBusy) return;
        microGBusy = true;
        try
        {
            if (!library.Settings.MicroG || MicroGInUse()) return;
            if (enabled)
            {
                if (!AppMessageDialog.Confirm(this, Strings.MicroGAccountOnTitle, Strings.MicroGAccountOnText, Strings.MicroGAccountAgree, Strings.Cancel)) return;
                library.SaveSettings(library.Settings with { MicroGAccount = true });
                StatusText.Text = Strings.MicroGAccountOnDone;
                return;
            }
            if (library.MicroG.HasData && !AppMessageDialog.ConfirmDestructive(this, Strings.MicroGAccountOffTitle, Strings.MicroGAccountOffText, Strings.GoogleTurnOff)) return;
            library.SaveSettings(library.Settings with { MicroGAccount = false });
            StatusText.Text = await Task.Run(library.MicroG.RemoveData) ? Strings.MicroGAccountOffDone : Strings.MicroGOffPartly;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException)
        {
            AppMessageDialog.ShowError(this, Strings.MicroGAccountTitle, Strings.MicroGInUse, e.Message);
        }
        finally
        {
            microGBusy = false;
            RefreshAll();
        }
    }
}
