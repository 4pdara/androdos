namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the library and the engine. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string GoogleFilesMissing(object? names) => T(
        $"בתיקייה חסרים קבצים שהגרסה הזאת צריכה: {names}.",
        $"The folder is missing files that this version needs: {names}.",
        $"Il manque dans le dossier des fichiers nécessaires à cette version : {names}.");
    public static string GoogleFileDiffers(object? names) => T(
        $"הקובץ {names} אינו זהה לקובץ שהגרסה הזאת מכירה. ייתכן שזו גרסה אחרת, או שהקובץ נפגם בהעתקה.",
        $"The file {names} is not the same as the one this version knows. It may be another version, or it was damaged while being copied.",
        $"Le fichier {names} n’est pas identique à celui que cette version connaît. C’est peut-être une autre version, ou il a été endommagé pendant la copie.");
    public static string GoogleFileSigner(object? names) => T(
        $"הקובץ {names} אינו חתום בחתימה של Google שהגרסה הזאת מכירה.",
        $"The file {names} is not signed with the Google signature that this version knows.",
        $"Le fichier {names} n’est pas signé avec la signature de Google que cette version connaît.");
    public static string GoogleFilePackage(object? names) => T(
        $"הקובץ {names} אינו החבילה או הגרסה הרשומה עבורו.",
        $"The file {names} is not the package or version listed for it.",
        $"Le fichier {names} n’est pas le package ou la version prévus pour lui.");
    public static string GoogleFileProcessor(object? names) => T(
        $"הקובץ {names} מיועד למעבד אחר, ולא למחשב הזה (x86_64).",
        $"The file {names} is for another processor, not for this computer (x86_64).",
        $"Le fichier {names} est destiné à un autre processeur, pas à cet ordinateur (x86_64).");
    public static string GoogleInsideSource => T(
        "אי אפשר לשמור את הקבצים בתוך תיקייה של קוד המקור.",
        "The files cannot be kept inside a source code folder.",
        "Impossible de conserver les fichiers dans un dossier de code source.");
    public static string FailureMissingApi => T(
        "האפליקציה ביקשה יכולת של אנדרואיד שעדיין חסרה ב־AndroDos.",
        "The app asked for an Android feature that AndroDos does not have yet.",
        "L’application a demandé une fonction d’Android qui manque encore dans AndroDos.");
    public static string FailureMemory => T(
        "לא נשאר לאפליקציה מספיק זיכרון.",
        "The app ran out of memory.",
        "L’application n’avait plus assez de mémoire.");
    public static string FailureDisk => T(
        "אין מספיק מקום פנוי בכונן.",
        "There is not enough free space on the drive.",
        "Il n’y a pas assez d’espace libre sur le disque.");
    public static string FailureAppCode => T(
        "הייתה שגיאה בקוד של האפליקציה בזמן שרצה.",
        "There was an error in the app’s own code while it was running.",
        "Une erreur s’est produite dans le code de l’application pendant son exécution.");
    public static string FailureNative => T(
        "רכיב פנימי קרס בזמן שהאפליקציה רצה.",
        "An internal component crashed while the app was running.",
        "Un composant interne s’est arrêté brusquement pendant l’exécution de l’application.");
    public static string FailureNativeIn(object? component) => T(
        $"רכיב פנימי של האפליקציה קרס ({component}).",
        $"An internal component of the app crashed ({component}).",
        $"Un composant interne de l’application s’est arrêté brusquement ({component}).");
    public static string FailureAbort => T(
        "רכיב פנימי של האפליקציה זיהה תקלה ועצר אותה.",
        "An internal component of the app found a fault and stopped it.",
        "Un composant interne de l’application a détecté une erreur et l’a arrêtée.");
    public static string FailureAbortIn(object? component) => T(
        $"רכיב פנימי של האפליקציה ({component}) זיהה תקלה ועצר אותה.",
        $"An internal component of the app ({component}) found a fault and stopped it.",
        $"Un composant interne de l’application ({component}) a détecté une erreur et l’a arrêtée.");
    public static string FailureSelfClosed => T(
        "האפליקציה סגרה את עצמה בלי לומר למה. אפליקציות מסוימות, למשל של בנקים, עושות זאת במכשיר שהן לא מכירות.",
        "The app closed itself without saying why. Some apps, such as banking apps, do this on a device they do not recognise.",
        "L’application s’est fermée d’elle-même sans dire pourquoi. Certaines applications, par exemple bancaires, le font sur un appareil qu’elles ne reconnaissent pas.");
    public static string FailureStart => T(
        "AndroDos לא הצליח להפעיל את האפליקציה.",
        "AndroDos could not start the app.",
        "AndroDos n’a pas pu démarrer l’application.");
    public static string FailureNoScreen => T(
        "לאפליקציה הזו אין מסך משלה. זו תוספת שאפליקציה אחרת פותחת, ולכן אי אפשר לפתוח אותה לבד.",
        "This app has no screen of its own. It is an add-on that another app opens, so it cannot be opened by itself.",
        "Cette application n’a pas d’écran à elle. C’est un module qu’une autre application ouvre : elle ne peut pas être ouverte seule.");
    public static string FailureStillRunning => T(
        "האפליקציה עוד פועלת מההפעלה הקודמת ולא הגיבה. אפשר להמתין דקה ולפתוח אותה שוב.",
        "The app is still running from the last time it was opened and did not respond. Wait a minute, then open it again.",
        "L’application est encore ouverte depuis la dernière fois et n’a pas répondu. Attendez une minute, puis ouvrez-la de nouveau.");
    public static string FailureUnknown => T(
        "הסיבה לא נרשמה ביומן.",
        "The reason was not written to the log.",
        "La raison n’a pas été inscrite dans le journal.");
    public static string RelayTooLarge => T(
        "הדוח גדול מדי לשליחה.",
        "The report is too large to send.",
        "Le rapport est trop volumineux pour être envoyé.");
    public static string RelayTooMany => T(
        "נשלחו כמה דוחות ברצף. אפשר לנסות שוב בעוד דקה.",
        "Several reports were sent in a row. You can try again in a minute.",
        "Plusieurs rapports ont été envoyés à la suite. Vous pouvez réessayer dans une minute.");
    public static string RelayUnavailable => T(
        "שירות הדוחות לא זמין כרגע. אפשר לנסות שוב בעוד כמה דקות.",
        "The report service is not available right now. You can try again in a few minutes.",
        "Le service de rapports n’est pas disponible pour le moment. Vous pouvez réessayer dans quelques minutes.");
    public static string RelayRefused => T(
        "שירות הדוחות לא קיבל את הדוח.",
        "The report service did not accept the report.",
        "Le service de rapports n’a pas accepté le rapport.");
    public static string RelayTimeout => T(
        "שירות הדוחות לא ענה בתוך דקה. כדאי לבדוק את החיבור לאינטרנט ולנסות שוב.",
        "The report service did not answer within a minute. Check the internet connection and try again.",
        "Le service de rapports n’a pas répondu en une minute. Vérifiez la connexion Internet et réessayez.");
    public static string RelayNoConnection => T(
        "לא היה אפשר להתחבר לשירות הדוחות. כדאי לבדוק את החיבור לאינטרנט, ואם יש במחשב סינון או חומת אש, שהם לא חוסמים את AndroDos.",
        "Could not connect to the report service. Check the internet connection and, if this computer has a filter or a firewall, that it does not block AndroDos.",
        "Impossible de se connecter au service de rapports. Vérifiez la connexion Internet et, si l’ordinateur a un filtre ou un pare-feu, qu’il ne bloque pas AndroDos.");
    public static string RelayNotSent => T("הדוח לא נשלח.", "The report was not sent.", "Le rapport n’a pas été envoyé.");
    public static string LibraryChecking => T("בודק את קובץ האפליקציה…", "Checking the app’s file…", "Vérification du fichier de l’application…");
    public static string LibraryCheckingBundle => T(
        "פותח את החבילה, בוחר את החלקים למחשב הזה ומאמת את החתימות…",
        "Opening the bundle, choosing the parts for this computer and checking the signatures…",
        "Ouverture du lot, choix des éléments pour cet ordinateur et vérification des signatures…");
    public static string LibraryVerifying => T(
        "מאמת חתימה וזהות…",
        "Checking signature and identity…",
        "Vérification de la signature et de l’identité…");
    public static string LibraryAdded => T(
        "האפליקציה נוספה לספרייה",
        "The app was added to the library",
        "L’application a été ajoutée à la bibliothèque");
    public static string LibraryLaunchAsked => T(
        "נשלחה בקשת פתיחה. הצלחת ההרצה תלויה בתאימות האפליקציה.",
        "Asked to open the app. Whether it runs depends on how compatible it is.",
        "Demande d’ouverture envoyée. Le résultat dépend de la compatibilité de l’application.");
    public static string LibraryLaunchOldEngine => T(
        "נשלחה בקשת פתיחה. מנוע ההרצה המותקן עדיין לא תומך בגודל חלון לכל אפליקציה, ולכן היא תיפתח בחלון רגיל. כדאי לעדכן את המנוע.",
        "Asked to open the app. The installed engine does not support a window size for each app yet, so it will open in a regular window. We suggest updating the engine.",
        "Demande d’ouverture envoyée. Le moteur installé ne permet pas encore de choisir la taille de fenêtre par application : elle s’ouvrira donc dans une fenêtre normale. Nous vous conseillons de mettre à jour le moteur.");
    public static string LibraryEngineFailed => T(
        "מנוע ההרצה נסגר עם שגיאה. פרטים ביומן המקומי.",
        "The engine closed with an error. The details are in the log on this computer.",
        "Le moteur s’est fermé avec une erreur. Les détails sont dans le journal sur cet ordinateur.");

    public static string VersionBeta(object? version, object? beta) => T($"{version} בטא {beta}", $"{version} beta {beta}", $"{version} bêta {beta}");
}
