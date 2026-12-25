using System.Text.RegularExpressions;

namespace AndroDos.Core;

public enum FailureKind { MissingFeature, Memory, Storage, AppError, NativeCrash, NativeAbort, NotStarted, ClosedItself, Unknown, StillRunning, NoScreen }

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
        FailureKind.MissingFeature => Strings.FailureMissingApi,
        FailureKind.Memory => Strings.FailureMemory,
        FailureKind.Storage => Strings.FailureDisk,
        FailureKind.AppError => Strings.FailureAppCode,
        FailureKind.NativeCrash => Component is null ? Strings.FailureNative : Strings.FailureNativeIn(Component),
        FailureKind.NativeAbort => Component is null ? Strings.FailureAbort : Strings.FailureAbortIn(Component),
        FailureKind.ClosedItself => Strings.FailureSelfClosed,
        FailureKind.NotStarted => Strings.FailureStart,
        FailureKind.StillRunning => Strings.FailureStillRunning,
        FailureKind.NoScreen => Strings.FailureNoScreen,
        _ => Strings.FailureUnknown,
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
            // The engine's own words (HostActivityLauncher): a part or an add-on that another app opens, such as an earbuds' module.
            if (cause.Contains("APK has no launcher Activity", StringComparison.Ordinal)) return new(FailureKind.NoScreen, "NO-SCREEN");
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
        // This start waited for the one before it, whose log tells more (ProblemReport adds it).
        if (child is null && text.Contains(LaunchOutcomes.StillRunningLine, StringComparison.Ordinal)) return new(FailureKind.StillRunning, "RUNNING");
        if (child is null && !text.Contains(LaunchOutcomes.FirstFrameLine, StringComparison.Ordinal)) return new(FailureKind.NotStarted, "START");
        return new(FailureKind.Unknown, "EXIT-" + (child ?? unchecked((uint)exitCode)));
    }
}

/// <summary>Why a report could not be sent, for the user.</summary>
public static class ReportSending
{
    public static string Explain(int status) => status switch
    {
        413 => Strings.RelayTooLarge,
        429 => Strings.RelayTooMany,
        >= 500 => Strings.RelayUnavailable,
        _ => Strings.RelayRefused,
    };

    public static string Explain(Exception error) => error switch
    {
        OperationCanceledException => Strings.RelayTimeout,
        HttpRequestException => Strings.RelayNoConnection,
        _ => Strings.RelayNotSent,
    };
}
