namespace AndroDos.Core;

// Ads in apps (docs/ADS.md). Nothing here may promise that every ad is gone.
public static partial class Strings
{
    public static string AdsTitle => T("פרסומות", "Ads", "Publicités");
    public static string BlockAds => T("לחסום פרסומות באפליקציות", "Block ads in apps", "Bloquer les publicités dans les applications");
    public static string BlockAdsText => T(
        "אפליקציות לא מוצאות את שרתי הפרסום המוכרים, ולכן רוב הפרסומות לא מופיעות. פרסומות שמגיעות מהשרת של האפליקציה עצמה, למשל ביוטיוב, נשארות. אפשר להתיר פרסומות לאפליקציה אחת בדף שלה.",
        "Apps do not find the known ad servers, so most ads do not appear. Ads that come from the app’s own server, as in YouTube, stay. You can allow ads for a single app on its page.",
        "Les applications ne trouvent pas les serveurs publicitaires connus : la plupart des publicités n’apparaissent donc pas. Celles qui viennent du serveur de l’application elle-même, comme dans YouTube, restent. Vous pouvez autoriser les publicités pour une seule application sur sa page.");
    public static string BlockAdsOn => T("פעיל. חל על אפליקציה מהפתיחה הבאה שלה.", "On. Applies to an app from the next time it opens.", "Activé. S’applique à une application dès sa prochaine ouverture.");
    public static string BlockAdsOff => T("כבוי. אפליקציות מציגות פרסומות כרגיל.", "Off. Apps show ads as usual.", "Désactivé. Les applications affichent les publicités normalement.");
    public static string BlockAdsHere => T("לחסום פרסומות באפליקציה הזו", "Block ads in this app", "Bloquer les publicités dans cette application");
    public static string BlockAdsHereOnText => T(
        "חל מהפתיחה הבאה של האפליקציה. אם משהו באפליקציה הפסיק לעבוד, או שצריך לצפות בפרסומת כדי לקבל פרס, כבו את זה.",
        "Applies the next time the app opens. If something in the app stopped working, or you need to watch an ad for a reward, turn this off.",
        "S’applique à la prochaine ouverture de l’application. Si quelque chose ne fonctionne plus, ou s’il faut regarder une publicité pour une récompense, désactivez cette option.");
    public static string BlockAdsHereOffText => T(
        "האפליקציה מציגה פרסומות כרגיל. שינוי חל מהפתיחה הבאה שלה.",
        "The app shows ads as usual. A change applies the next time it opens.",
        "L’application affiche les publicités normalement. Un changement s’applique à sa prochaine ouverture.");
    public static string BlockAdsAllOffText => T(
        "חסימת הפרסומות כבויה לכל האפליקציות. אפשר להפעיל אותה בהגדרות.",
        "Ad blocking is off for all apps. You can turn it on in the settings.",
        "Le blocage des publicités est désactivé pour toutes les applications. Vous pouvez l’activer dans les paramètres.");
    public static string BlockAdsOldEngine => T(
        "המנוע המותקן לא יודע לחסום פרסומות. עדכון של AndroDos יוסיף את זה.",
        "The installed engine cannot block ads. An update of AndroDos adds this.",
        "Le moteur installé ne sait pas bloquer les publicités. Une mise à jour d’AndroDos ajoute cette possibilité.");
    public static string BlockAdsNoInternet => T(
        "האפליקציה הזו לא משתמשת באינטרנט.", "This app does not use the internet.", "Cette application n’utilise pas Internet.");
    public static string AdsBlockedSaved(object? app) => T(
        $"פרסומות ב\"{app}\" ייחסמו מהפתיחה הבאה.", $"Ads in “{app}” are blocked from the next time it opens.", $"Les publicités dans « {app} » seront bloquées dès sa prochaine ouverture.");
    public static string AdsAllowedSaved(object? app) => T(
        $"\"{app}\" תציג פרסומות כרגיל מהפתיחה הבאה.", $"“{app}” shows ads as usual from the next time it opens.", $"« {app} » affichera les publicités normalement dès sa prochaine ouverture.");
    public static string AdsQuestionTitle => T("לחסום פרסומות באפליקציות?", "Block ads in apps?", "Bloquer les publicités dans les applications ?");
    public static string AdsQuestionText => T(
        "AndroDos יכולה לחסום פרסומות באפליקציות ובמשחקים. רוב הפרסומות לא יופיעו, אבל לא כולן.\n\nלפעמים החסימה מפריעה לאפליקציה: אולי משהו בה לא יעבוד, ולא יהיה אפשר לקבל פרס על צפייה בפרסומת. במקרה כזה מכבים את החסימה לאותה אפליקציה, בדף שלה.\n\nאפשר לשנות את הבחירה בכל רגע בהגדרות.",
        "AndroDos can block ads in apps and games. Most ads will not appear, but some will.\n\nBlocking sometimes gets in an app’s way: something in it may not work, and there is no reward for watching an ad. If so, turn blocking off for that app, on its page.\n\nYou can change your choice at any time in the settings.",
        "AndroDos peut bloquer les publicités dans les applications et les jeux. La plupart n’apparaîtront pas, mais certaines resteront.\n\nLe blocage gêne parfois une application : une fonction peut ne plus marcher, et il n’y a pas de récompense pour une publicité regardée. Dans ce cas, désactivez-le pour cette application, sur sa page.\n\nVous pouvez changer d’avis à tout moment dans les paramètres.");
    public static string AdsQuestionBlock => T("לחסום פרסומות", "Block ads", "Bloquer les publicités");
    public static string AdsQuestionShow => T("להציג פרסומות", "Show ads", "Afficher les publicités");
    public static string RefusedAdsNone => T(
        "בהפעלה האחרונה האפליקציה לא פנתה לשרתי פרסומות.", "In its last run the app did not turn to ad servers.", "Lors de sa dernière exécution, l’application ne s’est adressée à aucun serveur publicitaire.");
    public static string RefusedAds(int count) => count == 1
        ? T("בהפעלה האחרונה נחסמה פנייה אחת לשרת פרסומות.", "In the last run, 1 request to an ad server was blocked.", "Lors de la dernière exécution, 1 demande à un serveur publicitaire a été bloquée.")
        : T($"בהפעלה האחרונה נחסמו {count} פניות לשרתי פרסומות.", $"In the last run, {count} requests to ad servers were blocked.", $"Lors de la dernière exécution, {count} demandes à des serveurs publicitaires ont été bloquées.");
    public static string RefusedAdsMore(int count) => T(
        $"בהפעלה האחרונה נחסמו לפחות {count} פניות לשרתי פרסומות.", $"In the last run, at least {count} requests to ad servers were blocked.",
        $"Lors de la dernière exécution, au moins {count} demandes à des serveurs publicitaires ont été bloquées.");
}
