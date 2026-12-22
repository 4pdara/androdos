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
                StatusText.Text = "microG כבוי. הקבצים שלו נמחקו.";
                return;
            }
            if (library.Settings.Google)
            {
                AppMessageDialog.ShowInfo(this, "שירותי Google פעילים", "microG ושירותי Google לא יכולים לפעול יחד. כבה את שירותי Google ונסה שוב.");
                return;
            }
            if (!library.EngineConfigured() || !library.EngineSupportsMicroG(EngineBundle.Open(library.Settings.EngineBundle)))
            {
                AppMessageDialog.ShowInfo(this, "צריך מנוע חדש יותר", "מנוע ההרצה המותקן עדיין לא תומך ב־microG. עדכן את AndroDos ונסה שוב.");
                return;
            }
            if (!AppMessageDialog.Confirm(this, "להפעיל את microG?",
                    "microG הוא פרויקט קוד פתוח עצמאי שמחליף חלק משירותי Google. הוא לא של Google ולא של AndroDos.\n\n" +
                    $"• יורדים {FormatHelper.FormatBytes(MicroG.TotalBytes)} מהאתר של microG, והחתימה נבדקת.\n" +
                    "• אפליקציות יראו את microG במקום Google Play Services, כולל התעודה שהן מחפשות. חלק מהן יתחילו לעבוד, ולא כולן.\n" +
                    "• microG עשוי לפנות לשרתים של Google, למשל כשאפליקציה מבקשת התראות.\n" +
                    "• אין אישור מכשיר (Play Integrity ו־SafetyNet), ולכן אפליקציות בנק ותשלום שדורשות אותו לא יעבדו.\n\n" +
                    "אפשר לכבות בכל רגע. השינוי חל על אפליקציות שתפתח מעכשיו.", "הורד והפעל", "ביטול")) return;
            SettingsPage.ShowMicroGProgress(0);
            await library.MicroG.InstallAsync(new Progress<double>(SettingsPage.ShowMicroGProgress));
            library.SaveSettings(library.Settings with { MicroG = true });
            StatusText.Text = "microG פעיל.";
        }
        catch (Exception e) when (e is IOException or HttpRequestException or InvalidDataException or UnauthorizedAccessException or OperationCanceledException or InvalidOperationException)
        {
            AppMessageDialog.ShowError(this, "microG לא הופעל", e is InvalidDataException
                ? "הקובץ שירד אינו הקובץ החתום של microG, ולכן נמחק."
                : "ההורדה נכשלה. בדוק את החיבור לאינטרנט ואת המקום הפנוי בדיסק, ונסה שוב.", e.Message);
        }
        finally
        {
            microGBusy = false;
            RefreshAll();
        }
    }
}
