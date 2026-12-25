namespace AndroDos.Core;

// Blocked apps, and the lock of the blocking (docs/SITES.md).
public static partial class Strings
{
    public static string AppsBlockTitle => T("חסימת אפליקציות", "Blocked apps", "Applications bloquées");
    public static string AppsBlockText => T(
        "אפליקציה חסומה לא תותקן ולא תיפתח ב־AndroDos. הקבצים שלה לא נמחקים, ואם היא פתוחה עכשיו היא תיחסם רק מהפתיחה הבאה. אפליקציות VPN נחסמות יחד עם הסוג \"VPN, פרוקסי ו־DNS מוצפן\".",
        "A blocked app is not installed and does not open in AndroDos. Its files are not deleted, and an app that is open now is blocked only from the next time it opens. VPN apps are blocked together with the kind “VPN, proxy and encrypted DNS”.",
        "Une application bloquée ne s’installe pas et ne s’ouvre pas dans AndroDos. Ses fichiers ne sont pas supprimés, et une application ouverte n’est bloquée qu’à sa prochaine ouverture. Les applications VPN sont bloquées avec le type « VPN, proxy et DNS chiffré ».");
    public static string BlockBrowsers => T("דפדפנים", "Browsers", "Navigateurs");
    public static string BlockBrowsersText => T(
        "דפדפן יכול לעקוף את חסימת האתרים, לכן כדאי לחסום גם אותו. AndroDos מזהה דפדפן לפי מה שהאפליקציה מצהירה, ולפעמים אפליקציה אחרת נראית כמו דפדפן. אפשר להתיר אותה ב\"האפליקציות שלי\".",
        "A browser can get around the blocking of sites, so it is worth blocking too. AndroDos knows a browser by what the app declares, and sometimes another app looks like one. You can allow it in “My apps”.",
        "Un navigateur peut contourner le blocage des sites : mieux vaut le bloquer aussi. AndroDos reconnaît un navigateur à ce que l’application déclare, et une autre application y ressemble parfois. Vous pouvez l’autoriser dans « Mes applications ».");
    public static string BrowsersBlocked => T("דפדפנים לא ייפתחו ולא יותקנו מעכשיו.", "From now on browsers do not open and are not installed.", "Désormais, les navigateurs ne s’ouvrent pas et ne s’installent pas.");
    public static string BrowsersOpened => T("דפדפנים ייפתחו ויותקנו כרגיל.", "Browsers open and install as usual.", "Les navigateurs s’ouvrent et s’installent normalement.");
    public static string AppListsCard => T("אפליקציות שתמיד מותרות או תמיד חסומות", "Apps that are always allowed or always blocked", "Applications toujours autorisées ou toujours bloquées");
    public static string AppListsOpen => T("האפליקציות שלי", "My apps", "Mes applications");
    public static string AppListsCount(int allowed, int refused) => T($"מותרות: {allowed}, חסומות: {refused}", $"Allowed: {allowed}, blocked: {refused}", $"Autorisées : {allowed}, bloquées : {refused}");
    public static string AppListsIntro => T(
        "בחרו אילו אפליקציות חסומות. דפדפנים ואפליקציות VPN מסומנים לבד כשהסוג שלהם חסום.",
        "Choose which apps are blocked. Browsers and VPN apps are marked by themselves when their kind is blocked.",
        "Choisissez les applications bloquées. Les navigateurs et les applications VPN sont cochés d’eux-mêmes quand leur type est bloqué.");
    public static string AppListsInstalled => T("אפליקציות מותקנות", "Installed apps", "Applications installées");
    public static string AppListsNone => T("עדיין אין אפליקציות מותקנות.", "No apps are installed yet.", "Aucune application n’est encore installée.");
    public static string AppIsBlocked => T("חסומה", "Blocked", "Bloquée");
    public static string AppIsAllowed => T("מותרת", "Allowed", "Autorisée");
    public static string AppBlockSwitch(string app) => T($"לחסום את {app}", $"Block {app}", $"Bloquer {app}");
    public static string AppIsBrowser => T("דפדפן", "Browser", "Navigateur");
    public static string AppIsVpn => T("אפליקציית VPN", "VPN app", "Application VPN");
    public static string AppsAllowedLabel => T("אפליקציות אחרות שמותר להתקין", "Other apps that may be installed", "Autres applications dont l’installation est permise");
    public static string AppsRefusedLabel => T("אפליקציות אחרות שאסור להתקין", "Other apps that may not be installed", "Autres applications dont l’installation est interdite");
    public static string AppsByNameText => T(
        "כתבו בכל שורה שם חבילה אחד, למשל com.example.app, או הדביקו את כתובת האפליקציה בחנות.",
        "Write one package name in each line, such as com.example.app, or paste the address of the app in a store.",
        "Écrivez un nom de paquet par ligne, par exemple com.example.app, ou collez l’adresse de l’application dans un magasin.");
    public static string AppListsWrong(string word) => T($"\"{word}\" אינו שם של חבילה. כתבו למשל com.example.app.", $"“{word}” is not a package name. Write for example com.example.app.", $"« {word} » n’est pas un nom de paquet. Écrivez par exemple com.example.app.");
    public static string AppListsSaved => T("הבחירה נשמרה.", "The choice is saved.", "Le choix est enregistré.");
    public static string AppListsClose => T("לסגור את חלון האפליקציות בלי לשמור", "Close the window of apps without saving", "Fermer la fenêtre des applications sans enregistrer");

    public static string AppBlocked => T("האפליקציה חסומה", "The app is blocked", "L’application est bloquée");
    public static string BlockedBrowserText => T(
        "בהגדרות של AndroDos נבחר לחסום דפדפנים. כדי להתיר את האפליקציה הזו: הגדרות, \"חסימת אפליקציות\", \"האפליקציות שלי\".",
        "The settings of AndroDos block browsers. To allow this app: Settings, “Blocked apps”, “My apps”.",
        "Les paramètres d’AndroDos bloquent les navigateurs. Pour autoriser cette application : Paramètres, « Applications bloquées », « Mes applications ».");
    public static string BlockedVpnText => T(
        "בהגדרות של AndroDos נבחר לחסום אפליקציות VPN. כדי להתיר את האפליקציה הזו: הגדרות, \"חסימת אפליקציות\", \"האפליקציות שלי\".",
        "The settings of AndroDos block VPN apps. To allow this app: Settings, “Blocked apps”, “My apps”.",
        "Les paramètres d’AndroDos bloquent les applications VPN. Pour autoriser cette application : Paramètres, « Applications bloquées », « Mes applications ».");
    public static string BlockedAppText => T(
        "בהגדרות של AndroDos נבחר לחסום את האפליקציה הזו. כדי להתיר אותה: הגדרות, \"חסימת אפליקציות\", \"האפליקציות שלי\".",
        "The settings of AndroDos block this app. To allow it: Settings, “Blocked apps”, “My apps”.",
        "Les paramètres d’AndroDos bloquent cette application. Pour l’autoriser : Paramètres, « Applications bloquées », « Mes applications ».");

    public static string LockTitle => T("נעילת החסימה", "Lock of the blocking", "Verrouillage du blocage");
    public static string LockText => T(
        "אחרי נעילה אי אפשר לשנות את חסימת האתרים והאפליקציות בלי אישור של מנהל המחשב. Windows מבקשת את האישור, ול־AndroDos אין סיסמה משלה. הנעילה חלה רק על חשבון ה־Windows הזה, ונשארת גם אם מסירים את AndroDos ומתקינים שוב.",
        "Once locked, the blocking of sites and apps cannot be changed without the approval of the computer’s administrator. Windows asks for the approval, and AndroDos has no password of its own. The lock is of this Windows account only, and it stays even if AndroDos is removed and installed again.",
        "Une fois verrouillé, le blocage des sites et des applications ne peut plus être modifié sans l’accord de l’administrateur de l’ordinateur. C’est Windows qui demande cet accord : AndroDos n’a pas de mot de passe. Le verrouillage ne concerne que ce compte Windows, et il reste même si AndroDos est supprimé puis réinstallé.");
    public static string LockLimits => T(
        "הנעילה שווה משהו רק אם לילד יש חשבון Windows רגיל משלו, שאינו מנהל. היא לא חלה על תוכנות אחרות במחשב, כמו Edge.",
        "The lock is only of use if the child has a standard Windows account of their own, not an administrator’s. It does not cover other programs on the computer, such as Edge.",
        "Le verrouillage n’est utile que si l’enfant a son propre compte Windows standard, et non un compte administrateur. Il ne couvre pas les autres programmes de l’ordinateur, comme Edge.");
    public static string LockOff => T("לא נעול. כל מי שמשתמש בחשבון הזה יכול לשנות את החסימה.", "Not locked. Whoever uses this account can change the blocking.", "Non verrouillé. Quiconque utilise ce compte peut modifier le blocage.");
    public static string LockOn => T("נעול. לשינוי צריך לפתוח את הנעילה באישור מנהל.", "Locked. To change it, unlock it with an administrator’s approval.", "Verrouillé. Pour le modifier, déverrouillez-le avec l’accord d’un administrateur.");
    public static string LockNothing => T("אין עדיין מה לנעול: שום אתר או אפליקציה לא חסומים.", "There is nothing to lock yet: no site or app is blocked.", "Il n’y a encore rien à verrouiller : aucun site ni aucune application n’est bloqué.");
    public static string LockNow => T("לנעול", "Lock", "Verrouiller");
    public static string LockEnd => T("לפתוח את הנעילה", "Unlock", "Déverrouiller");
    public static string LockAskTitle => T("לנעול את החסימה?", "Lock the blocking?", "Verrouiller le blocage ?");
    public static string LockAskText => T(
        "Windows תבקש עכשיו אישור של מנהל המחשב. בחלון שלה יופיע Registry Console Tool, הכלי של Microsoft שכותב את הנעילה.\n\nאחר כך, כדי לשנות את החסימה, יהיה צריך אישור כזה שוב. לפני הסרה סופית של AndroDos כדאי לפתוח את הנעילה.",
        "Windows now asks for the approval of the computer’s administrator. Its window names Microsoft’s “Registry Console Tool”, which writes the lock.\n\nAfter that, changing the blocking needs such an approval again. Before you remove AndroDos for good, unlock it first.",
        "Windows va maintenant demander l’accord de l’administrateur de l’ordinateur. Sa fenêtre nomme l’outil « Registry Console Tool » de Microsoft, qui inscrit le verrouillage.\n\nEnsuite, toute modification du blocage demandera de nouveau cet accord. Avant de supprimer définitivement AndroDos, déverrouillez-le.");
    public static string LockDone => T("החסימה נעולה.", "The blocking is locked.", "Le blocage est verrouillé.");
    public static string LockEnded => T("הנעילה נפתחה.", "The blocking is unlocked.", "Le blocage est déverrouillé.");
    public static string LockNotChanged => T("הנעילה לא השתנתה, כי לא התקבל אישור של מנהל המחשב.", "The lock did not change, because an administrator did not approve it.", "Le verrouillage n’a pas changé, faute d’accord d’un administrateur.");
    public static string LockTooLong => T(
        "הרשימות של האתרים והאפליקציות ארוכות מדי לנעילה. קצרו אותן ונסו שוב.",
        "The lists of sites and apps are too long for a lock. Shorten them and try again.",
        "Les listes de sites et d’applications sont trop longues pour être verrouillées. Raccourcissez-les et réessayez.");
    public static string BlockingIsLocked => T(
        "החסימה נעולה. כדי לשנות אותה צריך קודם לפתוח את הנעילה, באישור של מנהל המחשב.",
        "The blocking is locked. To change it, unlock it first, with the approval of the computer’s administrator.",
        "Le blocage est verrouillé. Pour le modifier, déverrouillez-le d’abord, avec l’accord de l’administrateur de l’ordinateur.");
}
