namespace AndroDos.Core;

/// <summary>The texts of AndroDos: installing a file. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string InstallIntro => T(
        "קובץ APK יחיד או חבילת אפליקציה (APKS, APKM, XAPK): בדיקת חתימה קריפטוגרפית, תאימות והרשאות לפני ההתקנה בארגז החול.",
        "A single APK file or an app bundle (APKS, APKM, XAPK): its cryptographic signature, compatibility and permissions are checked before it is installed in the sandbox.",
        "Un fichier APK seul ou un lot d’application (APKS, APKM, XAPK) : signature cryptographique, compatibilité et autorisations sont vérifiées avant l’installation dans le bac à sable.");
    public static string Step1 => T("1. בחירת קובץ APK", "1. Choose an APK file", "1. Choisir un fichier APK");
    public static string Step2 => T("2. בדיקת חתימה והרשאות", "2. Check signature and permissions", "2. Vérifier signature et autorisations");
    public static string Step3 => T("3. התקנה", "3. Install", "3. Installer");
    public static string EngineMissingInstall => T(
        "מנוע AndroDos אינו מוגדר עדיין. אפשר לבדוק חתימה של קובץ APK כעת, אך כדי להשלים את ההתקנה יש לבחור את תיקיית המנוע בהגדרות.",
        "The AndroDos engine is not set up yet. You can check the signature of an APK file now, but to finish the installation choose the engine folder in Settings.",
        "Le moteur AndroDos n’est pas encore configuré. Vous pouvez déjà vérifier la signature d’un fichier APK, mais pour terminer l’installation, choisissez le dossier du moteur dans les Paramètres.");
    public static string SetEngine => T("הגדר מנוע", "Set up engine", "Configurer le moteur");
    public static string SetEngineName => T(
        "הגדר מנוע: עבור להגדרות לבחירת התיקייה שלו",
        "Set up engine: go to Settings to choose its folder",
        "Configurer le moteur : aller aux Paramètres pour choisir son dossier");
    public static string DropToInstall => T(
        "גררו קובץ APK או חבילת אפליקציה לכאן, או בחרו קובץ מהמחשב",
        "Drag an APK file or an app bundle here, or choose a file from the computer",
        "Faites glisser ici un fichier APK ou un lot d’application, ou choisissez un fichier sur l’ordinateur");
    public static string DropToInstallText => T(
        "נתמכים: APK, \u200fAPKS, \u200fAPKM (של APKMirror) ו־XAPK (של APKPure). AndroDos בודק את השלמות והחתימה (Scheme v2/v3) של כל קובץ ומציג את ההרשאות לפני ההתקנה.",
        "Supported: APK, APKS, APKM (from APKMirror) and XAPK (from APKPure). AndroDos checks the integrity and signature (Scheme v2/v3) of every file and shows its permissions before installing.",
        "Formats acceptés : APK, APKS, APKM (d’APKMirror) et XAPK (d’APKPure). AndroDos vérifie l’intégrité et la signature (Scheme v2/v3) de chaque fichier et affiche ses autorisations avant l’installation.");
    public static string ChooseFile => T("בחר קובץ מהמחשב...", "Choose a file...", "Choisir un fichier...");
    public static string ChooseFileName => T(
        "בחר קובץ מהמחשב: APK או חבילת אפליקציה",
        "Choose a file from the computer: an APK or an app bundle",
        "Choisir un fichier sur l’ordinateur : APK ou lot d’application");
    public static string CheckingFile => T(
        "בודק שלמות קובץ ומאמת חתימה קריפטוגרפית...",
        "Checking the file’s integrity and its cryptographic signature...",
        "Vérification de l’intégrité du fichier et de sa signature cryptographique...");
    public static string CheckingFileName => T("בדיקת הקובץ", "Checking the file", "Vérification du fichier");
    public static string FileNotInstallable => T("לא ניתן להתקין את הקובץ", "The file cannot be installed", "Impossible d’installer le fichier");
    public static string CopyErrorDetailsName => T(
        "העתק פרטים טכניים של השגיאה",
        "Copy technical details of the error",
        "Copier les détails techniques de l’erreur");
    public static string ChooseAnotherFile => T("בחר קובץ אחר", "Choose another file", "Choisir un autre fichier");
    public static string SelectedFile => T("קובץ נבחר: ", "Selected file: ", "Fichier choisi : ");
    public static string ChooseAnotherFileMore => T("בחר קובץ אחר...", "Choose another file...", "Choisir un autre fichier...");
    public static string ArchitectureLabel => T("ארכיטקטורה: ", "Architecture: ", "Architecture : ");
    public static string DisplayName => T("שם תצוגה בספרייה", "Name in the library", "Nom dans la bibliothèque");
    public static string DisplayNameHint => T(
        "שם האפליקציה כפי שיופיע בספרייה",
        "The app’s name as it appears in the library",
        "Le nom de l’application tel qu’il apparaît dans la bibliothèque");
    public static string DisplayNameName => T(
        "שם תצוגה של האפליקציה בספרייה",
        "Name in the library for this app",
        "Nom dans la bibliothèque pour cette application");
    public static string ApkSignatureCheck => T("בדיקת חתימת APK", "APK signature check", "Vérification de la signature de l’APK");
    public static string SignatureValid => T("חתימה תקינה", "Valid signature", "Signature valide");
    public static string SignatureValidText => T(
        "שלמות קובץ ה־APK והחתימה הקריפטוגרפית שלו אומתו לפני ההתקנה.",
        "The integrity of the APK file and its cryptographic signature were verified before installation.",
        "L’intégrité du fichier APK et sa signature cryptographique ont été vérifiées avant l’installation.");
    public static string PleaseNote => T("שימו לב: ", "Please note: ", "Attention : ");
    public static string SignatureCaution => T(
        "חתימה תקינה מאשרת שהקובץ לא שונה לאחר שנחתם, אך אינה מבטיחה שהאפליקציה בטוחה. יש להתקין קבצים ממקור מהימן בלבד.",
        "A valid signature confirms that the file was not changed after it was signed. It does not promise that the app is safe. Install files only from a source you trust.",
        "Une signature valide confirme que le fichier n’a pas été modifié après sa signature. Elle ne garantit pas que l’application est sûre. N’installez que des fichiers d’une source fiable.");
    public static string CopyFingerprint => T("העתק טביעת אצבע", "Copy the fingerprint", "Copier l’empreinte");
    public static string KnownLimits => T("תאימות ומגבלות ידועות", "Compatibility and known limits", "Compatibilité et limites connues");
    public static string NotTestedYetLabel => T("לא נבדק עדיין: ", "Not tested yet: ", "Pas encore testée : ");
    public static string NotTestedYetText => T(
        "קובץ APK זה לא נבדק במאגר תאימות של AndroDos. איננו טוענים שהוא יעבוד במלואו; לאחר ההתקנה הוא יופיע בסטטוס ״לא נבדק עדיין״.",
        "This APK file was not tested in the AndroDos compatibility list. We do not claim that it will work in full; once installed, it is shown as “Not tested yet”.",
        "Ce fichier APK n’a pas été testé pour la liste de compatibilité d’AndroDos. Nous n’affirmons pas qu’il fonctionnera entièrement ; une fois installé, il apparaît comme « Pas encore testée ».");
    public static string WithoutGoogleLabel => T("שירותי Google: ", "Google services: ", "Services Google : ");
    public static string WithoutGoogleText => T(
        "AndroDos לא כוללת את שירותי Google ואת חנות Google Play. אפליקציה שתלויה בהם עשויה לעבוד חלקית או לא לעבוד כלל. לחלק מהאפליקציות עוזר microG, שמפעילים בהגדרות.",
        "AndroDos does not include Google services or the Google Play store. An app that depends on them may work only in part, or not at all. microG, which you turn on in Settings, helps some of these apps.",
        "AndroDos n’inclut ni les services Google ni le Google Play Store. Une application qui en dépend peut ne fonctionner qu’en partie, ou pas du tout. microG, à activer dans les Paramètres, aide certaines de ces applications.");
    public static string RequestedPermissions => T(
        "הרשאות מבוקשות וארגז חול",
        "Requested permissions and sandbox",
        "Autorisations demandées et bac à sable");
    public static string RequestedPermissionsText => T(
        "האפליקציה תרוץ בבידוד Windows AppContainer נפרד עם תיקיית נתונים משלה, ללא גישה לשאר קובצי המחשב.",
        "The app will run in a Windows AppContainer of its own, with its own data folder and no access to the other files on the computer.",
        "L’application s’exécutera dans son propre AppContainer Windows, avec son propre dossier de données et sans accès aux autres fichiers de l’ordinateur.");
    public static string NetworkAccess => T("גישה לרשת (אינטרנט)", "Network access (internet)", "Accès au réseau (Internet)");
    public static string IsolatedLocalStorage => T("אחסון מקומי מבודד", "Isolated local storage", "Stockage local isolé");
    public static string IsolatedLocalStorageText => T(
        "שמירת נתוני האפליקציה בתיקיית ה־AppContainer שלה בלבד.",
        "The app’s data is kept only in its own AppContainer folder.",
        "Les données de l’application sont conservées uniquement dans son propre dossier AppContainer.");
    public static string PillIsolated => T("מבודד", "Isolated", "Isolé");
    public static string InstallAppButton => T("התקן אפליקציה", "Install app", "Installer l’application");
    public static string InstallAppName => T("התקן אפליקציה לספרייה", "Install app to the library", "Installer l’application dans la bibliothèque");
    public static string CancelInstallName => T("ביטול ההתקנה", "Cancel the installation", "Annuler l’installation");
    public static string RemovableAnyTime => T(
        "ניתן להסיר את האפליקציה מהספרייה בכל עת.",
        "You can remove the app from the library at any time.",
        "Vous pouvez retirer l’application de la bibliothèque à tout moment.");
    public static string FileKindText => T(
        "יש לבחור קובץ APK או חבילת אפליקציה מסוג APKS, ‏APKM (של APKMirror) או XAPK (של APKPure).",
        "Choose an APK file or an app bundle of the APKS, APKM (from APKMirror) or XAPK (from APKPure) kind.",
        "Choisissez un fichier APK ou un lot d’application de type APKS, APKM (d’APKMirror) ou XAPK (d’APKPure).");
    public static string ApkmNotOpened => T(
        "לא ניתן לפתוח את קובץ ה־APKM",
        "The APKM file could not be opened",
        "Impossible d’ouvrir le fichier APKM");
    public static string BundleNotOpened => T("לא ניתן לפתוח את החבילה", "The bundle could not be opened", "Impossible d’ouvrir le lot");
    public static string BundleEncrypted => T(
        "הקובץ מוצפן או שאינו חבילת ZIP רגילה. אפשר להוריד את האפליקציה כקובץ APK רגיל או כחבילה שאינה מוצפנת (APKS, ‏APKM או XAPK).",
        "The file is encrypted or is not an ordinary ZIP bundle. You can download the app as an ordinary APK file or as a bundle that is not encrypted (APKS, APKM or XAPK).",
        "Le fichier est chiffré ou n’est pas un lot ZIP ordinaire. Vous pouvez télécharger l’application sous forme de fichier APK ordinaire ou de lot non chiffré (APKS, APKM ou XAPK).");
    public static string BundleEmpty => T("החבילה ריקה", "The bundle is empty", "Le lot est vide");
    public static string BundleEmptyText => T(
        "לא נמצא בחבילה אף קובץ APK.",
        "No APK file was found in the bundle.",
        "Aucun fichier APK n’a été trouvé dans le lot.");
    public static string BundleNoBase => T(
        "חסר קובץ הבסיס של האפליקציה",
        "The app’s base file is missing",
        "Le fichier de base de l’application est absent");
    public static string BundleNoBaseText => T(
        "בחבילה אין קובץ בסיס (base.apk): כל הקבצים בה הם חלקים מפוצלים. יש להוריד את החבילה המלאה של האפליקציה.",
        "The bundle has no base file (base.apk): all the files in it are split parts. Download the app’s full bundle.",
        "Le lot ne contient pas de fichier de base (base.apk) : tous ses fichiers sont des éléments séparés. Téléchargez le lot complet de l’application.");
    public static string BundleInvalid => T("החבילה אינה תקינה", "The bundle is not valid", "Le lot n’est pas valide");
    public static string BundleTwoBases => T(
        "בחבילה יש יותר מקובץ בסיס אחד, ולכן לא ברור איזו אפליקציה להתקין.",
        "The bundle has more than one base file, so it is not clear which app to install.",
        "Le lot contient plus d’un fichier de base ; on ne sait donc pas quelle application installer.");
    public static string BundleTwice => T(
        "אותו חלק של האפליקציה מופיע בחבילה יותר מפעם אחת.",
        "The same part of the app appears in the bundle more than once.",
        "Le même élément de l’application figure plusieurs fois dans le lot.");
    public static string BundleMixed => T(
        "החבילה מערבת אפליקציות שונות",
        "The bundle mixes different apps",
        "Le lot mélange plusieurs applications");
    public static string BundleMixedText => T(
        "חלק מהקבצים בחבילה שייכים לאפליקציה אחרת מזו של קובץ הבסיס.",
        "Some of the files in the bundle belong to a different app from the one in the base file.",
        "Certains fichiers du lot appartiennent à une autre application que celle du fichier de base.");
    public static string BundleSigners => T("חתימות שונות בתוך החבילה", "Different signatures in the bundle", "Signatures différentes dans le lot");
    public static string BundleSignersText => T(
        "אחד מחלקי החבילה חתום במפתח אחר מזה של קובץ הבסיס. מטעמי אבטחה, AndroDos מתקין רק חבילה שכל חלקיה חתומים באותו מפתח.",
        "One of the bundle’s parts is signed with a different key from that of the base file. For security, AndroDos installs a bundle only when all its parts are signed with the same key.",
        "Un des éléments du lot est signé avec une autre clé que celle du fichier de base. Par sécurité, AndroDos n’installe un lot que si tous ses éléments sont signés avec la même clé.");
    public static string BundleVersions => T("גרסאות שונות בתוך החבילה", "Different versions in the bundle", "Versions différentes dans le lot");
    public static string BundleVersionsText => T(
        "חלקי החבילה שייכים לגרסאות שונות של האפליקציה.",
        "The bundle’s parts belong to different versions of the app.",
        "Les éléments du lot appartiennent à des versions différentes de l’application.");
    public static string PartOnly => T("הקובץ הוא רק חלק מאפליקציה", "The file is only a part of an app", "Le fichier n’est qu’une partie d’une application");
    public static string PartOnlyText => T(
        "יש אפליקציות שמחולקות לכמה קבצים, והקובץ הזה הוא אחד מהם. לבדו הוא לא יכול לפעול. צריך להוריד את האפליקציה כקובץ אחד שלם: חבילה (XAPK, APKS או APKM), או APK שרשום לידו universal.",
        "Some apps are divided into several files, and this file is one of them. It cannot work alone. Download the app as one whole file: a bundle (XAPK, APKS or APKM), or an APK marked “universal”.",
        "Certaines applications sont divisées en plusieurs fichiers, et celui-ci est l’un d’eux. Seul, il ne peut pas fonctionner. Téléchargez l’application en un seul fichier complet : un lot (XAPK, APKS ou APKM), ou un APK marqué « universal ».");
    public static string PartsMissing => T("חסרים חלקים של האפליקציה", "Parts of the app are missing", "Il manque des parties de l’application");
    public static string PartsMissingText => T(
        "זה הקובץ הראשי של האפליקציה, אבל היא צריכה קבצים נוספים שלא נמצאים כאן, ובלעדיהם היא לא תעבוד. צריך להוריד אותה כקובץ אחד שלם: חבילה (XAPK, APKS או APKM), או APK שרשום לידו universal.",
        "This is the app’s main file, but the app needs more files that are not here, and it does not work without them. Download it as one whole file: a bundle (XAPK, APKS or APKM), or an APK marked “universal”.",
        "C’est le fichier principal de l’application, mais elle a besoin d’autres fichiers absents ici, sans lesquels elle ne fonctionne pas. Téléchargez-la en un seul fichier complet : un lot (XAPK, APKS ou APKM), ou un APK marqué « universal ».");
    public static string SignerChanged => T("הקובץ נחתם במפתח אחר", "The file was signed with another key", "Le fichier est signé avec une autre clé");
    public static string OlderVersion => T("מותקנת גרסה חדשה יותר", "A newer version is installed", "Une version plus récente est installée");
    public static string OlderVersionText => T(
        "הגרסה שבקובץ ישנה מזו שמותקנת. כדי להתקין אותה צריך קודם להסיר את האפליקציה המותקנת, ואז גם הנתונים שלה נמחקים.",
        "The version in the file is older than the installed one. To install it, remove the installed app first; its data is deleted too.",
        "La version du fichier est plus ancienne que celle installée. Pour l’installer, supprimez d’abord l’application installée ; ses données sont aussi effacées.");
    public static string WrongProcessor => T(
        "האפליקציה לא מתאימה למחשב הזה",
        "The app does not fit this computer",
        "L’application ne convient pas à cet ordinateur");
    public static string WrongProcessorText => T(
        "הקובץ הזה נבנה לגרסת 32 ביט בלבד, או למעבד שהמנוע המותקן אינו מריץ. AndroDos מריץ קוד של 64 ביט: x86_64, ובמנוע עדכני גם ARM (‏arm64-v8a, ניסיוני). לכן היא לא יכולה להיפתח כאן. אם יש לה קובץ x86_64 או universal, אפשר להתקין אותו.",
        "This file was built only for 32-bit, or for a processor that the installed engine does not run. AndroDos runs 64-bit code: x86_64 and, with an up-to-date engine, also ARM (arm64-v8a, experimental). So the app cannot open here. If it has an x86_64 or universal file, you can install that one.",
        "Ce fichier est conçu uniquement pour le 32 bits, ou pour un processeur que le moteur installé ne prend pas en charge. AndroDos exécute du code 64 bits : x86_64 et, avec un moteur à jour, ARM (arm64-v8a, expérimental). L’application ne peut donc pas s’ouvrir ici. S’il existe un fichier x86_64 ou universal, vous pouvez l’installer.");
    public static string ObbNotSupported => T(
        "קובצי הרחבה (OBB) אינם נתמכים עדיין",
        "Expansion files (OBB) are not supported yet",
        "Les fichiers d’extension (OBB) ne sont pas encore pris en charge");
    public static string ObbNotSupportedText => T(
        "החבילה כוללת קובצי הרחבה (OBB) בתיקייה Android/obb. AndroDos עדיין אינו תומך בקובצי הרחבה, ולכן האפליקציה לא הותקנה.",
        "The bundle includes expansion files (OBB) in the Android/obb folder. AndroDos does not support expansion files yet, so the app was not installed.",
        "Le lot contient des fichiers d’extension (OBB) dans le dossier Android/obb. AndroDos ne les prend pas encore en charge ; l’application n’a donc pas été installée.");
    public static string TooManyParts => T("האפליקציה גדולה מדי", "The app is too large", "L’application est trop volumineuse");
    public static string TooManyPartsText => T(
        "האפליקציה דורשת יותר מ־64 קובצי APK, יותר ממה שמנוע AndroDos מקבל.",
        "The app needs more than 64 APK files, more than the AndroDos engine accepts.",
        "L’application a besoin de plus de 64 fichiers APK, plus que le moteur AndroDos n’en accepte.");
    public static string BadStructure => T("מבנה הקובץ אינו תקין", "The file’s structure is not valid", "La structure du fichier n’est pas valide");
    public static string FileTooLarge => T("הקובץ גדול מדי", "The file is too large", "Le fichier est trop volumineux");
    public static string FileTooLargeText => T(
        "AndroDos מקבל קובץ APK בגודל של עד 1GB (וחבילת אפליקציה של עד 4GB לאחר פריסה), ולכן הקובץ לא הותקן.",
        "AndroDos accepts an APK file of up to 1 GB (and an app bundle of up to 4 GB once unpacked), so the file was not installed.",
        "AndroDos accepte un fichier APK de 1 Go au maximum (et un lot d’application de 4 Go au maximum une fois décompressé) ; le fichier n’a donc pas été installé.");
    public static string BundleBadSignature => T(
        "לא ניתן להתקין את החבילה — חתימה אינה תקינה",
        "The bundle cannot be installed — a signature is not valid",
        "Impossible d’installer le lot — une signature n’est pas valide");
    public static string FileBadSignature => T(
        "לא ניתן להתקין את הקובץ — חתימת ה־APK אינה תקינה",
        "The file cannot be installed — the APK’s signature is not valid",
        "Impossible d’installer le fichier — la signature de l’APK n’est pas valide");
    public static string PartBase => T("קובץ הבסיס", "the base file", "le fichier de base");
    public static string PartArm => T("קוד ARM", "ARM code", "le code ARM");
    public static string PartX64 => T("קוד x86_64", "x86_64 code", "le code x86_64");
    public static string PartDensity => T("צפיפות המסך", "the screen density", "la densité d’écran");
    public static string ChooseApkDialog => T(
        "בחר קובץ APK או חבילת אפליקציה להתקנה",
        "Choose an APK file or an app bundle to install",
        "Choisir un fichier APK ou un lot d’application à installer");
    public static string InstallAndOpen => T("התקן ופתח", "Install and open", "Installer et ouvrir");
    public static string InstallAndOpenName => T("התקן את האפליקציה ופתח אותה", "Install and open the app", "Installer et ouvrir l’application");
    public static string CheckingApk => T(
        "בודק שלמות וחתימת APK...",
        "Checking the APK’s integrity and signature...",
        "Vérification de l’intégrité et de la signature de l’APK...");
    public static string FileKindNotSupported => T(
        "סוג הקובץ אינו נתמך",
        "This kind of file is not supported",
        "Ce type de fichier n’est pas pris en charge");
    public static string FileNotRead => T("לא ניתן לקרוא את הקובץ", "The file could not be read", "Impossible de lire le fichier");
    public static string FileNotReadText(object? file) => T(
        $"לא ניתן היה לקרוא את הקובץ \"{file}\". ייתכן שהוא פתוח בתוכנה אחרת, נמחק או הועבר. הקובץ לא הותקן.",
        $"The file “{file}” could not be read. It may be open in another program, or have been deleted or moved. The file was not installed.",
        $"Impossible de lire le fichier « {file} ». Il est peut-être ouvert dans un autre programme, ou a été supprimé ou déplacé. Le fichier n’a pas été installé.");
    public static string ErrorNotInstalled(object? error) => T(
        $"{error} — הקובץ לא הותקן.",
        $"{error} — the file was not installed.",
        $"{error} — le fichier n’a pas été installé.");
    public static string SignatureValidScheme(object? scheme) => T(
        $"חתימה תקינה (Scheme v{scheme})",
        $"Valid signature (Scheme v{scheme})",
        $"Signature valide (Scheme v{scheme})");
    public static string ManifestAsksNetwork => T(
        "המניפסט מבקש android.permission.INTERNET — המנוע ייתן גישת רשת (internetClient) בתוך AppContainer.",
        "The manifest asks for android.permission.INTERNET — the engine will give network access (internetClient) inside AppContainer.",
        "Le manifeste demande android.permission.INTERNET — le moteur donnera l’accès au réseau (internetClient) dans AppContainer.");
    public static string AskedInManifest => T("מבוקשת במניפסט", "Asked for in the manifest", "Demandé dans le manifeste");
    public static string ManifestNoNetwork => T(
        "האפליקציה אינה מבקשת גישה לרשת — Windows יחסום כל תקשורת רשת.",
        "The app does not ask for network access — Windows will block all network traffic.",
        "L’application ne demande pas l’accès au réseau — Windows bloquera toute communication réseau.");
    public static string BlockedByDefault => T("חסומה כברירת מחדל", "Blocked by default", "Bloqué par défaut");
    public static string ReviewApk(object? button) => T(
        $"חתימת ה־APK אומתה. בדקו את הפרטים ולחצו על ״{button}״.",
        $"The APK’s signature was verified. Check the details and click “{button}”.",
        $"La signature de l’APK est vérifiée. Contrôlez les détails et cliquez sur « {button} ».");
    public static string ReviewBundle(object? button) => T(
        $"החתימות של כל חלקי החבילה אומתו. בדקו את הפרטים ולחצו על ״{button}״.",
        $"The signatures of all the bundle’s parts were verified. Check the details and click “{button}”.",
        $"Les signatures de tous les éléments du lot sont vérifiées. Contrôlez les détails et cliquez sur « {button} ».");
    public static string StepDone(object? step) => T($"{step} (הושלם)", $"{step} (done)", $"{step} (terminé)");
    public static string StepCurrent(object? step) => T($"{step} (השלב הנוכחי)", $"{step} (current step)", $"{step} (étape en cours)");
    public static string FingerprintCopied => T(
        "טביעת האצבע (SHA-256) הועתקה ללוח.",
        "The fingerprint (SHA-256) was copied to the clipboard.",
        "L’empreinte (SHA-256) est copiée dans le Presse-papiers.");
    public static string DetailsCopied => T(
        "הפרטים הטכניים הועתקו ללוח.",
        "The technical details were copied to the clipboard.",
        "Les détails techniques sont copiés dans le Presse-papiers.");

    /// <summary>What the file picker offers: *.apk and so on stay as they are.</summary>
    public static string ApkFilter => T(
        "אפליקציות Android (*.apk;*.apks;*.apkm;*.xapk)|*.apk;*.apks;*.apkm;*.xapk|קובץ APK יחיד (*.apk)|*.apk|חבילות אפליקציה (*.apks;*.apkm;*.xapk)|*.apks;*.apkm;*.xapk",
        "Android apps (*.apk;*.apks;*.apkm;*.xapk)|*.apk;*.apks;*.apkm;*.xapk|Single APK file (*.apk)|*.apk|App bundles (*.apks;*.apkm;*.xapk)|*.apks;*.apkm;*.xapk",
        "Applications Android (*.apk;*.apks;*.apkm;*.xapk)|*.apk;*.apks;*.apkm;*.xapk|Fichier APK seul (*.apk)|*.apk|Lots d’application (*.apks;*.apkm;*.xapk)|*.apks;*.apkm;*.xapk");
    public static string ApkmEncrypted => T(
        "הקובץ מוצפן או שאינו חבילת ZIP רגילה. קובצי APKM חדשים של APKMirror מוצפנים ונפתחים רק באפליקציית APKMirror Installer. אפשר לפתוח את הקובץ שם, או להוריד את האפליקציה כקובץ APK רגיל או כחבילה שאינה מוצפנת.",
        "The file is encrypted or is not an ordinary ZIP bundle. New APKM files from APKMirror are encrypted and open only in the APKMirror Installer app. You can open the file there, or download the app as an ordinary APK file or as a bundle that is not encrypted.",
        "Le fichier est chiffré ou n’est pas un lot ZIP ordinaire. Les nouveaux fichiers APKM d’APKMirror sont chiffrés et ne s’ouvrent que dans l’application APKMirror Installer. Vous pouvez y ouvrir le fichier, ou télécharger l’application sous forme de fichier APK ordinaire ou de lot non chiffré.");
    public static string BadStructureText => T(
        "הקובץ פגום, או שמבנה הארכיון שלו אינו תקין: שם קובץ כפול או לא בטוח בתוכו, או שאין בו מניפסט של Android. זו אינה בעיית חתימה. מומלץ להוריד את הקובץ שוב ממקור מהימן.",
        "The file is damaged, or the structure of its archive is not valid: a file name in it is repeated or unsafe, or it has no Android manifest. This is not a signature problem. We suggest downloading the file again from a trusted source.",
        "Le fichier est endommagé, ou la structure de son archive n’est pas valide : un nom de fichier y est répété ou dangereux, ou il n’a pas de manifeste Android. Ce n’est pas un problème de signature. Nous vous conseillons de télécharger de nouveau le fichier depuis une source fiable.");
    public static string UnverifiedBundle => T(
        "אחד מחלקי החבילה פגום, חתום בשיטת v1 בלבד, או שונה לאחר שנחתם. מטעמי אבטחה, AndroDos אינו מתקין קבצים ללא חתימה מאומתת.",
        "One of the bundle’s parts is damaged, signed only with the v1 scheme, or was changed after it was signed. For security, AndroDos does not install files without a verified signature.",
        "Un des éléments du lot est endommagé, signé uniquement avec le schéma v1, ou a été modifié après sa signature. Par sécurité, AndroDos n’installe pas de fichiers sans signature vérifiée.");
    public static string UnverifiedFile => T(
        "הקובץ פגום, חתום בשיטת v1 בלבד, או שונה לאחר שנחתם. מטעמי אבטחה, AndroDos אינו מתקין קבצים ללא חתימה מאומתת.",
        "The file is damaged, signed only with the v1 scheme, or was changed after it was signed. For security, AndroDos does not install files without a verified signature.",
        "Le fichier est endommagé, signé uniquement avec le schéma v1, ou a été modifié après sa signature. Par sécurité, AndroDos n’installe pas de fichiers sans signature vérifiée.");
    public static string UnverifiedNamed(object? file) => T(
        $"הקובץ \"{file}\" פגום, חתום בשיטת v1 בלבד, או שונה לאחר שנחתם. מטעמי אבטחה, AndroDos אינו מתקין קבצים ללא חתימה מאומתת.",
        $"The file “{file}” is damaged, signed only with the v1 scheme, or was changed after it was signed. For security, AndroDos does not install files without a verified signature.",
        $"Le fichier « {file} » est endommagé, signé uniquement avec le schéma v1, ou a été modifié après sa signature. Par sécurité, AndroDos n’installe pas de fichiers sans signature vérifiée.");
    public static string PartLanguages(int count) => T(count == 1 ? "שפה אחת" : $"{count} שפות", count == 1 ? "one language" : $"{count} languages", count == 1 ? "une langue" : $"{count} langues");
    public static string PartFeatures(int count) => T(count == 1 ? "רכיב אחד" : $"{count} רכיבים", count == 1 ? "one component" : $"{count} components", count == 1 ? "un composant" : $"{count} composants");
    public static string PartOthers(int count) => T(count == 1 ? "חלק נוסף" : $"{count} חלקים נוספים", count == 1 ? "one more part" : $"{count} more parts", count == 1 ? "un autre élément" : $"{count} autres éléments");
    public static string PartHebrew => T("עברית", "Hebrew", "hébreu");
    public static string PartFrench => T("צרפתית", "French", "français");
    /// <summary>The bundle has parts for other languages, but none for the user's (<see cref="WindowsLanguages.Name"/>).</summary>
    public static string PartLanguageMissing(object? name) => T(
        $"שימו לב: בקובץ הזה אין את חלק השפה {name}, ולכן האפליקציה תופיע בשפה אחרת. אם היא קיימת גם ב{name}, חפשו קובץ שכולל את החלק הזה.",
        $"Note: this file has no {name} language part, so the app will be in another language. If the app exists in {name}, look for a file that includes that part.",
        $"Attention : ce fichier ne contient pas la partie de langue « {name} » ; l’application sera donc dans une autre langue. Si elle existe en {name}, cherchez un fichier qui contient cette partie.");
    public static string PartsChosen(object? kind, int chosen, object? total, object? details) => T(
        $"חבילת {kind}: נבחרו {(chosen == 1 ? "קובץ APK אחד" : $"{chosen} קובצי APK")} מתוך {total} למחשב הזה ({details}).",
        $"{kind} bundle: {(chosen == 1 ? "one APK file" : $"{chosen} APK files")} of {total} chosen for this computer ({details}).",
        $"Lot {kind} : {(chosen == 1 ? "un fichier APK choisi" : $"{chosen} fichiers APK choisis")} sur {total} pour cet ordinateur ({details}).");
}
