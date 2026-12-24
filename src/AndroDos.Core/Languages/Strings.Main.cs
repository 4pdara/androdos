namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the window around the screens. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string MainWindowTitle => T("AndroDos — אנדרודוס", "AndroDos", "AndroDos");
    public static string Beta => T("בטא", "Beta", "Bêta");
    public static string NavAppsTip => T("אפליקציות מותקנות (Ctrl+1)", "Installed apps (Ctrl+1)", "Applications installées (Ctrl+1)");
    public static string NavStoreTip => T("חנות (Ctrl+4)", "Store (Ctrl+4)", "Boutique (Ctrl+4)");
    public static string NavInstallTip => T(
        "התקנת קובץ APK (Ctrl+2 או Ctrl+O)",
        "Install an APK file (Ctrl+2 or Ctrl+O)",
        "Installer un fichier APK (Ctrl+2 ou Ctrl+O)");
    public static string NavSettingsTip => T("הגדרות (Ctrl+3 או Ctrl+,)", "Settings (Ctrl+3 or Ctrl+,)", "Paramètres (Ctrl+3 ou Ctrl+,)");
    public static string NavReportTip => T("דיווח תקלה (Ctrl+R)", "Report a problem (Ctrl+R)", "Signaler un problème (Ctrl+R)");
    public static string SystemStatus => T("מצב המערכת", "System status", "État du système");
    public static string SystemIsolation => T("בידוד:", "Isolation:", "Isolation :");
    public static string SystemEngine => T("מנוע:", "Engine:", "Moteur :");
    public static string SystemGraphics => T("גרפיקה:", "Graphics:", "Graphismes :");
    public static string SystemUpdates => T("עדכונים:", "Updates:", "Mises à jour :");
    public static string UpdatesAutomatic => T("אוטומטיים", "Automatic", "Automatiques");
    public static string SystemGoogle => T("שירותי גוגל:", "Google services:", "Services Google :");
    public static string GoogleNotIncluded => T("לא כלולים", "Not included", "Non inclus");
    public static string SandboxActive => T("ארגז חול פעיל", "Sandbox active", "Bac à sable actif");
    public static string WithoutGoogle => T("ללא שירותי גוגל", "No Google services", "Sans services Google");
    public static string Version => T("גרסה", "Version", "Version");
    public static string Working => T("הפעולה מתבצעת", "Working", "Opération en cours");
    public static string CancelDownload => T("ביטול ההורדה", "Cancel download", "Annuler le téléchargement");
    public static string DownloadProgress => T("התקדמות ההורדה", "Download progress", "Progression du téléchargement");
    public static string Ready => T("מוכן", "Ready", "Prêt");
    public static string AlreadyOpen => T(
        "AndroDos כבר פתוח עבור הספרייה הזו.",
        "AndroDos is already open for this library.",
        "AndroDos est déjà ouvert pour cette bibliothèque.");
    public static string UnexpectedError => T("אירעה שגיאה בלתי צפויה", "An unexpected error occurred", "Une erreur inattendue s’est produite");
    public static string UnexpectedErrorText => T(
        "הפעולה נקטעה עקב תקלה מקומית. אפשר להמשיך לעבוד או לשמור דוח אבחון.",
        "The action was interrupted by a fault on this computer. You can keep working or save a diagnostic report.",
        "L’action a été interrompue par une erreur sur cet ordinateur. Vous pouvez continuer ou enregistrer un rapport de diagnostic.");
    public static string ConfirmRemoveAndDelete => T("כן, הסר ומחק", "Yes, remove and delete", "Oui, retirer et supprimer");
    public static string UpdateNone => T("זו הגרסה העדכנית ביותר.", "This is the latest version.", "C’est la dernière version.");
    public static string UpdateNotInstalled => T("העדכון לא הותקן", "The update was not installed", "La mise à jour n’est pas installée");
    public static string UpdateChecking => T("בודק אם יש גרסה חדשה…", "Checking for a new version…", "Recherche d’une nouvelle version…");
    public static string LookIconsShown => T(
        "האפליקציות מוצגות כסמלים.",
        "The apps are shown as icons.",
        "Les applications sont affichées en icônes.");
    public static string LookCardsShown => T(
        "האפליקציות מוצגות ככרטיסים.",
        "The apps are shown as cards.",
        "Les applications sont affichées en cartes.");
    public static string GoogleCloseFirst => T("סגור קודם את האפליקציות", "Close the apps first", "Fermez d’abord les applications");
    public static string GoogleInUse => T(
        "שירותי Google עדיין בשימוש. סגור את כל האפליקציות, חכה כחצי דקה ונסה שוב.",
        "Google services are still in use. Close all the apps, wait half a minute and try again.",
        "Les services Google sont encore utilisés. Fermez toutes les applications, attendez une demi-minute et réessayez.");
    public static string GoogleTurnOffTitle => T("לכבות את שירותי Google?", "Turn off Google services?", "Désactiver les services Google ?");
    public static string GoogleTurnOffText => T(
        "הקבצים של שירותי Google וכל מה שהם שמרו במחשב הזה יימחקו, כולל חשבונות שנכנסת אליהם. האפליקציות שלך והנתונים שלהן יישארו.",
        "The files of Google services and everything they saved on this computer will be deleted, including the accounts you signed in to. Your apps and their data will stay.",
        "Les fichiers des services Google et tout ce qu’ils ont enregistré sur cet ordinateur seront supprimés, y compris les comptes auxquels vous êtes connecté. Vos applications et leurs données resteront.");
    public static string GoogleTurnOff => T("כבה ומחק", "Turn off and delete", "Désactiver et supprimer");
    public static string GoogleOffDone => T(
        "שירותי Google כבויים. הקבצים והחשבונות נמחקו.",
        "Google services are off. The files and the accounts were deleted.",
        "Les services Google sont désactivés. Les fichiers et les comptes ont été supprimés.");
    public static string GoogleOffPartly => T(
        "שירותי Google כבויים, אבל חלק מהקבצים עדיין בשימוש. הדלק וכבה שוב אחרי שכל האפליקציות נסגרו.",
        "Google services are off, but some of the files are still in use. Turn them on and off again after all the apps have closed.",
        "Les services Google sont désactivés, mais certains fichiers sont encore utilisés. Activez-les puis désactivez-les de nouveau quand toutes les applications seront fermées.");
    public static string MicroGIsOn => T("microG פעיל", "microG is on", "microG est actif");
    public static string GoogleNotWithMicroG => T(
        "microG ושירותי Google לא יכולים לפעול יחד. כבה את microG ונסה שוב.",
        "microG and Google services cannot run together. Turn off microG and try again.",
        "microG et les services Google ne peuvent pas fonctionner ensemble. Désactivez microG et réessayez.");
    public static string NewerEngineNeeded => T("צריך מנוע חדש יותר", "A newer engine is needed", "Un moteur plus récent est nécessaire");
    public static string GoogleOldEngine => T(
        "מנוע ההרצה המותקן עדיין לא תומך בשירותי Google. עדכן את AndroDos ונסה שוב.",
        "The installed engine does not support Google services yet. Update AndroDos and try again.",
        "Le moteur installé ne prend pas encore en charge les services Google. Mettez AndroDos à jour et réessayez.");
    public static string GoogleChooseFolder => T(
        "בחר את התיקייה עם הקבצים של Google",
        "Choose the folder with Google’s files",
        "Choisissez le dossier contenant les fichiers de Google");
    public static string GoogleCheckingFiles => T("בודק את הקבצים…", "Checking the files…", "Vérification des fichiers…");
    public static string GoogleCheckingFilesPart(object? percent) => T(
        $"בודק את הקבצים… {percent}",
        $"Checking the files… {percent}",
        $"Vérification des fichiers… {percent}");
    public static string GoogleOnDone => T(
        "שירותי Google פעילים באפליקציות שתפתח מעכשיו.",
        "Google services are on for the apps you open from now on.",
        "Les services Google sont actifs dans les applications que vous ouvrirez désormais.");
    public static string GoogleNotTurnedOn => T(
        "שירותי Google לא הופעלו",
        "Google services were not turned on",
        "Les services Google ne sont pas activés");
    public static string GoogleCopyFailed => T(
        "לא היה אפשר להעתיק את הקבצים. בדוק שהתיקייה נפתחת, שיש מקום פנוי בדיסק ושכל האפליקציות סגורות, ונסה שוב.",
        "The files could not be copied. Check that the folder opens, that there is free space on the disk and that all the apps are closed, and try again.",
        "Impossible de copier les fichiers. Vérifiez que le dossier s’ouvre, qu’il reste de l’espace sur le disque et que toutes les applications sont fermées, puis réessayez.");
    public static string MicroGOffDone => T(
        "microG כבוי. הקבצים שלו נמחקו.",
        "microG is off. Its files were deleted.",
        "microG est désactivé. Ses fichiers ont été supprimés.");
    public static string MicroGOffPartly => T(
        "כבוי, אבל חלק מהקבצים עדיין בשימוש ולא נמחקו. הדלק וכבה שוב אחרי שכל האפליקציות נסגרו.",
        "It is off, but some of the files are still in use and were not deleted. Turn it on and off again after all the apps have closed.",
        "C’est désactivé, mais certains fichiers sont encore utilisés et n’ont pas été supprimés. Activez puis désactivez de nouveau quand toutes les applications seront fermées.");
    public static string MicroGInUse => T(
        "microG עדיין בשימוש. סגור את כל האפליקציות, חכה כחצי דקה ונסה שוב.",
        "microG is still in use. Close all the apps, wait half a minute and try again.",
        "microG est encore utilisé. Fermez toutes les applications, attendez une demi-minute et réessayez.");
    public static string MicroGTurnOffTitle => T("לכבות את microG?", "Turn off microG?", "Désactiver microG ?");
    public static string MicroGTurnOffText => T(
        "הקבצים של microG וכל מה שהוא שמר במחשב הזה יימחקו, כולל חשבונות Google שנכנסת אליהם. האפליקציות שלך והנתונים שלהן יישארו.",
        "The files of microG and everything it saved on this computer will be deleted, including the Google accounts you signed in to. Your apps and their data will stay.",
        "Les fichiers de microG et tout ce qu’il a enregistré sur cet ordinateur seront supprimés, y compris les comptes Google auxquels vous êtes connecté. Vos applications et leurs données resteront.");
    public static string MicroGAccountOnTitle => T("להפעיל חשבון Google והתראות?", "Turn on a Google account and notifications?", "Activer un compte Google et les notifications ?");
    public static string MicroGAccountOnText => T(
        "microG ירשום את המחשב הזה אצל Google, כמו טלפון אנדרואיד חדש.\n\n" +
        "• Google תקבל את כתובת ה־IP, השפה, אזור הזמן, גודל המסך, יכולות המכשיר וגרסת אנדרואיד, ותראה שהמכשיר הוא AndroDos.\n" +
        "• microG מוסיף לרישום פרטי טלפון שהוא ממציא: מספר מכשיר, כתובת Wi‑Fi ומפעיל סלולרי. אלה לא הפרטים שלך.\n" +
        "• אם תיכנס לחשבון, Google תדע גם איזה חשבון ואילו אפליקציות משתמשות בו.\n" +
        "• את הסיסמה כותבים בדף של Google. החשבון נשמר במחשב הזה, ולא נשלח אלינו.\n" +
        "• microG הוא לא תוכנה של Google. Google עשויה לבקש אימות נוסף או לחסום את הכניסה, ולכן מומלץ לנסות קודם עם חשבון שאינו החשבון הראשי שלך.\n\n" +
        "אפשר לכבות בכל רגע, ואז החשבונות נמחקים מהמחשב הזה.",
        "microG will register this computer with Google, like a new Android phone.\n\n" +
        "• Google will receive the IP address, the language, the time zone, the screen size, the device’s capabilities and the Android version, and will see that the device is AndroDos.\n" +
        "• microG adds phone details that it makes up: a device number, a Wi‑Fi address and a mobile operator. They are not yours.\n" +
        "• If you sign in to an account, Google will also know which account it is and which apps use it.\n" +
        "• You type the password on Google’s own page. The account is kept on this computer and is not sent to us.\n" +
        "• microG is not software by Google. Google may ask for more verification or block the sign-in, so it is better to try first with an account that is not your main one.\n\n" +
        "You can turn it off at any time, and then the accounts are deleted from this computer.",
        "microG enregistrera cet ordinateur auprès de Google, comme un nouveau téléphone Android.\n\n" +
        "• Google recevra l’adresse IP, la langue, le fuseau horaire, la taille de l’écran, les capacités de l’appareil et la version d’Android, et verra que l’appareil est AndroDos.\n" +
        "• microG ajoute des informations de téléphone qu’il invente : un numéro d’appareil, une adresse Wi‑Fi et un opérateur mobile. Ce ne sont pas les vôtres.\n" +
        "• Si vous vous connectez à un compte, Google saura aussi quel compte et quelles applications l’utilisent.\n" +
        "• Le mot de passe se saisit sur la page de Google. Le compte est conservé sur cet ordinateur et ne nous est pas envoyé.\n" +
        "• microG n’est pas un logiciel de Google. Google peut demander une vérification supplémentaire ou bloquer la connexion ; mieux vaut donc essayer d’abord avec un compte qui n’est pas votre compte principal.\n\n" +
        "Vous pouvez le désactiver à tout moment ; les comptes sont alors supprimés de cet ordinateur.");
    public static string MicroGAccountAgree => T("אני מסכים, הפעל", "I agree, turn on", "J’accepte, activer");
    public static string MicroGAccountOnDone => T("חשבון Google והתראות פעילים.", "Google account and notifications are on.", "Compte Google et notifications actifs.");
    public static string MicroGAccountOffTitle => T("לכבות חשבון Google והתראות?", "Turn off the Google account and notifications?", "Désactiver le compte Google et les notifications ?");
    public static string MicroGAccountOffText => T(
        "החשבונות שנכנסת אליהם וההרשמה להתראות יימחקו מהמחשב הזה. החשבון עצמו אצל Google לא משתנה. האפליקציות שלך והנתונים שלהן יישארו.",
        "The accounts you signed in to and the registration for notifications will be deleted from this computer. The account itself at Google does not change. Your apps and their data will stay.",
        "Les comptes auxquels vous êtes connecté et l’inscription aux notifications seront supprimés de cet ordinateur. Le compte lui-même chez Google ne change pas. Vos applications et leurs données resteront.");
    public static string MicroGAccountOffDone => T(
        "חשבון Google והתראות כבויים, והחשבונות נמחקו מהמחשב.",
        "Google account and notifications are off, and the accounts were deleted from this computer.",
        "Compte Google et notifications désactivés ; les comptes ont été supprimés de cet ordinateur.");
    public static string MicroGPushOnTitle => T("לקבל התראות גם לאפליקציות סגורות?", "Get notifications of closed apps too?", "Recevoir aussi les notifications des applications fermées ?");
    public static string MicroGPushOnText => T(
        "כדי שהתראה תגיע גם כשאף אפליקציה לא פתוחה:\n\n" +
        "• microG ימשיך לפעול ברקע, ויתחיל לבד כשנכנסים ל־Windows. הוא תופס כמה מאות מגה־בייט של זיכרון.\n" +
        "• החיבור שלו ל־Google נשאר פתוח כל זמן שהמחשב פועל.\n" +
        "• כשמגיעה הודעה לאפליקציה סגורה, האפליקציה מתחילה בלי חלון, עם סמל ליד השעון, ונסגרת לבד כשאין לה עוד מה לעשות.\n\n" +
        "אפשר לכבות בכל רגע.",
        "So that a notification comes also when no app is open:\n\n" +
        "• microG will go on running in the background, and will start by itself when you sign in to Windows. It takes a few hundred megabytes of memory.\n" +
        "• Its connection to Google stays open as long as the computer is on.\n" +
        "• When a message comes for a closed app, the app starts without a window, with an icon beside the clock, and closes by itself when it has nothing more to do.\n\n" +
        "You can turn it off at any time.",
        "Pour qu’une notification arrive même si aucune application n’est ouverte :\n\n" +
        "• microG continuera de fonctionner en arrière-plan et démarrera seul à l’ouverture de session Windows. Il occupe quelques centaines de mégaoctets de mémoire.\n" +
        "• Sa connexion à Google reste ouverte tant que l’ordinateur est allumé.\n" +
        "• Quand un message arrive pour une application fermée, elle démarre sans fenêtre, avec une icône près de l’horloge, et se ferme seule quand elle n’a plus rien à faire.\n\n" +
        "Vous pouvez le désactiver à tout moment.");
    public static string MicroGPushAgree => T("הפעל", "Turn on", "Activer");
    public static string MicroGPushOnDone => T("התראות יגיעו גם לאפליקציות סגורות.", "Notifications will come to closed apps too.", "Les applications fermées recevront aussi leurs notifications.");
    public static string MicroGPushOffDone => T("microG לא יפעל עוד בלי אפליקציה פתוחה.", "microG will no longer run without an open app.", "microG ne fonctionnera plus sans application ouverte.");
    public static string MicroGPushFailed => T(
        "microG לא התחיל לפעול ברקע. נסה שוב, ואם זה חוזר, שלח דיווח על תקלה.",
        "microG did not start in the background. Try again, and if it happens again, report a problem.",
        "microG n’a pas démarré en arrière-plan. Réessayez et, si cela se reproduit, signalez un problème.");
    public static string GoogleIsOn => T("שירותי Google פעילים", "Google services are on", "Les services Google sont actifs");
    public static string MicroGNotWithGoogle => T(
        "microG ושירותי Google לא יכולים לפעול יחד. כבה את שירותי Google ונסה שוב.",
        "microG and Google services cannot run together. Turn off Google services and try again.",
        "microG et les services Google ne peuvent pas fonctionner ensemble. Désactivez les services Google et réessayez.");
    public static string MicroGOldEngine => T(
        "מנוע ההרצה המותקן עדיין לא תומך ב־microG. עדכן את AndroDos ונסה שוב.",
        "The installed engine does not support microG yet. Update AndroDos and try again.",
        "Le moteur installé ne prend pas encore en charge microG. Mettez AndroDos à jour et réessayez.");
    public static string MicroGTurnOnTitle => T("להפעיל את microG?", "Turn on microG?", "Activer microG ?");
    public static string DownloadAndTurnOn => T("הורד והפעל", "Download and turn on", "Télécharger et activer");
    public static string MicroGOnDone => T("microG פעיל.", "microG is on.", "microG est actif.");
    public static string MicroGNotTurnedOn => T("microG לא הופעל", "microG was not turned on", "microG n’est pas activé");
    public static string MicroGWrongFile => T(
        "הקובץ שירד אינו הקובץ החתום של microG, ולכן נמחק.",
        "The downloaded file is not the one signed by microG, so it was deleted.",
        "Le fichier téléchargé n’est pas celui signé par microG ; il a donc été supprimé.");
    public static string AppAlreadyOpen(object? app) => T(
        $"האפליקציה \"{app}\" כבר פתוחה.",
        $"The app “{app}” is already open.",
        $"L’application « {app} » est déjà ouverte.");
    public static string UpdateFound(object? version) => T(
        $"גרסה חדשה זמינה: {version}.",
        $"A new version is available: {version}.",
        $"Une nouvelle version est disponible : {version}.");
    public static string UpdateBadAnswer => T(
        "התשובה משרת העדכונים לא תקינה, ולכן לא הוצע עדכון. אפשר לנסות שוב מאוחר יותר.",
        "The answer from the update server is not valid, so no update was offered. You can try again later.",
        "La réponse du serveur de mise à jour n’est pas valide ; aucune mise à jour n’a donc été proposée. Vous pouvez réessayer plus tard.");
    public static string UpdateNoConnection => T(
        "לא הצלחנו להגיע לשרת העדכונים. בדוק את החיבור לאינטרנט ונסה שוב.",
        "We could not reach the update server. Check the internet connection and try again.",
        "Impossible de joindre le serveur de mise à jour. Vérifiez la connexion Internet et réessayez.");
    public static string UpdateTo(object? version) => T(
        $"עדכון לגרסה {version}",
        $"Update to version {version}",
        $"Mise à jour vers la version {version}");
    public static string UpdateAppsOpen => T("יש אפליקציות פתוחות", "Some apps are open", "Des applications sont ouvertes");
    public static string UpdateAppsOpenText => T(
        "העדכון מחליף גם את המנוע שמריץ אותן. סגור את כל האפליקציות שפתחת ב־AndroDos ונסה שוב.",
        "The update also replaces the engine that runs them. Close all the apps you opened in AndroDos and try again.",
        "La mise à jour remplace aussi le moteur qui les fait fonctionner. Fermez toutes les applications ouvertes dans AndroDos et réessayez.");
    public static string UpdateConfirmText(object? size) => T(
        $"יורד קובץ של {size}. בסוף ההורדה AndroDos ייסגר, יתעדכן וייפתח שוב. האפליקציות והנתונים שלך נשארים כמו שהם.",
        $"A file of {size} will be downloaded. AndroDos will then close, update and open again. Your apps and data stay as they are.",
        $"Un fichier de {size} va être téléchargé. AndroDos se fermera ensuite, se mettra à jour et se rouvrira. Vos applications et vos données restent telles quelles.");
    public static string UpdateAppOpened => T(
        "נפתחה אפליקציה בזמן ההורדה. סגור אותה ונסה שוב; הקובץ כבר ירד.",
        "An app was opened during the download. Close it and try again; the file is already here.",
        "Une application a été ouverte pendant le téléchargement. Fermez-la et réessayez ; le fichier est déjà téléchargé.");
    public static string UpdateInstalling => T("מתקין את העדכון…", "Installing the update…", "Installation de la mise à jour…");
    public static string UpdateKeptOld => T(
        "העדכון לא הותקן. הגרסה הנוכחית ממשיכה לעבוד.",
        "The update was not installed. The current version keeps working.",
        "La mise à jour n’est pas installée. La version actuelle continue de fonctionner.");
    public static string UpdateWrongFile => T(
        "הקובץ שירד אינו זהה לקובץ שחתום על ידי AndroDos, ולכן לא הופעל. אפשר לנסות שוב.",
        "The downloaded file is not the same as the one signed by AndroDos, so it was not run. You can try again.",
        "Le fichier téléchargé n’est pas identique à celui signé par AndroDos ; il n’a donc pas été exécuté. Vous pouvez réessayer.");
    public static string UpdateInterrupted => T(
        "ההורדה או ההתקנה נקטעה. בדוק את החיבור לאינטרנט ואת המקום הפנוי בדיסק, ונסה שוב.",
        "The download or the installation was interrupted. Check the internet connection and the free space on the disk, and try again.",
        "Le téléchargement ou l’installation a été interrompu. Vérifiez la connexion Internet et l’espace libre sur le disque, puis réessayez.");
    public static string VersionLine(object? version) => T(
        $"גרסה {version} • Windows x64",
        $"Version {version} • Windows x64",
        $"Version {version} • Windows x64");
    public static string GraphicsSoftwareShort => T("ציור תוכנה", "Software", "Logiciel");
    public static string GraphicsAutoShort => T("GPU אוטומטי", "Automatic GPU", "GPU automatique");
    public static string UpdatesAutoShort => T("אוטומטיים", "Automatic", "Automatiques");
    public static string UpdatesManualShort => T("ידניים", "Manual", "Manuelles");
    public static string GoogleOnShort => T("פעילים", "On", "Actifs");
    public static string GoogleOffShort => T("לא כלולים", "Not included", "Non inclus");
    public static string NoticeWithGoogle => T("עם שירותי גוגל", "With Google services", "Avec services Google");
    public static string NoticeWithMicroG => T(
        "microG במקום שירותי גוגל",
        "microG instead of Google services",
        "microG au lieu des services Google");
    public static string ActionNotCompleted => T("הפעולה לא הושלמה", "The action was not completed", "L’action n’est pas terminée");
    public static string ChooseEngineToInstall => T(
        "בחר את תיקיית מנוע AndroDos כדי להשלים התקנה.",
        "Choose the AndroDos engine folder to finish installing.",
        "Choisissez le dossier du moteur AndroDos pour terminer l’installation.");
    public static string AppAddedStatus(object? app, object? state) => T(
        $"האפליקציה \"{app}\" נוספה לספרייה (מצב: {state}).",
        $"The app “{app}” was added to the library (status: {state}).",
        $"L’application « {app} » a été ajoutée à la bibliothèque (état : {state}).");
    public static string AlreadyInstalledTitle(object? app) => T(
        $"\"{app}\" כבר מותקנת",
        $"“{app}” is already installed",
        $"« {app} » est déjà installée");
    public static string AlreadyInstalledText(object? version) => T(
        $"גרסה {version} של האפליקציה כבר נמצאת ב-AndroDos, ולכן אין צורך להתקין אותה שוב.",
        $"Version {version} of the app is already in AndroDos, so there is no need to install it again.",
        $"La version {version} de l’application est déjà dans AndroDos : inutile de la réinstaller.");
    public static string AlreadyInstalledOtherText(object? version) => T(
        $"גרסה {version} של האפליקציה כבר מותקנת, אבל הקובץ שבחרת שונה מהקובץ שהותקן. להחליף את האפליקציה בקובץ הזה? הנתונים שלה יישמרו.",
        $"Version {version} of the app is already installed, but the file you chose is not the one it was installed from. Replace the app with this file? Its data is kept.",
        $"La version {version} de l’application est déjà installée, mais le fichier choisi n’est pas celui d’origine. Remplacer l’application par ce fichier ? Ses données sont conservées.");
    public static string OpenInstalled => T("פתח את האפליקציה", "Open the app", "Ouvrir l’application");
    public static string ReplaceInstalled => T("החלף", "Replace", "Remplacer");
    public static string AppNotInstalled => T(
        "לא ניתן להתקין את האפליקציה",
        "The app could not be installed",
        "Impossible d’installer l’application");
    public static string AppNotOpened(object? app) => T(
        $"לא ניתן לפתוח את \"{app}\"",
        $"“{app}” could not be opened",
        $"Impossible d’ouvrir « {app} »");
    public static string CrashDetail(object? reason, object? code) => T(
        $"האפליקציה נסגרה באופן לא צפוי. {reason} (סוג התקלה: {code})",
        $"The app closed unexpectedly. {reason} (type of fault: {code})",
        $"L’application s’est fermée de façon inattendue. {reason} (type d’erreur : {code})");
    public static string ClosedNoWindow => T(
        "האפליקציה נסגרה בלי שנפתח לה חלון.",
        "The app closed without opening a window.",
        "L’application s’est fermée sans ouvrir de fenêtre.");
    public static string CrashStatus(object? app, object? reason) => T(
        $"האפליקציה \"{app}\" נסגרה באופן לא צפוי. {reason}",
        $"The app “{app}” closed unexpectedly. {reason}",
        $"L’application « {app} » s’est fermée de façon inattendue. {reason}");
    public static string ClosedNoWindowStatus(object? app) => T(
        $"האפליקציה \"{app}\" נסגרה בלי שנפתח לה חלון.",
        $"The app “{app}” closed without opening a window.",
        $"L’application « {app} » s’est fermée sans ouvrir de fenêtre.");
    public static string ClosedStatus(object? app) => T(
        $"האפליקציה \"{app}\" נסגרה.",
        $"The app “{app}” closed.",
        $"L’application « {app} » s’est fermée.");
    public static string AppIsOpen(object? app) => T($"\"{app}\" פתוחה עכשיו", $"“{app}” is open now", $"« {app} » est ouverte");
    public static string AppIsOpenText => T(
        "סגור את החלון שלה, ואז הסר אותה.",
        "Close its window, and then remove it.",
        "Fermez sa fenêtre, puis retirez-la.");
    public static string AppIsOpenClearText => T(
        "סגור את החלון שלה, ואז נקה את הנתונים.",
        "Close its window, and then clear its data.",
        "Fermez sa fenêtre, puis effacez ses données.");
    public static string RemoveTitle(object? app) => T($"הסרת \"{app}\"", $"Remove “{app}”", $"Retirer « {app} »");
    public static string RemoveText(object? app) => T(
        $"להסיר את \"{app}\" ולמחוק את כל הנתונים שלה מהמחשב?\n\nיימחקו גם קבצים שהאפליקציה הורידה או שמרה באחסון שלה, ועותק ההתקנה ש־AndroDos שמר. קובץ APK שהורדת בעצמך, ועותקים של קבצים שנשמרו בתיקיית ההורדות של Windows, נשארים במקומם. אי אפשר לבטל את המחיקה.",
        $"Remove “{app}” and delete all its data from the computer?\n\nFiles that the app downloaded or saved in its own storage will also be deleted, and so will the installation copy that AndroDos kept. An APK file you downloaded yourself, and copies of files saved in the Windows Downloads folder, stay where they are. This cannot be undone.",
        $"Retirer « {app} » et supprimer toutes ses données de l’ordinateur ?\n\nLes fichiers que l’application a téléchargés ou enregistrés dans son propre stockage seront aussi supprimés, ainsi que la copie d’installation conservée par AndroDos. Un fichier APK que vous avez téléchargé vous-même et les copies de fichiers placées dans le dossier Téléchargements de Windows restent en place. Cette suppression est définitive.");
    public static string Removing(object? app) => T($"מסיר את \"{app}\"…", $"Removing “{app}”…", $"Retrait de « {app} »…");
    public static string Removed(object? app) => T(
        $"האפליקציה \"{app}\" והנתונים שלה נמחקו.",
        $"The app “{app}” and its data were deleted.",
        $"L’application « {app} » et ses données ont été supprimées.");
    public static string RemovedPartly(object? app, object? folder) => T(
        $"האפליקציה \"{app}\" הוסרה, אבל חלק מהקבצים שלה לא נמחקו. הם בתיקייה {folder}.",
        $"The app “{app}” was removed, but some of its files were not deleted. They are in the folder {folder}.",
        $"L’application « {app} » a été retirée, mais certains de ses fichiers n’ont pas été supprimés. Ils se trouvent dans le dossier {folder}.");
    public static string RemoveFailed => T("לא ניתן להסיר את האפליקציה", "The app could not be removed", "Impossible de retirer l’application");
    public static string ClearTitle(object? app) => T($"ניקוי נתוני \"{app}\"", $"Clear the data of “{app}”", $"Effacer les données de « {app} »");
    public static string ClearText(object? app) => T(
        $"למחוק את כל הנתונים המקומיים השמורים בתיקיית האפליקציה \"{app}\"?\n\nפעולה זו אינה ניתנת לביטול, אך האפליקציה עצמה תישאר בספרייה.",
        $"Delete all the data kept on this computer in the folder of the app “{app}”?\n\nThis cannot be undone, but the app itself will stay in the library.",
        $"Supprimer toutes les données conservées sur cet ordinateur dans le dossier de l’application « {app} » ?\n\nCette action est définitive, mais l’application elle-même restera dans la bibliothèque.");
    public static string ClearConfirm => T("כן, נקה נתונים", "Yes, clear data", "Oui, effacer les données");
    public static string Cleared(object? app) => T(
        $"נתוני האפליקציה \"{app}\" נוקו.",
        $"The data of the app “{app}” was cleared.",
        $"Les données de l’application « {app} » ont été effacées.");
    public static string ClearedPartly(object? app) => T(
        $"חלק מהנתונים של \"{app}\" לא נמחקו. סגור את האפליקציה ונסה שוב.",
        $"Some of the data of “{app}” was not deleted. Close the app and try again.",
        $"Certaines données de « {app} » n’ont pas été supprimées. Fermez l’application et réessayez.");
    public static string CacheCleared(object? app, object? size) => T(
        $"המטמון של \"{app}\" נוקה. התפנו {size}.",
        $"The cache of “{app}” was cleared: {size}.",
        $"Le cache de « {app} » a été vidé : {size}.");
    public static string CacheClearedPartly(object? app, object? size) => T(
        $"המטמון של \"{app}\" נוקה חלקית, כי חלק מהקבצים בשימוש. התפנו {size}. אחרי סגירת האפליקציה אפשר לנקות שוב.",
        $"The cache of “{app}” was cleared in part, because some files are in use: {size}. Clear it again after the app is closed.",
        $"Le cache de « {app} » a été vidé en partie, car des fichiers sont utilisés : {size}. Recommencez après avoir fermé l’application.");
    public static string CacheNotCleared => T("לא ניתן לנקות את המטמון", "The cache could not be cleared", "Impossible de vider le cache");
    public static string ClearFailed => T(
        "לא ניתן לנקות את נתוני האפליקציה",
        "The app’s data could not be cleared",
        "Impossible d’effacer les données de l’application");
    public static string MarkedAs(object? app, object? mark) => T(
        $"\"{app}\" סומנה כ״{mark}״.",
        $"“{app}” was marked as “{mark}”.",
        $"« {app} » est marquée « {mark} ».");
    public static string MarkCleared(object? app) => T(
        $"הסימון של \"{app}\" נוקה.",
        $"The mark of “{app}” was cleared.",
        $"L’avis sur « {app} » est effacé.");
    public static string MarkSent(object? app) => T(
        $"הסימון של \"{app}\" נשלח לצוות AndroDos. תודה!",
        $"The mark of “{app}” was sent to the AndroDos team. Thank you!",
        $"L’avis sur « {app} » a été envoyé à l’équipe AndroDos. Merci !");
    public static string MarksSent(int count) => T(
        $"{count} סימונים נשלחו לצוות AndroDos. תודה!",
        $"{count} marks were sent to the AndroDos team. Thank you!",
        $"{count} avis ont été envoyés à l’équipe AndroDos. Merci !");
    public static string MarksWait => T(
        "הסימון נשמר, אבל עוד לא נשלח. הוא יישלח אוטומטית מאוחר יותר.",
        "The mark is saved but not sent yet. It will be sent automatically later.",
        "L’avis est enregistré mais pas encore envoyé. Il sera envoyé automatiquement plus tard.");
    public static string SendMarksOn => T(
        "מעכשיו הסימונים שלך נשלחים לצוות AndroDos אוטומטית.",
        "From now on, your marks are sent to the AndroDos team automatically.",
        "Désormais, vos avis sont envoyés automatiquement à l’équipe AndroDos.");
    public static string SendMarksOff => T(
        "הסימונים שלך נשמרים רק במחשב ולא נשלחים.",
        "Your marks are kept only on this computer and are not sent.",
        "Vos avis restent sur cet ordinateur et ne sont pas envoyés.");
    public static string MarkNotSaved => T("לא ניתן לשמור את הסימון", "The mark could not be saved", "Impossible d’enregistrer l’avis");
    public static string WindowModeSaved(object? app, object? mode) => T(
        $"\"{app}\" תיפתח מעכשיו במצב ״{mode}״.",
        $"From now on, “{app}” will open in the “{mode}” mode.",
        $"« {app} » s’ouvrira désormais dans le mode « {mode} ».");
    public static string WindowModeNotSaved => T(
        "לא ניתן לשמור את גודל החלון",
        "The window size could not be saved",
        "Impossible d’enregistrer la taille de la fenêtre");
    public static string TheMicrophone => T("המיקרופון", "Microphone", "Micro");
    public static string TheLocation => T("המיקום", "Location", "Position");
    public static string TheCamera => T("המצלמה", "Camera", "Caméra");
    public static string TheBluetooth => T("ה־Bluetooth", "Bluetooth", "Bluetooth");
    public static string DeviceAllowed(object? device, object? app) => T(
        $"{device}: מותר ל\"{app}\".",
        $"{device}: allowed for “{app}”.",
        $"{device} : autorisé pour « {app} ».");
    public static string DeviceBlocked(object? device, object? app) => T(
        $"{device}: חסום ל\"{app}\".",
        $"{device}: blocked for “{app}”.",
        $"{device} : bloqué pour « {app} ».");
    public static string DeviceAsks(object? device, object? app) => T(
        $"{device}: \"{app}\" תישאל בפעם הבאה שתבקש.",
        $"{device}: “{app}” will be asked about the next time it wants it.",
        $"{device} : la question sera posée la prochaine fois que « {app} » en aura besoin.");
    public static string DecisionNotSaved => T(
        "לא ניתן לשמור את ההחלטה",
        "The decision could not be saved",
        "Impossible d’enregistrer la décision");
    public static string NotificationsAllowed(object? app) => T(
        $"התראות: מותרות ל\"{app}\".",
        $"Notifications: allowed for “{app}”.",
        $"Notifications : autorisées pour « {app} ».");
    public static string NotificationsBlocked(object? app) => T(
        $"התראות: חסומות ל\"{app}\".",
        $"Notifications: blocked for “{app}”.",
        $"Notifications : bloquées pour « {app} ».");
    public static string NotificationsAsk(object? app) => T(
        $"התראות: \"{app}\" תישאל בפעם הבאה שתבקש.",
        $"Notifications: you will be asked the next time “{app}” wants to show them.",
        $"Notifications : la question sera posée la prochaine fois que « {app} » voudra en afficher.");
    public static string WindowSizeForgotten(object? app, object? mode) => T(
        $"\"{app}\" תיפתח בפעם הבאה בגודל של המצב ״{mode}״.",
        $"The next time “{app}” opens, it will have the size of the “{mode}” mode.",
        $"À sa prochaine ouverture, « {app} » aura la taille du mode « {mode} ».");
    public static string WindowSizeNone => T(
        "לא נשמר גודל חלון לאפליקציה הזו.",
        "No window size was kept for this app.",
        "Aucune taille de fenêtre n’est conservée pour cette application.");
    public static string WindowSizeNotReset => T(
        "לא ניתן לאפס את גודל החלון",
        "The window size could not be reset",
        "Impossible de rétablir la taille de la fenêtre");
    public static string CompatListOn => T(
        "הורדת רשימת התאימות הופעלה.",
        "Downloading the compatibility list is on.",
        "Le téléchargement de la liste de compatibilité est activé.");
    public static string CompatListOff => T(
        "הורדת רשימת התאימות כובתה, והרשימה שהורדה נמחקה.",
        "Downloading the compatibility list is off, and the downloaded list was deleted.",
        "Le téléchargement de la liste de compatibilité est désactivé et la liste téléchargée a été supprimée.");
    public static string CopyFilesDialog(object? app) => T(
        $"בחירת קבצים להעתקה אל \"{app}\"",
        $"Choose files to copy to “{app}”",
        $"Choisir les fichiers à copier vers « {app} »");
    public static string CopyFailed => T("לא ניתן להעתיק את הקבצים", "The files could not be copied", "Impossible de copier les fichiers");
    public static string FolderNotOpened => T("לא ניתן לפתוח את התיקייה", "The folder could not be opened", "Impossible d’ouvrir le dossier");
    public static string FilesFolderNotOpened => T(
        "תיקיית הקבצים של האפליקציה לא נפתחה.",
        "The app’s files folder did not open.",
        "Le dossier de fichiers de l’application ne s’est pas ouvert.");
    public static string Pinned(object? app) => T(
        $"\"{app}\" הוצמדה לראש הרשימה.",
        $"“{app}” was pinned to the top of the list.",
        $"« {app} » est épinglée en haut de la liste.");
    public static string Unpinned(object? app) => T(
        $"ההצמדה של \"{app}\" הוסרה.",
        $"“{app}” is no longer pinned.",
        $"« {app} » n’est plus épinglée.");
    public static string AppGraphicsSaved => T(
        "בחירת הגרפיקה של האפליקציה נשמרה, ותחול בפתיחה הבאה שלה.",
        "The app’s graphics choice was saved. It applies the next time the app opens.",
        "Le choix graphique de l’application est enregistré. Il s’appliquera à sa prochaine ouverture.");
    public static string EngineSetDone => T("מנוע AndroDos הוגדר בהצלחה.", "The AndroDos engine was set up.", "Le moteur AndroDos est configuré.");
    public static string EngineNotValid => T(
        "תיקיית המנוע שנבחרה אינה תקינה.",
        "The selected engine folder is not valid.",
        "Le dossier de moteur choisi n’est pas valide.");
    public static string HighContrastNow => T(
        "ניגודיות גבוהה של Windows פעילה.",
        "The high contrast mode of Windows is on.",
        "Le mode contraste élevé de Windows est actif.");
    public static string ThemeNowDark => T("ערכת הנושא הוחלפה לכהה.", "The theme changed to dark.", "Le thème est passé au mode sombre.");
    public static string ThemeNowLight => T("ערכת הנושא הוחלפה לבהירה.", "The theme changed to light.", "Le thème est passé au mode clair.");
    public static string ThemeNowWindows => T("ערכת הנושא עוקבת אחר Windows.", "The theme follows Windows.", "Le thème suit celui de Windows.");
    public static string GraphicsSaved => T(
        "בחירת הגרפיקה נשמרה, ותחול בפתיחה הבאה של כל אפליקציה.",
        "The graphics choice was saved. It applies the next time each app opens.",
        "Le choix graphique est enregistré. Il s’appliquera à la prochaine ouverture de chaque application.");
    public static string DiagnosticsLocalDialog => T(
        "שמור דוח אבחון מקומי",
        "Save a diagnostic report on this computer",
        "Enregistrer un rapport de diagnostic sur cet ordinateur");
    public static string DiagnosticsLocalSaved => T(
        "דוח האבחון המקומי נשמר במחשב.",
        "The diagnostic report was saved on this computer.",
        "Le rapport de diagnostic est enregistré sur cet ordinateur.");
    public static string DiagnosticsLocalSavedText(object? file) => T(
        $"דוח האבחון המקומי נשמר ללא שליחה לרשת:\n{file}",
        $"The diagnostic report was saved. Nothing was sent over the network:\n{file}",
        $"Le rapport de diagnostic est enregistré. Rien n’a été envoyé sur le réseau :\n{file}");
    public static string DiagnosticsLocalFailed => T(
        "שגיאה בייצוא דוח אבחון",
        "The diagnostic report was not saved",
        "Le rapport de diagnostic n’est pas enregistré");
    public static string DiagnosticsLocalFailedText => T(
        "לא ניתן לשמור את קובץ האבחון.",
        "The diagnostic file could not be saved.",
        "Impossible d’enregistrer le fichier de diagnostic.");

    public static string GoogleErrorNothingKept(object? error) => T($"{error} שום קובץ לא נשמר.", $"{error} No file was kept.", $"{error} Aucun fichier n’a été conservé.");
    public static string MicroGTurnOnText(object? size) => T(
        "microG הוא פרויקט קוד פתוח עצמאי שמחליף חלק משירותי Google. הוא לא של Google ולא של AndroDos.\n\n" +
        $"• יורדים {size} מהאתר של microG, והחתימה נבדקת.\n" +
        "• אפליקציות יראו את microG במקום Google Play Services, כולל התעודה שהן מחפשות. חלק מהן יתחילו לעבוד, ולא כולן.\n" +
        "• microG עשוי לפנות לשרתים של Google כשאפליקציה מבקשת ממנו משהו. חשבון Google והתראות מפעילים בנפרד, אחר כך.\n" +
        "• כשאפליקציה משתמשת ב־microG, הוא תופס בערך 350 מגה־בייט של זיכרון.\n" +
        "• אין אישור מכשיר (Play Integrity ו־SafetyNet), ולכן אפליקציות בנק ותשלום שדורשות אותו לא יעבדו.\n\n" +
        "אפשר לכבות בכל רגע. השינוי חל על אפליקציות שתפתח מעכשיו.",
        "microG is an independent open source project that replaces some of Google’s services. It belongs neither to Google nor to AndroDos.\n\n" +
        $"• {size} are downloaded from microG’s website, and the signature is checked.\n" +
        "• Apps will see microG instead of Google Play Services, including the certificate they look for. Some of them will start to work, but not all.\n" +
        "• microG may contact Google’s servers when an app asks it for something. A Google account and notifications are turned on separately, afterwards.\n" +
        "• While an app uses microG, it takes about 350 MB of memory.\n" +
        "• There is no device certification (Play Integrity and SafetyNet), so banking and payment apps that require it will not work.\n\n" +
        "You can turn it off at any time. The change applies to apps you open from now on.",
        "microG est un projet open source indépendant qui remplace une partie des services Google. Il n’appartient ni à Google ni à AndroDos.\n\n" +
        $"• {size} sont téléchargés depuis le site de microG, et la signature est vérifiée.\n" +
        "• Les applications verront microG à la place de Google Play Services, y compris le certificat qu’elles recherchent. Certaines se mettront à fonctionner, mais pas toutes.\n" +
        "• microG peut contacter des serveurs de Google quand une application lui demande quelque chose. Le compte Google et les notifications s’activent séparément, ensuite.\n" +
        "• Quand une application utilise microG, il occupe environ 350 Mo de mémoire.\n" +
        "• Il n’y a pas de certification de l’appareil (Play Integrity et SafetyNet) ; les applications bancaires et de paiement qui l’exigent ne fonctionneront donc pas.\n\n" +
        "Vous pouvez le désactiver à tout moment. Le changement s’applique aux applications ouvertes à partir de maintenant.");
    /// <summary>What the crash banner's problem report opens with: what happened, and what the log says about it.</summary>
    public static string CrashNote(object? what, object? cause) => T($"{what}\nמה שזוהה ביומן:\n{cause}", $"{what}\nWhat the log shows:\n{cause}", $"{what}\nCe que montre le journal :\n{cause}");
    public static string AllFilesFilter => T("כל הקבצים (*.*)|*.*", "All files (*.*)|*.*", "Tous les fichiers (*.*)|*.*");
    public static string CopyingFiles(int count) => T(
        count == 1 ? "מעתיק את הקובץ…" : $"מעתיק {count} קבצים…",
        count == 1 ? "Copying the file…" : $"Copying {count} files…",
        count == 1 ? "Copie du fichier…" : $"Copie de {count} fichiers…");
    public static string CopiedFiles(int count, object? app) => T(
        count == 1 ? $"הקובץ הועתק. \"{app}\" תמצא אותו באחסון הפנימי, בתיקייה Download." : $"{count} קבצים הועתקו. \"{app}\" תמצא אותם באחסון הפנימי, בתיקייה Download.",
        count == 1 ? $"The file was copied. “{app}” will find it in the internal storage, in the Download folder." : $"{count} files were copied. “{app}” will find them in the internal storage, in the Download folder.",
        count == 1 ? $"Le fichier est copié. « {app} » le trouvera dans le stockage interne, dans le dossier Download." : $"{count} fichiers sont copiés. « {app} » les trouvera dans le stockage interne, dans le dossier Download.");

    /// <summary>In the menu of an app's file, and the kind of file there. The same words are in packaging/androdos.iss.</summary>
    public static string OpenInAndroDos => T("פתח ב-AndroDos", "Open in AndroDos", "Ouvrir dans AndroDos");
    public static string AppFileKind => T("אפליקציית Android", "Android app", "Application Android");
}
