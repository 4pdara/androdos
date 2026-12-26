namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the store. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string StoreSearchHint => T(
        "חיפוש אפליקציה או מפתח...",
        "Search for an app or a developer...",
        "Application ou développeur...");
    public static string StoreSearchName => T("חיפוש אפליקציות בחנות", "Search apps in the store", "Rechercher des applications dans la boutique");
    public static string Categories => T("קטגוריות", "Categories", "Catégories");
    public static string CategoryAllName => T("הכל: כל הקטגוריות", "All: every category", "Toutes : toutes les catégories");
    public static string CategoryCommunicationName => T("קטגוריה: תקשורת", "Category: Communication", "Catégorie : Communication");
    public static string CategoryCommunication => T("תקשורת", "Communication", "Communication");
    public static string CategoryToolsName => T("קטגוריה: כלים", "Category: Tools", "Catégorie : Outils");
    public static string CategoryTools => T("כלים", "Tools", "Outils");
    public static string CategoryMediaName => T("קטגוריה: תמונות ווידאו", "Category: Photos and video", "Catégorie : Photos et vidéo");
    public static string CategoryMedia => T("תמונות ווידאו", "Photos and video", "Photos et vidéo");
    public static string CategoryNavigationName => T("קטגוריה: ניווט", "Category: Navigation", "Catégorie : Navigation");
    public static string CategoryNavigation => T("ניווט", "Navigation", "Navigation");
    public static string CategoryGamesName => T("קטגוריה: משחקים", "Category: Games", "Catégorie : Jeux");
    public static string CategoryGames => T("משחקים", "Games", "Jeux");
    public static string TestedOnly => T(
        "רק אפליקציות שנבדקו ב־AndroDos",
        "Only apps tested in AndroDos",
        "Seulement les applications testées dans AndroDos");
    public static string StoreSource => T("מקורות: F-Droid, IzzyOnDroid", "Sources: F-Droid, IzzyOnDroid", "Sources : F-Droid, IzzyOnDroid");
    public static string Refresh => T("רענן", "Refresh", "Actualiser");
    public static string RefreshStoreName => T("רענן את רשימת החנות", "Refresh the store’s list", "Actualiser la liste de la boutique");
    public static string StoreWelcome => T(
        "אפליקציות קוד פתוח, במקום אחד",
        "Open source apps, in one place",
        "Des applications open source, au même endroit");
    public static string StoreWelcomeText => T(
        "החנות מציגה אפליקציות קוד פתוח משני מאגרים ציבוריים, F-Droid ו־IzzyOnDroid, וכל אפליקציה מופיעה בה פעם אחת. כשהיא נפתחת, התוכנה מורידה את הרשימות מ־f-droid.org ומ־apt.izzysoft.de (כ־40 מגה־בייט, פעם ביום לכל היותר). כל קובץ נבדק מול החתימה של המאגר ושל המפתח לפני ההתקנה.",
        "The store shows open source apps from two public repositories, F-Droid and IzzyOnDroid, and lists each app once. When it opens, AndroDos downloads the lists from f-droid.org and apt.izzysoft.de (about 40 megabytes, at most once a day). Every file is checked against the signatures of the repository and of the developer before it is installed.",
        "La boutique présente des applications open source de deux dépôts publics, F-Droid et IzzyOnDroid, chacune une seule fois. À son ouverture, AndroDos télécharge les listes depuis f-droid.org et apt.izzysoft.de (environ 40 mégaoctets, au plus une fois par jour). Chaque fichier est comparé aux signatures du dépôt et du développeur avant l’installation.");
    public static string StoreWelcomePrivacy => T(
        "F-Droid ו־IzzyOnDroid הם פרויקטים עצמאיים שלא קשורים ל־AndroDos. השרתים שלהם רואים את כתובת ה־IP שלך, כמו כל אתר. אנחנו לא מקבלים מידע על מה שאתה מחפש או מתקין.",
        "F-Droid and IzzyOnDroid are independent projects, not related to AndroDos. Their servers see your IP address, as every website does. We receive nothing about what you search for or install.",
        "F-Droid et IzzyOnDroid sont des projets indépendants, sans lien avec AndroDos. Leurs serveurs voient votre adresse IP, comme tout site web. Nous ne recevons rien sur ce que vous recherchez ou installez.");
    public static string OpenStore => T("פתח את החנות", "Open the store", "Ouvrir la boutique");
    public static string StoreUpdatesText => T(
        "אותה חתימה של המפתח, נבדק לפני ההתקנה. לעדכון של אפליקציה אחת, לחץ על הכפתור בכרטיס שלה.",
        "Signed by the same developer key, checked before installation. To update one app, press the button on its card.",
        "Même signature du développeur, vérifiée avant l’installation. Pour mettre à jour une seule application, cliquez sur le bouton de sa carte.");
    public static string UpdateAll => T("עדכן הכל", "Update all", "Tout mettre à jour");
    public static string UpdateAllTitle(int count) => T($"לעדכן {count} אפליקציות?", $"Update {count} apps?", $"Mettre à jour {count} applications ?");
    public static string UpdateAllMore(int count) => T($"ועוד {count}", $"and {count} more", $"et {count} de plus");
    public static string UpdateAllSize(object? size) => T(
        $"סך הכול להורדה: {size}. האפליקציות יתעדכנו אחת אחרי השנייה.",
        $"To download in all: {size}. The apps are updated one after the other.",
        $"À télécharger au total : {size}. Les applications sont mises à jour l’une après l’autre.");
    public static string NavStoreWithUpdates(int count) => count == 1
        ? T("חנות, עדכון אחד לאפליקציות", "Store, 1 app update", "Boutique, 1 mise à jour d’application")
        : T($"חנות, {count} עדכונים לאפליקציות", $"Store, {count} app updates", $"Boutique, {count} mises à jour d’applications");
    public static string AppUpdatesFound(int count) => count == 1
        ? T("יש עדכון לאפליקציה אחת. אפשר לעדכן בחנות.", "There is an update for 1 app. You can update it in the store.", "Une mise à jour est disponible pour 1 application. Vous pouvez l’installer dans la boutique.")
        : T($"יש עדכונים ל־{count} אפליקציות. אפשר לעדכן בחנות.", $"There are updates for {count} apps. You can update them in the store.", $"Des mises à jour sont disponibles pour {count} applications. Vous pouvez les installer dans la boutique.");
    public static string UpdateAppTo(object? version) => T($"עדכן לגרסה {version}", $"Update to version {version}", $"Mettre à jour vers la version {version}");
    public static string StoreListName => T("אפליקציות בחנות", "Apps in the store", "Applications de la boutique");
    public static string ShowMore => T("הצג עוד", "Show more", "Afficher plus");
    public static string StoreFetching => T(
        "מביא את רשימת האפליקציות…",
        "Getting the list of apps…",
        "Récupération de la liste des applications…");
    public static string StoreFetchingPart(object? percent) => T(
        $"מביא את רשימת האפליקציות… {percent}",
        $"Getting the list of apps… {percent}",
        $"Récupération de la liste des applications… {percent}");
    public static string StoreSorting => T("בודק ומסדר את הרשימה…", "Checking and sorting the list…", "Vérification et tri de la liste…");
    public static string StoreBadSignature(object? source) => T(
        $"הרשימה שהתקבלה לא תואמת לחתימה של {source}, ולכן לא נעשה בה שימוש.",
        $"The list we received does not match the signature of {source}, so it was not used.",
        $"La liste reçue ne correspond pas à la signature de {source} ; elle n’a donc pas été utilisée.");
    public static string StoreNoConnection(object? source) => T(
        $"לא הצלחנו להגיע ל־{source}. בדוק את החיבור לאינטרנט ונסה שוב.",
        $"We could not reach {source}. Check the internet connection and try again.",
        $"Impossible de joindre {source}. Vérifiez la connexion Internet et réessayez.");
    public static string StoreAsksInternet => T(
        "האפליקציה מבקשת גישה לאינטרנט.",
        "The app asks for access to the internet.",
        "L’application demande l’accès à Internet.");
    public static string StoreSourceNotes(object? source, object? notes) => T(
        $"{source} מציין: {notes}",
        $"{source} notes: {notes}",
        $"{source} indique : {notes}");
    public static string StoreNotTested => T(
        "האפליקציה עוד לא נבדקה ב־AndroDos, וייתכן שלא תעבוד.",
        "The app has not been tested in AndroDos yet and may not work.",
        "L’application n’a pas encore été testée dans AndroDos et pourrait ne pas fonctionner.");
    public static string StoreWillWait => T(
        "הורדה אחרת כבר פעילה. האפליקציה תיכנס לתור ותותקן אחריה.",
        "Another download is in progress. The app will join the queue and be installed after it.",
        "Un autre téléchargement est en cours. L’application sera mise en file d’attente et installée ensuite.");
    public static string StoreUpdateTitle(object? app) => T($"לעדכן את {app}?", $"Update {app}?", $"Mettre à jour {app} ?");
    public static string StoreInstallTitle(object? app) => T($"להתקין את {app}?", $"Install {app}?", $"Installer {app} ?");
    public static string Update => T("עדכן", "Update", "Mettre à jour");
    public static string StoreWaiting => T("ממתין בתור", "Waiting in the queue", "En file d’attente");
    public static string StoreDownloadingShort(object? percent) => T($"מוריד… {percent}", $"Downloading… {percent}", $"Téléchargement… {percent}");
    public static string StoreInstalling(object? app) => T(
        $"בודק ומתקין את {app}…",
        $"Checking and installing {app}…",
        $"Vérification et installation de {app}…");
    public static string StoreInstallingShort => T("מתקין…", "Installing…", "Installation…");
    public static string StoreCancelled(object? app) => T(
        $"ההורדה של {app} בוטלה.",
        $"The download of {app} was cancelled.",
        $"Le téléchargement de {app} est annulé.");
    public static string StoreNoEngine => T(
        "מנוע ההרצה עוד לא מוגדר. אפשר להגדיר אותו בהגדרות.",
        "The engine is not set up yet. You can set it up in Settings.",
        "Le moteur n’est pas encore configuré. Vous pouvez le faire dans les Paramètres.");
    public static string StoreFileFailed => T(
        "הקובץ לא עבר את הבדיקה, ולכן לא הותקן.",
        "The file did not pass the check, so it was not installed.",
        "Le fichier n’a pas réussi la vérification ; il n’a donc pas été installé.");
    public static string StoreServerDown(object? source) => T(
        $"השרת של {source} לא זמין כרגע. נסה שוב בעוד כמה דקות.",
        $"The server of {source} is not available right now. Try again in a few minutes.",
        $"Le serveur de {source} n’est pas disponible pour le moment. Réessayez dans quelques minutes.");
    public static string AntiAds => T("יש בה פרסומות.", "It contains advertising.", "Elle contient de la publicité.");
    public static string AntiTracking => T(
        "היא עוקבת אחרי הפעילות שלך או מדווחת עליה.",
        "It tracks or reports your activity.",
        "Elle suit votre activité ou la communique.");
    public static string AntiNonFreeNet => T(
        "היא תלויה בשירות רשת לא חופשי.",
        "It depends on a network service that is not free software.",
        "Elle dépend d’un service en ligne non libre.");
    public static string AntiTetheredNet => T(
        "היא תלויה בשרת מסוים שאי אפשר להחליף.",
        "It depends on one particular server that cannot be replaced.",
        "Elle dépend d’un serveur précis, impossible à remplacer.");
    public static string AntiNonFreeAdd => T(
        "היא מציעה תוספות לא חופשיות.",
        "It offers add-ons that are not free software.",
        "Elle propose des compléments non libres.");
    public static string AntiNonFreeDep => T(
        "היא צריכה אפליקציה לא חופשית אחרת.",
        "It needs another app that is not free software.",
        "Elle a besoin d’une autre application non libre.");
    public static string AntiNonFreeAssets => T(
        "חלק מהתוכן שלה לא חופשי.",
        "Some of its content is not free.",
        "Une partie de son contenu n’est pas libre.");
    public static string AntiSourceArchived => T(
        "המפתח סגר את הפרויקט, ולא צפויים לה עדכונים.",
        "Its developer has closed the project; no more updates are expected.",
        "Son développeur a clos le projet ; plus aucune mise à jour n’est prévue.");
    public static string AntiNonFreeComp => T(
        "יש בה רכיבים לא חופשיים.",
        "It includes components that are not free software.",
        "Elle comprend des composants non libres.");
    public static string AntiDebuggable => T(
        "היא נבנתה כגרסה לבדיקת מפתחים, שמוגנת פחות.",
        "It was built for debugging and is less protected.",
        "Elle a été compilée pour le débogage et est moins protégée.");
    public static string AntiNoSource => T(
        "קוד המקור שלה כבר לא מתפרסם.",
        "Its source code is no longer published.",
        "Son code source n’est plus publié.");
    public static string AntiVulnerability => T(
        "ידועה בה פרצת אבטחה.",
        "It has a known security hole.",
        "Elle présente une faille de sécurité connue.");
    public static string AntiNsfw => T(
        "יש בה תוכן שלא מתאים לכולם.",
        "It has content that is not suitable for everyone.",
        "Son contenu ne convient pas à tout le monde.");
    public static string AntiUpstreamNonFree => T(
        "המקור שלה כולל חלקים לא חופשיים.",
        "Its source includes parts that are not free software.",
        "Son code d’origine comprend des parties non libres.");
    public static string AntiOldSignature => T(
        "היא חתומה בשיטה ישנה.",
        "It is signed with an old method.",
        "Elle est signée avec une méthode ancienne.");
    public static string PillOlderTested => T("גרסה קודמת נבדקה", "Earlier version tested", "Version précédente testée");
    public static string PillUpdate => T("עדכון זמין", "Update available", "Mise à jour disponible");
    public static string PillInstalled => T("מותקן", "Installed", "Installée");
    public static string ButtonInstall => T("התקנה", "Install", "Installer");
    public static string ButtonUpdate => T("עדכון", "Update", "Mettre à jour");
    public static string StoreRecommended(object? count) => T($"מומלצות ({count})", $"Recommended ({count})", $"Recommandées ({count})");
    public static string StoreNoneTested => T(
        "לא נמצאו אפליקציות שנבדקו. אפשר לכבות את הסינון ולחפש בכל האפליקציות; ייתכן שחלקן לא יעבדו.",
        "No tested apps were found. You can turn the filter off and search all the apps; some may not work.",
        "Aucune application testée trouvée. Vous pouvez désactiver le filtre et chercher parmi toutes les applications ; certaines pourraient ne pas fonctionner.");
    public static string StoreNone => T("לא נמצאו אפליקציות.", "No apps were found.", "Aucune application trouvée.");
    public static string StoreUpdatesTitle(object? count) => T(
        $"עדכונים זמינים ({count})",
        $"Updates available ({count})",
        $"Mises à jour disponibles ({count})");
    public static string StoreUpdateLine(object? app, object? old, object? version) => T(
        $"{app}: מגרסה {old} לגרסה {version}",
        $"{app}: from version {old} to version {version}",
        $"{app} : de la version {old} à la version {version}");
    public static string StoreSourceLine(object? sources, object? date) => T(
        $"מקורות: {sources} • עודכן ב־{date}",
        $"Sources: {sources} • updated on {date}",
        $"Sources : {sources} • mise à jour le {date}");

    public static string StoreErrorOthers(object? error) => T($"{error} מוצגות האפליקציות משאר המקורות.", $"{error} The apps of the other sources are shown.", $"{error} Les applications des autres sources sont affichées.");
    public static string StoreErrorOldList(object? error) => T($"{error} מוצגת הרשימה הקודמת.", $"{error} The previous list is shown.", $"{error} La liste précédente est affichée.");
    public static string StoreAppLine(object? source, object? version, object? size, string licence) => T(
        $"גרסה {version}, {size}, מ־{source}. רישיון: {(licence.Length > 0 ? licence : "לא צוין")}.",
        $"Version {version}, {size}, from {source}. Licence: {(licence.Length > 0 ? licence : "not stated")}.",
        $"Version {version}, {size}, de {source}. Licence : {(licence.Length > 0 ? licence : "non précisée")}.");
    /// <param name="waiting">How many more apps wait in the queue.</param>
    public static string StoreDownloading(object? app, object? percent, object? size, int waiting) => T(
        $"מוריד את {app}… {percent} מתוך {size}" + (waiting switch { 0 => "", 1 => " (עוד אחת ממתינה בתור)", var n => $" (עוד {n} ממתינות בתור)" }),
        $"Downloading {app}… {percent} of {size}" + (waiting switch { 0 => "", 1 => " (one more is waiting)", var n => $" ({n} more are waiting)" }),
        $"Téléchargement de {app}… {percent} sur {size}" + (waiting switch { 0 => "", 1 => " (une autre en attente)", var n => $" ({n} autres en attente)" }));
    public static string StoreInstalled(object? app) => T($"{app} הותקנה. היא נמצאת במסך \"אפליקציות\".", $"{app} was installed. It is on the “Apps” screen.", $"{app} est installée. Elle se trouve sur l’écran « Applications ».");
    public static string StoreUpdated(object? app) => T($"{app} עודכנה. היא נמצאת במסך \"אפליקציות\".", $"{app} was updated. It is on the “Apps” screen.", $"{app} est à jour. Elle se trouve sur l’écran « Applications ».");
    public static string StoreNotInstalled(object? app) => T($"{app}: האפליקציה לא הותקנה", $"{app}: the app was not installed", $"{app} : l’application n’est pas installée");
    public static string StoreNotUpdated(object? app) => T($"{app}: העדכון לא הותקן", $"{app}: the update was not installed", $"{app} : la mise à jour n’est pas installée");
    public static string StoreAppCount(int count) => T(
        count == 1 ? "אפליקציה אחת" : $"{UiFormat.Number(count)} אפליקציות",
        count == 1 ? "1 app" : $"{UiFormat.Number(count)} apps",
        count == 1 ? "1 application" : $"{UiFormat.Number(count)} applications");
}
