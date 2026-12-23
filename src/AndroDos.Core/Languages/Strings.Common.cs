namespace AndroDos.Core;

/// <summary>The texts of AndroDos: used on more than one screen. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string TechnicalDetails => T("פרטים טכניים", "Technical details", "Détails techniques");
    public static string CopyTechnicalDetails => T("העתק פרטים טכניים", "Copy technical details", "Copier les détails techniques");
    public static string Copyright => T(
        "© 2026 AndroDos. כל הזכויות שמורות.",
        "© 2026 AndroDos. All rights reserved.",
        "© 2026 AndroDos. Tous droits réservés.");
    public static string Changes => T("רשימת השינויים", "What’s new", "Nouveautés");
    public static string ReportProblem => T("דיווח תקלה", "Report a problem", "Signaler un problème");
    public static string Cancel => T("ביטול", "Cancel", "Annuler");
    public static string LogoName => T("סמל AndroDos", "AndroDos logo", "Logo AndroDos");
    public static string NavApps => T("אפליקציות", "Apps", "Applications");
    public static string NavStore => T("חנות", "Store", "Boutique");
    public static string InstallApk => T("התקנת APK", "Install APK", "Installer un APK");
    public static string NavSettings => T("הגדרות", "Settings", "Paramètres");
    public static string NotSet => T("לא הוגדר", "Not set", "Non configuré");
    public static string GpuAutomatic => T("GPU אוטומטי", "Automatic GPU", "GPU automatique");
    // Side by side at the foot of the sidebar: short enough for one line.
    public static string SidebarAccessibility => T("הצהרת נגישות", "Accessibility", "Accessibilité");
    public static string SidebarPrivacy => T("מדיניות פרטיות", "Privacy", "Confidentialité");
    public static string AccessibilityStatement => T("הצהרת נגישות", "Accessibility statement", "Déclaration d’accessibilité");
    public static string OpenAccessibilityStatement => T(
        "פתח הצהרת נגישות",
        "Open the accessibility statement",
        "Ouvrir la déclaration d’accessibilité");
    public static string PrivacyPolicy => T("מדיניות פרטיות", "Privacy policy", "Politique de confidentialité");
    public static string OpenPrivacyPolicy => T("פתח מדיניות פרטיות", "Open the privacy policy", "Ouvrir la politique de confidentialité");
    public static string SwitchOff => T("כבוי", "Off", "Désactivé");
    public static string SwitchOn => T("מופעל", "On", "Activé");
    public static string Show => T("הצג", "Show", "Afficher");
    public static string Hide => T("הסתר", "Hide", "Masquer");
    public static string BackToApps => T("חזרה לאפליקציות", "Back to apps", "Retour aux applications");
    public static string VersionLabel => T("גרסה ", "Version ", "Version ");
    public static string Open => T("פתח", "Open", "Ouvrir");
    public static string ReportAProblem => T("דווח על תקלה", "Report a problem", "Signaler un problème");
    public static string RemoveFromLibrary => T("הסר מהספרייה", "Remove from library", "Retirer de la bibliothèque");
    public static string MarkBroken => T("לא עובד", "Doesn’t work", "Ne fonctionne pas");
    public static string IsolatedStorage => T("אחסון מבודד", "Isolated storage", "Stockage isolé");
    public static string NetworkInternet => T("רשת (אינטרנט)", "Network (internet)", "Réseau (Internet)");
    public static string SignerFingerprint => T(
        "טביעת אצבע של החותם (SHA-256)",
        "Signer’s fingerprint (SHA-256)",
        "Empreinte du signataire (SHA-256)");
    public static string CopySignerName => T("העתק טביעת אצבע של החותם", "Copy the fingerprint of the signer", "Copier l’empreinte du signataire");
    public static string FilterAll => T("הכל", "All", "Toutes");
    public static string InterfaceLanguage => T("שפת הממשק", "Language", "Langue");
    /// <summary>The names of the languages, each in itself.</summary>
    public static string LanguageHebrew => "עברית (מימין לשמאל)";
    public static string LanguageEnglish => "English";
    public static string LanguageFrench => "Français";
    public static string ThemeTitle => T("ערכת נושא", "Theme", "Thème");
    public static string ThemeWindows => T("לפי Windows", "Same as Windows", "Comme Windows");
    public static string ThemeWindowsName => T("ערכת נושא לפי Windows", "Theme: Same as Windows", "Thème : Comme Windows");
    public static string ThemeLight => T("בהיר", "Light", "Clair");
    public static string ThemeLightName => T("ערכת נושא בהירה", "Theme: Light", "Thème : Clair");
    public static string ThemeDark => T("כהה", "Dark", "Sombre");
    public static string ThemeDarkName => T("ערכת נושא כהה", "Theme: Dark", "Thème : Sombre");
    public static string StatusPartial => T("עובד חלקית", "Partly works", "Fonctionne en partie");
    public static string StatusUntested => T("לא נבדק עדיין", "Not tested yet", "Pas encore testée");
    public static string VersionNamed(object? version) => T($"גרסה {version}", $"Version {version}", $"Version {version}");
    public static string DiagnosticsSaved => T("דוח האבחון נשמר", "The diagnostic report was saved", "Le rapport de diagnostic est enregistré");
    public static string SourceYourMark => T("הסימון שלך", "Your mark", "Votre avis");
    public static string Install => T("התקן", "Install", "Installer");
    public static string InstalledOn(object? date) => T($"הותקנה ב־{date}", $"Installed on {date}", $"Installée le {date}");
    public static string DownloadFailed => T(
        "ההורדה נכשלה. בדוק את החיבור לאינטרנט ואת המקום הפנוי בדיסק, ונסה שוב.",
        "The download failed. Check the internet connection and the free space on the disk, and try again.",
        "Le téléchargement a échoué. Vérifiez la connexion Internet et l’espace libre sur le disque, puis réessayez.");
    public static string EngineSet => T("מוגדר", "Set up", "Configuré");
    public static string EngineNotSet => T("לא הוגדר", "Not set up", "Non configuré");
    public static string PinTip => T("הצמד לראש הרשימה", "Pin to the top of the list", "Épingler en haut de la liste");
    public static string StatusTestedWorks => T("נבדק ועובד", "Tested, works", "Testée, fonctionne");
    public static string SizeUnknown => T("גודל לא זמין", "Size not available", "Taille non disponible");
    public static string FreeOnDrive(object? size, object? drive) => T(
        $"{size} פנויים בכונן {drive}",
        $"{size} free on drive {drive}",
        $"{size} libres sur le disque {drive}");
    public static string ArmWarning => T(
        "ניסיוני: האפליקציה בנויה למעבדי ARM בלבד. AndroDos מתרגם אותה בזמן הריצה, ולכן היא עלולה לפעול לאט יותר, וחלק מהאפליקציות האלה עוד לא נפתחות.",
        "Experimental: the app is built only for ARM processors. AndroDos translates it while it runs, so it may be slower, and some of these apps do not open yet.",
        "Expérimental : l’application est conçue uniquement pour les processeurs ARM. AndroDos la traduit pendant l’exécution ; elle peut donc être plus lente, et certaines de ces applications ne s’ouvrent pas encore.");
    public static string JavaOnly => T(
        "Java / Kotlin בלבד (ללא קוד native)",
        "Java / Kotlin only (no native code)",
        "Java / Kotlin uniquement (sans code natif)");
}
