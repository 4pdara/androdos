using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>Hebrew titles and explanations for each class of install refusal (<see cref="InstallRefusal"/>):
/// archive structure, signature, ABI, size, and the bundle-specific ones of <see cref="AppBundles"/>.</summary>
public static class BundleMessages
{
    public const string PickerFilter =
        "אפליקציות Android (*.apk;*.apks;*.apkm;*.xapk)|*.apk;*.apks;*.apkm;*.xapk|קובץ APK יחיד (*.apk)|*.apk|חבילות אפליקציה (*.apks;*.apkm;*.xapk)|*.apks;*.apkm;*.xapk";

    public const string UnsupportedFile = "יש לבחור קובץ APK או חבילת אפליקציה מסוג APKS, ‏APKM (של APKMirror) או XAPK (של APKPure).";

    /// <summary>The title and explanation for a refused bundle, or null when the error is not a bundle refusal.</summary>
    public static (string Title, string Summary)? Describe(Exception error, string fileName)
    {
        var apkm = fileName.EndsWith(".apkm", StringComparison.OrdinalIgnoreCase);
        var bundle = AppBundles.IsBundle(fileName);
        return InstallRefusals.Of(error) switch
        {
            InstallRefusal.NotZip or InstallRefusal.Encrypted when apkm => ("לא ניתן לפתוח את קובץ ה־APKM",
                "הקובץ מוצפן או שאינו חבילת ZIP רגילה. קובצי APKM חדשים של APKMirror מוצפנים ונפתחים רק באפליקציית APKMirror Installer. " +
                "אפשר לפתוח את הקובץ שם, או להוריד את האפליקציה כקובץ APK רגיל או כחבילה שאינה מוצפנת."),
            InstallRefusal.NotZip or InstallRefusal.Encrypted => ("לא ניתן לפתוח את החבילה",
                "הקובץ מוצפן או שאינו חבילת ZIP רגילה. אפשר להוריד את האפליקציה כקובץ APK רגיל או כחבילה שאינה מוצפנת (APKS, ‏APKM או XAPK)."),
            InstallRefusal.NoApk => ("החבילה ריקה", "לא נמצא בחבילה אף קובץ APK."),
            InstallRefusal.NoBase => ("חסר קובץ הבסיס של האפליקציה",
                "בחבילה אין קובץ בסיס (base.apk): כל הקבצים בה הם חלקים מפוצלים. יש להוריד את החבילה המלאה של האפליקציה."),
            InstallRefusal.TwoBases => ("החבילה אינה תקינה", "בחבילה יש יותר מקובץ בסיס אחד, ולכן לא ברור איזו אפליקציה להתקין."),
            InstallRefusal.DuplicateSplit => ("החבילה אינה תקינה", "אותו חלק של האפליקציה מופיע בחבילה יותר מפעם אחת."),
            InstallRefusal.OtherPackage => ("החבילה מערבת אפליקציות שונות", "חלק מהקבצים בחבילה שייכים לאפליקציה אחרת מזו של קובץ הבסיס."),
            InstallRefusal.OtherSigner => ("חתימות שונות בתוך החבילה",
                "אחד מחלקי החבילה חתום במפתח אחר מזה של קובץ הבסיס. מטעמי אבטחה, AndroDos מתקין רק חבילה שכל חלקיה חתומים באותו מפתח."),
            InstallRefusal.OtherVersion => ("גרסאות שונות בתוך החבילה", "חלקי החבילה שייכים לגרסאות שונות של האפליקציה."),
            InstallRefusal.NoX86Code => ("האפליקציה לא מתאימה למחשב הזה",
                "הקובץ הזה נבנה לגרסת 32 ביט בלבד, או למעבד שהמנוע המותקן אינו מריץ. AndroDos מריץ קוד של 64 ביט: x86_64, ובמנוע עדכני גם ARM (‏arm64-v8a, ניסיוני). האפליקציה לא הייתה נפתחת, ולכן היא לא הותקנה. אם יש לה קובץ x86_64 או universal, אפשר להתקין אותו."),
            InstallRefusal.ExpansionFiles => ("קובצי הרחבה (OBB) אינם נתמכים עדיין",
                "החבילה כוללת קובצי הרחבה (OBB) בתיקייה Android/obb. AndroDos עדיין אינו תומך בקובצי הרחבה, ולכן האפליקציה לא הותקנה."),
            InstallRefusal.TooManyParts => ("האפליקציה גדולה מדי", "האפליקציה דורשת יותר מ־64 קובצי APK, יותר ממה שמנוע AndroDos מקבל."),
            InstallRefusal.Unsafe => ("מבנה הקובץ אינו תקין",
                "הקובץ פגום, או שמבנה הארכיון שלו אינו תקין: שם קובץ כפול או לא בטוח בתוכו, או שאין בו מניפסט של Android. " +
                "זו אינה בעיית חתימה. מומלץ להוריד את הקובץ שוב ממקור מהימן."),
            InstallRefusal.TooLarge => ("הקובץ גדול מדי",
                "AndroDos מקבל קובץ APK בגודל של עד 1GB (וחבילת אפליקציה של עד 4GB לאחר פריסה), ולכן הקובץ לא הותקן."),
            InstallRefusal.Unverified => (bundle ? "לא ניתן להתקין את החבילה — חתימה אינה תקינה" : "לא ניתן להתקין את הקובץ — חתימת ה־APK אינה תקינה",
                (bundle ? "אחד מחלקי החבילה" : fileName.Length == 0 ? "הקובץ" : $"הקובץ \"{fileName}\"") +
                " פגום, חתום בשיטת v1 בלבד, או שונה לאחר שנחתם. מטעמי אבטחה, AndroDos אינו מתקין קבצים ללא חתימה מאומתת."),
            _ => null
        };
    }

    /// <summary>How many of the bundle's APKs were chosen for this PC, and what they are.</summary>
    public static string PartsSummary(BundleIntake intake)
    {
        string Count(int n, string one, string many) => n == 1 ? one : $"{n} {many}";
        var details = new List<string> { "קובץ הבסיס" };
        var abi = intake.Splits.FirstOrDefault(x => x.Role == "abi");
        if (abi is not null) details.Add(abi.Split.EndsWith("arm64_v8a", StringComparison.Ordinal) ? "קוד ARM" : "קוד x86_64");
        if (intake.Splits.Any(x => x.Role == "density")) details.Add("צפיפות המסך");
        var languages = intake.Splits.Count(x => x.Role == "language");
        if (languages > 0) details.Add(Count(languages, "שפה אחת", "שפות"));
        var features = intake.Splits.Count(x => x.Role == "feature");
        if (features > 0) details.Add(Count(features, "רכיב אחד", "רכיבים"));
        var other = intake.Splits.Count(x => x.Role == "other");
        if (other > 0) details.Add(Count(other, "חלק נוסף", "חלקים נוספים"));
        return $"חבילת {intake.Kind.ToUpperInvariant()}: נבחרו {Count(intake.ChosenApks, "קובץ APK אחד", "קובצי APK")} " +
               $"מתוך {intake.TotalApks} למחשב הזה ({string.Join(", ", details)}).";
    }
}
