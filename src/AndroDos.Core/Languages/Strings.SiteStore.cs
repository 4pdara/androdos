namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the sites whose own pages the store shows (SiteStore.cs). Hebrew, English, French.</summary>
public static partial class Strings
{
    // The row after the results.
    public static string SitesSearch(string words) => T($"חיפוש ״{words}״ ב:", $"Search “{words}” in:", $"Rechercher « {words} » sur :");
    public static string SitesMore => T("עוד אפליקציות:", "More apps:", "Plus d’applications :");
    public static string SiteSearchName(string words, string site) => T($"חיפוש ״{words}״ באתר {site}", $"Search “{words}” on the site {site}", $"Rechercher « {words} » sur le site {site}");
    public static string SiteOpenName(string site) => T($"פתיחת האתר {site}", $"Open the site {site}", $"Ouvrir le site {site}");
    public static string SitesNote => T(
        "האתר נפתח כאן, בתוך החנות. הוא לא של AndroDos.",
        "The site opens here, inside the store. It does not belong to AndroDos.",
        "Le site s’ouvre ici, dans la boutique. Il n’appartient pas à AndroDos.");
    public static string SitesSecond(string second, string first) => T(
        $"ב־{second} אפשר למצוא גם אפליקציות שאין ב־{first}.",
        $"{second} also has apps that {first} does not have.",
        $"{second} propose aussi des applications absentes de {first}.");

    // The page of a site.
    public static string SiteBackToResults => T("חזרה לתוצאות", "Back to results", "Retour aux résultats");
    public static string SiteBackToResultsArrow => T("→ חזרה לתוצאות", "← Back to results", "← Retour aux résultats");
    public static string SiteGoBack => T("הדף הקודם", "Previous page", "Page précédente");
    public static string SiteGoForward => T("הדף הבא", "Next page", "Page suivante");
    public static string SiteReload => T("טעינה מחדש", "Reload", "Recharger");
    public static string SiteHome => T("דף הבית", "Home page", "Page d’accueil");
    public static string SiteAddress(string address) => T($"כתובת הדף: {address}", $"Page address: {address}", $"Adresse de la page : {address}");
    public static string SiteLoading => T("הדף נטען", "The page is loading", "Chargement de la page");
    public static string SiteLoaded(string site) => T($"הדף של {site} נטען.", $"The page of {site} has loaded.", $"La page de {site} est chargée.");
    public static string SiteNotice(string site) => T(
        $"זה הדף של {site}, לא של AndroDos. העוגיות והפרסומות של {site} חלות בו. קובץ שתוריד ייבדק לפני ההתקנה.",
        $"This page belongs to {site}, not to AndroDos. The cookies and the ads of {site} apply. A file that you download is checked before it is installed.",
        $"Cette page appartient à {site}, pas à AndroDos. Les cookies et les publicités de {site} s’y appliquent. Un fichier téléchargé est vérifié avant son installation.");
    public static string SiteClear => T("מחיקת נתוני האתר", "Clear the site’s data", "Effacer les données du site");
    public static string SiteClearTitle(string site) => T($"למחוק את הנתונים של {site}?", $"Clear the data of {site}?", $"Effacer les données de {site} ?");
    public static string SiteClearText => T(
        "העוגיות, הקבצים השמורים וההיסטוריה של האתר יימחקו מהמחשב הזה. אפליקציות שהתקנת נשארות.",
        "The site’s cookies, saved files and history are deleted from this computer. Apps that you installed stay.",
        "Les cookies, les fichiers enregistrés et l’historique du site sont supprimés de cet ordinateur. Les applications installées restent.");
    public static string SiteCleared(string site) => T($"הנתונים של {site} נמחקו.", $"The data of {site} was cleared.", $"Les données de {site} sont effacées.");
    public static string SiteNotCleared(string site) => T($"הנתונים של {site} לא נמחקו. אפשר לנסות שוב.", $"The data of {site} was not cleared. You can try again.", $"Les données de {site} n’ont pas été effacées. Vous pouvez réessayer.");
    public static string SitePageName(string site) => T($"הדף של {site}", $"The page of {site}", $"La page de {site}");

    public static string SiteNoBrowser => T("חסר רכיב של Windows", "A part of Windows is missing", "Un composant de Windows est absent");
    public static string SiteNoBrowserText => T(
        "כדי להציג את האתר כאן צריך את Microsoft Edge WebView2 Runtime. הוא מגיע עם Windows, אבל לא נמצא במחשב הזה. אפשר להתקין אותו מהאתר של Microsoft ולנסות שוב.",
        "To show the site here, AndroDos needs the Microsoft Edge WebView2 Runtime. It comes with Windows, but it is not on this computer. You can install it from Microsoft’s site and try again.",
        "Pour afficher le site ici, il faut Microsoft Edge WebView2 Runtime. Il est fourni avec Windows, mais il est absent de cet ordinateur. Vous pouvez l’installer depuis le site de Microsoft et réessayer.");
    public static string SiteGetBrowser => T("לאתר של Microsoft", "Go to Microsoft’s site", "Aller au site de Microsoft");
    public static string SiteNotShown => T("הדף לא נפתח", "The page did not open", "La page ne s’est pas ouverte");
    public static string SiteNotShownText(string site) => T(
        $"לא הצלחנו להגיע ל־{site}. כדאי לבדוק את החיבור לאינטרנט ולנסות שוב.",
        $"We could not reach {site}. Check the internet connection and try again.",
        $"Impossible de joindre {site}. Vérifiez la connexion à Internet et réessayez.");
    public static string SiteStopped => T("הדף הפסיק לעבוד. אפשר לטעון אותו שוב.", "The page stopped working. You can load it again.", "La page a cessé de fonctionner. Vous pouvez la recharger.");
    public static string SiteBrowserFailed => T("הדפדפן שמציג את האתר לא נפתח. אפשר לנסות שוב.", "The browser that shows the site did not open. You can try again.", "Le navigateur qui affiche le site ne s’est pas ouvert. Vous pouvez réessayer.");
    public static string SiteTryAgain => T("נסה שוב", "Try again", "Réessayer");
    public static string SiteOpenedOutside(string host) => T($"{host} הוא אתר אחר, ולכן נפתח בדפדפן שלך.", $"{host} is another site, so it opened in your browser.", $"{host} est un autre site : il s’est ouvert dans votre navigateur.");
    public static string SiteAddressRefused => T("הקישור הזה לא נפתח ב־AndroDos.", "This link does not open in AndroDos.", "Ce lien ne s’ouvre pas dans AndroDos.");

    // A file from a site.
    public static string SiteFileRefused(string site) => T(
        $"הקובץ מ־{site} לא הורד: AndroDos מוריד רק קובצי אפליקציה (APK, XAPK, APKS, APKM).",
        $"The file from {site} was not downloaded: AndroDos downloads only app files (APK, XAPK, APKS, APKM).",
        $"Le fichier de {site} n’a pas été téléchargé : AndroDos ne télécharge que des fichiers d’application (APK, XAPK, APKS, APKM).");
    public static string SiteFileTooLarge(string site) => T($"הקובץ מ־{site} גדול מדי ולא הורד.", $"The file from {site} is too large and was not downloaded.", $"Le fichier de {site} est trop volumineux et n’a pas été téléchargé.");
    public static string SiteFileBusy => T("יש כבר הורדה. אחרי שהיא תסתיים אפשר ללחוץ שוב.", "Something is already downloading. You can click again when it ends.", "Un téléchargement est déjà en cours. Vous pourrez cliquer de nouveau quand il sera terminé.");
    public static string SiteFileAskTitle(string site) => T($"להוריד קובץ מ־{site}?", $"Download a file from {site}?", $"Télécharger un fichier de {site} ?");
    public static string SiteFileAskText(string file) => T(
        $"הדף התחיל להוריד את הקובץ {file} בלי לחיצה. אם לא ביקשת אותו, אפשר לבטל.",
        $"The page started to download the file {file} without a click. If you did not ask for it, you can cancel.",
        $"La page a commencé à télécharger le fichier {file} sans clic. Si vous ne l’avez pas demandé, vous pouvez annuler.");
    public static string SiteFileDownload => T("הורדה", "Download", "Télécharger");
    public static string SiteDownloading(string file, string site, string done) => T($"מוריד את {file} מ־{site}: {done}", $"Downloading {file} from {site}: {done}", $"Téléchargement de {file} depuis {site} : {done}");
    public static string SiteDownloadPart(string percent, string size) => T($"{percent} מתוך {size}", $"{percent} of {size}", $"{percent} sur {size}");
    public static string SiteDownloadCancelled(string file) => T($"ההורדה של {file} בוטלה.", $"The download of {file} was cancelled.", $"Le téléchargement de {file} est annulé.");
    public static string SiteDownloadFailed(string file) => T($"ההורדה של {file} לא הסתיימה. אפשר לנסות שוב.", $"The download of {file} did not finish. You can try again.", $"Le téléchargement de {file} ne s’est pas terminé. Vous pouvez réessayer.");
    public static string SiteDownloadBlocked(string file) => T($"Windows חסם את הקובץ {file} כי הוא נראה לו מסוכן. הקובץ נמחק.", $"Windows blocked the file {file} because it seems dangerous to it. The file was deleted.", $"Windows a bloqué le fichier {file}, qu’il juge dangereux. Le fichier est supprimé.");
    public static string SiteDownloadNoSpace(string file) => T($"אין מספיק מקום בדיסק בשביל {file}.", $"There is not enough room on the disk for {file}.", $"Il n’y a pas assez de place sur le disque pour {file}.");

    // Where the file came from, on the page before the installation.
    public static string OriginFrom(string site, string address) => T($"הקובץ הורד מ־{site}: {address}", $"The file was downloaded from {site}: {address}", $"Le fichier vient de {site} : {address}");
    public static string AskedByApp(string app) => T($"האפליקציה {app} מבקשת להתקין את האפליקציה הזאת.", $"The app {app} asks to install this app.", $"L’application {app} demande à installer cette application.");
    public static string OriginUnknown => T(
        "ל־AndroDos אין מפתח מוכר של האפליקציה הזאת, ולכן אי אפשר לבדוק אם הקובץ מגיע מהמפתח שלה. חתימה תקינה לבדה לא מראה את זה.",
        "AndroDos knows no signing key of this app, so it cannot check whether the file comes from the app’s developer. A valid signature alone does not show that.",
        "AndroDos ne connaît aucune clé de signature de cette application et ne peut donc pas vérifier que le fichier vient de son développeur. Une signature valide ne suffit pas à le montrer.");
    public static string OriginDeveloper => T("הקובץ נחתם במפתח המוכר של מפתח האפליקציה.", "The file was signed with the known key of the app’s developer.", "Le fichier est signé avec la clé connue du développeur de l’application.");
    public static string OriginInstalled => T("הקובץ נחתם באותו מפתח כמו האפליקציה שכבר מותקנת כאן.", "The file was signed with the same key as the app that is already installed here.", "Le fichier est signé avec la même clé que l’application déjà installée ici.");
    public static string OriginKnown => T(
        "הקובץ נחתם באותו מפתח כמו הגרסה של האפליקציה שמוכרת ל־AndroDos.",
        "The file was signed with the same key as the copy of this app that AndroDos knows.",
        "Le fichier est signé avec la même clé que la copie de cette application connue d’AndroDos.");
    public static string OriginNotComparable => T(
        "הקובץ נחתם במפתח אחר מזה של הגרסה שמוכרת ל־AndroDos. זה מצב רגיל כשמאגר חותם על אפליקציות בעצמו, אבל אי אפשר לאשר כך שהקובץ מגיע ממפתח האפליקציה.",
        "The file was signed with another key than the copy of this app that AndroDos knows. That is usual when a repository signs apps itself, but it cannot confirm that the file comes from the app’s developer.",
        "Le fichier est signé avec une autre clé que la copie de cette application connue d’AndroDos. C’est courant quand un dépôt signe lui-même les applications, mais cela ne permet pas de confirmer que le fichier vient du développeur.");
    public static string OriginOtherInstalled => T(
        "אזהרה: הקובץ נחתם במפתח אחר מזה של האפליקציה שמותקנת כאן. ייתכן שמישהו שינה אותו. אי אפשר להתקין אותו במקומה, והאפליקציה המותקנת נשארת כמו שהיא. אם אתה בטוח בקובץ, צריך קודם להסיר את המותקנת, ואז גם הנתונים שלה נמחקים.",
        "Warning: the file was signed with another key than the app that is installed here. Someone may have changed it. It cannot be installed in its place, and the installed app stays as it is. If you are sure of the file, remove the installed app first; its data is deleted too.",
        "Attention : le fichier est signé avec une autre clé que l’application installée ici. Quelqu’un l’a peut-être modifié. Il ne peut pas la remplacer, et l’application installée reste telle quelle. Si vous êtes sûr du fichier, supprimez d’abord l’application installée ; ses données sont aussi effacées.");
    public static string OriginOtherDeveloper => T(
        "אזהרה: הקובץ לא נחתם במפתח המוכר של מפתח האפליקציה. ייתכן שמישהו שינה אותו. לא כדאי להתקין אותו.",
        "Warning: the file was not signed with the known key of the app’s developer. Someone may have changed it. It is better not to install it.",
        "Attention : le fichier n’est pas signé avec la clé connue du développeur de l’application. Quelqu’un l’a peut-être modifié. Mieux vaut ne pas l’installer.");

    public static string Origin(SignerOrigin origin) => origin switch
    {
        SignerOrigin.SameAsInstalled => OriginInstalled,
        SignerOrigin.SameAsDeveloper => OriginDeveloper,
        SignerOrigin.SameAsKnown => OriginKnown,
        SignerOrigin.NotComparable => OriginNotComparable,
        SignerOrigin.OtherThanInstalled => OriginOtherInstalled,
        SignerOrigin.OtherThanDeveloper => OriginOtherDeveloper,
        _ => OriginUnknown
    };

    /// <summary>The section of the privacy policy about the sites that are offered. Added on 24 December 2026, after the lawyer's approval of the policy.</summary>
    public static string SitesPrivacy(string sites, string addresses) => T(
        $"""
        14. אתרים בתוך החנות (נוסף ב-24.12.2026)
        • אחרי התוצאות בחנות אפשר לפתוח אתר של גורם אחר: {sites} ({addresses}). הדף מוצג בתוך AndroDos ברכיב הדפדפן של Windows (Microsoft Edge WebView2). שום דבר לא נשלח לאתר לפני שלחצת על הכפתור שלו. סעיף זה הוא חריג לסעיפים 2 ו-8.
        • אחרי הלחיצה האתר מקבל את מילות החיפוש שכתבת, ורואה את כתובת ה־IP שלך, את הדפים שפתחת ואת הקבצים שהורדת, כמו בכל דפדפן. העוגיות, הפרסומות וכלי המעקב שלו ושל השותפים שלו חלים שם, לפי מדיניות הפרטיות שלו. השרתים שלו יכולים להיות מחוץ לישראל.
        • נתוני האתר נשמרים במחשב שלך, בתיקייה נפרדת מהדפדפן שלך. אפשר למחוק אותם בכפתור "מחיקת נתוני האתר".
        • רכיב הדפדפן יכול לשלוח ל־Microsoft כתובות ופרטים על קבצים שהורדו, כדי לבדוק אם הם מסוכנים (SmartScreen), לפי מדיניות הפרטיות שלה ולפי ההגדרות שלך ב־Windows.
        • AndroDos לא קורא את הדפים, ואנחנו לא מקבלים שום מידע על השימוש שלך באתר.
        """,
        $"""
        14. Sites inside the store (added on 24 December 2026)
        • After the results in the store you can open a site that belongs to someone else: {sites} ({addresses}). The page is shown inside AndroDos by the browser component of Windows (Microsoft Edge WebView2). Nothing is sent to the site before you press its button. This section is an exception to sections 2 and 8.
        • After you press it, the site receives the search words you typed, and sees your IP address, the pages you open and the files you download, as in any browser. Its own cookies, ads and trackers, and those of its partners, apply there, under its privacy policy. Its servers may be outside Israel.
        • The site’s data is kept on your computer, in a folder apart from your own browser. You can delete it with the button “Clear the site’s data”.
        • The browser component can send Microsoft addresses and details of downloaded files, to check whether they are dangerous (SmartScreen), under Microsoft’s privacy policy and your Windows settings.
        • AndroDos does not read the pages, and we receive no information about your use of the site.
        """,
        $"""
        14. Sites dans la boutique (ajouté le 24 décembre 2026)
        • Après les résultats de la boutique, vous pouvez ouvrir un site qui appartient à un tiers : {sites} ({addresses}). La page s’affiche dans AndroDos avec le composant de navigation de Windows (Microsoft Edge WebView2). Rien n’est envoyé au site avant que vous ne cliquiez sur son bouton. Cette section est une exception aux sections 2 et 8.
        • Après le clic, le site reçoit les mots que vous avez saisis et voit votre adresse IP, les pages ouvertes et les fichiers téléchargés, comme dans tout navigateur. Ses cookies, publicités et outils de suivi, et ceux de ses partenaires, s’y appliquent selon sa politique de confidentialité. Ses serveurs peuvent se trouver hors d’Israël.
        • Les données du site restent sur votre ordinateur, dans un dossier séparé de votre navigateur. Vous pouvez les supprimer avec le bouton « Effacer les données du site ».
        • Le composant de navigation peut envoyer à Microsoft des adresses et des détails sur les fichiers téléchargés, pour vérifier s’ils sont dangereux (SmartScreen), selon la politique de confidentialité de Microsoft et vos réglages de Windows.
        • AndroDos ne lit pas les pages, et nous ne recevons aucune information sur votre utilisation du site.
        """);
}
