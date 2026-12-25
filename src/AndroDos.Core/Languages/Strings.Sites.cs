namespace AndroDos.Core;

// Blocked sites by kind (docs/SITES.md). Each text says what its list does not catch, and none names more than the kind in general.
public static partial class Strings
{
    public static string SitesTitle => T("חסימת אתרים", "Blocked sites", "Sites bloqués");
    public static string SitesText => T(
        "אפליקציות לא ייכנסו לאתרים מהסוגים שתבחרו, גם בדפים שנפתחים בתוך האפליקציה. שום רשימה אינה שלמה: יש אתרים שיעברו, ולפעמים אתר רגיל ייחסם בטעות. אפליקציה עם רשת או DNS משלה, כמו VPN וחלק מהדפדפנים, יכולה לעקוף את החסימה. AndroDos לא אוספת את האתרים שאתם נכנסים אליהם.",
        "Apps do not reach sites of the kinds you choose, also in pages that open inside an app. No list is complete: some sites get through, and an ordinary site is sometimes blocked by mistake. An app with a network or DNS of its own, such as a VPN and some browsers, can get around the blocking. AndroDos does not collect the sites you visit.",
        "Les applications n’accèdent pas aux sites des types que vous choisissez, même dans les pages ouvertes à l’intérieur d’une application. Aucune liste n’est complète : certains sites passent, et un site ordinaire est parfois bloqué par erreur. Une application qui a son propre réseau ou son propre DNS, comme un VPN et certains navigateurs, peut contourner le blocage. AndroDos ne collecte pas les sites que vous visitez.");

    public static string SiteKind(string kind) => kind switch
    {
        "adults" => T("מבוגרים", "Adults", "Adultes"),
        "fraud" => T("הונאה ותוכנות זדוניות", "Fraud and malware", "Fraude et logiciels malveillants"),
        "gambling" => T("הימורים", "Gambling", "Jeux d’argent"),
        "dating" => T("היכרויות", "Dating", "Rencontres"),
        "violence" => T("אלימות", "Violence", "Violence"),
        "drugs" => T("סמים", "Drugs", "Drogues"),
        "crypto" => T("קריפטו", "Crypto", "Cryptomonnaies"),
        "around" => T("VPN, פרוקסי ו־DNS מוצפן", "VPN, proxy and encrypted DNS", "VPN, proxy et DNS chiffré"),
        _ => kind
    };
    public static string SiteKindText(string kind) => kind switch
    {
        "adults" => T(
            "אתרים שמיועדים למבוגרים בלבד, ועם זה חיפוש בטוח ב־Google, ב־Bing וב־DuckDuckGo. חוסם גם רוב אתרי הסמים והאלימות. שמות האתרים נבדקים בשירות של Cloudflare.",
            "Sites for adults only, and with it safe search in Google, Bing and DuckDuckGo. It also blocks most sites of drugs and violence. The names of sites are checked with a service of Cloudflare.",
            "Sites réservés aux adultes, avec la recherche sécurisée dans Google, Bing et DuckDuckGo. Bloque aussi la plupart des sites de drogues et de violence. Les noms des sites sont vérifiés auprès d’un service de Cloudflare."),
        "fraud" => T(
            "אתרים ידועים של גניבת סיסמאות ושל תוכנות זדוניות. חנויות מזויפות לרוב לא נתפסות. שמות האתרים נבדקים בשירות של Cloudflare.",
            "Known sites that steal passwords or spread malware. Fake shops are mostly not caught. The names of sites are checked with a service of Cloudflare.",
            "Sites connus pour voler des mots de passe ou diffuser des logiciels malveillants. Les fausses boutiques échappent le plus souvent. Les noms des sites sont vérifiés auprès d’un service de Cloudflare."),
        "gambling" => T(
            "קזינו, הימורי ספורט, פוקר והגרלות, גם של המדינה, כמו מפעל הפיס.",
            "Casinos, sports betting, poker and lotteries, state lotteries too.",
            "Casinos, paris sportifs, poker et loteries, y compris celles de l’État."),
        "dating" => T("אתרים ושירותים להיכרויות.", "Dating sites and services.", "Sites et services de rencontres."),
        "violence" => T(
            "אתרים של תיעוד אלימות קשה. הרשימה קצרה, ולכן הרבה אתרים לא ייחסמו.",
            "Sites that show severe violence. The list is short, so many sites are not blocked.",
            "Sites montrant des violences graves. La liste est courte : beaucoup de sites ne sont pas bloqués."),
        "drugs" => T(
            "אתרים שמוכרים סמים או מדריכים לשימוש בהם. הרשימה קצרה, ולכן הרבה אתרים לא ייחסמו.",
            "Sites that sell drugs or guide their use. The list is short, so many sites are not blocked.",
            "Sites qui vendent des drogues ou en expliquent l’usage. La liste est courte : beaucoup de sites ne sont pas bloqués."),
        "crypto" => T("בורסות, ארנקים ואתרים של מטבעות.", "Exchanges, wallets and coin sites.", "Plateformes d’échange, portefeuilles et sites de monnaies."),
        "around" => T(
            "דרכים לעקוף את החסימה: שירותי VPN, אתרי פרוקסי ושרתים של DNS מוצפן. VPN של מקום העבודה אפשר להוסיף לאתרים המותרים.",
            "Ways around the blocking: VPN services, proxy sites and servers of encrypted DNS. You can add your workplace’s VPN to the allowed sites.",
            "Moyens de contourner le blocage : services VPN, sites proxy et serveurs de DNS chiffré. Vous pouvez ajouter le VPN de votre travail aux sites autorisés."),
        _ => kind
    };
    public static string SafeYouTube => T("מצב מוגבל ב־YouTube", "Restricted mode in YouTube", "Mode restreint dans YouTube");
    public static string SafeYouTubeText => T(
        "YouTube מסתיר סרטונים שהוא סימן כלא מתאימים לילדים, ואת התגובות.",
        "YouTube hides videos that it marked as unsuitable for children, and comments.",
        "YouTube masque les vidéos qu’il juge inadaptées aux enfants, ainsi que les commentaires.");

    public static string SitesOff => T("כבוי. שום אתר לא נחסם.", "Off. No site is blocked.", "Désactivé. Aucun site n’est bloqué.");
    public static string SitesOn => T("פעיל. שינוי חל על אפליקציה מהפתיחה הבאה שלה.", "On. A change applies to an app from the next time it opens.", "Activé. Un changement s’applique à une application dès sa prochaine ouverture.");
    public static string SitesOldEngine => T(
        "המנוע המותקן לא יודע לחסום אתרים. עדכון של AndroDos יוסיף את זה.",
        "The installed engine cannot block sites. An update of AndroDos adds this.",
        "Le moteur installé ne sait pas bloquer les sites. Une mise à jour d’AndroDos ajoute cette possibilité.");
    public static string SiteKindBlocked(string kind) => T($"אתרים מסוג \"{SiteKind(kind)}\" ייחסמו מהפתיחה הבאה של כל אפליקציה.", $"Sites of the kind “{SiteKind(kind)}” are blocked from the next time each app opens.", $"Les sites du type « {SiteKind(kind)} » seront bloqués dès la prochaine ouverture de chaque application.");
    public static string SiteKindOpened(string kind) => T($"אתרים מסוג \"{SiteKind(kind)}\" ייפתחו כרגיל מהפתיחה הבאה של כל אפליקציה.", $"Sites of the kind “{SiteKind(kind)}” open as usual from the next time each app opens.", $"Les sites du type « {SiteKind(kind)} » s’ouvriront normalement dès la prochaine ouverture de chaque application.");

    public static string SitesAskTitle => T("לבדוק שמות של אתרים ב־Cloudflare?", "Check the names of sites with Cloudflare?", "Vérifier les noms des sites auprès de Cloudflare ?");
    public static string SitesAskText => T(
        "כדי לדעת אם אתר שייך לסוג הזה, AndroDos שואלת שירות חינמי של Cloudflare, חברה אמריקאית.\n\nCloudflare תקבל את השם של כל אתר שאפליקציות פונות אליו, למשל example.com, ואת כתובת ה־IP שלכם. היא לא תקבל את הדף עצמו, מה שכתבתם בו או באיזו אפליקציה מדובר.\n\nAndroDos לא מקבלת את השמות ולא שומרת אותם. אם השירות לא עונה, אתרים לא נפתחים עד שהוא עונה.\n\nאפשר לכבות את זה בכל רגע.",
        "To know whether a site is of this kind, AndroDos asks a free service of Cloudflare, an American company.\n\nCloudflare gets the name of every site that apps turn to, such as example.com, and your IP address. It does not get the page itself, what you write in it, or which app it is.\n\nAndroDos does not receive the names and does not keep them. If the service does not answer, sites do not open until it does.\n\nYou can turn this off at any time.",
        "Pour savoir si un site est de ce type, AndroDos interroge un service gratuit de Cloudflare, une entreprise américaine.\n\nCloudflare reçoit le nom de chaque site auquel les applications s’adressent, par exemple example.com, et votre adresse IP. Elle ne reçoit ni la page, ni ce que vous y écrivez, ni l’application concernée.\n\nAndroDos ne reçoit pas ces noms et ne les conserve pas. Si le service ne répond pas, les sites ne s’ouvrent pas tant qu’il ne répond pas.\n\nVous pouvez désactiver cela à tout moment.");
    public static string SitesAgree => T("לבדוק ולחסום", "Check and block", "Vérifier et bloquer");

    public static string SiteListsOpen => T("האתרים שלי", "My sites", "Mes sites");
    public static string SiteListsCard => T("אתרים שתמיד מותרים או תמיד חסומים", "Sites that are always allowed or always blocked", "Sites toujours autorisés ou toujours bloqués");
    public static string SiteListsCount(int allowed, int refused) => T($"מותרים: {allowed}, חסומים: {refused}", $"Allowed: {allowed}, blocked: {refused}", $"Autorisés : {allowed}, bloqués : {refused}");
    public static string SiteListsIntro => T(
        "כתבו אתר אחד בכל שורה, למשל example.com. הבחירה חלה גם על כל מה שתחתיו, כמו mail.example.com.",
        "Write one site in each line, such as example.com. The choice covers everything under it too, such as mail.example.com.",
        "Écrivez un site par ligne, par exemple example.com. Le choix couvre aussi tout ce qui en dépend, comme mail.example.com.");
    public static string SitesAllowedLabel => T("תמיד מותרים", "Always allowed", "Toujours autorisés");
    public static string SitesAllowedText => T("נפתחים גם כשהסוג שלהם חסום.", "They open even when their kind is blocked.", "Ils s’ouvrent même si leur type est bloqué.");
    public static string SitesRefusedLabel => T("תמיד חסומים", "Always blocked", "Toujours bloqués");
    public static string SitesRefusedText => T("נחסמים גם כשכל המתגים כבויים.", "They are blocked even when every switch is off.", "Ils sont bloqués même si tous les interrupteurs sont désactivés.");
    public static string SiteListsWrong(string word) => T($"\"{word}\" אינו כתובת של אתר. כתבו למשל example.com.", $"“{word}” is not the address of a site. Write for example example.com.", $"« {word} » n’est pas l’adresse d’un site. Écrivez par exemple example.com.");
    public static string SiteListsLong => T("הרשימה ארוכה מדי. מחקו חלק מהאתרים.", "The list is too long. Remove some of the sites.", "La liste est trop longue. Retirez certains sites.");
    public static string SiteListsBoth(string site) => T($"{site} נמצא בשתי הרשימות. השאירו אותו באחת מהן.", $"{site} is in both lists. Leave it in one of them.", $"{site} figure dans les deux listes. Laissez-le dans une seule.");
    public static string SiteListsSave => T("שמירה", "Save", "Enregistrer");
    public static string SiteListsSaved => T("הרשימות נשמרו. הן חלות על אפליקציה מהפתיחה הבאה שלה.", "The lists are saved. They apply to an app from the next time it opens.", "Les listes sont enregistrées. Elles s’appliquent à une application dès sa prochaine ouverture.");
    public static string SiteListsClose => T("לסגור את חלון האתרים בלי לשמור", "Close the window of sites without saving", "Fermer la fenêtre des sites sans enregistrer");

    public static string RefusedSitesNone => T("בהפעלה האחרונה לא נחסמה פנייה לאתר.", "In the last run no request to a site was blocked.", "Lors de la dernière exécution, aucune demande à un site n’a été bloquée.");
    public static string RefusedSites(int count, bool more) => more
        ? T($"בהפעלה האחרונה נחסמו לפחות {count} פניות לאתרים.", $"In the last run, at least {count} requests to sites were blocked.", $"Lors de la dernière exécution, au moins {count} demandes à des sites ont été bloquées.")
        : count == 1 ? T("בהפעלה האחרונה נחסמה פנייה אחת לאתר.", "In the last run, 1 request to a site was blocked.", "Lors de la dernière exécution, 1 demande à un site a été bloquée.")
        : T($"בהפעלה האחרונה נחסמו {count} פניות לאתרים.", $"In the last run, {count} requests to sites were blocked.", $"Lors de la dernière exécution, {count} demandes à des sites ont été bloquées.");
    public static string RefusedSitesHint => T(
        "אם אתר נחסם בטעות, הוסיפו אותו לאתרים המותרים בהגדרות, בכרטיס \"חסימת אתרים\".",
        "If a site was blocked by mistake, add it to the allowed sites in the settings, on the “Blocked sites” card.",
        "Si un site a été bloqué par erreur, ajoutez-le aux sites autorisés dans les paramètres, dans la carte « Sites bloqués ».");
    public static string RefusedSitesNoAnswer => T(
        "חלק מהאתרים לא נפתחו כי שירות הבדיקה לא ענה.", "Some sites did not open because the checking service did not answer.", "Certains sites ne se sont pas ouverts parce que le service de vérification n’a pas répondu.");
}
