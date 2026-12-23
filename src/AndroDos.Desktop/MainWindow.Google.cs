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
                if (AppsAreRunning())
                {
                    AppMessageDialog.ShowInfo(this, "סגור קודם את האפליקציות", "שירותי Google עדיין בשימוש. סגור את כל האפליקציות, חכה כחצי דקה ונסה שוב.");
                    return;
                }
                if (!AppMessageDialog.ConfirmDestructive(this, "לכבות את שירותי Google?",
                        "הקבצים של שירותי Google וכל מה שהם שמרו במחשב הזה יימחקו, כולל חשבונות שנכנסת אליהם. האפליקציות שלך והנתונים שלהן יישארו.", "כבה ומחק")) return;
                library.SaveSettings(library.Settings with { Google = false });
                StatusText.Text = await Task.Run(library.Google.Remove)
                    ? "שירותי Google כבויים. הקבצים והחשבונות נמחקו."
                    : "שירותי Google כבויים, אבל חלק מהקבצים עדיין בשימוש. הדלק וכבה שוב אחרי שכל האפליקציות נסגרו.";
                return;
            }
            if (library.Settings.MicroG)
            {
                AppMessageDialog.ShowInfo(this, "microG פעיל", "microG ושירותי Google לא יכולים לפעול יחד. כבה את microG ונסה שוב.");
                return;
            }
            if (!library.EngineConfigured() || !library.EngineSupportsSystemProcesses(EngineBundle.Open(library.Settings.EngineBundle)))
            {
                AppMessageDialog.ShowInfo(this, "צריך מנוע חדש יותר", "מנוע ההרצה המותקן עדיין לא תומך בשירותי Google. עדכן את AndroDos ונסה שוב.");
                return;
            }
            if (!library.Google.Installed)
            {
                var picker = new OpenFolderDialog { Title = "בחר את התיקייה עם הקבצים של Google", Multiselect = false };
                if (picker.ShowDialog(this) != true) return;
                SettingsPage.ShowGoogleStatus("בודק את הקבצים…");
                await library.Google.ImportAsync(picker.FolderName, new Progress<double>(part => SettingsPage.ShowGoogleStatus($"בודק את הקבצים… {part:P0}")));
            }
            library.SaveSettings(library.Settings with { Google = true });
            StatusText.Text = "שירותי Google פעילים באפליקציות שתפתח מעכשיו.";
        }
        catch (GooglePackagesException e)
        {
            AppMessageDialog.ShowError(this, "שירותי Google לא הופעלו", e.Text + " שום קובץ לא נשמר.", e.Message);
        }
        catch (Exception e) when (e is IOException or InvalidDataException or UnauthorizedAccessException or InvalidOperationException)
        {
            AppMessageDialog.ShowError(this, "שירותי Google לא הופעלו", "לא היה אפשר להעתיק את הקבצים. בדוק שהתיקייה נפתחת, שיש מקום פנוי בדיסק ושכל האפליקציות סגורות, ונסה שוב.", e.Message);
        }
        finally
        {
            googleBusy = false;
            RefreshAll();
        }
    }
}
