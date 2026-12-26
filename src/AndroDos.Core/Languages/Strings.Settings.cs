namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the settings. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string SettingsIntro => T(
        "תיקיית מנוע ההרצה, גרפיקה ותצוגה, אחסון נתונים, הרשאות ברירת מחדל, שפה, עדכונים ומידע משפטי.",
        "Engine folder, graphics and display, app data, default permissions, language, updates and legal information.",
        "Dossier du moteur, graphismes et affichage, données des applications, autorisations par défaut, langue, mises à jour et informations légales.");
    public static string EngineTitle => T("מנוע ההרצה AndroDos", "AndroDos engine", "Moteur AndroDos");
    public static string EngineText => T(
        "בחרו את תיקיית חבילת המנוע המכילה את AndroDos.Engine.exe, התיקייה runtime, הקובץ framework.jar והקובץ framework.jar.sha256. אין שימוש באמולטור או במכונה וירטואלית.",
        "Choose the engine’s folder: the one with AndroDos.Engine.exe, the runtime folder, framework.jar and framework.jar.sha256. No emulator or virtual machine is used.",
        "Choisissez le dossier du moteur : celui qui contient AndroDos.Engine.exe, le dossier runtime, framework.jar et framework.jar.sha256. Aucun émulateur ni machine virtuelle n’est utilisé.");
    public static string EngineFolder => T("תיקיית חבילת מנוע נוכחית", "Current engine folder", "Dossier actuel du moteur");
    public static string EngineFolderHint => T("טרם נבחרה תיקיית מנוע", "No engine folder chosen yet", "Aucun dossier de moteur choisi");
    public static string EngineFolderName => T(
        "נתיב תיקיית מנוע AndroDos",
        "Path of the AndroDos engine folder",
        "Chemin du dossier du moteur AndroDos");
    public static string ChooseEngineFolder => T("בחר תיקיית מנוע...", "Choose engine folder...", "Choisir le dossier du moteur...");
    public static string ChooseEngineFolderName => T(
        "בחר תיקיית מנוע של AndroDos",
        "Choose engine folder of AndroDos",
        "Choisir le dossier du moteur d’AndroDos");
    public static string OpenInExplorer => T("פתח בסייר הקבצים", "Open in File Explorer", "Ouvrir dans l’Explorateur");
    public static string OpenEngineInExplorerName => T(
        "פתח בסייר הקבצים את תיקיית המנוע",
        "Open in File Explorer: the engine folder",
        "Ouvrir dans l’Explorateur : dossier du moteur");
    public static string GraphicsAndDisplay => T("גרפיקה ותצוגה", "Graphics and display", "Graphismes et affichage");
    public static string DrawingEngine => T("מנוע ציור (גרפיקה)", "Rendering (graphics)", "Rendu (graphismes)");
    public static string GpuRecommended => T("GPU אוטומטי (מומלץ)", "Automatic GPU (recommended)", "GPU automatique (recommandé)");
    public static string GpuRecommendedText => T(
        "הציור נעשה בכרטיס המסך, אחרי בדיקה קצרה בכל פתיחה של אפליקציה. אם אין כרטיס מסך מתאים או שהבדיקה נכשלת, הציור נעשה לבד בתוכנה (CPU).",
        "Drawing is done by the graphics card, after a short test each time an app opens. If there is no suitable graphics card or the test fails, drawing is done in software (CPU) by itself.",
        "L’affichage est fait par la carte graphique, après un court test à chaque ouverture d’une application. S’il n’y a pas de carte adaptée ou si le test échoue, il est fait automatiquement par logiciel (CPU).");
    public static string GraphicsSoftware => T("ציור תוכנה (CPU)", "Software rendering (CPU)", "Rendu logiciel (CPU)");
    public static string GraphicsSoftwareText => T(
        "בלי כרטיס המסך, איטי יותר. מתאים אם מופיעים מסכים שחורים או תקלות בתצוגה. חל בפתיחה הבאה של כל אפליקציה.",
        "Without the graphics card, slower. For black screens or display faults. Applies the next time each app opens.",
        "Sans la carte graphique, plus lent. Utile en cas d’écran noir ou de défaut d’affichage. S’applique à la prochaine ouverture de chaque application.");
    public static string HighContrastText => T(
        "במצב ניגודיות גבוהה של Windows, התוכנה מותאמת אוטומטית לצבעי המערכת.",
        "In the high contrast mode of Windows, AndroDos follows the system colours by itself.",
        "En mode contraste élevé de Windows, AndroDos suit automatiquement les couleurs du système.");
    public static string HighContrastOn => T(
        "מצב ניגודיות גבוהה של Windows פעיל כעת — התוכנה משתמשת אוטומטית בצבעי המערכת.",
        "The high contrast mode of Windows is on — AndroDos uses the system colours.",
        "Le mode contraste élevé de Windows est actif — AndroDos utilise les couleurs du système.");
    public static string StorageTitle => T("אחסון נתוני אפליקציות", "App data", "Données des applications");
    public static string StorageText => T(
        "הנתונים של כל אפליקציה נשמרים בתיקייה נפרדת ומבודדת ב־AppContainer.",
        "The data of each app is kept in a separate folder, isolated by AppContainer.",
        "Les données de chaque application sont conservées dans un dossier séparé, isolé par AppContainer.");
    public static string StorageFolder => T("תיקיית אחסון נוכחית", "Current data folder", "Dossier de données actuel");
    public static string StorageFolderName => T(
        "תיקיית אחסון נתוני האפליקציות",
        "The folder of the apps’ data",
        "Dossier des données des applications");
    public static string OpenStorageInExplorerName => T(
        "פתח בסייר הקבצים את תיקיית נתוני האפליקציות",
        "Open in File Explorer: the folder of the apps’ data",
        "Ouvrir dans l’Explorateur : dossier des données des applications");
    public static string OpenLogs => T("פתח תיקיית יומנים", "Open logs folder", "Ouvrir le dossier des journaux");
    public static string OpenLogsName => T(
        "פתח תיקיית יומנים בסייר הקבצים",
        "Open logs folder in File Explorer",
        "Ouvrir le dossier des journaux dans l’Explorateur");
    public static string LogsKept => T(
        $"היומנים נשארים במחשב, בלי מה שמקלידים, ונמחקים אחרי {LogPrivacy.Days} ימים או כשמסירים את האפליקציה.",
        $"Logs stay on this computer, without what is typed. They are deleted after {LogPrivacy.Days} days, or when the app is removed.",
        $"Les journaux restent sur cet ordinateur, sans le texte saisi. Ils sont supprimés après {LogPrivacy.Days} jours, ou quand l’application est retirée.");
    public static string DefaultPermissions => T(
        "הרשאות ברירת מחדל לאפליקציות",
        "Default permissions for apps",
        "Autorisations par défaut des applications");
    public static string DefaultPermissionsText => T(
        "העדפות ברירת מחדל לאפליקציות חדשות. במנוע הנוכחי גישת הרשת נאכפת על ידי Windows לפי הרשאת INTERNET במניפסט.",
        "Defaults for new apps. In the current engine, Windows enforces network access by the INTERNET permission in the manifest.",
        "Réglages par défaut des nouvelles applications. Avec le moteur actuel, Windows impose l’accès au réseau selon l’autorisation INTERNET du manifeste.");
    public static string DefaultStorageText => T(
        "גישה לתיקיית הנתונים המבודדת של האפליקציה בלבד (ללא גישה למסמכים אישיים).",
        "Access only to the app’s own isolated data folder (no access to personal documents).",
        "Accès uniquement au dossier de données isolé de l’application (aucun accès aux documents personnels).");
    public static string DefaultStorageName => T(
        "הרשאת ברירת מחדל לאחסון מבודד",
        "Default permission: isolated storage",
        "Autorisation par défaut : stockage isolé");
    public static string DefaultNetworkText => T(
        "חיבור לאינטרנט עבור אפליקציות שמבקשות זאת במניפסט.",
        "A connection to the internet for apps that ask for it in their manifest.",
        "Connexion à Internet pour les applications qui la demandent dans leur manifeste.");
    public static string DefaultNetworkName => T("הרשאת ברירת מחדל לרשת", "Default permission: network", "Autorisation par défaut : réseau");
    public static string DevicesTitle => T("מיקרופון, מיקום, מצלמה ו־Bluetooth", "Microphone, location, camera and Bluetooth", "Micro, position, caméra et Bluetooth");
    public static string DevicesText => T(
        "חסומים לכל אפליקציה עד שתאשרו: AndroDos שואל בפעם הראשונה שהאפליקציה מבקשת. משנים את ההחלטה בפרטי האפליקציה.",
        "Blocked for every app until you agree: AndroDos asks the first time the app wants one. You can change the decision in the app’s details.",
        "Bloqués pour chaque application jusqu’à votre accord : AndroDos demande la première fois que l’application en a besoin. Vous pouvez changer d’avis dans les détails de l’application.");
    public static string LanguageAndUpdates => T("שפה ועדכונים", "Language and updates", "Langue et mises à jour");
    public static string LanguageText => T(
        "השפה שתבחרו חלה מיד על כל AndroDos. עד שתבחרו, השפה היא זו של Windows.",
        "The whole of AndroDos is shown in the language you choose, at once. Until you choose one, it follows the language of Windows.",
        "Tout AndroDos s’affiche aussitôt dans la langue choisie. Tant que vous n’en choisissez pas, il suit la langue de Windows.");
    /// <summary>After a choice, in the status bar.</summary>
    public static string LanguageNow => T("השפה הוחלפה לעברית.", "The language is now English.", "La langue est maintenant le français.");
    public static string CloseToClockTitle => T("X מסתיר את AndroDos ליד השעון", "X hides AndroDos next to the clock", "X masque AndroDos près de l’horloge");
    public static string CloseToClockOff => T(
        "עכשיו X סוגר את AndroDos. אפליקציות שפתוחות ממשיכות לפעול גם אחרי זה.",
        "Now X closes AndroDos. Apps that are open go on running after that.",
        "Actuellement, X ferme AndroDos. Les applications ouvertes continuent de fonctionner.");
    public static string CloseToClockOn => T(
        "החלון נסגר, ו-AndroDos נשאר כסמל ליד השעון של Windows, לפעמים מאחורי החץ. לחיצה עליו פותחת את החלון, ולחיצה ימנית מאפשרת לסגור את AndroDos לגמרי.",
        "The window closes and AndroDos stays as an icon next to the Windows clock, sometimes behind the arrow. A click opens the window, and a right click lets you close AndroDos completely.",
        "La fenêtre se ferme et AndroDos reste sous forme d’icône près de l’horloge de Windows, parfois derrière la flèche. Un clic ouvre la fenêtre, et un clic droit permet de fermer complètement AndroDos.");
    public static string CloseToClockSaved => T("מעכשיו X מסתיר את AndroDos ליד השעון.", "From now on X hides AndroDos next to the clock.", "Désormais, X masque AndroDos près de l’horloge.");
    public static string CloseClosesSaved => T("מעכשיו X סוגר את AndroDos.", "From now on X closes AndroDos.", "Désormais, X ferme AndroDos.");
    public static string OpenAndroDos => T("פתח את AndroDos", "Open AndroDos", "Ouvrir AndroDos");
    public static string CloseAndroDos => T("סגור את AndroDos", "Close AndroDos", "Fermer AndroDos");
    public static string AutomaticUpdates => T("עדכונים אוטומטיים", "Automatic updates", "Mises à jour automatiques");
    public static string UpdatesOnText => T(
        "התוכנה בודקת פעם ביום אם יש גרסה חדשה שלה, ואחרי שפתחת את החנות גם אם יש עדכונים לאפליקציות מהחנות. ההתקנה תמיד רק באישור שלך.",
        "AndroDos checks once a day for a new version of itself and, once you have opened the store, for updates of apps from it. Nothing is ever installed without your approval.",
        "AndroDos recherche une fois par jour une nouvelle version de lui-même et, une fois la boutique ouverte par vous, les mises à jour des applications qui en viennent. Rien n’est installé sans votre accord.");
    public static string DownloadAndUpdate => T("הורד ועדכן", "Download and update", "Télécharger et mettre à jour");
    public static string DownloadAndUpdateName => T(
        "הורד ועדכן לגרסה החדשה",
        "Download and update to the new version",
        "Télécharger et mettre à jour vers la nouvelle version");
    public static string UpdateProgressName => T(
        "התקדמות הורדת העדכון",
        "Progress of the update’s download",
        "Progression du téléchargement de la mise à jour");
    public static string CheckUpdatesNow => T("בדוק עדכונים עכשיו", "Check for updates now", "Rechercher maintenant");
    public static string ChangesText => T(
        "מה חדש בכל גרסה. הרשימה נפתחת לבד פעם אחת אחרי כל עדכון.",
        "What is new in each version. The list opens by itself once after every update.",
        "Les nouveautés de chaque version. La liste s’ouvre d’elle-même une fois après chaque mise à jour.");
    public static string WhatsNew => T("מה חדש", "What’s new", "Nouveautés");
    public static string WhatsNewName => T(
        "מה חדש: פתח את רשימת השינויים",
        "What’s new: open the list of changes",
        "Nouveautés : ouvrir la liste des changements");
    public static string GoogleTitle => T("שירותי Google", "Google services", "Services Google");
    public static string MicroGTitle => T("microG (תחליף קוד פתוח)", "microG (an open source replacement)", "microG (alternative open source)");
    public static string MicroGText => T(
        "AndroDos לא כוללת את שירותי Google. אפשר להפעיל את microG כדי שחלק מהאפליקציות שדורשות אותם יעבדו. הוא יורד מ־microG רק אם תדליק.",
        "AndroDos does not include Google services. You can turn on microG so that some of the apps that need them work. It is downloaded from microG only if you turn it on.",
        "AndroDos n’inclut pas les services Google. Vous pouvez activer microG pour que certaines applications qui en ont besoin fonctionnent. Il n’est téléchargé auprès de microG que si vous l’activez.");
    public static string MicroGSwitchName => T("הפעל את microG", "Turn on microG", "Activer microG");
    public static string MicroGAccountTitle => T("חשבון Google והתראות", "Google account and notifications", "Compte Google et notifications");
    public static string MicroGAccountText => T(
        "כדי להיכנס לחשבון Google באפליקציות ולקבל בהן התראות, microG רושם את המחשב הזה אצל Google.",
        "To sign in to a Google account in apps and get notifications in them, microG registers this computer with Google.",
        "Pour se connecter à un compte Google dans les applications et y recevoir des notifications, microG enregistre cet ordinateur auprès de Google.");
    public static string MicroGAccountOn => T(
        "פעיל. את החשבון מוסיפים מתוך האפליקציה, כשהיא מבקשת אותו.",
        "On. You add the account inside the app, when it asks for one.",
        "Actif. Le compte s’ajoute dans l’application, quand elle en demande un.");
    public static string MicroGAccountOff => T("כבוי. המחשב לא נרשם אצל Google.", "Off. This computer is not registered with Google.", "Désactivé. Cet ordinateur n’est pas enregistré auprès de Google.");
    public static string MicroGPushTitle => T("התראות גם כשהאפליקציות סגורות", "Notifications of closed apps too", "Notifications des applications fermées aussi");
    public static string MicroGPushText => T(
        "כשזה כבוי, התראות מגיעות רק לאפליקציות פתוחות או כאלה שממשיכות לפעול ברקע.",
        "When this is off, notifications come only to apps that are open or that keep running in the background.",
        "Si c’est désactivé, seules les applications ouvertes ou qui continuent en arrière-plan reçoivent des notifications.");
    public static string MicroGPushOn => T(
        "פעיל. microG פועל ברקע ומתחיל יחד עם Windows.",
        "On. microG runs in the background and starts with Windows.",
        "Actif. microG fonctionne en arrière-plan et démarre avec Windows.");
    public static string MicroGPushOff => T("כבוי. microG פועל רק יחד עם אפליקציות.", "Off. microG runs only together with apps.", "Désactivé. microG ne fonctionne qu’avec des applications.");
    public static string GoogleOriginalTitle => T("שירותי Google המקוריים", "Google’s own services", "Services Google d’origine");
    public static string GoogleOriginalText => T(
        "אם קיבלת את הקבצים של Google, בחר את התיקייה שלהם. AndroDos בודקת שכל קובץ הוא המקורי והחתום, ומפעילה אותם במקום microG.",
        "If you were given Google’s files, choose their folder. AndroDos checks that every file is the original, signed one, and uses them instead of microG.",
        "Si vous avez reçu les fichiers de Google, choisissez leur dossier. AndroDos vérifie que chaque fichier est l’original signé et les utilise à la place de microG.");
    public static string GoogleSwitchName => T(
        "הפעל את שירותי Google המקוריים",
        "Turn on Google’s own services",
        "Activer les services Google d’origine");
    public static string CompatListTitle => T("רשימת התאימות", "Compatibility list", "Liste de compatibilité");
    public static string CompatListSwitch => T("הורדת רשימת התאימות", "Download the compatibility list", "Télécharger la liste de compatibilité");
    public static string CompatListText => T(
        "פעם ביום לכל היותר AndroDos מורידה משרת AndroDos (אצל Cloudflare) רשימה של אפליקציות שנבדקו, כדי להציג \"נבדק ועובד\" או \"עובד חלקית\". הבקשה לא כוללת שום מידע על האפליקציות שלך. כשהאפשרות כבויה, לא נשלחת בקשה והרשימה שהורדה נמחקת. הסימון שלך תמיד גובר על הרשימה.",
        "At most once a day, AndroDos downloads a list of tested apps from an AndroDos server (at Cloudflare), to show “Tested, works” or “Partly works”. The request contains nothing about your apps. When this is off, no request is made and the downloaded list is deleted. Your own mark always takes precedence over the list.",
        "Au plus une fois par jour, AndroDos télécharge depuis un serveur AndroDos (chez Cloudflare) une liste d’applications testées, pour afficher « Testée, fonctionne » ou « Fonctionne en partie ». La demande ne contient rien sur vos applications. Quand cette option est désactivée, aucune demande n’est envoyée et la liste téléchargée est supprimée. Votre avis prévaut toujours sur la liste.");
    public static string CompatListSwitchName => T(
        "הורדת רשימת התאימות פעם ביום",
        "Download the compatibility list once a day",
        "Télécharger la liste de compatibilité une fois par jour");
    public static string SendMarksSwitch => T(
        "שליחת הסימונים שלי ל-AndroDos",
        "Send my marks to AndroDos",
        "Envoyer mes avis à AndroDos");
    public static string SendMarksText => T(
        "כל סימון שלך (עובד טוב, עובד חלקית או לא עובד) נשלח לצוות AndroDos אוטומטית, כדי שנדע מה עובד ומה צריך לתקן. נשלחים: שם האפליקציה, מזהה החבילה, הגרסה והחותם שלה, הסימון, קוד התקלה האחרונה אם הייתה, וגרסאות Windows ו-AndroDos. לא נשלחים יומנים, קבצים, או משהו שמזהה אותך או את המחשב.",
        "Every mark of yours (works well, partly works or doesn’t work) is sent to the AndroDos team automatically, so that we know what works and what to fix. What is sent: the app’s name, package name, version and signer, the mark, the code of the last failure if there was one, and the versions of Windows and AndroDos. No logs, no files, and nothing that identifies you or the computer.",
        "Chacun de vos avis (fonctionne bien, fonctionne en partie ou ne fonctionne pas) est envoyé automatiquement à l’équipe AndroDos, pour que nous sachions ce qui fonctionne et ce qu’il faut corriger. Sont envoyés : le nom de l’application, son package, sa version et son signataire, l’avis, le code de la dernière panne s’il y en a eu une, et les versions de Windows et d’AndroDos. Aucun journal, aucun fichier, rien qui vous identifie ou identifie l’ordinateur.");
    public static string SendMarksSwitchName => T(
        "שליחת הסימונים שלי ל-AndroDos אוטומטית",
        "Send my marks to AndroDos automatically",
        "Envoyer automatiquement mes avis à AndroDos");
    public static string GoogleLimitsTitle => T(
        "שירותי Google והמגבלות",
        "Google services and their limits",
        "Services Google et leurs limites");
    public static string GoogleLimitsText => T(
        "שירותי Google וחנות Google Play אינם כלולים ב־AndroDos. לכניסה לחשבון Google ולהתראות אפשר להפעיל את microG, תוכנה חופשית שמחליפה חלק מהם. אפליקציות שתלויות בשאר עשויות לעבוד חלקית בלבד או לא לעבוד כלל.",
        "Google services and the Google Play store are not part of AndroDos. For signing in with Google and for notifications you can turn on microG, free software that stands in for some of them. Apps that depend on the rest may work only in part, or not at all.",
        "Les services Google et le Google Play Store ne font pas partie d’AndroDos. Pour la connexion avec Google et les notifications, vous pouvez activer microG, un logiciel libre qui en remplace une partie. Les applications qui dépendent du reste peuvent ne fonctionner qu’en partie, ou pas du tout.");
    public static string LegalTitle => T(
        "נגישות, פרטיות, אבחון ומידע משפטי",
        "Accessibility, privacy, diagnostics and legal information",
        "Accessibilité, confidentialité, diagnostic et informations légales");
    public static string AccessibilityText => T(
        "מה הונגש, מה עדיין לא ומה החלופה, ואיך לפנות אלינו בבעיית נגישות.",
        "What is accessible, what is not yet and what to do instead, and how to contact us about an accessibility problem.",
        "Ce qui est accessible, ce qui ne l’est pas encore et par quoi le remplacer, et comment nous signaler un problème d’accessibilité.");
    public static string PrivacyText => T(
        "לפי חוק הגנת הפרטיות (תיקון 13): ללא מעקב או פרסום; דוחות תקלה נוצרים רק ביוזמתך לאחר ניקוי מזהים.",
        "By Israel’s Privacy Protection Law (Amendment 13): no tracking or advertising; problem reports are made only when you ask for one, after identifying details are removed.",
        "Selon la loi israélienne sur la protection de la vie privée (amendement 13) : ni suivi ni publicité ; un rapport n’est créé qu’à votre demande, après suppression des identifiants.");
    public static string OpenTermsAndLicences => T(
        "פתח תנאי שימוש ורישיונות קוד פתוח",
        "Open the terms of use and open source licences",
        "Ouvrir : conditions d’utilisation et licences open source");
    public static string TermsAndLicences => T(
        "תנאי שימוש ורישיונות קוד פתוח",
        "Terms of use and open source licences",
        "Conditions d’utilisation et licences open source");
    public static string TermsText => T(
        "הסכם הרישיון למשתמש (דין ישראלי) ומידע על רכיבי הקוד הפתוח.",
        "The licence agreement for users (Israeli law) and information about the open source components.",
        "Le contrat de licence de l’utilisateur (droit israélien) et des informations sur les composants open source.");
    public static string ExportDiagnostics => T(
        "ייצוא דוח אבחון מקומי",
        "Save a diagnostic report on this computer",
        "Enregistrer un rapport de diagnostic sur cet ordinateur");
    public static string ExportDiagnosticsText => T(
        "כולל גרסת תוכנה, מערכת הפעלה, מספר אפליקציות וזמינות מנוע. אינו כולל רשימת אפליקציות, נתיבים או יומנים — ללא שליחה לרשת.",
        "Holds the program version, the operating system, the number of apps and whether the engine is ready. No list of apps, no paths and no logs — nothing is sent.",
        "Contient la version du programme, le système d’exploitation, le nombre d’applications et l’état du moteur. Ni liste d’applications, ni chemins, ni journaux — rien n’est envoyé.");
    public static string SaveDiagnostics => T("שמור דוח מקומי (.json)", "Save report (.json)", "Enregistrer le rapport (.json)");
    public static string SaveDiagnosticsName => T(
        "שמור דוח מקומי (.json) לאבחון",
        "Save report (.json) for diagnostics",
        "Enregistrer le rapport (.json) de diagnostic");
    public static string EngineIncomplete => T("חבילה לא שלמה", "Incomplete package", "Dossier incomplet");
    public static string EngineIncompleteText => T(
        "התיקייה שנבחרה אינה חבילת מנוע שלמה. ודאו שהיא כוללת AndroDos.Engine.exe, runtime\\, framework.jar ו־framework.jar.sha256.",
        "The selected folder is not a complete engine package. Make sure it includes AndroDos.Engine.exe, runtime\\, framework.jar and framework.jar.sha256.",
        "Le dossier choisi n’est pas un moteur complet. Vérifiez qu’il contient AndroDos.Engine.exe, runtime\\, framework.jar et framework.jar.sha256.");
    public static string UpdatesAutoText => T(
        "התוכנה בודקת פעם ביום אם יש גרסה חדשה שלה, ואחרי שפתחת את החנות גם אם יש עדכונים לאפליקציות מהחנות. ההתקנה תמיד רק באישור שלך.",
        "The program checks once a day for a new version of itself and, once you have opened the store, for updates of apps from it. Nothing is ever installed without your approval.",
        "Le programme recherche une fois par jour une nouvelle version de lui-même et, une fois la boutique ouverte par vous, les mises à jour des applications qui en viennent. Rien n’est installé sans votre accord.");
    public static string UpdatesManualText => T(
        "הבדיקה האוטומטית כבויה. אפשר לבדוק בלחיצה.",
        "The automatic check is off. You can check with a click.",
        "La recherche automatique est désactivée. Vous pouvez rechercher d’un clic.");
    public static string MicroGOnVersion(object? version) => T($"פעיל, גרסה {version}.", $"On, version {version}.", $"Actif, version {version}.");
    public static string MicroGOff => T("כבוי. לא הורד דבר.", "Off. Nothing was downloaded.", "Désactivé. Rien n’a été téléchargé.");
    public static string GoogleOn => T("פעיל.", "On.", "Actifs.");
    public static string GoogleOff => T("כבוי.", "Off.", "Désactivés.");
    public static string CompatListIsOff => T(
        "ההורדה כבויה. לא נשלחות בקשות לשרת.",
        "The download is off. No requests are sent to the server.",
        "Le téléchargement est désactivé. Aucune demande n’est envoyée au serveur.");
    public static string CompatListNoneYet => T(
        "עדיין לא הורדה רשימה.",
        "No list has been downloaded yet.",
        "Aucune liste téléchargée pour l’instant.");
    public static string ChooseEngineDialog => T(
        "בחר את תיקיית חבילת מנוע AndroDos",
        "Choose the folder of the AndroDos engine package",
        "Choisir le dossier du moteur AndroDos");
    public static string FolderNotOpenedReason(object? reason) => T(
        $"לא ניתן לפתוח את התיקייה: {reason}",
        $"The folder could not be opened: {reason}",
        $"Impossible d’ouvrir le dossier : {reason}");
    public static string MicroGDownloading(object? percent) => T(
        $"מוריד את microG… {percent}",
        $"Downloading microG… {percent}",
        $"Téléchargement de microG… {percent}");
    public static string UpdateAvailable(object? version) => T(
        $"גרסה {version} זמינה",
        $"Version {version} is available",
        $"La version {version} est disponible");
    public static string UpdateDownloading(object? percent) => T(
        $"מוריד את העדכון… {percent}",
        $"Downloading the update… {percent}",
        $"Téléchargement de la mise à jour… {percent}");

    public static string StorageUsed(object? size, int apps) => T(
        $"{size} בשימוש על ידי {(apps == 1 ? "אפליקציה אחת" : $"{apps} אפליקציות")}",
        $"{size} used by {(apps == 1 ? "1 app" : $"{apps} apps")}",
        $"{size} utilisés par {(UiFormat.One(apps) ? $"{apps} application" : $"{apps} applications")}");
    public static string YourVersion(object? version, object? updates) => T($"הגרסה שלך: {version}. {updates}", $"Your version: {version}. {updates}", $"Votre version : {version}. {updates}");
    public static string CompatListState(object? date, int entries) => T(
        $"הרשימה עודכנה ב־{date} ({entries} רשומות).",
        $"The list was updated on {date} ({(entries == 1 ? "1 entry" : $"{entries} entries")}).",
        $"La liste a été mise à jour le {date} ({(UiFormat.One(entries) ? $"{entries} entrée" : $"{entries} entrées")}).");
    public static string CompatListStateAnd(object? date, int entries, object? downloaded) => T(
        $"הרשימה עודכנה ב־{date} ({entries} רשומות), הורדה ב־{downloaded}.",
        $"The list was updated on {date} ({(entries == 1 ? "1 entry" : $"{entries} entries")}) and downloaded on {downloaded}.",
        $"La liste a été mise à jour le {date} ({(UiFormat.One(entries) ? $"{entries} entrée" : $"{entries} entrées")}) et téléchargée le {downloaded}.");
}
