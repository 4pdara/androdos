using System.ComponentModel;
using System.Windows;
using AndroDos.Core;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>What X does (a setting, off at first): closes AndroDos, or hides its window behind an icon next to the clock.</summary>
public partial class MainWindow
{
    private ClockIcon? clockIcon;
    /// <summary>AndroDos really closes: for an update, with Windows, or by the icon's menu.</summary>
    private bool leaving;

    private void WireClosing()
    {
        SettingsPage.CloseToClockChanged += hides =>
        {
            prefs.CloseToClock = hides;
            prefsStore.Save(prefs);
            StatusText.Text = hides ? Strings.CloseToClockSaved : Strings.CloseClosesSaved;
        };
        // Windows closes, or Setup asks for the files.
        if (Application.Current is { } app) app.SessionEnding += (_, _) => leaving = true;
        Closed += (_, _) => clockIcon?.Dispose();
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        base.OnClosing(e);
        if (e.Cancel || leaving || smokeRun || !prefs.CloseToClock) return;
        clockIcon ??= new ClockIcon(this, ComeForward, () => { leaving = true; Close(); });
        if (!clockIcon.Show()) return;
        e.Cancel = true;
        Hide();
    }

    private void ComeBack()
    {
        if (IsVisible) return;
        Show();
        clockIcon?.Hide();
    }
}
