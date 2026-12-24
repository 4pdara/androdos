using System.IO;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using Microsoft.Win32;

namespace AndroDos.Desktop;

/// <summary>Google's own packages (AndroDos.Core GooglePackages.cs): from a folder the user chooses, only the files this
/// version knows. The settings show nothing about it while the built-in list is empty.</summary>
public partial class MainWindow
{
    private bool googleBusy;

    private async Task SetGoogleAsync(bool enabled)
    {
        if (googleBusy || !library.Google.Offered) return;
        googleBusy = true;
        try
        {
            if (!enabled)
            {
                if (await AppsUseTheSystemAsync())
                {
                    AppMessageDialog.ShowInfo(this, Strings.GoogleCloseFirst, Strings.GoogleInUse);
                    return;
                }
                if (!AppMessageDialog.ConfirmDestructive(this, Strings.GoogleTurnOffTitle,
                        Strings.GoogleTurnOffText, Strings.GoogleTurnOff)) return;
                library.SaveSettings(library.Settings with { Google = false });
                StatusText.Text = await Task.Run(library.Google.Remove)
                    ? Strings.GoogleOffDone
                    : Strings.GoogleOffPartly;
                return;
            }
            if (library.Settings.MicroG)
            {
                AppMessageDialog.ShowInfo(this, Strings.MicroGIsOn, Strings.GoogleNotWithMicroG);
                return;
            }
            if (!library.EngineConfigured() || !library.EngineSupportsSystemProcesses(EngineBundle.Open(library.Settings.EngineBundle)))
            {
                AppMessageDialog.ShowInfo(this, Strings.NewerEngineNeeded, Strings.GoogleOldEngine);
                return;
            }
            if (!library.Google.Installed)
            {
                var picker = new OpenFolderDialog { Title = Strings.GoogleChooseFolder, Multiselect = false };
                if (picker.ShowDialog(this) != true) return;
                SettingsPage.ShowGoogleStatus(Strings.GoogleCheckingFiles);
                await library.Google.ImportAsync(picker.FolderName, new Progress<double>(part => SettingsPage.ShowGoogleStatus(Strings.GoogleCheckingFilesPart(UiFormat.Percent(part)))));
            }
            library.SaveSettings(library.Settings with { Google = true });
            StatusText.Text = Strings.GoogleOnDone;
        }
        catch (GooglePackagesException e)
        {
            AppMessageDialog.ShowError(this, Strings.GoogleNotTurnedOn, Strings.GoogleErrorNothingKept(e.Text), e.Message);
        }
        catch (Exception e) when (e is IOException or InvalidDataException or UnauthorizedAccessException or InvalidOperationException)
        {
            AppMessageDialog.ShowError(this, Strings.GoogleNotTurnedOn, Strings.GoogleCopyFailed, e.Message);
        }
        finally
        {
            googleBusy = false;
            RefreshAll();
        }
    }
}
