namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the details of one app. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string BackToAppsTip => T(
        "חזרה לרשימת האפליקציות (Alt+Right)",
        "Back to the list of apps (Alt+Left)",
        "Retour à la liste des applications (Alt+Gauche)");
    /// <summary>At the end of a row that opens something.</summary>
    public static string ForwardArrow => T("←", "→", "→");
    public static string BackToAppsArrow => T("→ חזרה לאפליקציות", "← Back to apps", "← Retour aux applications");
    public static string OpenApp => T("פתח את האפליקציה", "Open the app", "Ouvrir l’application");
    public static string PinToTop => T("הצמד לראש הרשימה", "Pin to the top of the list", "Épingler en haut de la liste");
    public static string ReportThisAppName => T(
        "דווח על תקלה באפליקציה זו",
        "Report a problem with this app",
        "Signaler un problème avec cette application");
    public static string RemoveFromLibraryName => T(
        "הסר מהספרייה את האפליקציה",
        "Remove from library: this app",
        "Retirer de la bibliothèque : cette application");
    public static string CompatibilityTitle => T("מצב תאימות", "Compatibility", "Compatibilité");
    public static string ReportCompatibility => T("דווח על בעיה", "Report an issue", "Signaler une incompatibilité");
    public static string ReportCompatibilityName => T(
        "דווח על בעיה בתאימות",
        "Report an issue with compatibility",
        "Signaler une incompatibilité de cette application");
    public static string HowDoesItWork => T(
        "איך האפליקציה עובדת אצלך?",
        "How does the app work for you?",
        "Comment l’application fonctionne-t-elle chez vous ?");
    public static string YourMarkForApp => T("הסימון שלך לאפליקציה", "Your mark for the app", "Votre avis sur l’application");
    public static string MarkWorksName => T("סמן: עובד טוב", "Mark: works well", "Avis : fonctionne bien");
    public static string MarkWorks => T("עובד טוב", "Works well", "Fonctionne bien");
    public static string MarkPartialName => T("סמן: עובד חלקית", "Mark: partly works", "Avis : fonctionne en partie");
    public static string MarkPartial => T("עובד חלקית", "Partly works", "Fonctionne en partie");
    public static string MarkBrokenName => T("סמן: לא עובד", "Mark: doesn’t work", "Avis : ne fonctionne pas");
    public static string MarkNoneName => T("ללא סימון (נקה את הסימון)", "No mark (clear the mark)", "Aucun avis (effacer l’avis)");
    public static string MarkNone => T("ללא סימון", "No mark", "Aucun avis");
    public static string MarkExplanation => T(
        "הסימון קובע את התג בספרייה וגובר על רשימת התאימות.",
        "The mark sets the badge in the library and takes precedence over the compatibility list.",
        "L’avis détermine le badge dans la bibliothèque et prévaut sur la liste de compatibilité.");
    public static string MarkSentNote => T(
        "הסימון נשלח לצוות AndroDos.",
        "The mark was sent to the AndroDos team.",
        "L’avis a été envoyé à l’équipe AndroDos.");
    public static string MarkWaitsNote => T(
        "הסימון יישלח לצוות AndroDos אוטומטית.",
        "The mark will be sent to the AndroDos team automatically.",
        "L’avis sera envoyé automatiquement à l’équipe AndroDos.");
    public static string MarkOldNote => T(
        "הסימון הוא מלפני העדכון האחרון של האפליקציה, ולכן לא יישלח. אפשר לסמן שוב.",
        "The mark is from before the app’s last update, so it is not sent. You can mark it again.",
        "L’avis date d’avant la dernière mise à jour de l’application ; il n’est donc pas envoyé. Vous pouvez en donner un nouveau.");
    public static string MarkStaysNote => T(
        "הסימון נשמר רק במחשב שלך.",
        "The mark is kept only on your computer.",
        "L’avis est conservé uniquement sur votre ordinateur.");
    public static string SendWorksReport => T(
        "שלח את הסימון ל-AndroDos…",
        "Send the mark to AndroDos…",
        "Envoyer l’avis à AndroDos…");
    public static string SendWorksReportTip => T(
        "דיווח קצר לצוות AndroDos. לפני השליחה יוצג בדיוק מה נשלח.",
        "A short report to the AndroDos team. You see exactly what is sent before it is sent.",
        "Un court rapport à l’équipe AndroDos. Vous voyez exactement ce qui est envoyé avant l’envoi.");
    public static string PermissionsTitle => T(
        "הרשאות האפליקציה ובידוד",
        "App permissions and isolation",
        "Autorisations et isolation de l’application");
    public static string PermissionsText => T(
        "הרשאות הרשת נקבעות ישירות לפי המניפסט המאומת של ה־APK ונאכפות על ידי Windows AppContainer. על ההתראות, המיקרופון, המיקום, המצלמה וה־Bluetooth מחליטים אתם, לכל אפליקציה בנפרד.",
        "Network access follows the APK’s verified manifest and is enforced by Windows AppContainer. Notifications, the microphone, location, the camera and Bluetooth are your decision, for each app separately.",
        "L’accès au réseau suit le manifeste vérifié de l’APK et est imposé par Windows AppContainer. Pour les notifications, le micro, la position, la caméra et le Bluetooth, c’est vous qui décidez, application par application.");
    public static string IsolatedStorageText => T(
        "גישה לתיקיית הנתונים המבודדת של האפליקציה בלבד (ללא גישה לשאר קובצי המחשב).",
        "Access only to the app’s own isolated data folder (no access to the other files on the computer).",
        "Accès uniquement au dossier de données isolé de l’application (aucun accès aux autres fichiers de l’ordinateur).");
    public static string PillActive => T("פעיל", "On", "Actif");
    public static string Notifications => T("התראות", "Notifications", "Notifications");
    public static string NotificationsGroupName => T("התראות האפליקציה", "The app’s notifications", "Notifications de l’application");
    public static string NotificationsAskName => T("התראות: לשאול", "Notifications: Ask", "Notifications : Demander");
    public static string NotificationsAskHelp => T(
        "AndroDos ישאל אותך כשהאפליקציה תבקש להציג התראות",
        "AndroDos asks you when the app wants to show notifications",
        "AndroDos vous demande quand l’application veut afficher des notifications");
    public static string ChoiceAsk => T("לשאול", "Ask", "Demander");
    public static string NotificationsAllowName => T("התראות: מותר", "Notifications: Allow", "Notifications : Autoriser");
    public static string NotificationsAllowHelp => T(
        "האפליקציה יכולה להציג התראות ב־Windows כשהיא פועלת",
        "The app can show notifications in Windows while it runs",
        "L’application peut afficher des notifications dans Windows quand elle est ouverte");
    public static string ChoiceAllow => T("מותר", "Allow", "Autoriser");
    public static string NotificationsBlockName => T("התראות: חסום", "Notifications: Block", "Notifications : Bloquer");
    public static string NotificationsBlockHelp => T(
        "האפליקציה לא תציג התראות ולא תישאל שוב",
        "The app shows no notifications and will not be asked about again",
        "L’application n’affiche aucune notification et la question ne sera plus posée");
    public static string ChoiceBlock => T("חסום", "Block", "Bloquer");
    public static string Microphone => T("מיקרופון", "Microphone", "Micro");
    public static string MicrophoneGroupName => T("גישת האפליקציה: מיקרופון", "The app’s access: microphone", "Accès de l’application : micro");
    public static string MicrophoneAskName => T("מיקרופון: לשאול", "Microphone: Ask", "Micro : Demander");
    public static string DeviceAskHelp => T(
        "AndroDos ישאל אותך כשהאפליקציה תבקש",
        "AndroDos asks you when the app wants it",
        "AndroDos vous demande quand l’application en a besoin");
    public static string MicrophoneAllowName => T("מיקרופון: מותר", "Microphone: Allow", "Micro : Autoriser");
    public static string DeviceAllowHelp => T(
        "האפליקציה יכולה להשתמש בזה כשהיא פועלת",
        "The app can use it while it runs",
        "L’application peut l’utiliser quand elle est ouverte");
    public static string MicrophoneBlockName => T("מיקרופון: חסום", "Microphone: Block", "Micro : Bloquer");
    public static string DeviceBlockHelp => T(
        "האפליקציה לא תקבל גישה ולא תישאל שוב",
        "The app gets no access and you will not be asked again",
        "L’application n’y a pas accès et la question ne sera plus posée");
    public static string Location => T("מיקום", "Location", "Position");
    public static string LocationGroupName => T("גישת האפליקציה: מיקום", "The app’s access: location", "Accès de l’application : position");
    public static string LocationAskName => T("מיקום: לשאול", "Location: Ask", "Position : Demander");
    public static string LocationAllowName => T("מיקום: מותר", "Location: Allow", "Position : Autoriser");
    public static string LocationBlockName => T("מיקום: חסום", "Location: Block", "Position : Bloquer");
    public static string Camera => T("מצלמה", "Camera", "Caméra");
    public static string CameraGroupName => T("גישת האפליקציה: מצלמה", "The app’s access: camera", "Accès de l’application : caméra");
    public static string CameraAskName => T("מצלמה: לשאול", "Camera: Ask", "Caméra : Demander");
    public static string CameraAllowName => T("מצלמה: מותר", "Camera: Allow", "Caméra : Autoriser");
    public static string CameraBlockName => T("מצלמה: חסום", "Camera: Block", "Caméra : Bloquer");
    public static string CameraPictureTitle => T("תמונה במקום המצלמה", "A picture instead of the camera", "Une image à la place de la caméra");
    public static string CameraPictureNone => T(
        "האפליקציה מקבלת את מצלמת הרשת. אפשר לתת לה במקומה תמונה מהמחשב, למשל צילום מסך של קוד QR לסריקה.",
        "The app gets the webcam. You can give it a picture from this PC instead, for example a screenshot of a QR code to scan.",
        "L’application reçoit la webcam. Vous pouvez lui donner à la place une image de ce PC, par exemple la capture d’un code QR à scanner.");
    public static string CameraPictureSet => T(
        "האפליקציה מקבלת את התמונה הזו, ומצלמת הרשת לא נפתחת.",
        "The app gets this picture, and the webcam is not opened.",
        "L’application reçoit cette image, et la webcam n’est pas ouverte.");
    public static string CameraPictureChoose => T("בחירת תמונה…", "Choose a picture…", "Choisir une image…");
    public static string CameraPictureClear => T("חזרה למצלמת הרשת", "Back to the webcam", "Revenir à la webcam");
    public static string CameraPictureAlt => T("התמונה שהאפליקציה מקבלת", "The picture the app gets", "L’image que reçoit l’application");
    public static string CameraPictureDialog => T("בחירת תמונה במקום המצלמה", "Choose a picture instead of the camera", "Choisir une image à la place de la caméra");
    public static string CameraPictureFilter => T(
        "תמונות|*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.heic|כל הקבצים|*.*",
        "Pictures|*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.heic|All files|*.*",
        "Images|*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.heic|Tous les fichiers|*.*");
    public static string CameraPictureFailed => T("אי אפשר להשתמש בתמונה", "The picture cannot be used", "L’image ne peut pas être utilisée");
    public static string CameraPictureUnreadable => T(
        "Windows לא הצליח לפתוח את הקובץ כתמונה. כדאי לנסות קובץ PNG או JPG.",
        "Windows could not open the file as a picture. Try a PNG or JPG file.",
        "Windows n’a pas pu ouvrir le fichier comme image. Essayez un fichier PNG ou JPG.");
    public static string CameraPictureIsSet(object? app) => T(
        $"\"{app}\" מקבלת עכשיו את התמונה שבחרת במקום המצלמה.",
        $"“{app}” now gets the picture you chose instead of the camera.",
        $"« {app} » reçoit maintenant l’image choisie à la place de la caméra.");
    public static string CameraPictureCleared(object? app) => T(
        $"\"{app}\" חזרה למצלמת הרשת.",
        $"“{app}” is back to the webcam.",
        $"« {app} » utilise de nouveau la webcam.");
    public static string Bluetooth => T("Bluetooth", "Bluetooth", "Bluetooth");
    public static string BluetoothGroupName => T("גישת האפליקציה: Bluetooth", "The app’s access: Bluetooth", "Accès de l’application : Bluetooth");
    public static string BluetoothAskName => T("Bluetooth: לשאול", "Bluetooth: Ask", "Bluetooth : Demander");
    public static string BluetoothAllowName => T("Bluetooth: מותר", "Bluetooth: Allow", "Bluetooth : Autoriser");
    public static string BluetoothBlockName => T("Bluetooth: חסום", "Bluetooth: Block", "Bluetooth : Bloquer");
    public static string GraphicsAndLaunch => T("גרפיקה והפעלה", "Graphics", "Graphismes");
    public static string AppGraphics => T("מצב גרפיקה לאפליקציה זו", "Graphics mode for this app", "Mode graphique de cette application");
    public static string GraphicsAsSystem => T("לפי הגדרת המערכת", "Use the setting for all apps", "Selon le réglage général");
    public static string GraphicsSoftwareCompat => T(
        "ציור תוכנה (CPU) — מצב תאימות",
        "Software rendering (CPU) — compatibility mode",
        "Rendu logiciel (CPU) — mode de compatibilité");
    public static string AppGraphicsText => T(
        "״לפי הגדרת המערכת״ הוא מה שבחרתם במסך ההגדרות. ב״GPU אוטומטי״ הציור עובר לכרטיס המסך רק אחרי בדיקה קצרה, ואם היא נכשלת הוא נעשה בתוכנה (CPU). הבחירה חלה בפתיחה הבאה של האפליקציה.",
        "“Use the setting for all apps” is what you chose in Settings. With “Automatic GPU”, drawing moves to the graphics card only after a short test; if the test fails, it is done in software (CPU). The choice applies the next time the app opens.",
        "« Selon le réglage général » reprend votre choix dans les Paramètres. Avec « GPU automatique », l’affichage passe à la carte graphique seulement après un court test ; si le test échoue, il est fait par logiciel (CPU). Le choix s’applique à la prochaine ouverture de l’application.");
    public static string WindowSize => T("גודל החלון", "Window size", "Taille de la fenêtre");
    public static string WindowSizeText => T(
        "איך נפתח החלון של האפליקציה. הגדלים מותאמים לקנה המידה של המסך ונשארים בתוך שטח העבודה שלו. השינוי חל בפתיחה הבאה של האפליקציה.",
        "How the app’s window opens. Sizes follow the screen’s scaling and stay inside its work area. A change applies the next time the app opens.",
        "Comment s’ouvre la fenêtre de l’application. Les tailles suivent la mise à l’échelle de l’écran et restent dans sa zone de travail. Le changement s’applique à la prochaine ouverture de l’application.");
    public static string WindowSizeGroupName => T(
        "גודל החלון של האפליקציה",
        "The size of the app’s window",
        "Taille de la fenêtre de l’application");
    public static string WindowAutoName => T("גודל החלון: אוטומטי", "Window size: Automatic", "Taille de la fenêtre : Automatique");
    public static string WindowAutoHelp => T(
        "חלון בגודל טלפון, לאורך או לרוחב לפי האפליקציה",
        "A phone-sized window, upright or on its side as the app needs",
        "Une fenêtre de la taille d’un téléphone, en portrait ou en paysage selon l’application");
    public static string WindowAuto => T("אוטומטי", "Automatic", "Automatique");
    public static string WindowPhoneName => T("גודל החלון: טלפון", "Window size: Phone", "Taille de la fenêtre : Téléphone");
    public static string WindowPhoneHelp => T(
        "חלון לאורך, 412 על 915 dp",
        "An upright window, 412 by 915 dp",
        "Une fenêtre en portrait, 412 sur 915 dp");
    public static string WindowPhone => T("טלפון", "Phone", "Téléphone");
    public static string WindowTabletName => T("גודל החלון: טאבלט", "Window size: Tablet", "Taille de la fenêtre : Tablette");
    public static string WindowTabletHelp => T(
        "חלון לרוחב, 1280 על 800 dp",
        "A wide window, 1280 by 800 dp",
        "Une fenêtre en paysage, 1280 sur 800 dp");
    public static string WindowTablet => T("טאבלט", "Tablet", "Tablette");
    public static string WindowRegularName => T("גודל החלון: חלון רגיל", "Window size: Regular window", "Taille de la fenêtre : Fenêtre normale");
    public static string WindowRegularHelp => T(
        "1280 על 800 dp, במקום ש־Windows בוחרת",
        "1280 by 800 dp, where Windows places it",
        "1280 sur 800 dp, à l’endroit choisi par Windows");
    public static string WindowRegular => T("חלון רגיל", "Regular window", "Fenêtre normale");
    public static string WindowFullName => T("גודל החלון: מסך מלא", "Window size: Full screen", "Taille de la fenêtre : Plein écran");
    public static string WindowFullHelp => T(
        "כל המסך בלי מסגרת, סוגרים עם Alt+F4",
        "The whole screen without a frame; close with Alt+F4",
        "Tout l’écran, sans cadre ; fermer avec Alt+F4");
    public static string WindowFull => T("מסך מלא", "Full screen", "Plein écran");
    public static string WindowReset => T("חזרה לגודל של המצב", "Reset size", "Rétablir la taille");
    public static string WindowResetTip => T(
        "מוחק את הגודל והמיקום ששמרנו, והפתיחה הבאה תהיה בגודל של המצב שנבחר.",
        "Forgets the size and position we kept; next time the window opens in the size of the chosen mode.",
        "Oublie la taille et la position conservées ; à la prochaine ouverture, la fenêtre prend la taille du mode choisi.");
    public static string WindowResetName => T(
        "חזרה לגודל של המצב שנבחר",
        "Reset size to that of the chosen mode",
        "Rétablir la taille du mode choisi");
    public static string SandboxTitle => T("ארגז חול, אחסון וחתימה", "Sandbox, storage and signature", "Bac à sable, stockage et signature");
    public static string AppContainerActive => T("בידוד AppContainer פעיל", "AppContainer isolation on", "Isolation AppContainer active");
    public static string CopyFilesText => T(
        "קבצים שמעתיקים לאפליקציה מופיעים אצלה באחסון הפנימי, בתיקייה Download. כך מנגנים, למשל, סרטים מהמחשב בנגן וידאו. גם מה שהאפליקציה שומרת שם נמצא בתיקיית הקבצים שלה.",
        "Files you copy to the app appear in its internal storage, in the Download folder. This is how you play films from the computer in a video player, for example. What the app saves there is also in its files folder.",
        "Les fichiers que vous copiez vers l’application apparaissent dans son stockage interne, dans le dossier Download. C’est ainsi que l’on lit, par exemple, des films de l’ordinateur dans un lecteur vidéo. Ce que l’application y enregistre se trouve aussi dans son dossier de fichiers.");
    public static string CopyFilesFromComputer => T(
        "העתקת קבצים מהמחשב…",
        "Copy files from the computer…",
        "Copier des fichiers depuis l’ordinateur…");
    public static string CopyFilesName => T(
        "העתקת קבצים מהמחשב לאפליקציה",
        "Copy files from the computer to the app",
        "Copier des fichiers depuis l’ordinateur vers l’application");
    public static string OpenFilesFolder => T("פתיחת תיקיית הקבצים", "Open the files folder", "Ouvrir le dossier de fichiers");
    public static string OpenFilesFolderName => T(
        "פתיחת תיקיית הקבצים של האפליקציה בסייר הקבצים",
        "Open the files folder of the app in File Explorer",
        "Ouvrir le dossier de fichiers de l’application dans l’Explorateur");
    public static string OpenDataFolder => T("פתח תיקיית נתונים", "Open data folder", "Ouvrir le dossier de données");
    public static string OpenDataFolderName => T(
        "פתח תיקיית נתונים של האפליקציה בסייר הקבצים",
        "Open data folder of the app in File Explorer",
        "Ouvrir le dossier de données de l’application dans l’Explorateur");
    public static string ClearCache => T("נקה מטמון", "Clear cache", "Vider le cache");
    public static string ClearCacheTip => T(
        "מוחק קבצים זמניים בלבד. ההגדרות, החשבונות והקבצים שלך נשארים.",
        "Deletes temporary files only. Your settings, accounts and files stay.",
        "Supprime uniquement les fichiers temporaires. Vos réglages, comptes et fichiers restent.");
    public static string ClearAppData => T("נקה נתוני אפליקציה", "Clear app data", "Effacer les données de l’application");
    public static string PackageId => T("מזהה חבילה", "Package name", "Nom du package");
    public static string AndroidVersions => T(
        "גרסת Android (Min / Target SDK)",
        "Android version (Min / Target SDK)",
        "Version d’Android (Min / Target SDK)");
    public static string Architecture => T("ארכיטקטורה (ABI)", "Architecture (ABI)", "Architecture (ABI)");
    public static string SignatureAndEngine => T("שיטת חתימה ומנוע", "Signature scheme and engine", "Schéma de signature et moteur");
    public static string Copy => T("העתק", "Copy", "Copier");
    public static string ApkDigest => T(
        "מזהה קובץ ה־APK השמור (SHA-256)",
        "Digest of the stored APK file (SHA-256)",
        "Empreinte du fichier APK conservé (SHA-256)");
    public static string CopyApkDigestName => T(
        "העתק SHA-256 של קובץ ה־APK",
        "Copy the SHA-256 of the APK file",
        "Copier le SHA-256 du fichier APK");
    public static string SignatureMeaning => T(
        "חתימה תקינה מאשרת שהקובץ לא שונה מאז שנחתם, אך אינה מבטיחה שהאפליקציה בטוחה.",
        "A valid signature confirms that the file has not changed since it was signed. It does not promise that the app is safe.",
        "Une signature valide confirme que le fichier n’a pas changé depuis sa signature. Elle ne garantit pas que l’application est sûre.");
    public static string CompatYours(object? mark) => T(
        $"סימנת את האפליקציה כ״{mark}״. הסימון שלך גובר על רשימת התאימות, ואפשר לשנות או לנקות אותו כאן.",
        $"You marked the app as “{mark}”. Your mark takes precedence over the compatibility list, and you can change or clear it here.",
        $"Vous avez marqué l’application « {mark} ». Votre avis prévaut sur la liste de compatibilité ; vous pouvez le modifier ou l’effacer ici.");
    public static string CompatTested(object? date, object? state) => T(
        $"לפי רשימת התאימות של AndroDos (עודכנה {date}): \"{state}\". הגרסה והחותם של קובץ ה־APK שלך זהים לאלה שנבדקו בבדיקות האוטומטיות.",
        $"By the AndroDos compatibility list (updated {date}): “{state}”. The version and signer of your APK file are the same as those tested in the automatic tests.",
        $"D’après la liste de compatibilité d’AndroDos (mise à jour le {date}) : « {state} ». La version et le signataire de votre fichier APK sont identiques à ceux vérifiés par les tests automatiques.");
    public static string CompatReports(object? date, object? state) => T(
        $"לפי רשימת התאימות של AndroDos (עודכנה {date}): \"{state}\", לפי דיווחים של משתמשים על אותה אפליקציה ואותו חותם.",
        $"By the AndroDos compatibility list (updated {date}): “{state}”, from reports by users about the same app and the same signer.",
        $"D’après la liste de compatibilité d’AndroDos (mise à jour le {date}) : « {state} », selon des utilisateurs de la même application avec le même signataire.");
    public static string CompatNone => T(
        "לאפליקציה זו אין עדיין נתוני תאימות מאומתים ב־AndroDos ולכן היא מסומנת כ״לא נבדק עדיין״. אחרי שתנסו אותה, אפשר לסמן כאן איך היא עובדת. אם נתקלתם בבעיה, אפשר ליצור דוח תקלה.",
        "AndroDos has no verified compatibility data for this app yet, so it is shown as “Not tested yet”. After you try it, you can mark here how it works. If you ran into a problem, you can create a problem report.",
        "AndroDos n’a pas encore de données de compatibilité vérifiées pour cette application ; elle est donc signalée « Pas encore testée ». Après l’avoir essayée, vous pouvez indiquer ici comment elle fonctionne. En cas de problème, vous pouvez créer un rapport.");
    public static string NetworkAskedText => T(
        "האפליקציה ביקשה android.permission.INTERNET במניפסט, ולכן מקבלת גישת רשת בתוך AppContainer.",
        "The app asked for android.permission.INTERNET in its manifest, so it gets network access inside AppContainer.",
        "L’application a demandé android.permission.INTERNET dans son manifeste ; elle a donc accès au réseau dans AppContainer.");
    public static string NetworkOnByManifest => T("מופעל (לפי מניפסט)", "On (by manifest)", "Actif (selon le manifeste)");
    public static string NetworkNotAskedText => T(
        "האפליקציה אינה מבקשת גישה לרשת במניפסט — Windows חוסם כל גישה לאינטרנט.",
        "The app does not ask for network access in its manifest — Windows blocks all access to the internet.",
        "L’application ne demande pas l’accès au réseau dans son manifeste — Windows bloque tout accès à Internet.");
    public static string Blocked => T("חסום", "Blocked", "Bloqué");
    public static string DataFolderText(object? apk, object? data) => T(
        $"תיקיית נתוני האפליקציה ({apk} APK • {data} נתונים מקומיים)",
        $"The app’s data folder ({apk} APK • {data} of data on this computer)",
        $"Dossier de données de l’application ({apk} d’APK • {data} de données sur cet ordinateur)");
    public static string DecisionNotRead => T(
        "לא ניתן לקרוא את ההחלטה השמורה.",
        "The saved decision could not be read.",
        "Impossible de lire la décision enregistrée.");
    public static string NotificationsNotAsked => T(
        "האפליקציה הזו לא מבקשת להציג התראות, ולכן הן חסומות.",
        "This app does not ask to show notifications, so they are blocked.",
        "Cette application ne demande pas à afficher de notifications ; elles sont donc bloquées.");
    public static string NotificationsAllowedText => T(
        "האפליקציה יכולה להציג התראות ב־Windows כשהיא פועלת. אפשר לכבות גם בהגדרות ההתראות של Windows.",
        "The app can show notifications in Windows while it runs. You can also turn them off in the notification settings of Windows.",
        "L’application peut afficher des notifications dans Windows quand elle est ouverte. Vous pouvez aussi les désactiver dans les paramètres de notification de Windows.");
    public static string NotificationsBlockedText => T(
        "האפליקציה לא מציגה התראות ב־Windows.",
        "The app shows no notifications in Windows.",
        "L’application n’affiche aucune notification dans Windows.");
    public static string NotificationsAskText => T(
        "אין התראות עד שתחליטו: AndroDos ישאל כשהאפליקציה תבקש.",
        "No notifications until you decide: AndroDos will ask when the app wants to show them.",
        "Aucune notification avant votre décision : AndroDos vous demandera quand l’application voudra en afficher.");
    public static string DeviceNotAsked => T(
        "האפליקציה הזו לא מבקשת גישה, ולכן היא חסומה.",
        "This app does not ask for access, so it is blocked.",
        "Cette application ne demande pas l’accès ; il est donc bloqué.");
    public static string DeviceAllowedText => T(
        "מותר כשהאפליקציה פועלת. אפשר לבטל בכל רגע, והביטול חל מהשימוש הבא.",
        "Allowed while the app runs. You can take it back at any time; this applies from the next use.",
        "Autorisé quand l’application est ouverte. Vous pouvez l’annuler à tout moment ; cela s’applique dès l’utilisation suivante.");
    public static string DeviceBlockedText => T(
        "חסום, והאפליקציה לא תישאל שוב.",
        "Blocked, and you will not be asked again.",
        "Bloqué, et la question ne sera plus posée.");
    public static string DeviceAskText => T(
        "חסום עד שתחליטו: AndroDos ישאל בפעם הראשונה שהאפליקציה תבקש.",
        "Blocked until you decide: AndroDos will ask the first time the app wants it.",
        "Bloqué jusqu’à votre décision : AndroDos demandera la première fois que l’application en aura besoin.");
    public static string WindowKept => T(
        "שמרנו את הגודל והמיקום שנתתם לחלון, והם ישוחזרו בפתיחה הבאה במצב הזה.",
        "We kept the size and position you gave the window, and they come back the next time it opens in this mode.",
        "La taille et la position données à la fenêtre sont conservées et seront reprises à la prochaine ouverture dans ce mode.");
    public static string WindowNotKept => T(
        "אם תשנו את גודל החלון או תזיזו אותו, הפתיחה הבאה תשחזר את הגודל והמיקום.",
        "If you resize or move the window, the next time it opens it will have the same size and position.",
        "Si vous redimensionnez ou déplacez la fenêtre, elle reprendra cette taille et cette position à la prochaine ouverture.");
    public static string WindowPhoneText => T(
        "טלפון: חלון לאורך בגודל 412 על 915 dp, כמו טלפון נפוץ.",
        "Phone: an upright window of 412 by 915 dp, like a common phone.",
        "Téléphone : une fenêtre en portrait de 412 sur 915 dp, comme un téléphone courant.");
    public static string WindowTabletText => T(
        "טאבלט: חלון לרוחב בגודל 1280 על 800 dp.",
        "Tablet: a wide window of 1280 by 800 dp.",
        "Tablette : une fenêtre en paysage de 1280 sur 800 dp.");
    public static string WindowRegularText => T(
        "חלון רגיל: 1280 על 800 dp, במקום ש־Windows בוחרת, כמו בגרסאות הקודמות.",
        "Regular window: 1280 by 800 dp, where Windows places it, as in earlier versions.",
        "Fenêtre normale : 1280 sur 800 dp, à l’endroit choisi par Windows, comme dans les versions précédentes.");
    public static string WindowFullText => T(
        "מסך מלא: כל המסך, בלי מסגרת. סוגרים את האפליקציה עם Alt+F4.",
        "Full screen: the whole screen, without a frame. Close the app with Alt+F4.",
        "Plein écran : tout l’écran, sans cadre. Fermez l’application avec Alt+F4.");
    public static string WindowAutoText => T(
        "אוטומטי: האפליקציה נפתחת בחלון בגודל טלפון. משחק או אפליקציה שנעולים לתצוגה לרוחב נפתחים בגודל טלפון לרוחב, ואפליקציה שנועדה רק לטאבלטים נפתחת בחלון רגיל.",
        "Automatic: the app opens in a phone-sized window. A game or an app locked to landscape opens in a phone-sized window on its side, and an app made only for tablets opens in a regular window.",
        "Automatique : l’application s’ouvre dans une fenêtre de la taille d’un téléphone. Un jeu ou une application verrouillés en paysage s’ouvrent à la taille d’un téléphone en paysage, et une application conçue uniquement pour les tablettes s’ouvre dans une fenêtre normale.");
    public static string PinnedToTop => T("מוצמד לראש הרשימה", "Pinned to the top of the list", "Épinglée en haut de la liste");
    public static string DataFolderNotOpened(object? reason) => T(
        $"לא ניתן לפתוח את תיקיית הנתונים: {reason}",
        $"The data folder could not be opened: {reason}",
        $"Impossible d’ouvrir le dossier de données : {reason}");
    public static string CopyAppName => T("העתקת שם האפליקציה", "Copy the app’s name", "Copier le nom de l’application");
    public static string AppNameCopied => T(
        "שם האפליקציה הועתק ללוח.",
        "The app’s name was copied to the clipboard.",
        "Le nom de l’application est copié dans le Presse-papiers.");
    public static string NotCopied => T(
        "לא הצלחנו להעתיק, כי תוכנה אחרת משתמשת בלוח. נסו שוב.",
        "Nothing was copied, because another program is using the clipboard. Try again.",
        "Rien n’a été copié : un autre programme utilise le Presse-papiers. Réessayez.");
    public static string SignerCopied => T(
        "טביעת האצבע של החותם הועתקה ללוח.",
        "The signer’s fingerprint was copied to the clipboard.",
        "L’empreinte du signataire est copiée dans le Presse-papiers.");
    public static string ApkDigestCopied => T(
        "מזהה ה־SHA-256 של קובץ ה־APK הועתק ללוח.",
        "The SHA-256 of the APK file was copied to the clipboard.",
        "Le SHA-256 du fichier APK est copié dans le Presse-papiers.");

    public static string InstalledAndUpdatedOn(object? installed, object? updated) => T($"הותקנה ב־{installed}, עודכנה ב־{updated}", $"Installed on {installed}, updated on {updated}", $"Installée le {installed}, mise à jour le {updated}");
    public static string SchemeJar => T("חתימת JAR ישנה (v1)", "Old JAR signature (v1)", "Ancienne signature JAR (v1)");
    public static string SchemeAndEngine(object? scheme, object? engine) => T($"{scheme} • מנוע {engine}", $"{scheme} • engine {engine}", $"{scheme} • moteur {engine}");
}
