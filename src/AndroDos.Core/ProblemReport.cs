using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>
/// Builds a problem report for one application that the user can send to the
/// AndroDos developers when the app misbehaves or crashes. The user creates it
/// explicitly. It never contains the APK, the app's data directory, the Windows
/// user name, the machine name or personal paths (those are replaced by
/// placeholders). Logs are what the engine printed for each run (its JSON proof
/// on stdout, its run log on stderr) including what the app printed, so the user is
/// told to review the file before sending it.
/// </summary>
public static class ProblemReport
{
    public const int MaxLaunches = 5;
    /// <summary>The most of each log that goes into the report (LogDigest), so that it can always be sent.</summary>
    public const int MaxLogLength = 256 * 1024, MaxProofLength = 64 * 1024;
    private const int MaxReadBytes = 16 * 1024 * 1024;
    public const int MaxNoteLength = 4000;

    public sealed record LaunchRecord(string Name, DateTimeOffset StartedUtc, int? ExitCode, DateTimeOffset? ExitedUtc);

    public static string Create(AppPaths paths, ManagedApp app, string target, string? userNote = null)
    {
        target = Path.GetFullPath(target);
        if (!target.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The problem report must be saved as a .zip file.");
        var redactor = Redactor.ForCurrentUser(paths);
        var launches = Launches(paths, app).Take(MaxLaunches).ToList();
        // The logs of the last run, and of the last one that failed when that is another. A start that failed
        // because the app was still running says nothing itself: then also those of the run that was going on.
        var logged = launches.Take(1).Concat(launches.Where(x => x.ExitCode is not null and not 0).Take(1)).Distinct().ToList();
        if (logged.Any(x => x.ExitCode is int code and not 0 && LaunchFailure.Read(paths, x.Name, code).Kind == FailureKind.StillRunning))
            logged = logged.Concat(launches.SkipWhile(x => x != logged[^1]).Skip(1).Take(1)).Distinct().ToList();
        var installs = Directory.EnumerateFiles(paths.Logs, "*-install-" + app.Id + ".json")
            .Order(StringComparer.Ordinal).TakeLast(2).ToList();
        var note = (userNote ?? "").Trim();
        if (note.Length > MaxNoteLength) note = note[..MaxNoteLength];
        var info = app.Identity;
        var report = new
        {
            Kind = "AndroDos application problem report", FormatVersion = 1,
            Product = "AndroDos", ProductVersion = typeof(ProblemReport).Assembly.GetName().Version?.ToString() ?? "unknown",
            CreatedUtc = DateTimeOffset.UtcNow,
            OS = Environment.OSVersion.ToString(),
            Architecture = System.Runtime.InteropServices.RuntimeInformation.OSArchitecture.ToString(),
            Engine = app.Engine.ToString(),
            App = new
            {
                info.Package, info.VersionCode, info.VersionName, info.Abis, info.MinSdk, info.TargetSdk,
                SignatureScheme = info.Scheme, Signers = info.Signers, ApkSha256 = app.Sha256, app.ImportedAt,
                RequestsInternet = info.Internet
            },
            Launches = launches.Select(x => new
            {
                x.StartedUtc, x.ExitCode, x.ExitedUtc, Crashed = x.ExitCode is not null and not 0,
                Failure = x.ExitCode is int code and not 0 ? LaunchFailure.Read(paths, x.Name, code) : null
            }),
            UserNote = redactor.Apply(note),
            Privacy = "No APK, no app data, no Windows user or machine name, personal paths replaced by placeholders. App logs may contain what the app itself printed."
        };
        var temporary = target + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var zip = ZipFile.Open(temporary, ZipArchiveMode.Create))
            {
                Add(zip, "report.json", JsonSerializer.Serialize(report, JsonFiles.Options));
                foreach (var launch in logged)
                    foreach (var stream in new[] { "stdout", "stderr" })
                    {
                        var file = Path.Combine(paths.Logs, launch.Name + "." + stream + ".txt");
                        if (File.Exists(file)) Add(zip, $"logs/{launch.StartedUtc:yyyyMMdd-HHmmss-fff}.{stream}.txt", redactor.Apply(LogPrivacy.MaskAll(LogDigest.Reduce(Tail(file), stream == "stderr" ? MaxLogLength : MaxProofLength))));
                    }
                foreach (var file in installs)
                    Add(zip, "logs/" + Path.GetFileName(file).Replace(app.Id, "app"), redactor.Apply(LogDigest.Reduce(Tail(file), MaxProofLength)));
            }
            File.Move(temporary, target, true);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
        return target;
    }

    /// <summary>Most recent first. Launch logs are named yyyyMMdd-HHmmss-fff-launch-{id}, or -woken-{id} when
    /// a message started the app.</summary>
    public static IEnumerable<LaunchRecord> Launches(AppPaths paths, ManagedApp app)
    {
        string[] suffixes = ["-launch-" + app.Id, "-woken-" + app.Id];
        var names = suffixes.SelectMany(suffix => Directory.EnumerateFiles(paths.Logs, "*" + suffix + ".*")
            .Select(Path.GetFileName).OfType<string>()
            .Select(x => x[..(x.IndexOf(suffix, StringComparison.Ordinal) + suffix.Length)]))
            .Distinct().OrderDescending(StringComparer.Ordinal);
        foreach (var name in names)
        {
            if (!DateTimeOffset.TryParseExact(name[..^suffixes[name.EndsWith(suffixes[0], StringComparison.Ordinal) ? 0 : 1].Length], "yyyyMMdd-HHmmss-fff",
                    System.Globalization.CultureInfo.InvariantCulture,
                    System.Globalization.DateTimeStyles.AssumeUniversal, out var started)) continue;
            var exitFile = Path.Combine(paths.Logs, name + ".exit.json");
            LaunchExit? exit = null;
            try { if (File.Exists(exitFile)) exit = JsonFiles.Load<LaunchExit?>(exitFile, null); }
            catch (Exception e) when (e is JsonException or InvalidDataException) { }
            yield return new(name, started, exit?.ExitCode, exit?.ExitedUtc);
        }
    }

    public sealed record LaunchExit(int ExitCode, DateTimeOffset ExitedUtc);

    private static string Tail(string file)
    {
        using var stream = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
        var skipped = Math.Max(0, stream.Length - MaxReadBytes);
        stream.Seek(skipped, SeekOrigin.Begin);
        using var reader = new StreamReader(stream, Encoding.UTF8);
        var text = reader.ReadToEnd();
        return skipped > 0 ? $"[AndroDos: first {skipped} bytes omitted]\n" + text : text;
    }

    private static void Add(ZipArchive zip, string name, string text)
    {
        using var writer = new StreamWriter(zip.CreateEntry(name, CompressionLevel.Optimal).Open(), new UTF8Encoding(false));
        writer.Write(text);
    }
}

/// <summary>Replaces personal values in report text with placeholders.</summary>
public sealed class Redactor
{
    private readonly List<(string Value, string Placeholder, bool Word)> replacements = [];

    /// <param name="word">Match only as a whole word (user and machine names), so "dan" does not change "Dangerous".</param>
    public Redactor Add(string? value, string placeholder, bool word = false, int minimumLength = 2)
    {
        if (string.IsNullOrWhiteSpace(value) || value.Length < minimumLength) return this;
        replacements.Add((value, placeholder, word));
        // Escaped (JSON) and forward-slash spellings of Windows paths, and the WSL /mnt/<drive>/ form.
        if (value.Contains('\\'))
        {
            replacements.Add((value.Replace("\\", "\\\\"), placeholder, false));
            replacements.Add((value.Replace('\\', '/'), placeholder, false));
            if (value.Length > 2 && char.IsAsciiLetter(value[0]) && value[1] == ':')
                replacements.Add(("/mnt/" + char.ToLowerInvariant(value[0]) + value[2..].Replace('\\', '/'), placeholder, false));
        }
        return this;
    }

    public static Redactor ForCurrentUser(AppPaths paths) => new Redactor()
        .Add(paths.Root, "<AndroDos>")
        .Add(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "<UserProfile>")
        .Add(Environment.UserName, "<user>", word: true)
        .Add(Environment.MachineName, "<machine>", word: true);

    public string Apply(string text)
    {
        // Longest first, so a path is replaced before the user name inside it.
        foreach (var (value, placeholder, word) in replacements.OrderByDescending(x => x.Value.Length))
        {
            var pattern = word ? @"(?<![\p{L}\p{N}_])" + Regex.Escape(value) + @"(?![\p{L}\p{N}_])" : Regex.Escape(value);
            text = Regex.Replace(text, pattern, placeholder.Replace("$", "$$"), RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        }
        return text;
    }
}
