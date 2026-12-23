namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the list of installed apps. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string CrashAdvice => T(
        "אפשר לנסות להפעיל אותה במצב ציור תוכנה (CPU), או ליצור דוח תקלה שיעזור לנו לתקן את הבעיה.",
        "You can try to run it with software rendering (CPU), or create a problem report that helps us fix it.",
        "Vous pouvez essayer de l’ouvrir avec le rendu logiciel (CPU), ou créer un rapport qui nous aidera à corriger le problème.");
    public static string CrashReportName => T(
        "דווח על תקלה עבור האפליקציה שנסגרה",
        "Report a problem with the app that closed",
        "Signaler un problème avec l’application qui s’est fermée");
    public static string CrashRetry => T("נסה בציור תוכנה (CPU)", "Try software rendering (CPU)", "Essayer le rendu logiciel (CPU)");
    public static string CrashRetryName => T(
        "נסה בציור תוכנה (CPU) את האפליקציה שנסגרה",
        "Try software rendering (CPU) for the app that closed",
        "Essayer le rendu logiciel (CPU) pour l’application qui s’est fermée");
    public static string CrashMarkBroken => T("לסמן \"לא עובד\"", "Mark as “doesn’t work”", "Marquer « ne fonctionne pas »");
    public static string CrashMarkBrokenTip => T(
        "הצעה בלבד: הסימון נשמר רק אם תלחצו כאן",
        "Only a suggestion: nothing is marked unless you press here",
        "Simple suggestion : rien n’est marqué si vous ne cliquez pas ici");
    public static string CrashMarkBrokenName => T(
        "לסמן ״לא עובד״ את האפליקציה שנסגרה",
        "Mark as “doesn’t work”: the app that closed",
        "Marquer « ne fonctionne pas » : l’application qui s’est fermée");
    public static string DismissMessage => T("סגור הודעה", "Dismiss", "Fermer le message");
    public static string DismissCrashName => T(
        "סגור הודעה על האפליקציה שנסגרה",
        "Dismiss the message about the app that closed",
        "Fermer le message sur l’application qui s’est fermée");
    public static string WorksPromptText => T(
        "אפשר לשלוח לצוות AndroDos דיווח קצר שיעזור למשתמשים אחרים לדעת שהאפליקציה עובדת. לפני השליחה יוצג בדיוק מה נשלח.",
        "You can send the AndroDos team a short report that helps other people know that the app works. You see exactly what is sent before it is sent.",
        "Vous pouvez envoyer à l’équipe AndroDos un court rapport qui aidera les autres utilisateurs à savoir que l’application fonctionne. Vous voyez exactement ce qui est envoyé avant l’envoi.");
    public static string WorksPromptSend => T("הצג ושלח דיווח", "Review and send", "Vérifier et envoyer");
    public static string WorksPromptSendName => T(
        "הצג ושלח דיווח על אפליקציה שעובדת",
        "Review and send a report about an app that works",
        "Vérifier et envoyer un rapport sur une application qui fonctionne");
    public static string NotNow => T("לא עכשיו", "Not now", "Pas maintenant");
    public static string WorksPromptDismissName => T(
        "לא עכשיו: סגור את ההצעה לשלוח דיווח",
        "Not now: close the offer to send a report",
        "Pas maintenant : fermer la proposition d’envoyer un rapport");
    public static string EngineMissingText => T(
        "תיקיית חבילת מנוע AndroDos עדיין לא הוגדרה. יש לבחור את תיקיית המנוע בהגדרות לפני התקנה והרצה של אפליקציות.",
        "The folder of the AndroDos engine is not set yet. Choose the engine folder in Settings before you install and run apps.",
        "Le dossier du moteur AndroDos n’est pas encore configuré. Choisissez-le dans les Paramètres avant d’installer et d’ouvrir des applications.");
    public static string SetEngineInSettings => T("הגדר מנוע בהגדרות", "Set up the engine in Settings", "Configurer le moteur dans les Paramètres");
    public static string SearchAppsHint => T("חיפוש אפליקציות...", "Search apps...", "Rechercher une application...");
    public static string SearchAppsTip => T(
        "חיפוש לפי שם אפליקציה או מזהה חבילה (Ctrl+F)",
        "Search by app name or package name (Ctrl+F)",
        "Rechercher par nom d’application ou de package (Ctrl+F)");
    public static string SearchAppsName => T("חיפוש אפליקציות", "Search apps", "Rechercher une application");
    public static string ClearSearch => T("נקה חיפוש", "Clear search", "Effacer la recherche");
    public static string SortTip => T("לפי מה לסדר את האפליקציות", "How to order the apps", "Ordre des applications");
    public static string SortByName => T("מיון: שם", "Sort: Name", "Tri : Nom");
    public static string LookCardsTip => T("כרטיסים עם פרטים וכפתורים", "Cards with details and buttons", "Cartes avec détails et boutons");
    public static string LookCardsName => T("תצוגת כרטיסים", "Card view", "Affichage en cartes");
    public static string LookIconsTip => T(
        "סמלים קטנים, כמו במסך הבית של טלפון",
        "Small icons, as on a phone’s home screen",
        "Petites icônes, comme sur l’écran d’accueil d’un téléphone");
    public static string LookIconsName => T("תצוגת סמלים", "Icon view", "Affichage en icônes");
    public static string FilterWorksName => T("סנן לפי מצב עובד", "Show only apps marked: Works", "Afficher seulement : Fonctionnent");
    public static string FilterWorks => T("עובד", "Works", "Fonctionnent");
    public static string FilterPartialName => T("סנן לפי מצב עובד חלקית", "Show only apps marked: Partly", "Afficher seulement : En partie");
    public static string FilterPartial => T("חלקי", "Partly", "En partie");
    public static string FilterBrokenName => T(
        "סנן לפי מצב לא עובד",
        "Show only apps marked: Doesn’t work",
        "Afficher seulement : Ne fonctionnent pas");
    public static string FilterBroken => T("לא עובד", "Doesn’t work", "Ne fonctionnent pas");
    public static string FilterUntestedName => T(
        "סנן לפי מצב לא נבדק עדיין",
        "Show only apps marked: Not tested yet",
        "Afficher seulement : Non testées");
    public static string FilterUntested => T("לא נבדק עדיין", "Not tested yet", "Non testées");
    public static string InstallNewTip => T(
        "התקנת קובץ APK חדש (Ctrl+O)",
        "Install a new APK file (Ctrl+O)",
        "Installer un nouveau fichier APK (Ctrl+O)");
    public static string DropHere => T(
        "גררו קובץ APK או חבילה (APKS, APKM, XAPK) לכאן, או בחרו קובץ מהמחשב",
        "Drag an APK file or a bundle (APKS, APKM, XAPK) here, or choose a file from the computer",
        "Faites glisser ici un fichier APK ou un lot (APKS, APKM, XAPK), ou choisissez un fichier sur l’ordinateur");
    public static string DropHereText => T(
        "חתימת הקובץ נבדקת לפני ההתקנה • כל אפליקציה רצה בארגז חול מבודד",
        "The file’s signature is checked before it is installed • Every app runs in its own sandbox",
        "La signature du fichier est vérifiée avant l’installation • Chaque application s’exécute dans son propre bac à sable");
    public static string AppsListName => T("רשימת אפליקציות מותקנות", "List of installed apps", "Liste des applications installées");
    public static string ReportCardTip => T(
        "יצירת דוח תקלה מקומי עבור אפליקציה זו",
        "Create a problem report about this app",
        "Créer un rapport de problème sur cette application");
    public static string ReportShort => T("דווח", "Report", "Signaler");
    public static string MoreActionsTip => T(
        "פעולות נוספות (פרטים, קבצים, הסרה)",
        "More actions (details, files, removal)",
        "Autres actions (détails, fichiers, retrait)");
    public static string AppDetails => T("פרטי אפליקציה", "App details", "Détails de l’application");
    public static string CopyFilesToApp => T(
        "העתקת קבצים מהמחשב לאפליקציה…",
        "Copy files from the computer to the app…",
        "Copier des fichiers depuis l’ordinateur vers l’application…");
    public static string OpenAppFilesFolder => T(
        "פתיחת תיקיית הקבצים של האפליקציה",
        "Open the app’s files folder",
        "Ouvrir le dossier de fichiers de l’application");
    public static string AppsIconsName => T("אפליקציות מותקנות, סמלים", "Installed apps, icons", "Applications installées, icônes");
    public static string AppsIconsHelp => T(
        "החצים עוברים בין האפליקציות, Enter פותח, ומקש התפריט מציג עוד פעולות",
        "The arrows move between the apps, Enter opens one, and the Menu key shows more actions",
        "Les flèches passent d’une application à l’autre, Entrée ouvre, et la touche Menu affiche d’autres actions");
    public static string NoAppsYet => T("עדיין אין אפליקציות מותקנות", "No apps installed yet", "Aucune application installée pour l’instant");
    public static string NoAppsYetText => T(
        "גררו קובץ APK או חבילת אפליקציה (APKS, APKM, XAPK) ישירות לכאן, או בחרו קובץ מהמחשב. לפני ההתקנה נבדוק את החתימה של כל קובץ ונציג את ההרשאות המבוקשות.",
        "Drag an APK file or an app bundle (APKS, APKM, XAPK) straight here, or choose a file from the computer. Before installing, we check the signature of every file and show the permissions it asks for.",
        "Faites glisser ici un fichier APK ou un lot d’application (APKS, APKM, XAPK), ou choisissez un fichier sur l’ordinateur. Avant l’installation, nous vérifions la signature de chaque fichier et affichons les autorisations demandées.");
    public static string ChooseApkFromComputer => T(
        "בחרו קובץ APK מהמחשב",
        "Choose an APK file from the computer",
        "Choisir un fichier APK sur l’ordinateur");
    public static string QuickGuide => T("מדריך הפעלה קצר", "Quick start guide", "Guide de démarrage rapide");
    public static string OpenQuickGuide => T("פתח מדריך הפעלה קצר", "Open the quick start guide", "Ouvrir le guide de démarrage rapide");
    public static string FeatureSignature => T(
        "בדיקת חתימה לפני התקנה",
        "Signature checked before installing",
        "Signature vérifiée avant l’installation");
    public static string FeatureSandbox => T("ארגז חול AppContainer", "AppContainer sandbox", "Bac à sable AppContainer");
    public static string FeatureNoEmulator => T("ללא אמולטור", "No emulator", "Sans émulateur");
    public static string GoogleBetaNote => T(
        "שימו לב: שירותי גוגל (חנות Play, התחברות עם Google והתראות Push) עדיין אינם כלולים בגרסת הבטא.",
        "Note: Google services (the Play store, signing in with Google and push notifications) are not included in the beta yet.",
        "Remarque : les services Google (Play Store, connexion avec Google et notifications Push) ne sont pas encore inclus dans la version bêta.");
    public static string NoMatchingApps => T("לא נמצאו אפליקציות תואמות", "No matching apps", "Aucune application correspondante");
    public static string NoMatchingAppsText => T(
        "נסו לשנות את מילות החיפוש או לאפס את סינון התאימות.",
        "Try other search words or clear the compatibility filter.",
        "Essayez d’autres mots ou effacez le filtre de compatibilité.");
    public static string ClearSearchAndFilter => T("נקה חיפוש וסינון", "Clear search and filter", "Effacer la recherche et le filtre");
    public static string SortInstalled => T("תאריך התקנה", "Date installed", "Date d’installation");
    public static string SortUsed => T("שימוש אחרון", "Last used", "Dernière utilisation");
    public static string SortSize => T("גודל", "Size", "Taille");
    public static string SortName => T("שם", "Name", "Nom");
    public static string SortNameUp => T("מא׳ עד ת׳", "A to Z", "De A à Z");
    public static string SortNameDown => T("מת׳ עד א׳", "Z to A", "De Z à A");
    public static string SortSizeDown => T("מהגדול לקטן", "Largest first", "De la plus grande à la plus petite");
    public static string SortSizeUp => T("מהקטן לגדול", "Smallest first", "De la plus petite à la plus grande");
    public static string SortDateDown => T("מהחדש לישן", "Newest first", "De la plus récente à la plus ancienne");
    public static string SortDateUp => T("מהישן לחדש", "Oldest first", "De la plus ancienne à la plus récente");
    public static string SortChanged(object? key, object? direction) => T(
        $"הרשימה מסודרת לפי {key}, {direction}.",
        $"The list is sorted by {key}: {direction}.",
        $"La liste est triée par {key} : {direction}.");
    public static string StatusWorks => T("עובד", "Works", "Fonctionne");
    public static string StatusBroken => T("לא עובד", "Doesn’t work", "Ne fonctionne pas");
    public static string StatusRunning => T("פועל כעת", "Running now", "En cours");
    public static string StatusInfo => T("מידע", "Info", "Info");
    public static string CardMarkName(object? app, object? state, object? source) => T(
        $"סימון תאימות עבור {app}. מצב נוכחי: {state}, {source}. לחצו כדי לסמן",
        $"Compatibility mark for {app}. Current status: {state}, {source}. Press to mark",
        $"Avis de compatibilité pour {app}. État actuel : {state}, {source}. Appuyez pour donner un avis");
    public static string CardMarkTip(object? state, object? source) => T(
        $"{state} ({source}). לחצו כדי לסמן אם האפליקציה עובדת.",
        $"{state} ({source}). Click to mark whether the app works.",
        $"{state} ({source}). Cliquez pour indiquer si l’application fonctionne.");
    public static string OpenedOn(object? date) => T($"נפתחה ב־{date}", $"Opened on {date}", $"Ouverte le {date}");
    public static string NeverOpened => T("עוד לא נפתחה", "Not opened yet", "Jamais ouverte");
    public static string SizeWithData(object? size) => T($"{size} עם הנתונים", $"{size} with data", $"{size} avec les données");
    public static string OpenNamed(object? app) => T($"פתח את {app}", $"Open {app}", $"Ouvrir {app}");
    public static string DetailsNamed(object? app) => T($"פתח פרטים עבור {app}", $"Open details of {app}", $"Ouvrir les détails de {app}");
    public static string ReportNamed(object? app) => T($"דווח על תקלה ב־{app}", $"Report a problem with {app}", $"Signaler un problème avec {app}");
    public static string MoreNamed(object? app) => T($"פעולות נוספות עבור {app}", $"More actions for {app}", $"Autres actions pour {app}");
    public static string PinNamed(object? app) => T(
        $"הצמד לראש הרשימה את {app}",
        $"Pin {app} to the top of the list",
        $"Épingler {app} en haut de la liste");
    public static string PinnedNamed(object? details) => T(
        $"מוצמד לראש הרשימה, {details}",
        $"Pinned to the top of the list, {details}",
        $"Épinglée en haut de la liste, {details}");
    public static string PinnedTip => T(
        "מוצמד לראש הרשימה — לחצו להסרת הצמדה",
        "Pinned to the top of the list — click to unpin",
        "Épinglée en haut de la liste — cliquez pour retirer");
    public static string StatusWorksWell => T("עובד טוב", "Works well", "Fonctionne bien");
    public static string SourceTested => T(
        "מרשימת התאימות: נבדק בבדיקות האוטומטיות של AndroDos",
        "From the compatibility list: tested in AndroDos’s automatic tests",
        "De la liste de compatibilité : testée par les tests automatiques d’AndroDos");
    public static string SourceReports => T(
        "מרשימת התאימות: לפי דיווחי משתמשים",
        "From the compatibility list: by users’ reports",
        "De la liste de compatibilité : d’après des utilisateurs");
    public static string SourceNone => T(
        "אין סימון ואין נתון ברשימת התאימות",
        "No mark, and nothing in the compatibility list",
        "Aucun avis, et rien dans la liste de compatibilité");
    public static string SortLabel(object? key) => T($"מיון: {key}", $"Sort: {key}", $"Tri : {key}");
    public static string SortButtonName(object? label, object? direction) => T(
        $"{label}, {direction}. לחצו כדי לשנות",
        $"{label}, {direction}. Press to change",
        $"{label}, {direction}. Appuyez pour changer");
    public static string SortByKey(object? key) => T($"מיון לפי {key}", $"Sort by {key}", $"Trier par {key}");
    public static string SortOrder(object? direction) => T($"סדר {direction}", $"Order: {direction}", $"Ordre : {direction}");
    public static string UnpinFromTop => T("הסר הצמדה מראש הרשימה", "Unpin from the top of the list", "Ne plus épingler en haut de la liste");
    public static string MarkMenu(object? mark) => T($"סימון: {mark}", $"Mark: {mark}", $"Avis : {mark}");
    public static string ClosedNoWindowTitle(object? app) => T(
        $"האפליקציה \"{app}\" נסגרה בלי שנפתח לה חלון",
        $"The app “{app}” closed without opening a window",
        $"L’application « {app} » s’est fermée sans ouvrir de fenêtre");
    public static string CrashTitle(object? app) => T(
        $"האפליקציה \"{app}\" נסגרה באופן לא צפוי",
        $"The app “{app}” closed unexpectedly",
        $"L’application « {app} » s’est fermée de façon inattendue");
    public static string CrashReason(object? reason, object? code) => T(
        $"{reason} (סוג התקלה: \u2066{code}\u2069)\n",
        $"{reason} (type of fault: {code})\n",
        $"{reason} (type d’erreur : {code})\n");
    public static string CrashAdviceMark => T(
        "אפשר לנסות להפעיל אותה במצב ציור תוכנה (CPU), ליצור דוח תקלה שיעזור לנו לתקן את הבעיה, או לסמן אותה כ״לא עובד״ ברשימה שלך.",
        "You can try to run it with software rendering (CPU), create a problem report that helps us fix it, or mark it as “Doesn’t work” in your list.",
        "Vous pouvez essayer de l’ouvrir avec le rendu logiciel (CPU), créer un rapport qui nous aidera à corriger le problème, ou la marquer « Ne fonctionne pas » dans votre liste.");
    public static string YouMarked(object? app, object? mark) => T(
        $"סימנת את \"{app}\" כ״{mark}״",
        $"You marked “{app}” as “{mark}”",
        $"Vous avez marqué « {app} » : « {mark} »");
    public static string FilterChipName(object? label, object? count) => T(
        $"{label} ({count}), סינון לפי מצב",
        $"{label} ({count}), filter by status",
        $"{label} ({count}), filtrer par état");
    public static string NoAppsInFilter => T(
        "אין אפליקציות במצב התאימות שנבחר",
        "No apps with the selected compatibility status",
        "Aucune application avec l’état de compatibilité choisi");
    public static string NoAppsForQuery(object? query) => T(
        $"לא נמצאו אפליקציות התואמות ל־\"{query}\"",
        $"No apps match “{query}”",
        $"Aucune application ne correspond à « {query} »");
    public static string NoAppsForQueryText => T(
        "אפשר לנקות את שדה החיפוש כדי להציג את כל האפליקציות.",
        "Clear the search box to show all the apps.",
        "Effacez la recherche pour afficher toutes les applications.");
    public static string FilterActive(object? filter) => T(
        $"סינון פעיל: \"{filter}\". אפשר לנקות את החיפוש והסינון כדי להציג את כל האפליקציות.",
        $"Active filter: “{filter}”. Clear the search and the filter to show all the apps.",
        $"Filtre actif : « {filter} ». Effacez la recherche et le filtre pour afficher toutes les applications.");
    public static string MarkAsNamed(object? app, object? mark) => T(
        $"סמן את {app} כ״{mark}״",
        $"Mark {app} as “{mark}”",
        $"Marquer {app} : « {mark} »");
    public static string ClearMark => T("נקה סימון", "Clear mark", "Effacer l’avis");
    public static string ClearMarkNamed(object? app) => T($"נקה סימון של {app}", $"Clear mark of {app}", $"Effacer l’avis sur {app}");
    public static string SendWorksMenu => T("שלח דיווח \"עובד\"…", "Send a “works” report…", "Envoyer un rapport « fonctionne »…");
    public static string SendWorksNamed(object? app) => T(
        $"שלח דיווח \"עובד\" עבור {app}",
        $"Send a “works” report for {app}",
        $"Envoyer un rapport « fonctionne » pour {app}");

    /// <summary>The choice that is in force, in a menu.</summary>
    public static string MenuCurrent => T("(נוכחי)", "(current)", "(actuel)");
    public static string NamedCurrent(object? name) => T($"{name} (נוכחי)", $"{name} (current)", $"{name} (actuel)");
    public static string NamedCurrentMark(object? name) => T($"{name} (הסימון הנוכחי)", $"{name} (current mark)", $"{name} (avis actuel)");
}
