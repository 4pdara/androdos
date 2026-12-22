using System.Text;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>
/// The part of a run log that helps to fix a fault, small enough to send: without the lines that repeat
/// with every drawn frame, with runs of like lines counted once, and, when it is still too long, its start,
/// the place of the crash and its end.
/// </summary>
public static class LogDigest
{
    static readonly string[] Noise =
    [
        "ANDRODOS_SURFACE_FRAME", "ANDRODOS_INPUT=", "ANDRODOS_GPU_HWUI_SWAP", "ANDRODOS_JIT_APP_METHOD",
        "ANDRODOS_FOCUS=", "in the future! Check that graphics HAL", "Failed to perform haptic feedback",
        "SetCloseOnExec is not supported on Windows", "realpath is unsupported", "ThreadCpuNanoTime() unimplemented",
        "Unable to set the name of current thread", "Surface's mNativeObject", "SensitiveContentProtectionService shouldn't be null",
    ];
    static readonly string[] Crash =
        ["FATAL EXCEPTION", "ANDRODOS_ENGINE_CRASH", "ANDRODOS_ART_CRASH", "ANDRODOS_ENGINE_FAULT", "ANDRODOS_APP_NATIVE_CRASH", "ANDRODOS_BIONIC_CALLER", "Fatal signal"];
    // "12-22 17:58:28.028   344   348 " before the level and tag.
    static readonly Regex Stamp = new(@"^\d\d-\d\d \d\d:\d\d:\d\d\.\d+\s+\d+\s+\d+\s", RegexOptions.CultureInvariant);
    static readonly Regex Number = new(@"0x[0-9a-fA-F]+|\d+", RegexOptions.CultureInvariant);

    static bool IsCrash(string line) => Crash.Any(x => line.Contains(x, StringComparison.Ordinal));
    /// <summary>Lines that are never counted together: two frames of a stack differ only in a number.</summary>
    static bool IsStack(string line) => line.Contains("\tat ", StringComparison.Ordinal) || line.TrimStart().StartsWith("at ", StringComparison.Ordinal)
        || line.Contains("Caused by:", StringComparison.Ordinal) || IsCrash(line);

    /// <param name="max">The most characters the result has (a little more, for the lines that say what was left out).</param>
    public static string Reduce(string text, int max)
    {
        var kept = new List<string>();
        string? previous = null;
        var repeated = 0;
        void Count()
        {
            if (repeated > 0) kept.Add($"[AndroDos: {repeated} more lines like this]");
            repeated = 0;
        }
        foreach (var raw in text.Split('\n'))
        {
            var line = raw.TrimEnd('\r', ' ', '\t');
            if (line.Length == 0 || Noise.Any(x => line.Contains(x, StringComparison.Ordinal))) continue;
            if (line.Length > 2000) line = line[..2000] + "…";
            var like = IsStack(line) ? null : Number.Replace(Stamp.Replace(line, ""), "#");
            if (like is not null && like == previous) { repeated++; continue; }
            Count();
            previous = like;
            kept.Add(line);
        }
        Count();
        if (kept.Sum(x => (long)x.Length + 1) <= max) return string.Join('\n', kept) + (kept.Count > 0 ? "\n" : "");

        var take = new bool[kept.Count];
        void Take(int from, int step, int budget)
        {
            for (var i = from; i >= 0 && i < kept.Count && (budget -= kept[i].Length + 1) >= 0; i += step) take[i] = true;
        }
        Take(0, 1, max / 4);
        Take(kept.Count - 1, -1, max / 4);
        var crash = kept.FindLastIndex(x => x.Contains("FATAL EXCEPTION", StringComparison.Ordinal));
        if (crash < 0) crash = kept.FindIndex(IsCrash);
        if (crash >= 0)
        {
            Take(crash - 1, -1, max / 8);
            Take(crash, 1, max * 3 / 8);
        }
        else Take(kept.Count - 1, -1, max * 3 / 4);
        var result = new StringBuilder();
        var omitted = 0;
        for (var i = 0; i <= kept.Count; i++)
        {
            if (i < kept.Count && !take[i]) { omitted++; continue; }
            if (omitted > 0) result.Append($"[AndroDos: {omitted} lines omitted]\n");
            omitted = 0;
            if (i < kept.Count) result.Append(kept[i]).Append('\n');
        }
        return result.ToString();
    }
}
