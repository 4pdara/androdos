namespace AndroDos.Core;

// An app that goes on after its window closed (art/framework/BACKGROUND-HOST.md). Nothing here may promise the messages
// that a sender pushes through Google.
public static partial class Strings
{
    public static string BackgroundTitle => T("סגירת החלון", "Closing the window", "Fermeture de la fenêtre");
    public static string KeepRunning => T("להמשיך לפעול ברקע", "Keep running in the background", "Continuer en arrière-plan");
    public static string KeepRunningHelp => T(
        "מה עושה סגירת החלון של האפליקציה הזו",
        "What closing the window of this app does",
        "Ce que fait la fermeture de la fenêtre de cette application");
    public static string KeepRunningOffText => T(
        "סגירת החלון סוגרת את האפליקציה. התראות, תזכורות ושעונים מעוררים שלה לא יגיעו עד שתיפתח שוב.",
        "Closing the window closes the app. Its notifications, reminders and alarms do not arrive until it is opened again.",
        "Fermer la fenêtre ferme l’application. Ses notifications, rappels et alarmes n’arrivent plus jusqu’à sa prochaine ouverture.");
    public static string KeepRunningOnText => T(
        "סגירת החלון מסתירה את האפליקציה, והיא ממשיכה לפעול, עם התזכורות והשעונים המעוררים שקבעה. הסמל שלה מופיע ליד השעון של Windows, לפעמים מאחורי החץ: לחיצה עליו פותחת אותה, ולחיצה ימנית מאפשרת לסגור אותה לגמרי.\n\nכל עוד היא פועלת היא משתמשת בזיכרון של המחשב. המצלמה כבויה ברקע, והמיקרופון והמיקום ממשיכים רק אם היו בשימוש כשהחלון נסגר. כשהמחשב ישן או כבוי שום דבר לא פועל.",
        "Closing the window hides the app and it keeps running, with the reminders and alarms it has set. Its icon is next to the Windows clock, sometimes behind the arrow: a click opens it, and a right click lets you close it completely.\n\nWhile it runs it uses the computer’s memory. In the background the camera is off, and the microphone and the location go on only if they were in use when the window was closed. Nothing runs while the computer sleeps or is off.",
        "Fermer la fenêtre masque l’application, qui continue de fonctionner, avec les rappels et les alarmes qu’elle a programmés. Son icône se trouve près de l’horloge de Windows, parfois derrière la flèche : un clic l’ouvre, et un clic droit permet de la fermer complètement.\n\nTant qu’elle fonctionne, elle utilise la mémoire de l’ordinateur. En arrière-plan, la caméra est éteinte, et le micro et la position ne continuent que s’ils étaient utilisés à la fermeture de la fenêtre. Rien ne fonctionne quand l’ordinateur est en veille ou éteint.");
    public static string KeepRunningOldEngine => T(
        "המנוע המותקן לא יודע להמשיך אפליקציה ברקע. עדכון של AndroDos יוסיף את זה.",
        "The installed engine cannot keep an app in the background. An update of AndroDos adds this.",
        "Le moteur installé ne sait pas garder une application en arrière-plan. Une mise à jour d’AndroDos ajoute cette possibilité.");
    public static string KeepRunningSaved(object? app) => T(
        $"\"{app}\" תמשיך לפעול ברקע אחרי סגירת החלון.",
        $"“{app}” will keep running in the background after its window is closed.",
        $"« {app} » continuera en arrière-plan après la fermeture de sa fenêtre.");
    public static string ClosesWithWindowSaved(object? app) => T(
        $"\"{app}\" תיסגר עם החלון שלה.",
        $"“{app}” will close with its window.",
        $"« {app} » se fermera avec sa fenêtre.");
    public static string StatusInBackground => T("פועל ברקע", "In the background", "En arrière-plan");
    public static string BackgroundNow => T("פועלות עכשיו ברקע", "Running in the background now", "En arrière-plan actuellement");
    public static string BackgroundNowText => T(
        "החלונות שלהן סגורים, והן ממשיכות לפעול.",
        "Their windows are closed and they keep running.",
        "Leurs fenêtres sont fermées et elles continuent de fonctionner.");
    public static string CloseNamed(object? app) => T($"סגור את {app}", $"Close {app}", $"Fermer {app}");
    public static string BackgroundRowName(object? app) => T($"{app}, פועל ברקע", $"{app}, in the background", $"{app}, en arrière-plan");
    public static string ClosingApp(object? app) => T($"סוגר את \"{app}\"…", $"Closing “{app}”…", $"Fermeture de « {app} »…");
    public static string AppNotClosed(object? app) => T($"\"{app}\" לא נסגרה", $"“{app}” did not close", $"« {app} » ne s’est pas fermée");
    public static string AppNotClosedText => T(
        "נסה שוב בעוד רגע. אם זה חוזר, הפעל מחדש את המחשב.",
        "Try again in a moment. If it happens again, restart the computer.",
        "Réessayez dans un instant. Si cela se reproduit, redémarrez l’ordinateur.");
    public static string ClosedFirstNote => T(
        "האפליקציה פועלת עכשיו ברקע, והיא תיסגר קודם.",
        "The app is running in the background now, and it will be closed first.",
        "L’application fonctionne actuellement en arrière-plan et sera d’abord fermée.");
    public static string UpdateBackgroundTitle => T("יש אפליקציות שפועלות ברקע", "Some apps run in the background", "Des applications fonctionnent en arrière-plan");
    public static string UpdateBackgroundText(object? apps) => T(
        $"העדכון מחליף גם את המנוע שמריץ אותן. לסגור אותן ולהמשיך?\n\n{apps}",
        $"The update also replaces the engine that runs them. Close them and continue?\n\n{apps}",
        $"La mise à jour remplace aussi le moteur qui les fait fonctionner. Les fermer et continuer ?\n\n{apps}");
    public static string CloseThemAndGoOn => T("סגור והמשך", "Close and continue", "Fermer et continuer");
}
