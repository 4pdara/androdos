using System.Text;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>One open source component of AndroDos, with the numbers of its licence texts.</summary>
public sealed record NoticeComponent(string Id, string Name, string Licence, string Details, IReadOnlyList<string> TextIds);

/// <summary>
/// THIRD-PARTY-NOTICES.txt, which is installed beside the program: the components that AndroDos ships and
/// their licences. The file is generated and checked by scripts/third-party-notices.py, which defines its format.
/// </summary>
public sealed partial class OpenSourceNotices
{
    public const string FileName = "THIRD-PARTY-NOTICES.txt";

    public required IReadOnlyList<NoticeComponent> Components { get; init; }
    public required IReadOnlyDictionary<string, string> Texts { get; init; }

    public static OpenSourceNotices Load(string file) => Parse(File.ReadAllText(file, Encoding.UTF8));

    public static OpenSourceNotices Parse(string content)
    {
        content = content.Replace("\r\n", "\n");
        var headings = Heading().Matches(content);
        var components = new List<NoticeComponent>();
        var texts = new Dictionary<string, string>();
        for (var i = 0; i < headings.Count; i++)
        {
            var heading = headings[i];
            var start = heading.Index + heading.Length;
            var body = content[start..(i + 1 < headings.Count ? headings[i + 1].Index : content.Length)].Trim('\n');
            if (heading.Groups["text"].Success)
            {
                if (!texts.TryAdd(heading.Groups["text"].Value, body)) throw new InvalidDataException("A licence text is there twice.");
                continue;
            }
            var numbers = body.LastIndexOf("\nLicence texts:", StringComparison.Ordinal);
            var licence = LicenceLine().Match(body);
            if (numbers < 0 || !licence.Success) throw new InvalidDataException("A component has no licence.");
            components.Add(new(heading.Groups["id"].Value, heading.Groups["name"].Value, licence.Groups[1].Value, body,
                TextNumber().Matches(body, numbers).Select(x => x.Groups[1].Value).ToList()));
        }
        if (components.Count == 0 || components.SelectMany(x => x.TextIds).Any(x => !texts.ContainsKey(x)))
            throw new InvalidDataException("The list of licences is not complete.");
        return new() { Components = components, Texts = texts };
    }

    /// <summary>What there is to read about a component: its details, then its licence texts in full.</summary>
    public string Read(NoticeComponent component)
    {
        var all = new StringBuilder(component.Details);
        foreach (var id in component.TextIds) all.Append("\n\n").Append('-', 20).Append(' ').Append(id).Append(' ').Append('-', 20).Append("\n\n").Append(Texts[id]);
        return all.Append('\n').ToString();
    }

    [GeneratedRegex(@"^=== (?:COMPONENT (?<id>[^\n|]+) \| (?<name>[^\n|]+)|LICENCE TEXT (?<text>T\d+)) ===$", RegexOptions.Multiline)]
    private static partial Regex Heading();
    [GeneratedRegex(@"^Licence:\s+(.+) \(SPDX\)$", RegexOptions.Multiline)]
    private static partial Regex LicenceLine();
    [GeneratedRegex(@"^  (T\d+)  ", RegexOptions.Multiline)]
    private static partial Regex TextNumber();
}
