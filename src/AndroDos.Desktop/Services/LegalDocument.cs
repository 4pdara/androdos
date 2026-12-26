using System.Text.RegularExpressions;
using AndroDos.Core;

namespace AndroDos.Desktop.Services;

public enum LegalPartKind { Heading, Paragraph, Bullet }

/// <summary>One part of a legal text, as it is said.</summary>
public sealed record LegalPart(LegalPartKind Kind, string Text)
{
    /// <summary>The same with invisible marks for the screen. WPF turns brackets around English words in a Hebrew line the
    /// wrong way ("AA (WCAG 2.2 AA)", "(.zip)") and breaks a line inside "Ctrl+O".</summary>
    public string Shown
    {
        get
        {
            if (!Text.Any(c => c is >= '\u0590' and <= '\u05FF')) return Text;
            return Regex.Replace(UiLanguages.Directed(Text), @"\b(Ctrl|Alt)\+(?=\S)", "$1\u2060+\u2060");
        }
    }
}

/// <summary>A legal text (LegalTexts) taken apart for the screen: the line of its date, then headings, paragraphs and bullets.</summary>
public sealed record LegalDocument(string Updated, IReadOnlyList<LegalPart> Parts)
{
    public static LegalDocument Read(string body)
    {
        var lines = body.ReplaceLineEndings("\n").Split('\n').Select(x => x.Trim()).Where(x => x.Length > 0).ToArray();
        var parts = new List<LegalPart>();
        for (var i = 1; i < lines.Length; i++)
        {
            var line = lines[i];
            if (line[0] == '•') parts.Add(new(LegalPartKind.Bullet, line[1..].Trim()));
            // "3. Reports", or "What is accessible:" with bullets under it.
            else if (Regex.IsMatch(line, @"^\d+\. ")) parts.Add(new(LegalPartKind.Heading, line));
            else if (line[^1] == ':' && i + 1 < lines.Length && lines[i + 1][0] == '•') parts.Add(new(LegalPartKind.Heading, line[..^1].Trim()));
            else parts.Add(new(LegalPartKind.Paragraph, line));
        }
        return new(lines[0], parts);
    }
}
