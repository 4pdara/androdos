using System.Globalization;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>The user's own mark for an app in the library ("עובד טוב", "עובד חלקית", "לא עובד").
/// Stored by name in the catalog (<see cref="ManagedApp.Mark"/>); a catalog without it loads as no mark.</summary>
[JsonConverter(typeof(JsonStringEnumConverter<AppMark>))]
public enum AppMark { Works, Partial, Broken }

/// <summary>A status the compatibility list can give (services/report-relay GET /v1/compat).</summary>
public enum CompatStatus { Works, Partial }

/// <summary>Where a list entry comes from: the CI app matrix or users' "works" reports.</summary>
public enum CompatSource { Ci, Reports }

/// <summary>One entry of the compatibility list. <paramref name="VersionMin"/> and
/// <paramref name="VersionMax"/> are both null for "any" version.</summary>
/// <param name="Signer">The signer certificate SHA-256 as <see cref="ApkIdentity.Signers"/> spells it
/// (lowercase hex; several signers sorted and joined by commas).</param>
public sealed record CompatEntry(string Package, long? VersionMin, long? VersionMax, string Signer,
    CompatStatus Status, CompatSource Source, string Updated)
{
    public bool AnyVersion => VersionMin is null;
    public bool Matches(ApkIdentity identity) =>
        string.Equals(Package, identity.Package, StringComparison.Ordinal) &&
        string.Equals(Signer, identity.Signers.ToLowerInvariant(), StringComparison.Ordinal) &&
        (AnyVersion || (identity.VersionCode >= VersionMin && identity.VersionCode <= VersionMax));
}

/// <summary>
/// The compatibility list the manager downloads (at most once a day) from the report relay:
/// <code>
/// {"schema": "androdos-compat/1", "updated": "2026-12-21", "entries": [
///   {"package": "org.example", "versionCode": {"min": 10, "max": 12} | "any",
///    "signerSha256": "64 hex[,64 hex...]", "status": "works" | "partial",
///    "source": "ci" | "reports", "updated": "2026-12-21"}]}
/// </code>
/// The relay checks the same rules before it stores a list (services/report-relay/src/index.js,
/// validateCompat); scripts/compat-from-matrix.py writes the CI part.
/// </summary>
public sealed record CompatList(string Updated, IReadOnlyList<CompatEntry> Entries)
{
    public const string Schema = "androdos-compat/1";
    public const int MaxEntries = 20000;
    public const int MaxBytes = 4 * 1024 * 1024;
    static readonly Regex PackageName = new(@"^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z][A-Za-z0-9_]*)+$", RegexOptions.CultureInvariant);
    static readonly Regex SignerList = new("^[0-9a-f]{64}(,[0-9a-f]{64}){0,9}$", RegexOptions.CultureInvariant);
    static readonly Regex Date = new(@"^\d{4}-\d{2}-\d{2}$", RegexOptions.CultureInvariant);

    public static CompatList Empty { get; } = new("", []);

    /// <summary>Parses and checks a list; throws <see cref="InvalidDataException"/> on anything unexpected
    /// (unknown fields included), so a damaged or foreign document never replaces a good cache.</summary>
    public static CompatList Parse(string json)
    {
        if (json.Length > MaxBytes) throw new InvalidDataException("The compatibility list is too large.");
        JsonDocument document;
        try { document = JsonDocument.Parse(json, new JsonDocumentOptions { MaxDepth = 8 }); }
        catch (JsonException e) { throw new InvalidDataException("The compatibility list is not JSON: " + e.Message, e); }
        using (document)
        {
            var root = document.RootElement;
            if (root.ValueKind != JsonValueKind.Object) throw new InvalidDataException("The compatibility list must be an object.");
            Only(root, "schema", "updated", "entries");
            if (Text(root, "schema") != Schema) throw new InvalidDataException("Unknown compatibility list schema.");
            var updated = DateText(root, "updated");
            if (!root.TryGetProperty("entries", out var items) || items.ValueKind != JsonValueKind.Array)
                throw new InvalidDataException("The compatibility list has no entries array.");
            if (items.GetArrayLength() > MaxEntries) throw new InvalidDataException("The compatibility list has too many entries.");
            var entries = new List<CompatEntry>();
            foreach (var item in items.EnumerateArray())
            {
                if (item.ValueKind != JsonValueKind.Object) throw new InvalidDataException("A compatibility entry must be an object.");
                Only(item, "package", "versionCode", "signerSha256", "status", "source", "updated");
                var package = Text(item, "package");
                if (package.Length > 200 || !PackageName.IsMatch(package)) throw new InvalidDataException("Invalid package name in the compatibility list.");
                var signer = Text(item, "signerSha256");
                if (!SignerList.IsMatch(signer)) throw new InvalidDataException("Invalid signer SHA-256 in the compatibility list.");
                long? min = null, max = null;
                if (!item.TryGetProperty("versionCode", out var version)) throw new InvalidDataException("A compatibility entry has no versionCode.");
                if (version.ValueKind == JsonValueKind.String)
                {
                    if (version.GetString() != "any") throw new InvalidDataException("versionCode must be \"any\" or {min, max}.");
                }
                else if (version.ValueKind == JsonValueKind.Object)
                {
                    Only(version, "min", "max");
                    min = Version(version, "min");
                    max = Version(version, "max");
                    if (min > max) throw new InvalidDataException("versionCode min is above max.");
                }
                else throw new InvalidDataException("versionCode must be \"any\" or {min, max}.");
                var status = Text(item, "status") switch
                {
                    "works" => CompatStatus.Works,
                    "partial" => CompatStatus.Partial,
                    _ => throw new InvalidDataException("Unknown status in the compatibility list.")
                };
                var source = Text(item, "source") switch
                {
                    "ci" => CompatSource.Ci,
                    "reports" => CompatSource.Reports,
                    _ => throw new InvalidDataException("Unknown source in the compatibility list.")
                };
                entries.Add(new(package, min, max, signer, status, source, DateText(item, "updated")));
            }
            return new(updated, entries);
        }
    }

    /// <summary>The entry for this APK: package and signer must match, and the version when the entry
    /// names one. An entry for the APK's version range wins over an "any version" entry; then the most
    /// recently updated; then CI over reports.</summary>
    public CompatEntry? Match(ApkIdentity identity) => Entries
        .Where(x => x.Matches(identity))
        .OrderBy(x => x.AnyVersion ? 1 : 0)
        .ThenByDescending(x => x.Updated, StringComparer.Ordinal)
        .ThenBy(x => x.Source == CompatSource.Ci ? 0 : 1)
        .FirstOrDefault();

    static void Only(JsonElement element, params string[] names)
    {
        foreach (var property in element.EnumerateObject())
            if (!names.Contains(property.Name)) throw new InvalidDataException("Unknown field in the compatibility list: " + property.Name);
    }
    static string Text(JsonElement element, string name) =>
        element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString()!
            : throw new InvalidDataException("The compatibility list has no " + name + ".");
    static string DateText(JsonElement element, string name)
    {
        var text = Text(element, name);
        if (!Date.IsMatch(text) || !DateOnly.TryParseExact(text, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out _))
            throw new InvalidDataException(name + " must be a date (YYYY-MM-DD).");
        return text;
    }
    static long Version(JsonElement element, string name) =>
        element.TryGetProperty(name, out var value) && value.ValueKind == JsonValueKind.Number && value.TryGetInt64(out var number) && number >= 0
            ? number : throw new InvalidDataException("versionCode " + name + " must be a whole number.");
}

/// <summary>What the library shows for an app, and why.</summary>
public enum CompatOrigin { None, User, List }

/// <param name="Mark">The status shown: the user's mark, or the list's status as a mark; null when neither.</param>
public sealed record EffectiveCompatibility(AppMark? Mark, CompatOrigin Origin, CompatEntry? Entry);

public static class Compatibility
{
    /// <summary>The user's own mark wins; otherwise a matching list entry; otherwise nothing ("לא נבדק עדיין").</summary>
    public static EffectiveCompatibility Resolve(ManagedApp app, CompatList? list)
    {
        if (app.Mark is { } mark) return new(mark, CompatOrigin.User, null);
        if (list?.Match(app.Identity) is { } entry)
            return new(entry.Status == CompatStatus.Works ? AppMark.Works : AppMark.Partial, CompatOrigin.List, entry);
        return new(null, CompatOrigin.None, null);
    }
}

/// <summary>
/// The downloaded compatibility list, kept under the profile (compat\compat.json) with the time of the
/// last download attempt (compat\state.json). A download is tried at most once a day; a network
/// failure or a list that does not check out is silent and keeps the cached list.
/// </summary>
public sealed class CompatCache(AppPaths paths)
{
    public static readonly TimeSpan Interval = TimeSpan.FromDays(1);
    public sealed record State(DateTimeOffset? LastAttemptUtc, DateTimeOffset? LastSuccessUtc);

    public string Folder => Path.Combine(paths.Root, "compat");
    public string ListFile => Path.Combine(Folder, "compat.json");
    public string StateFile => Path.Combine(Folder, "state.json");

    public State Current
    {
        get
        {
            try { return JsonFiles.Load(StateFile, new State(null, null)); }
            catch (Exception e) when (e is JsonException or InvalidDataException or IOException) { return new State(null, null); }
        }
    }

    /// <summary>The cached list, or null when there is none or it does not check out.</summary>
    public CompatList? Load()
    {
        try { return File.Exists(ListFile) ? CompatList.Parse(File.ReadAllText(ListFile)) : null; }
        catch (Exception e) when (e is InvalidDataException or IOException or UnauthorizedAccessException) { return null; }
    }

    /// <summary>Whether a download is due: never tried, a day or more since the last attempt, or the
    /// clock is before the last attempt (changed by hand).</summary>
    public bool Due(DateTimeOffset now) => Current.LastAttemptUtc is not { } last || now - last >= Interval || now < last;

    /// <summary>Downloads the list when due. Returns true when a new list was stored. Any failure of
    /// <paramref name="download"/> or of the list's checks keeps the cache and returns false.</summary>
    public async Task<bool> RefreshAsync(Func<CancellationToken, Task<string>> download, DateTimeOffset now,
        CancellationToken token = default)
    {
        if (!Due(now)) return false;
        var previous = Current;
        Directory.CreateDirectory(Folder);
        JsonFiles.Save(StateFile, previous with { LastAttemptUtc = now });
        string text;
        try
        {
            text = await download(token);
            CompatList.Parse(text);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { throw; }
        catch (Exception) { return false; }
        var temporary = ListFile + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllText(temporary, text);
            File.Move(temporary, ListFile, true);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
        JsonFiles.Save(StateFile, new State(now, now));
        return true;
    }

    /// <summary>Removes the cached list and its state (the user turned the download off).</summary>
    public void Clear()
    {
        foreach (var file in new[] { ListFile, StateFile })
            if (File.Exists(file)) File.Delete(file);
    }
}

/// <summary>
/// The short report of a mark: "עובד טוב", "עובד חלקית" or "לא עובד" (services/report-relay POST /v1/works).
/// Sent for every mark once the user agreed (<see cref="MarkReports"/>), or for one mark by a click. Exactly these
/// fields: no logs, no files, no user or machine identifiers. The dialog shows <see cref="ToJson"/> as it is sent.
/// </summary>
public sealed record WorksReport(string AppLabel, string AppPackage, string VersionCode, string VersionName,
    string SignerSha256, string Mark, string Windows, string ManagerVersion, string EngineVersion, string Failure = "")
{
    public static readonly IReadOnlyDictionary<string, int> Limits = new Dictionary<string, int>
    {
        ["appLabel"] = 120, ["appPackage"] = 200, ["versionCode"] = 19, ["versionName"] = 60, ["signerSha256"] = 649,
        ["mark"] = 10, ["windows"] = 60, ["managerVersion"] = 40, ["engineVersion"] = 60, ["failure"] = 120,
    };

    /// <param name="failure">How the app last failed here (<see cref="MarkReports.LastFailure"/>); left out of a report that the app works.</param>
    public static WorksReport Create(ManagedApp app, AppMark mark, string windows, string managerVersion, string engineVersion, string failure = "")
    {
        return new(
            Clip(app.DisplayName, "appLabel"),
            Clip(app.Identity.Package, "appPackage"),
            app.Identity.VersionCode.ToString(CultureInfo.InvariantCulture),
            Clip(app.Identity.VersionName ?? "", "versionName"),
            Clip(app.Identity.Signers.ToLowerInvariant(), "signerSha256"),
            mark switch { AppMark.Works => "works", AppMark.Partial => "partial", _ => "broken" },
            Clip(windows, "windows"),
            Clip(managerVersion, "managerVersion"),
            Clip(engineVersion, "engineVersion"),
            mark == AppMark.Works ? "" : Clip(new string(failure.Where(c => char.IsAsciiLetterOrDigit(c) || "_.+$ -".Contains(c)).ToArray()), "failure"));
    }

    /// <summary>The Windows version as the report names it, for example "Windows 10.0.26100".</summary>
    public static string WindowsBuild() => "Windows " + Environment.OSVersion.Version.ToString(3);

    public IReadOnlyList<KeyValuePair<string, string>> Fields() =>
    [
        new("appLabel", AppLabel), new("appPackage", AppPackage), new("versionCode", VersionCode),
        new("versionName", VersionName), new("signerSha256", SignerSha256), new("mark", Mark),
        new("windows", Windows), new("managerVersion", ManagerVersion), new("engineVersion", EngineVersion),
        .. Failure.Length == 0 ? Array.Empty<KeyValuePair<string, string>>() : [new("failure", Failure)],
    ];

    public string ToJson() => JsonSerializer.Serialize(Fields().ToDictionary(x => x.Key, x => x.Value),
        new JsonSerializerOptions { WriteIndented = true, Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping });

    static string Clip(string value, string field)
    {
        // Control characters are refused by the relay; they never belong in these fields.
        var clean = new string(value.Where(c => !char.IsControl(c)).ToArray()).Trim();
        var max = Limits[field];
        return clean.Length > max ? clean[..max] : clean;
    }
}

/// <summary>How a launch ended, from its exit code and the engine's run log (logs\{name}.stderr.txt):
/// the engine prints ANDRODOS_FIRST_FRAME when the app's window drew its first frame. NeedsGoogle: the app said that
/// Google's services are missing and closed itself before its window drew more than a few frames.</summary>
public enum LaunchOutcome { Ran, Crashed, NoWindow, NeedsGoogle, Unknown }

/// <summary>What went wrong in a run, in one or two lines from its run log, for the report the user is
/// offered after a crash: the app's Java exception (with its root cause) or the engine's crash line.</summary>
public static class CrashSummary
{
    const int MaxBytes = 2 * 1024 * 1024, MaxLine = 300;
    static readonly Regex Thrown = new(@"(?:Caused by: )?(?:[a-z_][\w$]*\.)+(?:[A-Z][\w$]*)?(?:Exception|Error|Throwable)\b(?::[^\r\n]*)?", RegexOptions.CultureInvariant);

    public static string? Read(AppPaths paths, string log) => Tail(paths, log) is { } text ? Find(text) : null;

    /// <summary>The end of the run log, where a failure is written; null when there is none.</summary>
    internal static string? Tail(AppPaths paths, string log)
    {
        try
        {
            using var stream = new FileStream(Path.Combine(paths.Logs, log + ".stderr.txt"), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            stream.Seek(Math.Max(0, stream.Length - MaxBytes), SeekOrigin.Begin);
            using var reader = new StreamReader(stream);
            return reader.ReadToEnd();
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return null; }
    }

    public static string? Find(string text)
    {
        var lines = text.Split('\n');
        // The main thread's exception, which ends the run, comes after the engine's own line; an exception of
        // another thread is only logged, unless the app then ends itself.
        var fatal = Array.FindLastIndex(lines, x => x.Contains("ANDRODOS_ACTIVITY_FAILURE_LINE", StringComparison.Ordinal));
        if (fatal < 0) fatal = Array.FindLastIndex(lines, x => x.Contains("FATAL EXCEPTION", StringComparison.Ordinal));
        if (fatal >= 0)
        {
            var thrown = lines.Skip(fatal).Take(400).Select(x => Thrown.Match(x)).Where(x => x.Success).Select(x => x.Value).ToList();
            var cause = thrown.LastOrDefault(x => x.StartsWith("Caused by: ", StringComparison.Ordinal));
            if (thrown.Count > 0) return cause is null ? Short(thrown[0]) : Short(thrown[0]) + "\n" + Short(cause);
        }
        var engine = lines.LastOrDefault(x => x.Contains("ANDRODOS_ENGINE_CRASH", StringComparison.Ordinal)
            || x.Contains("ANDRODOS_ART_CRASH", StringComparison.Ordinal) || x.Contains("ANDRODOS_ENGINE_FAULT", StringComparison.Ordinal)
            || x.Contains("ANDRODOS_APP_NATIVE_CRASH signal", StringComparison.Ordinal));
        return engine is null ? null : Short(engine[Math.Max(0, engine.IndexOf("ANDRODOS_", StringComparison.Ordinal))..]);
        static string Short(string line) => (line = line.Trim()).Length > MaxLine ? line[..MaxLine] + "…" : line;
    }
}

public static class LaunchOutcomes
{
    public const string FirstFrameLine = "ANDRODOS_FIRST_FRAME";
    /// <summary>A run that found the app running and opened its window (engine/src/sandbox.cpp, AppRun).</summary>
    public const string OpenedRunningLine = "ANDRODOS_APP_RUN=opened the running app";
    /// <summary>A start that gave up: the app was running, showed no window and did not end (the same place).</summary>
    public const string StillRunningLine = "The app is still running";

    /// <summary>A window that a user looked at drew more than this; an app that opened and closed itself at once did not.</summary>
    const int FewFrames = 3;
    // Google's own library, inside the app, writes the first two.
    static readonly string[] GoogleMissing = ["requires the Google Play Store, but it is missing", "GooglePlayServices not available due to error"];
    static readonly Regex FrameCounts = new(@"^ANDRODOS_FRAME_STATS software=(\d+) hwui=(\d+) .*\bproducer=(\d+)", RegexOptions.CultureInvariant);

    public static LaunchOutcome Read(AppPaths paths, string log, int exitCode)
    {
        if (exitCode != 0) return LaunchOutcome.Crashed;
        var stderr = Path.Combine(paths.Logs, log + ".stderr.txt");
        try
        {
            if (!File.Exists(stderr) || new FileInfo(stderr).Length == 0) return LaunchOutcome.Unknown;
            using var reader = new StreamReader(new FileStream(stderr, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete));
            bool drew = false, missing = false;
            while (reader.ReadLine() is { } line)
            {
                if (line.StartsWith(OpenedRunningLine, StringComparison.Ordinal)) return LaunchOutcome.Ran;
                drew |= line.Contains(FirstFrameLine, StringComparison.Ordinal);
                missing |= GoogleMissing.Any(x => line.Contains(x, StringComparison.Ordinal));
                if (missing && drew && FrameCounts.Match(line) is { Success: true } counts)
                    return counts.Groups.Values.Skip(1).Sum(x => long.TryParse(x.Value, out var n) ? n : FewFrames + 1) <= FewFrames ? LaunchOutcome.NeedsGoogle : LaunchOutcome.Ran;
            }
            return drew ? LaunchOutcome.Ran : LaunchOutcome.NoWindow;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { return LaunchOutcome.Unknown; }
    }
}
