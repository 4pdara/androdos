using System.Text.RegularExpressions;

namespace AndroDos.Core;

public enum FailureKind { MissingFeature, Memory, Storage, AppError, NativeCrash, NativeAbort, NotStarted, ClosedItself, Unknown }

/// <summary>
/// Why a run failed. The engine itself always ends with exit code 1 when the app failed; the app's own end
/// is in its run log: "AppContainer child exit N", the Java exception, or the place of a native crash.
/// </summary>
/// <param name="Code">Short and stable, for a report or a conversation: "JAVA-IllegalStateException", "NATIVE-C0000005".</param>
/// <param name="Component">The native library the crash was in, when the log names it.</param>
public sealed record LaunchFailure(FailureKind Kind, string Code, string? Component = null)
{
    static readonly Regex Child = new(@"child exit (\d+)", RegexOptions.CultureInvariant);
    static readonly Regex SystemExit = new(@"ANDRODOS_APP_SYSTEM_EXIT status=(-?\d+)", RegexOptions.CultureInvariant);
    static readonly Regex Library = new(@"ANDRODOS_BIONIC_CALLER ([\w.+-]+\.so)\+|\blibrary=([\w.+-]+\.so)", RegexOptions.CultureInvariant);
    static readonly Regex Name = new(@"(?:[a-z_][\w$]*\.)+([A-Z][\w$]*)", RegexOptions.CultureInvariant);
    static readonly Regex MissingService = new(@"\.I[A-Z]\w+\.\w+\(.*on a null object reference|null object.*\bI[A-Z]\w+Service", RegexOptions.CultureInvariant);

    /// <summary>One sentence for the user.</summary>
    public string Text => Kind switch
    {
        FailureKind.MissingFeature => "האפליקציה ביקשה יכולת של אנדרואיד שעדיין חסרה ב־AndroDos.",
        FailureKind.Memory => "לא נשאר לאפליקציה מספיק זיכרון.",
        FailureKind.Storage => "אין מספיק מקום פנוי בכונן.",
        FailureKind.AppError => "הייתה שגיאה בקוד של האפליקציה בזמן שרצה.",
        FailureKind.NativeCrash => Component is null ? "רכיב פנימי קרס בזמן שהאפליקציה רצה." : $"רכיב פנימי של האפליקציה קרס ({Component}).",
        FailureKind.NativeAbort => Component is null ? "רכיב פנימי של האפליקציה זיהה תקלה ועצר אותה." : $"רכיב פנימי של האפליקציה ({Component}) זיהה תקלה ועצר אותה.",
        FailureKind.ClosedItself => "האפליקציה סגרה את עצמה בלי לומר למה. אפליקציות מסוימות, למשל של בנקים, עושות זאת במכשיר שהן לא מכירות.",
        FailureKind.NotStarted => "AndroDos לא הצליח להפעיל את האפליקציה.",
        _ => "הסיבה לא נרשמה ביומן.",
    };

    public static LaunchFailure Read(AppPaths paths, string log, int exitCode) => Find(CrashSummary.Tail(paths, log) ?? "", exitCode);

    public static LaunchFailure Find(string text, int exitCode)
    {
        var child = Child.Matches(text).LastOrDefault() is { } match && uint.TryParse(match.Groups[1].Value, out var ended) ? ended : (uint?)null;
        var summary = CrashSummary.Find(text);
        if (summary is not null && !summary.StartsWith("ANDRODOS_", StringComparison.Ordinal))
        {
            var cause = summary.Split('\n')[^1];
            var name = Name.Match(cause) is { Success: true } named ? named.Groups[1].Value : "Exception";
            if (summary.Contains("OutOfMemoryError", StringComparison.Ordinal)) return new(FailureKind.Memory, "MEMORY");
            if (summary.Contains("ENOSPC", StringComparison.Ordinal) || summary.Contains("No space left", StringComparison.Ordinal)) return new(FailureKind.Storage, "STORAGE");
            var missing = name is "UnsatisfiedLinkError" or "ServiceNotFoundException" || MissingService.IsMatch(cause)
                || cause.Contains("No implementation found", StringComparison.Ordinal) || cause.Contains("hosted Windows", StringComparison.Ordinal)
                || cause.Contains("Windows host profile", StringComparison.Ordinal);
            return new(missing ? FailureKind.MissingFeature : FailureKind.AppError, (missing ? "MISSING-" : "JAVA-") + name);
        }
        var library = Library.Matches(text).FirstOrDefault() is { } found ? (found.Groups[1].Success ? found.Groups[1] : found.Groups[2]).Value : null;
        // 134: abort() of a native library; 128 + a signal number for the others.
        if (child == 134) return new(FailureKind.NativeAbort, "ABORT", library);
        if (child is >= 0xC0000000 or (> 128 and < 160)) return new(FailureKind.NativeCrash, child < 160 ? "SIGNAL-" + (child - 128) : $"NATIVE-{child:X8}", library);
        if (summary is not null) return new(FailureKind.NativeCrash, "NATIVE", library);
        // System.exit with an error status, and no exception in the log.
        if (SystemExit.Matches(text).LastOrDefault() is { } exit) return new(FailureKind.ClosedItself, "SELF-EXIT-" + exit.Groups[1].Value);
        if (child is null && !text.Contains(LaunchOutcomes.FirstFrameLine, StringComparison.Ordinal)) return new(FailureKind.NotStarted, "START");
        return new(FailureKind.Unknown, "EXIT-" + (child ?? unchecked((uint)exitCode)));
    }
}

/// <summary>Why a report could not be sent, for the user.</summary>
public static class ReportSending
{
    public static string Explain(int status) => status switch
    {
        413 => "הדוח גדול מדי לשליחה.",
        429 => "נשלחו כמה דוחות ברצף. אפשר לנסות שוב בעוד דקה.",
        >= 500 => "שירות הדוחות לא זמין כרגע. אפשר לנסות שוב בעוד כמה דקות.",
        _ => "שירות הדוחות לא קיבל את הדוח.",
    };

    public static string Explain(Exception error) => error switch
    {
        OperationCanceledException => "שירות הדוחות לא ענה בתוך דקה. כדאי לבדוק את החיבור לאינטרנט ולנסות שוב.",
        HttpRequestException => "לא היה אפשר להתחבר לשירות הדוחות. כדאי לבדוק את החיבור לאינטרנט, ואם יש במחשב סינון או חומת אש, שהם לא חוסמים את AndroDos.",
        _ => "הדוח לא נשלח.",
    };
}
