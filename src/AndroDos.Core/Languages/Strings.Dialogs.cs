namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the dialogs. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string CloseEscTip => T("סגור (Esc)", "Close (Esc)", "Fermer (Échap)");
    public static string LegalCloseWindowName => T("סגור חלון מסמך", "Close the document window", "Fermer la fenêtre du document");
    public static string LegalBodyName => T("תוכן המסמך", "Document text", "Texte du document");
    public static string Close => T("סגור", "Close", "Fermer");
    public static string LegalCloseName => T("סגור מסמך", "Close the document", "Fermer le document");
    public static string OpenSourceLicences => T("רישיונות קוד פתוח", "Open source licences", "Licences open source");
    public static string LicencesHelp => T(
        "פותח חלון עם הרכיבים והרישיונות שלהם",
        "Opens a window with the components and their licences",
        "Ouvre une fenêtre avec les composants et leurs licences");
    public static string LicencesWindowTitle => T(
        "AndroDos — רישיונות קוד פתוח",
        "AndroDos — Open source licences",
        "AndroDos — Licences open source");
    public static string LicencesIntro => T(
        "הרכיבים של אחרים שיש ב־AndroDos, והרישיון של כל אחד מהם בשפת המקור. בחרו רכיב כדי לקרוא.",
        "The components by others that are in AndroDos, each with its licence in the original language. Select a component to read it.",
        "Les composants tiers inclus dans AndroDos, chacun avec sa licence dans la langue d’origine. Sélectionnez un composant pour la lire.");
    public static string LicencesCloseWindowName => T("סגור חלון רישיונות", "Close the licences window", "Fermer la fenêtre des licences");
    public static string LicencesListName => T("רשימת הרכיבים", "List of components", "Liste des composants");
    public static string LicencesTextName => T(
        "פרטי הרכיב ונוסח הרישיון",
        "Component details and licence text",
        "Détails du composant et texte de la licence");
    public static string LicencesCloseName => T("סגור רישיונות", "Close the licences", "Fermer les licences");
    public static string LicencesOpenFile => T("פתיחת הקובץ המלא", "Open the full file", "Ouvrir le fichier complet");
    public static string LicencesOpenFileName => T(
        "פתיחת הקובץ המלא של הרישיונות",
        "Open the full file of licences",
        "Ouvrir le fichier complet des licences");
    public static string ChangesWindowTitle => T("AndroDos — רשימת השינויים", "AndroDos — What’s new", "AndroDos — Nouveautés");
    public static string ChangesCloseWindowName => T("סגור את רשימת השינויים", "Close the list of changes", "Fermer la liste des nouveautés");
    public static string ChangesAll => T("כל הגרסאות", "All versions", "Toutes les versions");
    public static string ChangesAllName => T(
        "הצג את השינויים בכל הגרסאות",
        "Show what’s new in all versions",
        "Afficher les nouveautés de toutes les versions");
    public static string ReportWindowTitle => T("AndroDos — דיווח תקלה", "AndroDos — Report a problem", "AndroDos — Signaler un problème");
    public static string ReportIntro => T(
        "שליחת הדוח היא בחירה מלאה שלך. לפני היצירה מוצג בדיוק מה ייכלל, וניתן להסיר סימון מכל פריט או לשמור לקובץ מקומי.",
        "Sending a report is entirely your choice. You see exactly what it will contain before it is created, and you can clear any item or save it to a file on this computer.",
        "L’envoi du rapport dépend entièrement de vous. Vous voyez exactement son contenu avant sa création, et vous pouvez décocher chaque élément ou l’enregistrer dans un fichier sur cet ordinateur.");
    public static string ReportCloseWindowName => T("סגור חלון דיווח תקלה", "Close the problem report window", "Fermer la fenêtre du signalement");
    public static string ReportNoApps => T(
        "אין עדיין אפליקציות מותקנות לדיווח",
        "There are no installed apps to report yet",
        "Aucune application installée à signaler pour l’instant");
    public static string ReportNoAppsText => T(
        "דוח תקלה נוצר עבור אפליקציה מותקנת וכולל את יומני ההרצה המנוקים שלה. אם ברצונכם לדווח על בעיה כללית במערכת, אפשר לייצא דוח אבחון מקומי (.json).",
        "A problem report is about an installed app and includes its run logs, with personal details removed. To report a general problem, you can save a diagnostic report on this computer (.json).",
        "Un signalement concerne une application installée et contient ses journaux d’exécution, sans données personnelles. Pour un problème général, vous pouvez enregistrer un rapport de diagnostic sur cet ordinateur (.json).");
    public static string ReportSaveDiagnostics => T(
        "שמור דוח אבחון מערכת (.json)",
        "Save a system diagnostic report (.json)",
        "Enregistrer un rapport de diagnostic du système (.json)");
    public static string ReportWhichApp => T("אפליקציה לדיווח", "App to report", "Application concernée");
    public static string ShowInExplorer => T("הצג קובץ בסייר הקבצים", "Show in File Explorer", "Afficher dans l’Explorateur de fichiers");
    public static string ReportNoteLabel => T(
        "תיאור קצר של התקלה (לא חובה)",
        "Short description of the problem (optional)",
        "Brève description du problème (facultatif)");
    public static string ReportNoteHint => T(
        "לדוגמה: האפליקציה נסגרה כשלחצתי על שמירה...",
        "For example: the app closed when I clicked Save...",
        "Par exemple : l’application s’est fermée quand j’ai cliqué sur Enregistrer...");
    public static string ReportNoteHelp => T(
        "אין להזין סיסמאות, מספרי זיהוי או פרטים אישיים. לדוגמה: האפליקציה נסגרה כשלחצתי על שמירה...",
        "Do not enter passwords, ID numbers or personal details. For example: the app closed when I clicked Save...",
        "N’indiquez ni mot de passe, ni numéro d’identité, ni données personnelles. Par exemple : l’application s’est fermée quand j’ai cliqué sur Enregistrer...");
    public static string ReportNoteWarning => T(
        "אין להזין סיסמאות, מספרי זיהוי או פרטים אישיים.",
        "Do not enter passwords, ID numbers or personal details.",
        "N’indiquez ni mot de passe, ni numéro d’identité, ni données personnelles.");
    public static string ReportWhatIsIncluded => T(
        "בדיוק מה ייכלל בדוח (אפשר להסיר סימון מכל פריט):",
        "Exactly what the report will contain (you can clear any item):",
        "Contenu exact du rapport (vous pouvez décocher chaque élément) :");
    public static string ReportAppDetails => T("פרטי האפליקציה", "App details", "Informations sur l’application");
    public static string ReportVersions => T(
        "גרסת Windows ומנוע AndroDos",
        "Windows version and AndroDos engine",
        "Version de Windows et moteur AndroDos");
    public static string ReportLogs => T(
        "יומן מנוקה מההרצות האחרונות",
        "Cleaned log of the latest runs",
        "Journal nettoyé des dernières exécutions");
    public static string ReportLogsText => T(
        "שורות יומן של המנוע והאפליקציה לאחר החלפת שם משתמש, שם מחשב ונתיבים אישיים בסימונים.",
        "Log lines of the engine and the app, with your user name, computer name and personal paths replaced by placeholders.",
        "Lignes de journal du moteur et de l’application, où le nom d’utilisateur, le nom de l’ordinateur et les chemins personnels sont remplacés par des repères.");
    public static string ReportNeverIncluded => T("לא נכללים לעולם: ", "Never included: ", "Jamais inclus : ");
    public static string ReportNeverIncludedText => T(
        "קובץ ה־APK, נתוני האפליקציה, התמונות, הקבצים השמורים ומסד הנתונים שלך.",
        "the APK file, the app’s data, your pictures, your saved files and your database.",
        "le fichier APK, les données de l’application, vos images, vos fichiers enregistrés et votre base de données.");
    public static string ReportCleaning => T(
        "ניקוי פרטים מזהים ופרטיות: ",
        "Personal details are removed: ",
        "Suppression des données personnelles : ");
    public static string ReportCleaningText => T(
        "שם המשתמש, שם המחשב ונתיבים אישיים כבר מוחלפים אוטומטית ב־",
        "your user name, computer name and personal paths have already been replaced with ",
        "le nom d’utilisateur, le nom de l’ordinateur et les chemins personnels sont déjà remplacés par ");
    public static string ReportCleaningEnd => T(
        ". היומנים עשויים לכלול טקסט שהאפליקציה עצמה הדפיסה — מומלץ לעבור על התצוגה המקדימה לפני שליחה. מסירת הדוח היא בהתנדבות מלאה.",
        ". The logs may contain text that the app itself wrote, so look through the preview before you send it. Sending a report is entirely voluntary.",
        ". Les journaux peuvent contenir du texte écrit par l’application elle-même : parcourez l’aperçu avant l’envoi. L’envoi du rapport est entièrement facultatif.");
    public static string ReadPrivacyPolicy => T("קראו את מדיניות הפרטיות", "Read the privacy policy", "Lire la politique de confidentialité");
    public static string ReportPreview => T(
        "תצוגה מקדימה של היומן המנוקה והנתונים בדוח",
        "Preview of the cleaned log and the data in the report",
        "Aperçu du journal nettoyé et des données du rapport");
    public static string ReportPreviewText => T(
        "נוצר ישירות ממנוע הדוחות של AndroDos ומתעדכן לפי התיבות שסימנת",
        "Made by AndroDos’s own report engine; it follows the boxes you tick",
        "Créé par le module de rapport d’AndroDos ; il suit les cases que vous cochez");
    public static string ReportPreviewName => T(
        "תצוגה מקדימה של היומן המנוקה ותוכן הדוח",
        "Preview of the cleaned log and the contents of the report",
        "Aperçu du journal nettoyé et du contenu du rapport");
    public static string ReportSend => T("שלח דוח תקלה", "Send report", "Envoyer le rapport");
    public static string ReportSendTip => T(
        "שולח לצוות AndroDos את מה שמוצג למעלה בלבד. הדוח נשמר 90 יום.",
        "Sends the AndroDos team only what is shown above. The report is kept for 90 days.",
        "Envoie à l’équipe AndroDos uniquement ce qui est affiché ci-dessus. Le rapport est conservé 90 jours.");
    public static string ReportSendName => T(
        "שלח דוח תקלה לצוות AndroDos",
        "Send report to the AndroDos team",
        "Envoyer le rapport à l’équipe AndroDos");
    public static string ReportSaveZip => T(
        "שמור לקובץ (.zip) במקום לשלוח",
        "Save to a file (.zip) instead",
        "Enregistrer dans un fichier (.zip) à la place");
    public static string WorksWindowTitle => T(
        "AndroDos — שליחת סימון",
        "AndroDos — Send a mark",
        "AndroDos — Envoyer un avis");
    public static string WorksTitle => T(
        "שליחת הסימון לצוות AndroDos",
        "Send the mark to the AndroDos team",
        "Envoyer l’avis à l’équipe AndroDos");
    public static string MarksAskTitle => T(
        "לשלוח לנו את הסימונים שלך?",
        "Send us your marks?",
        "Nous envoyer vos avis ?");
    public static string MarksAskIntro => T(
        "כך נדע אילו אפליקציות עובדות ומה צריך לתקן. אם תאשר, כל סימון (עובד טוב, עובד חלקית או לא עובד) יישלח מעכשיו אוטומטית, וגם הסימונים שכבר עשית. לא נשאל שוב, ואפשר לכבות את זה בכל רגע בהגדרות. זה מה שנשלח, לדוגמה על האפליקציה שסימנת עכשיו:",
        "This tells us which apps work and what we need to fix. If you agree, every mark (works well, partly works or doesn’t work) is sent automatically from now on, and so are the marks you already made. We won’t ask again, and you can turn it off at any time in Settings. This is what is sent, for example for the app you have just marked:",
        "Nous saurons ainsi quelles applications fonctionnent et ce qu’il faut corriger. Si vous acceptez, chaque avis (fonctionne bien, fonctionne en partie ou ne fonctionne pas) sera désormais envoyé automatiquement, ainsi que ceux que vous avez déjà donnés. Nous ne reposerons pas la question, et vous pouvez désactiver l’envoi à tout moment dans les paramètres. Voici ce qui est envoyé, par exemple pour l’application que vous venez de marquer :");
    public static string MarksAskYes => T(
        "כן, לשלוח אוטומטית",
        "Yes, send automatically",
        "Oui, envoyer automatiquement");
    public static string MarksAskNo => T(
        "לא לשלוח",
        "Don’t send",
        "Ne pas envoyer");
    public static string MarksAskYesTip => T(
        "מעכשיו כל סימון יישלח לצוות AndroDos אוטומטית.",
        "From now on, every mark is sent to the AndroDos team automatically.",
        "Désormais, chaque avis sera envoyé automatiquement à l’équipe AndroDos.");
    public static string WorksIntro => T(
        "השליחה היא בחירה שלך. זה כל מה שיישלח, בדיוק כפי שמוצג כאן, ורק אחרי שתלחצו על \"שלח דיווח\".",
        "Sending is your choice. This is everything that will be sent, exactly as shown here, and only after you press “Send report”.",
        "L’envoi dépend de vous. Voici tout ce qui sera envoyé, exactement comme affiché ici, et seulement après avoir cliqué sur « Envoyer le rapport ».");
    public static string WorksCloseWindowName => T("סגור את חלון הדיווח", "Close the report window", "Fermer la fenêtre du rapport");
    public static string WorksWhatIsSent => T("מה יישלח", "What will be sent", "Ce qui sera envoyé");
    public static string WorksFieldsName => T("השדות שיישלחו בדיווח", "The fields that will be sent", "Les champs qui seront envoyés");
    public static string WorksNotSent => T("לא נשלחים: ", "Not sent: ", "Non envoyé : ");
    public static string WorksNotSentText => T(
        "יומנים, קבצים, קובץ ה־APK, נתוני האפליקציה, שם המשתמש, שם המחשב, ושום מזהה שלך או של המחשב.",
        "logs, files, the APK file, the app’s data, your user name, your computer name, or anything that identifies you or the computer.",
        "journaux, fichiers, fichier APK, données de l’application, nom d’utilisateur, nom de l’ordinateur, ni aucun identifiant de vous ou de l’ordinateur.");
    public static string WorksWhereTo => T("לאן זה הולך: ", "Where it goes: ", "Destination : ");
    public static string WorksWhereToText => T(
        "דרך שרת של AndroDos אצל Cloudflare אל מאגר פרטי של AndroDos ב־GitHub (שניהם מחוץ לישראל). כתובת ה־IP שלך לא נשמרת. הסימון משמש רק כדי לדעת אילו אפליקציות עובדות, לתקן את מה שלא עובד ולעדכן את רשימת התאימות, ונמחק אחרי 12 חודשים לכל המאוחר.",
        "through an AndroDos server at Cloudflare to a private AndroDos repository on GitHub (both outside Israel). Your IP address is not stored. The mark is used only to know which apps work, to fix what does not and to update the compatibility list, and is deleted after 12 months at the latest.",
        "via un serveur AndroDos chez Cloudflare vers un dépôt privé d’AndroDos sur GitHub (tous deux hors d’Israël). Votre adresse IP n’est pas conservée. L’avis sert uniquement à savoir quelles applications fonctionnent, à corriger ce qui ne fonctionne pas et à mettre à jour la liste de compatibilité ; il est supprimé au plus tard après 12 mois.");
    public static string WorksExact => T(
        "התוכן המדויק שיישלח (JSON)",
        "The exact content that will be sent (JSON)",
        "Le contenu exact qui sera envoyé (JSON)");
    public static string WorksExactText => T(
        "זה גוף הבקשה כפי שהוא, בלי שום תוספת",
        "This is the body of the request as it is, with nothing added",
        "Voici le corps de la requête tel quel, sans aucun ajout");
    public static string WorksExactName => T(
        "התוכן המדויק שיישלח, בפורמט JSON",
        "The exact content that will be sent, as JSON",
        "Le contenu exact qui sera envoyé, au format JSON");
    public static string WorksSend => T("שלח דיווח", "Send report", "Envoyer le rapport");
    public static string WorksSendTip => T(
        "שולח לצוות AndroDos את מה שמוצג למעלה בלבד.",
        "Sends the AndroDos team only what is shown above.",
        "Envoie à l’équipe AndroDos uniquement ce qui est affiché ci-dessus.");
    public static string WorksSendName => T(
        "שלח דיווח לצוות AndroDos",
        "Send report to the AndroDos team",
        "Envoyer le rapport à l’équipe AndroDos");
    public static string ConfirmRemove => T("כן, הסר", "Yes, remove", "Oui, retirer");
    public static string LicencesTextFor(object? name) => T(
        $"פרטי הרכיב ונוסח הרישיון: {name}",
        $"Component details and licence text: {name}",
        $"Détails du composant et texte de la licence : {name}");
    public static string FileNotOpened => T("לא ניתן לפתוח את הקובץ", "The file could not be opened", "Impossible d’ouvrir le fichier");
    public static string FileIsHere(object? path) => T(
        $"הקובץ נמצא כאן:\n{path}",
        $"The file is here:\n{path}",
        $"Le fichier se trouve ici :\n{path}");
    public static string UpdatedTo(object? version) => T(
        $"AndroDos עודכן לגרסה {version}",
        $"AndroDos was updated to version {version}",
        $"AndroDos est passé à la version {version}");
    public static string UpdatedText => T(
        "מה חדש. אפשר לחזור לרשימה הזו מההגדרות, תחת \"שפה ועדכונים\".",
        "Here is what’s new. You can come back to this list from Settings, under “Language and updates”.",
        "Voici les nouveautés. Vous retrouverez cette liste dans les Paramètres, sous « Langue et mises à jour ».");
    public static string ChangesTitle => T("רשימת השינויים", "What’s new", "Nouveautés");
    public static string ChangesTitleText(object? version) => T(
        $"מה השתנה בכל גרסה של AndroDos. הגרסה שלך: {version}.",
        $"What changed in each version of AndroDos. Your version: {version}.",
        $"Ce qui a changé dans chaque version d’AndroDos. Votre version : {version}.");
    public static string ReportTitleFor(object? app) => T($"דיווח תקלה — {app}", $"Report a problem — {app}", $"Signaler un problème — {app}");
    public static string ReportPreviewFailed(object? reason) => T(
        $"לא ניתן לטעון תצוגה מקדימה: {reason}",
        $"The preview could not be loaded: {reason}",
        $"Impossible de charger l’aperçu : {reason}");
    public static string ReportSystemLine(object? windows, object? architecture, object? engine) => T(
        $"{windows}, ארכיטקטורה {architecture}, מנוע {engine}.",
        $"{windows}, {architecture} architecture, engine {engine}.",
        $"{windows}, architecture {architecture}, moteur {engine}.");
    public static string ReportLogsNone => T(
        "יומן מנוקה (אין עדיין הרצות מוקלטות לאפליקציה זו)",
        "Cleaned log (no runs of this app recorded yet)",
        "Journal nettoyé (aucune exécution enregistrée pour cette application)");
    public static string ReportLogsSome(object? crashes, object? launches) => T(
        $"יומן מקוצר ומנוקה ({crashes} מתוך {launches} ההרצות האחרונות הסתיימו בשגיאה)",
        $"Shortened, cleaned log ({crashes} of the last {launches} runs ended with an error)",
        $"Journal abrégé et nettoyé ({crashes} des {launches} dernières exécutions se sont terminées par une erreur)");
    public static string ReportSaveDialog => T(
        "שמירת דוח תקלה מקומי (.zip)",
        "Save a problem report on this computer (.zip)",
        "Enregistrer un rapport de problème sur cet ordinateur (.zip)");
    public static string ReportSaveToFile => T(
        "שמור דוח תקלה לקובץ (.zip)",
        "Save the problem report to a file (.zip)",
        "Enregistrer le rapport dans un fichier (.zip)");
    public static string ReportSavedAndPage(object? file) => T(
        $"הדוח נשמר ב־{file}. בדפדפן נפתח טופס דיווח בגיטהאב של AndroDos: גררו אליו את הקובץ ושלחו. הדף ציבורי, ושום דבר לא נשלח בלי שתלחצו שם על שליחה.",
        $"The report was saved as {file}. The AndroDos report form on GitHub has opened in your browser: drag the file into it and submit. The page is public, and nothing is sent until you submit it there.",
        $"Le rapport est enregistré sous {file}. Le formulaire de signalement d’AndroDos sur GitHub s’est ouvert dans votre navigateur : faites-y glisser le fichier, puis envoyez. La page est publique, et rien n’est envoyé tant que vous ne validez pas là-bas.");
    public static string ReportSaved(object? file) => T(
        $"דוח התקלה נשמר בהצלחה בקובץ {file} ללא שליחה לרשת.",
        $"The problem report was saved to {file}. Nothing was sent over the network.",
        $"Le rapport de problème est enregistré dans {file}. Rien n’a été envoyé sur le réseau.");
    public static string ReportNotSaved => T(
        "לא ניתן לשמור את דוח התקלה",
        "The problem report could not be saved",
        "Impossible d’enregistrer le rapport de problème");
    public static string ReportNotSavedText => T(
        "אירעה שגיאה בעת יצירת קובץ ה־ZIP.",
        "Something went wrong while creating the ZIP file.",
        "Une erreur s’est produite lors de la création du fichier ZIP.");
    public static string IssueTitle(object? app, object? package) => T(
        $"[בטא] בעיה ב־{app} ({package})",
        $"[Beta] Problem with {app} ({package})",
        $"[Bêta] Problème avec {app} ({package})");
    public static string ReportSentNumber(object? number) => T(
        $"הדוח נשלח לצוות AndroDos. מספר הדוח: {number}. הוא נשמר 90 יום ומשמש רק לתיקון התקלה.",
        $"The report was sent to the AndroDos team. Report number: {number}. It is kept for 90 days and used only to fix the problem.",
        $"Le rapport a été envoyé à l’équipe AndroDos. Numéro du rapport : {number}. Il est conservé 90 jours et sert uniquement à corriger le problème.");
    public static string SendFailed => T("השליחה לא הצליחה", "Sending did not work", "L’envoi a échoué");
    public static string DiagnosticsSaveDialog => T(
        "שמור דוח אבחון מערכת",
        "Save a system diagnostic report",
        "Enregistrer un rapport de diagnostic du système");
    public static string DiagnosticsSavedText(object? file) => T(
        $"הדוח נשמר במחשב שלך:\n{file}",
        $"The report was saved on your computer:\n{file}",
        $"Le rapport est enregistré sur votre ordinateur :\n{file}");
    public static string DiagnosticsFailed => T(
        "שגיאה בשמירת דוח אבחון",
        "The diagnostic report was not saved",
        "Le rapport de diagnostic n’est pas enregistré");
    public static string FileNotSaved => T("לא ניתן לשמור את הקובץ.", "The file could not be saved.", "Impossible d’enregistrer le fichier.");
    public static string FieldEmpty => T("ריק", "empty", "vide");
    public static string WorksTitleFor(object? app) => T(
        $"שליחת הסימון — {app}",
        $"Send the mark — {app}",
        $"Envoyer l’avis — {app}");
    public static string FieldAppName => T("שם האפליקציה", "App name", "Nom de l’application");
    public static string FieldPackage => T("מזהה חבילה", "Package name", "Nom du package");
    public static string FieldVersionCode => T("מספר גרסה (versionCode)", "Version number (versionCode)", "Numéro de version (versionCode)");
    public static string FieldVersionName => T("שם גרסה (versionName)", "Version name (versionName)", "Nom de version (versionName)");
    public static string FieldSigner => T("טביעת אצבע של החותם (SHA-256)", "Signer’s fingerprint (SHA-256)", "Empreinte du signataire (SHA-256)");
    public static string FieldMarkWorks => T("works (עובד טוב)", "works (works well)", "works (fonctionne bien)");
    public static string FieldMarkPartial => T("partial (עובד חלקית)", "partial (partly works)", "partial (fonctionne en partie)");
    public static string FieldMarkBroken => T("broken (לא עובד)", "broken (doesn’t work)", "broken (ne fonctionne pas)");
    public static string FieldFailure => T("קוד התקלה האחרונה", "Code of the last failure", "Code de la dernière panne");
    public static string FieldWindows => T("גרסת Windows", "Windows version", "Version de Windows");
    public static string FieldManager => T("גרסת מנהל AndroDos", "AndroDos manager version", "Version du gestionnaire AndroDos");
    public static string FieldEngine => T("גרסת מנוע AndroDos", "AndroDos engine version", "Version du moteur AndroDos");
    public static string WorksThanks => T(
        "תודה! הסימון נשלח לצוות AndroDos.",
        "Thank you! The mark was sent to the AndroDos team.",
        "Merci ! L’avis a été envoyé à l’équipe AndroDos.");
    public static string WorksSendFailed(object? details) => T(
        $"השליחה לא הצליחה, ושום דבר לא נשמר. אפשר לנסות שוב מאוחר יותר. פרטים: {details}",
        $"Sending did not work, and nothing was saved. You can try again later. Details: {details}",
        $"L’envoi a échoué et rien n’a été enregistré. Vous pouvez réessayer plus tard. Détails : {details}");
    public static string PreviewShortened(object? size) => T(
        $"[התצוגה המקדימה קוצרה — הקובץ המלא יישמר בתוך ארכיון ה-ZIP ({size})]",
        $"[The preview was shortened — the full file will be saved inside the ZIP archive ({size})]",
        $"[Aperçu abrégé — le fichier complet sera enregistré dans l’archive ZIP ({size})]");
    public static string PreviewNoLogs => T(
        "(אין עדיין יומני הרצה מקומיים לאפליקציה זו)",
        "(There are no run logs of this app on this computer yet)",
        "(Aucun journal d’exécution de cette application sur cet ordinateur pour l’instant)");
    public static string PreviewNothing => T(
        "(לא סומן אף פריט לכלול בדוח. סמנו לפחות פריט אחד למעלה.)",
        "(Nothing is ticked to include in the report. Tick at least one item above.)",
        "(Rien n’est coché pour le rapport. Cochez au moins un élément ci-dessus.)");

    public static string LicencesUnreadable(object? file, object? details) => T(
        $"אי אפשר לקרוא את קובץ הרישיונות. הקובץ {file} אמור להיות בתיקייה של AndroDos; התקנה מחדש מחזירה אותו.\n\n{details}",
        $"The licences file could not be read. The file {file} should be in the AndroDos folder; installing again brings it back.\n\n{details}",
        $"Impossible de lire le fichier des licences. Le fichier {file} devrait se trouver dans le dossier d’AndroDos ; une réinstallation le remet en place.\n\n{details}");
    public static string ReportAppLine(object? package, object? version, object? scheme, bool network) => T(
        $"מזהה חבילה ({package}), גרסה {version}, שיטת חתימה v{scheme}, וגישת רשת ({(network ? "מבוקשת" : "לא מבוקשת")}).",
        $"Package name ({package}), version {version}, signature scheme v{scheme}, and network access ({(network ? "requested" : "not requested")}).",
        $"Nom du package ({package}), version {version}, schéma de signature v{scheme} et accès au réseau ({(network ? "demandé" : "non demandé")}).");
    /// <summary>The text of the page that opens on GitHub, for the user to complete.</summary>
    public static string IssueBody(object? app, object? package, object? version, object? windows, string note, object? file) => T(
        $"**אפליקציה:** {app}\n**חבילה:** `{package}` גרסה {version}\n**Windows:** {windows}\n\n**מה קרה:**\n{(note.Length > 0 ? note : "(לא נכתב)")}\n\nצרפו כאן את הקובץ {file} (גררו אותו לתיבה). הדף ציבורי: אל תכתבו בו פרטים אישיים.",
        $"**App:** {app}\n**Package:** `{package}` version {version}\n**Windows:** {windows}\n\n**What happened:**\n{(note.Length > 0 ? note : "(not written)")}\n\nAttach the file {file} here (drag it into the box). The page is public: do not write personal details in it.",
        $"**Application :** {app}\n**Package :** `{package}` version {version}\n**Windows :** {windows}\n\n**Ce qui s’est passé :**\n{(note.Length > 0 ? note : "(non renseigné)")}\n\nJoignez ici le fichier {file} (faites-le glisser dans la zone). La page est publique : n’y écrivez aucune donnée personnelle.");
    public static string SendFailedText(object? reason) => T(
        $"{reason}\nאפשר גם לשמור את הדוח לקובץ ולשלוח אותו דרך דף הדיווח בגיטהאב.",
        $"{reason}\nYou can also save the report to a file and send it through the report page on GitHub.",
        $"{reason}\nVous pouvez aussi enregistrer le rapport dans un fichier et l’envoyer par la page de signalement sur GitHub.");
}
