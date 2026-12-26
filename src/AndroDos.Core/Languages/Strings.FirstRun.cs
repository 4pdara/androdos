namespace AndroDos.Core;

/// <summary>The texts of AndroDos: the first screen. Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string WelcomeTo => T("ברוכים הבאים ל־", "Welcome to ", "Bienvenue dans ");
    public static string PublicBeta => T("בטא ציבורית", "Public beta", "Bêta publique");
    public static string WelcomeText => T(
        "הריצו אפליקציות Android רגילות (קבצי APK) ישירות בחלונות Windows — בלי אמולטור, עם הקלדה בעברית ובידוד מלא.",
        "Run ordinary Android apps (APK files) right in Windows windows — no emulator, with your own keyboard and full isolation.",
        "Ouvrez des applications Android ordinaires (fichiers APK) directement dans des fenêtres Windows — sans émulateur, avec votre clavier et une isolation complète.");
    public static string PillarWindows => T("חלונות Windows רגילים", "Real Windows windows", "De vraies fenêtres Windows");
    public static string PillarWindowsText => T(
        "כל אפליקציה נפתחת בחלון משלה שניתן להקטין ולהגדיל, עם עכבר, מקלדת, עברית ושמירת נתונים בין הפעלות.",
        "Every app opens in a window of its own that you can resize, with mouse, keyboard and your language, and keeps its data between runs.",
        "Chaque application s’ouvre dans sa propre fenêtre redimensionnable, avec la souris, le clavier et votre langue, et conserve ses données d’une ouverture à l’autre.");
    public static string PillarSandbox => T("ארגז חול ובדיקת חתימה", "Sandbox and signature check", "Bac à sable et vérification de signature");
    public static string PillarSandboxText => T(
        "חתימת כל קובץ APK נבדקת לפני ההתקנה, וכל אפליקציה פועלת בארגז חול נפרד (AppContainer).",
        "The signature of every APK file is checked before it is installed, and every app runs in a sandbox of its own (AppContainer).",
        "La signature de chaque fichier APK est vérifiée avant l’installation, et chaque application s’exécute dans son propre bac à sable (AppContainer).");
    public static string PillarHonest => Product.IsBeta
        ? T("כנות מלאה בבטא", "An honest beta", "Une bêta honnête")
        : T("כנות מלאה", "Honest about its limits", "Franc sur ses limites");
    public static string PillarHonestText => T(
        "שירותי Google וחנות Play לא כלולים. לכניסה לחשבון Google אפשר להפעיל את microG בהגדרות. אפליקציות שלא נבדקו מסומנות בבירור כ״לא נבדק עדיין״.",
        "Google services and the Play store are not included. To sign in with Google, turn on microG in the settings. Apps that were not tested are clearly marked “Not tested yet”.",
        "Les services Google et le Play Store ne sont pas inclus. Pour se connecter avec Google, activez microG dans les réglages. Les applications non testées sont clairement signalées « Pas encore testée ».");
    public static string FirstChoices => T(
        "העדפות ראשוניות (ניתן לשנות בכל עת בהגדרות)",
        "First choices (you can change them at any time in Settings)",
        "Premiers réglages (modifiables à tout moment dans les Paramètres)");
    public static string AutoCheckUpdates => T(
        "בדיקה אוטומטית של עדכונים ל־AndroDos",
        "Check for AndroDos updates automatically",
        "Rechercher automatiquement les mises à jour d’AndroDos");
    public static string AutoCheckUpdatesText => T(
        "פעם ביום לכל היותר נבדוק אם יש גרסה חדשה. ההתקנה תמיד רק באישור שלך. אין איסוף נתוני שימוש ואין דיוור שיווקי.",
        "We check for a new version at most once a day. It is only ever installed with your approval. No usage data is collected and no marketing mail is sent.",
        "Nous recherchons une nouvelle version au plus une fois par jour. Elle n’est installée qu’avec votre accord. Aucune donnée d’utilisation n’est collectée et aucun message publicitaire n’est envoyé.");
    public static string ChooseFirstApk => T("בחר קובץ APK ראשון", "Choose your first APK file", "Choisir un premier fichier APK");
    public static string ContinueToMain => T("המשך למסך הראשי", "Continue to the main screen", "Continuer vers l’écran principal");
    public static string TermsOfUse => T("תנאי שימוש", "Terms of use", "Conditions d’utilisation");
    public static string OpenTermsOfUse => T("פתח תנאי שימוש", "Open the terms of use", "Ouvrir les conditions d’utilisation");
}
