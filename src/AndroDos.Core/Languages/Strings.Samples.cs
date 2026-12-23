namespace AndroDos.Core;

/// <summary>The texts of AndroDos: made-up apps for the display checks (--smoke-output, --accessibility-output). Hebrew, English, French.</summary>
public static partial class Strings
{
    public static string SampleFirst => T("ראשונה", "First", "Première");
    public static string SampleSecond => T("שנייה", "Second", "Deuxième");
    public static string SampleThird => T("שלישית", "Third", "Troisième");
    public static string SampleRemoveTitle => T("הסרת \"ראשונה\"", "Remove “First”", "Retirer « Première »");
    public static string SampleRemoveText => T(
        "להסיר את האפליקציה ולמחוק את הנתונים שלה?",
        "Remove the app and delete its data?",
        "Retirer l’application et supprimer ses données ?");
    public static string SampleApp => T("אפליקציה", "App", "Application");
    public static string SampleBundle => T("חבילה של 3 חלקים", "Bundle of 3 parts", "Lot de 3 éléments");
    public static string SampleAppNumber(object? number) => T($"אפליקציה {number}", $"App {number}", $"Application {number}");
    public static string SampleSummary => T(
        "תיאור קצר של האפליקציה.",
        "A short description of the app.",
        "Une brève description de l’application.");
    public static string SampleDeveloper => T("מפתח לדוגמה", "Example developer", "Développeur exemple");
    public static string SampleStoreError => T(
        "לא הצלחנו להגיע ל־F-Droid. מוצגת הרשימה הקודמת.",
        "We could not reach F-Droid. The previous list is shown.",
        "Impossible de joindre F-Droid. La liste précédente est affichée.");
    public static string SampleDownloading => T(
        "מוריד את אפליקציה 3… 24% מתוך 14 MB",
        "Downloading App 3… 24% of 14 MB",
        "Téléchargement d’Application 3… 24 % sur 14 Mo");
    public static string SampleDownloadingShort => T("מוריד… 24%", "Downloading… 24%", "Téléchargement… 24 %");
    public static string SampleDownloadingPart(object? percent) => T(
        $"מוריד את אפליקציה 3… {percent} מתוך 14 MB",
        $"Downloading App 3… {percent} of 14 MB",
        $"Téléchargement d’Application 3… {percent} sur 14 Mo");
    public static string SampleCancelled => T(
        "ההורדה של אפליקציה 3 בוטלה.",
        "The download of App 3 was cancelled.",
        "Le téléchargement d’Application 3 est annulé.");
    public static string SampleNotes => T(
        "דוגמה לבדיקה:\n• שיפור ראשון",
        "An example for the check:\n• First improvement",
        "Un exemple pour la vérification :\n• Première amélioration");
    public static string SampleEngineError => T(
        "התיקייה שנבחרה אינה חבילת מנוע שלמה.",
        "The selected folder is not a complete engine package.",
        "Le dossier choisi n’est pas un moteur complet.");
    public static string SampleUpdateError => T(
        "ההורדה נקטעה. אפשר לנסות שוב.",
        "The download was interrupted. You can try again.",
        "Le téléchargement a été interrompu. Vous pouvez réessayer.");
    public static string SampleInstallTitle => T("להתקין?", "Install?", "Installer ?");
    public static string SampleInstallText => T("גרסה 1.2, מ־F-Droid.", "Version 1.2, from F-Droid.", "Version 1.2, de F-Droid.");
    public static string SampleNothing => T("אין כזו", "nothing like it", "rien de tel");
    public static string SampleLongName => T("אפליקציה עם שם ארוך מאוד ", "An app with a very long name ", "Une application au nom très long ");
    public static string SampleShortName => T("א", "A", "A");
    public static string SampleStoreApp(object? number) => T($"אפליקציה לדוגמה {number}", $"Example app {number}", $"Application exemple {number}");
    public static string SampleStoreSummary => T(
        "תיאור קצר של האפליקציה, כדי לראות איך הוא נשבר לשתי שורות.",
        "A short description of the app, to see how it wraps onto two lines.",
        "Une brève description de l’application, pour voir comment elle passe sur deux lignes.");
    public static string SampleStoreDownloading => T(
        "מוריד את אפליקציה לדוגמה 3… 24% מתוך 14 MB",
        "Downloading Example app 3… 24% of 14 MB",
        "Téléchargement d’Application exemple 3… 24 % sur 14 Mo");
    public static string SampleUpdateNotes => T(
        "דוגמה לבדיקת התצוגה:\n• שיפור ראשון\n• תיקון שני",
        "An example for checking the display:\n• First improvement\n• Second fix",
        "Un exemple pour vérifier l’affichage :\n• Première amélioration\n• Deuxième correction");
}
