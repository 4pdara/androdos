using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Interop;
using AndroDos.Core;

namespace AndroDos.Desktop;

// App files opened from Windows: a double click on an APK, or "open in AndroDos" in its menu.
// An app that is installed from that very file opens at once, in its own window, and this window stays aside. Any other file is shown first, as one that was
// chosen in the window: what it is, who signed it and what it asks for, and one button that installs and opens it.
public partial class MainWindow
{
    private readonly Queue<string> filesToOpen = new();
    private bool openingFile;
    /// <summary>This window is minimized because AndroDos was started only to open an installed app.</summary>
    private bool aside;

    /// <summary>A file from Windows (null: only the window). It waits while something else is asked or done.</summary>
    public void OpenFromWindows(string? file)
    {
        if (file is null || FirstRunOverlay.Visibility == Visibility.Visible) ComeForward();
        if (file is null) return;
        filesToOpen.Enqueue(file);
        adsQuestion?.Close();  // Not in the way of what the user just opened: it is asked at the next start.
        _ = OpenNextFileAsync();
    }

    /// <summary>Before the window is shown: AndroDos was started by this file. An app that is installed from it needs no other window.</summary>
    public void StartWith(string file)
    {
        if (!AppBundles.IsBundle(file) && InstalledFrom(Task.Run(() => DigestAsync(file)).Result) is not null)
        {
            aside = true;
            ShowActivated = false;
            WindowState = WindowState.Minimized;
        }
        OpenFromWindows(file);
    }

    private void ComeForward()
    {
        aside = false;
        ComeBack();
        if (WindowState == WindowState.Minimized) SystemCommands.RestoreWindow(this);
        Activate();
    }

    private ManagedApp? InstalledFrom(string? digest) => digest is null ? null : library.Apps.FirstOrDefault(x => x.Sha256 == digest);

    private void WireOpenedFiles()
    {
        // A file that came while a dialog was open.
        EventHandler left = (_, _) => Dispatcher.InvokeAsync(OpenNextFileAsync, System.Windows.Threading.DispatcherPriority.ApplicationIdle);
        ComponentDispatcher.LeaveThreadModal += left;
        Closed += (_, _) => ComponentDispatcher.LeaveThreadModal -= left;
        Loaded += (_, _) => _ = OpenNextFileAsync();
    }

    private async Task OpenNextFileAsync()
    {
        if (openingFile || busy || !IsLoaded || ComponentDispatcher.IsThreadModal || FirstRunOverlay.Visibility == Visibility.Visible) return;
        openingFile = true;
        try
        {
            while (!busy && filesToOpen.TryDequeue(out var file)) await OpenFileAsync(file);
        }
        finally { openingFile = false; }
    }

    private async Task OpenFileAsync(string file)
    {
        if (AppInstalls.AskerOf(library.Paths, library.Apps, file) is { } asker)
        {
            ComeForward();
            ShowInstallPage();
            await InstallPage.InspectFileAsync(file, from: new Views.SiteFile(asker.DisplayName, null));
            return;
        }
        var installed = InstalledFrom(AppBundles.IsBundle(file) ? null : await DigestAsync(file));
        if (installed is null)
        {
            ComeForward();
            ShowInstallPage();
            await InstallPage.InspectFileAsync(file, thenOpen: true);
            // An app bundle is known by its base APK, which only the inspection takes out of it.
            installed = InstalledFrom(InstallPage.VerifiedDigest);
            if (installed is null) return;
            InstallPage.Reset();
        }
        ShowAppsPage();
        // An engine without background work cannot be asked for its window.
        if (runningAppIds.Contains(installed.Id) && !AppBackground.IsRunning(library.Paths, installed) && AppBackground.HasEngine(library.Paths, installed))
        {
            ComeForward();
            StatusText.Text = Strings.AppAlreadyOpen(installed.DisplayName);
        }
        else
        {
            OpenRequests.LetAppComeForward();
            await LaunchAppAsync(installed);
        }
    }

    /// <summary>The installation screen has no more use for a file that an app asked to install: the app hears why, unless it already heard that it was
    /// installed. Its user goes back to it, except where this window still says why the file was refused.</summary>
    private void AnswerAsker(string file)
    {
        if (AppInstalls.AskerOf(library.Paths, library.Apps, file) is not { } asker) return;
        if (InstallPage.Refusal is { } why) { AppInstalls.Refused(file, why); return; }
        AppInstalls.Cancelled(file);
        if (asker.App is not { } app || !AppBackground.IsRunning(library.Paths, app)) return;
        OpenRequests.LetAppComeForward();
        AppBackground.Open(library.Paths, app);
    }

    /// <summary>Null when the file cannot be read: the install screen then says why.</summary>
    private static async Task<string?> DigestAsync(string file)
    {
        try { return await Task.Run(() => ApkFiles.HashAsync(file)); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or CryptographicException) { return null; }
    }
}
