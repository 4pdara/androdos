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
                if (await MicroGInUseAsync()) return;
                if (library.MicroG.HasData && !AppMessageDialog.ConfirmDestructive(this, Strings.MicroGTurnOffTitle,
                        Strings.MicroGTurnOffText, Strings.GoogleTurnOff)) return;
                library.SaveSettings(library.Settings with { MicroG = false, MicroGAccount = false, MicroGPush = false });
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
            library.SaveSettings(library.Settings with { MicroG = true, MicroGAccount = false, MicroGPush = false });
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
            _ = KeepSystemAsync();
        }
    }

    /// <summary>microG's process works with the settings it started with, and ends half a minute after the last app, or not at
    /// all (<see cref="PushBackground"/>). Without an app it is ended here; <see cref="KeepSystemAsync"/> starts it again.</summary>
    private async Task<bool> MicroGInUseAsync()
    {
        if (!await AppsUseTheSystemAsync()) return false;
        AppMessageDialog.ShowInfo(this, Strings.GoogleCloseFirst, Strings.MicroGInUse);
        return true;
    }

    private async Task SetMicroGAccountAsync(bool enabled)
    {
        if (microGBusy) return;
        microGBusy = true;
        try
        {
            if (!library.Settings.MicroG || await MicroGInUseAsync()) return;
            if (enabled)
            {
                if (!AppMessageDialog.Confirm(this, Strings.MicroGAccountOnTitle, Strings.MicroGAccountOnText, Strings.MicroGAccountAgree, Strings.Cancel)) return;
                library.SaveSettings(library.Settings with { MicroGAccount = true });
                StatusText.Text = Strings.MicroGAccountOnDone;
                return;
            }
            if (library.MicroG.HasData && !AppMessageDialog.ConfirmDestructive(this, Strings.MicroGAccountOffTitle, Strings.MicroGAccountOffText, Strings.GoogleTurnOff)) return;
            library.SaveSettings(library.Settings with { MicroGAccount = false, MicroGPush = false });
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
            _ = KeepSystemAsync();
        }
    }

    private async Task SetMicroGPushAsync(bool enabled)
    {
        if (microGBusy) return;
        microGBusy = true;
        try
        {
            if (!library.Settings.MicroG || !library.Settings.MicroGAccount || await MicroGInUseAsync()) return;
            if (!enabled)
            {
                library.SaveSettings(library.Settings with { MicroGPush = false });
                await KeepSystemAsync();
                StatusText.Text = Strings.MicroGPushOffDone;
                return;
            }
            var engine = library.EngineConfigured() ? EngineBundle.Open(library.Settings.EngineBundle) : null;
            if (engine is null || !await Task.Run(() => library.EngineWakesApps(engine)))
            {
                AppMessageDialog.ShowInfo(this, Strings.NewerEngineNeeded, Strings.MicroGOldEngine);
                return;
            }
            if (!AppMessageDialog.Confirm(this, Strings.MicroGPushOnTitle, Strings.MicroGPushOnText, Strings.MicroGPushAgree, Strings.Cancel)) return;
            library.SaveSettings(library.Settings with { MicroGPush = true });
            if (await KeepSystemAsync()) { StatusText.Text = Strings.MicroGPushOnDone; return; }
            library.SaveSettings(library.Settings with { MicroGPush = false });
            await KeepSystemAsync();
            AppMessageDialog.ShowError(this, Strings.MicroGPushTitle, Strings.MicroGPushFailed);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException)
        {
            AppMessageDialog.ShowError(this, Strings.MicroGPushTitle, Strings.MicroGPushFailed, e.Message);
        }
        finally
        {
            microGBusy = false;
            RefreshAll();
            _ = KeepSystemAsync();
        }
    }

    /// <summary>microG by itself, and its start with Windows, as the user chose; false when it is wanted and did not start.</summary>
    private async Task<bool> KeepSystemAsync()
    {
        if (smokeRun || Environment.ProcessPath is not { } program) return true;
        try
        {
            var wanted = library.Settings.WakesApps && library.EngineConfigured();
            PushBackground.StartWithWindows(program, library.Paths.Root, wanted);
            return !wanted || await Task.Run(() => library.StartSystemAsync(program));
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidOperationException or InvalidDataException
                                      or TimeoutException or System.ComponentModel.Win32Exception or System.Security.SecurityException) { return false; }
    }

    /// <summary>Whether an app runs. microG that stays without one would look like an app, so it ends first.</summary>
    private async Task<bool> AppsUseTheSystemAsync()
    {
        if (!AppsAreRunning()) return false;
        if (runningAppIds.Count > 0 || await Task.Run(() => knownApps.Any(x => AppBackground.HasEngine(library.Paths, x)))) return true;
        await Task.Run(() => PushBackground.StopAsync(library.Paths));
        return AppsAreRunning();
    }
}
