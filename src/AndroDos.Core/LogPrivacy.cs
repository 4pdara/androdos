using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>
/// The logs of app runs: they stay full, because a fault is found with them, but not with what identifies a
/// person or opens an account. The engine never writes what is typed (only how many characters); an app may write
/// anything to its own log, which on a phone stays in memory and here is a file. So known kinds of details are
/// covered before a line reaches the disk, and the files go after two weeks or with their app.
/// </summary>
public static partial class LogPrivacy
{
    public const int Days = 14;
    private const string Hidden = "<hidden>";

    /// <summary>One line of a log without addresses, passwords, keys, phone and card numbers and positions.</summary>
    public static string Mask(string line)
    {
        // The engine's own lines have none, and are full of numbers that a fault is found with.
        if (line.Length < 6 || line.StartsWith("ANDRODOS_", StringComparison.Ordinal)) return line;
        if (line.Contains("ookie", StringComparison.OrdinalIgnoreCase)) line = Cookie().Replace(line, "$1" + Hidden);
        if (line.Contains("://", StringComparison.Ordinal)) line = Address().Replace(line, m => m.Groups[1].Value + m.Groups[2].Value + (m.Groups[3].Success ? "?" + Hidden : ""));
        line = Bearer().Replace(line, "$1 " + Hidden);
        line = WebToken().Replace(line, Hidden);
        line = Named().Replace(line, "$1" + Hidden);
        if (line.Contains('@')) line = Mail().Replace(line, "<email>");
        line = Card().Replace(line, m => IsCard(m.Value) ? "<number>" : m.Value);
        return Phone().Replace(line, "<phone>");
    }

    /// <summary>Whole lines of a text (a log of an earlier version, before it goes into a report).</summary>
    public static string MaskAll(string text) => string.Join('\n', text.Split('\n').Select(Mask));

    private static bool IsCard(string text)
    {
        int sum = 0, count = 0;
        for (var i = text.Length - 1; i >= 0; i--)
        {
            if (!char.IsAsciiDigit(text[i])) continue;
            var digit = text[i] - '0';
            if (count++ % 2 == 1 && (digit *= 2) > 9) digit -= 9;
            sum += digit;
        }
        return count is >= 14 and <= 19 && sum % 10 == 0;
    }

    [GeneratedRegex(@"((?:set-)?cookie[""']?\s*[:=]\s*).+", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex Cookie();
    [GeneratedRegex(@"(\b[a-z][a-z0-9+.-]{1,20}://)(?:[^\s/@""']{1,200}@)?([^\s?#""'<>]*)(\?[^\s""'<>]*)?", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex Address();
    [GeneratedRegex(@"\b(bearer|basic)\s+[a-z0-9._~+/=-]{8,}", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex Bearer();
    [GeneratedRegex(@"\beyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{4,}(?:\.[A-Za-z0-9_-]*)?", RegexOptions.CultureInvariant)]
    private static partial Regex WebToken();
    [GeneratedRegex(@"(?<![a-z])((?:[a-z]{0,16}[_-]?(?:password|passwd|passcode|secret|token|api[_-]?key)|pwd|pin(?:[_-]?code)?|otp|cvv|session[_-]?id|national[_-]?id|id[_-]?number|latitude|longitude|lat|lng|lon)[""']?\s*[:=]\s*)(?:""[^""]*""|'[^']*'|[^\s,;&""'{}\[\]()]+)", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex Named();
    [GeneratedRegex(@"(?<![\w.+-])[\w.+-]{1,64}@[\w-]{1,63}(?:\.[\w-]{1,63}){0,4}\.[a-z]{2,24}(?![\w])", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex Mail();
    [GeneratedRegex(@"(?<![\w.:/-])[2-6]\d{3}(?:[ -]?\d){10,15}(?![\w:/])", RegexOptions.CultureInvariant)]
    private static partial Regex Card();
    [GeneratedRegex(@"(?<![\w.:/+-])(?:\+\d(?:[ -]?\d){8,13}|0\d{1,2}-?\d{3}-?\d{4})(?![\w:/])", RegexOptions.CultureInvariant)]
    private static partial Regex Phone();

    /// <summary>Deletes the logs older than <see cref="Days"/>; returns how many. One still written to is left.</summary>
    public static int DeleteOld(AppPaths paths, DateTimeOffset now) =>
        Delete(paths, file => File.GetLastWriteTimeUtc(file) < now.UtcDateTime.AddDays(-Days));

    /// <summary>Deletes the logs of an app that was removed.</summary>
    public static int DeleteOf(AppPaths paths, string id) =>
        Delete(paths, file => Guid.TryParseExact(id, "N", out _) && Path.GetFileName(file).Contains("-" + id + ".", StringComparison.Ordinal));

    private static int Delete(AppPaths paths, Func<string, bool> chosen)
    {
        try
        {
            return Directory.EnumerateFiles(paths.Logs).Where(x => Own().IsMatch(Path.GetFileName(x)) && chosen(x)).ToList().Count(FileTree.Delete);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return 0; }
    }

    /// <summary>The names the program gives its logs (LibraryService): another file in the folder is not touched.</summary>
    [GeneratedRegex(@"^\d{8}-\d{6}-\d{3}-[a-z0-9-]+\.(?:stdout\.txt|stderr\.txt|exit\.json|json)$", RegexOptions.CultureInvariant)]
    private static partial Regex Own();
}
