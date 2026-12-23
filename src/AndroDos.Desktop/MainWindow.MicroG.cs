using System.IO;
using System.Net.Http;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>microG (AndroDos.Core MicroG.cs): only when the user turns it on, after saying what it does and where it
/// comes from. Turning it off removes its files; each app's own data stays with the app.</summary>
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
                library.SaveSettings(library.Settings with { MicroG = false });
                await Task.Run(library.MicroG.Remove);
                StatusText.Text = Strings.MicroGOffDone;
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
            library.SaveSettings(library.Settings with { MicroG = true });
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
}
