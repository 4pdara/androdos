namespace AndroDos.Core;

/// <summary>What the relay did with one mark. Refused: this report did not check out, so the others go on without it.</summary>
public enum MarkPost { Sent, Refused, TooMany, Failed }

/// <param name="Sent">The apps whose marks were sent now.</param>
/// <param name="Waiting">How many marks are still to be sent.</param>
/// <param name="TooMany">The relay asked to wait a minute.</param>
public sealed record MarkPass(IReadOnlyList<ManagedApp> Sent, int Waiting, bool TooMany);

/// <summary>
/// Sends the user's marks ("עובד טוב", "עובד חלקית", "לא עובד") to the AndroDos team, once the user agreed to it
/// (the manager's SendMarks setting). There is no queue: what is to be sent is every mark in the library that was not
/// sent yet (compat\marks-sent.json), so a mark made without a connection goes later, a changed mark replaces the one
/// before it, and nothing is sent twice.
/// </summary>
public sealed class MarkReports(AppPaths paths)
{
    public sealed record SentMark(AppMark Mark, long VersionCode, DateTimeOffset? MarkedAt);

    readonly SemaphoreSlim gate = new(1, 1);

    public string SentFile => Path.Combine(paths.Root, "compat", "marks-sent.json");

    Dictionary<string, SentMark> LoadSent()
    {
        try { return JsonFiles.Load(SentFile, new Dictionary<string, SentMark>()); }
        catch (Exception e) when (e is System.Text.Json.JsonException or InvalidDataException) { return []; }
    }

    /// <summary>The marks to send, the oldest first. A mark from before the app's last update is left out: it was about another version.</summary>
    public IReadOnlyList<ManagedApp> Pending(IEnumerable<ManagedApp> apps)
    {
        var sent = LoadSent();
        return apps.Where(x => x.Mark is not null && !(x.MarkedAt < x.ImportedAt) && !Done(sent.GetValueOrDefault(x.Id), x))
            .OrderBy(x => x.MarkedAt).ToList();
    }

    public bool IsSent(ManagedApp app) => app.Mark is not null && Done(LoadSent().GetValueOrDefault(app.Id), app);

    static bool Done(SentMark? sent, ManagedApp app) => sent is not null &&
        (sent.MarkedAt == app.MarkedAt || (sent.Mark == app.Mark && sent.VersionCode == app.Identity.VersionCode));

    /// <summary>Remembers that the app's mark was sent, and forgets apps that are not in the library any more.</summary>
    public void Remember(ManagedApp app, IEnumerable<ManagedApp> library)
    {
        var sent = LoadSent();
        var ids = library.Select(x => x.Id).ToHashSet(StringComparer.Ordinal);
        foreach (var id in sent.Keys.Where(x => !ids.Contains(x)).ToList()) sent.Remove(id);
        sent[app.Id] = new(app.Mark!.Value, app.Identity.VersionCode, app.MarkedAt);
        Directory.CreateDirectory(Path.GetDirectoryName(SentFile)!);
        JsonFiles.Save(SentFile, sent);
    }

    /// <summary>Sends every mark that waits, one after the other, and stops when there is no answer or the relay asks to wait.</summary>
    /// <param name="library">Read again before each mark: the user may have changed or removed it meanwhile.</param>
    /// <param name="allowed">Asked before each mark: the user may have turned the sending off.</param>
    public async Task<MarkPass> SendAsync(Func<IReadOnlyList<ManagedApp>> library, Func<bool> allowed,
        Func<ManagedApp, WorksReport> report, Func<string, CancellationToken, Task<MarkPost>> post, CancellationToken token = default)
    {
        await gate.WaitAsync(token);
        try
        {
            var done = new List<ManagedApp>();
            var refused = new HashSet<string>(StringComparer.Ordinal);
            while (allowed() && Pending(library()).FirstOrDefault(x => !refused.Contains(x.Id)) is { } app)
            {
                var result = await post(report(app).ToJson(), token);
                if (result == MarkPost.Refused) { refused.Add(app.Id); continue; }
                if (result != MarkPost.Sent) return new(done, Pending(library()).Count, result == MarkPost.TooMany);
                Remember(app, library());
                done.Add(app);
            }
            return new(done, refused.Count, false);
        }
        finally { gate.Release(); }
    }

    /// <summary>How the app last failed on this computer since it was installed or updated, for example
    /// "NATIVE-C0000005 libgame.so"; empty when it did not. Only this code, never a line of a log.</summary>
    public static string LastFailure(AppPaths paths, ManagedApp app)
    {
        try
        {
            foreach (var launch in ProblemReport.Launches(paths, app).Take(20))
            {
                if (launch.StartedUtc < app.ImportedAt) break;
                if (launch.ExitCode is not { } code) continue;
                var outcome = LaunchOutcomes.Read(paths, launch.Name, code);
                if (outcome == LaunchOutcome.NoWindow) return "NO-WINDOW";
                if (outcome != LaunchOutcome.Crashed) continue;
                var failure = LaunchFailure.Read(paths, launch.Name, code);
                return failure.Component is null ? failure.Code : failure.Code + " " + failure.Component;
            }
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        return "";
    }
}
