using System.Globalization;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

public enum AppSortKey { Name, Installed, LastUsed, Size }

/// <summary>How the list of installed apps is ordered. The default value is the default order: by name, from the first
/// letter. In the manager's settings it is one word, "installed-descending"; anything else there is the default.</summary>
[JsonConverter(typeof(AppSortJson))]
public readonly record struct AppSort(AppSortKey Key, bool Descending = false)
{
    private const string Down = "-descending";

    /// <summary>What a key starts with: names from the first letter, the newest and the largest first.</summary>
    public static AppSort Of(AppSortKey key) => new(key, key != AppSortKey.Name);

    public static AppSort Parse(string? text)
    {
        var descending = text?.EndsWith(Down, StringComparison.Ordinal) == true;
        var word = descending ? text![..^Down.Length] : text;
        foreach (var key in Enum.GetValues<AppSortKey>())
            if (Word(key) == word) return new(key, descending);
        return default;
    }

    public override string ToString() => Word(Key) + (Descending ? Down : "");
    private static string Word(AppSortKey key) => key switch { AppSortKey.Installed => "installed", AppSortKey.LastUsed => "last-used", AppSortKey.Size => "size", _ => "name" };
}

/// <summary>The installed apps as cards with their actions (the default) or as icons with a name under each.</summary>
[JsonConverter(typeof(AppsLookJson))]
public enum AppsLook { Cards, Icons }

/// <summary>A value of the settings that is read leniently: a word it does not know, or something that is no word at all,
/// is the default, and the rest of the file is still read.</summary>
public abstract class LenientJson<T>(Func<string?, T> parse, Func<T, string?> write) : JsonConverter<T>
{
    public override bool HandleNull => true;
    public override T Read(ref Utf8JsonReader reader, Type type, JsonSerializerOptions options)
    {
        if (reader.TokenType == JsonTokenType.String)
        {
            try { return parse(reader.GetString()); }
            catch (InvalidOperationException) { return parse(null); } // not text that can be read
        }
        reader.Skip();
        return parse(null);
    }
    public override void Write(Utf8JsonWriter writer, T value, JsonSerializerOptions options) => writer.WriteStringValue(write(value));
}

public sealed class AppSortJson() : LenientJson<AppSort>(AppSort.Parse, x => x.ToString());
public sealed class AppsLookJson() : LenientJson<AppsLook>(x => x == "icons" ? AppsLook.Icons : AppsLook.Cards, x => x == AppsLook.Icons ? "icons" : "cards");
public sealed class LenientTimeJson() : LenientJson<DateTimeOffset?>(
    x => DateTimeOffset.TryParse(x, CultureInfo.InvariantCulture, DateTimeStyles.AssumeUniversal, out var time) ? time : null, x => x?.ToString("O", CultureInfo.InvariantCulture));

/// <summary>What an app is ordered by. LastUsed and Size are null when they are not known.</summary>
public readonly record struct AppFacts(string Id, string Name, bool Pinned, DateTimeOffset Installed, DateTimeOffset? LastUsed, long? Size);

public static class AppOrder
{
    /// <summary>Pinned apps first, ordered among themselves by the same rule. An app whose value is not known comes after
    /// those that have one, in both directions. Equal apps are ordered by name, then by ID, so the order never depends on
    /// the order in the catalog.</summary>
    public static List<T> Sort<T>(IEnumerable<T> apps, AppSort sort, Func<T, AppFacts> facts, CultureInfo? culture = null)
    {
        var names = StringComparer.Create(culture ?? CultureInfo.CurrentCulture, ignoreCase: true);
        int Known<TValue>(TValue? x, TValue? y) where TValue : struct, IComparable<TValue> =>
            x is null || y is null ? (x is null).CompareTo(y is null) : sort.Descending ? y.Value.CompareTo(x.Value) : x.Value.CompareTo(y.Value);
        int Compare(AppFacts x, AppFacts y)
        {
            var order = y.Pinned.CompareTo(x.Pinned);
            if (order == 0)
                order = sort.Key switch
                {
                    AppSortKey.Installed => Known<DateTimeOffset>(x.Installed, y.Installed),
                    AppSortKey.LastUsed => Known(x.LastUsed, y.LastUsed),
                    AppSortKey.Size => Known(x.Size, y.Size),
                    _ => sort.Descending ? names.Compare(y.Name, x.Name) : names.Compare(x.Name, y.Name)
                };
            if (order == 0) order = names.Compare(x.Name, y.Name);
            return order != 0 ? order : string.CompareOrdinal(x.Id, y.Id);
        }
        var all = apps.Select(app => (App: app, Facts: facts(app))).ToList();
        all.Sort((x, y) => Compare(x.Facts, y.Facts));
        return [.. all.Select(x => x.App)];
    }
}

/// <summary>The Hebrew words for the order of the apps.</summary>
public static class AppSortText
{
    public static string Key(AppSortKey key) => key switch
    {
        AppSortKey.Installed => Strings.SortInstalled,
        AppSortKey.LastUsed => Strings.SortUsed,
        AppSortKey.Size => Strings.SortSize,
        _ => Strings.SortName
    };

    public static string Direction(AppSort sort) => (sort.Key, sort.Descending) switch
    {
        (AppSortKey.Name, false) => Strings.SortNameUp,
        (AppSortKey.Name, true) => Strings.SortNameDown,
        (AppSortKey.Size, true) => Strings.SortSizeDown,
        (AppSortKey.Size, false) => Strings.SortSizeUp,
        (_, true) => Strings.SortDateDown,
        _ => Strings.SortDateUp
    };

    /// <summary>What a screen reader says when the order changes.</summary>
    public static string Changed(AppSort sort) => Strings.SortChanged(Key(sort.Key), Direction(sort));
}

public static partial class AppUse
{
    /// <summary>When each app was last opened, by the names of the launch logs (LibraryService.LaunchAsync names them
    /// {UTC time}-launch-{app ID}): for the time before the manager kept it. No file is opened.</summary>
    public static IReadOnlyDictionary<string, DateTimeOffset> FromLogs(AppPaths paths)
    {
        var last = new Dictionary<string, DateTimeOffset>(StringComparer.Ordinal);
        try
        {
            foreach (var file in Directory.EnumerateFiles(paths.Logs, "*-launch-*"))
                if (LaunchLog().Match(Path.GetFileName(file)) is { Success: true } match
                    && DateTimeOffset.TryParseExact(match.Groups[1].Value, "yyyyMMdd-HHmmss-fff", CultureInfo.InvariantCulture, DateTimeStyles.AssumeUniversal, out var time)
                    && (!last.TryGetValue(match.Groups[2].Value, out var known) || known < time))
                    last[match.Groups[2].Value] = time;
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { /* what was read so far */ }
        return last;
    }

    [GeneratedRegex(@"^(\d{8}-\d{6}-\d{3})-launch-([0-9a-f]{32})\.")]
    private static partial Regex LaunchLog();
}

public static class AppSizes
{
    /// <summary>What an app takes on the disk: its APK, its splits and its data folder. The engine gives the APKs a second
    /// name in the data folder, which takes nothing more (<see cref="Data"/>). Null when that is not known.
    /// Reads the whole data folder: never on the thread of the window.</summary>
    public static long? Total(AppPaths paths, ManagedApp app)
    {
        try { return (app.Splits ?? []).Prepend(app.Sha256).Distinct().Sum(x => new FileInfo(paths.Apk(x)).Length) + Data(paths.Data(app)); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { return null; }
    }

    /// <summary>The app's data folder without first\app, its /data/app: that holds the installed APKs, not data.</summary>
    public static long Data(string folder, int maxFiles = int.MaxValue) => Math.Max(0, Folder(folder, maxFiles) - Folder(Path.Combine(folder, "first", "app"), maxFiles));

    /// <summary>The files of a folder and everything under it; not what links in it lead to, nor what may not be read.</summary>
    public static long Folder(string path, int maxFiles = int.MaxValue)
    {
        if (string.IsNullOrWhiteSpace(path) || !Directory.Exists(path)) return 0;
        long total = 0;
        try
        {
            foreach (var file in new DirectoryInfo(path).EnumerateFiles("*", new EnumerationOptions { RecurseSubdirectories = true, IgnoreInaccessible = true, AttributesToSkip = FileAttributes.ReparsePoint }).Take(maxFiles))
            {
                try { total += file.Length; }
                catch (IOException) { /* deleted meanwhile */ }
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { /* what was counted so far */ }
        return total;
    }
}

public enum GridStep { Next, Previous, Down, Up, First, Last }

/// <summary>Where the arrows go in a grid of icons that is filled row by row.</summary>
public static class IconGrid
{
    /// <returns>The new place, or the same one when there is nowhere to go.</returns>
    public static int Move(int index, int count, int columns, GridStep step)
    {
        if (count <= 0) return -1;
        columns = Math.Max(1, columns);
        var next = step switch
        {
            GridStep.Next => index + 1,
            GridStep.Previous => index - 1,
            GridStep.Up => index - columns,
            // The last row may be shorter than the one above it: to its last icon.
            GridStep.Down => index / columns < (count - 1) / columns ? Math.Min(index + columns, count - 1) : index,
            GridStep.First => 0,
            _ => count - 1
        };
        return next < 0 || next >= count ? Math.Clamp(index, 0, count - 1) : next;
    }

    /// <summary>How many columns of at least <paramref name="cell"/> fit.</summary>
    public static int Columns(double width, double cell) => Math.Max(1, (int)(width / cell));
}
