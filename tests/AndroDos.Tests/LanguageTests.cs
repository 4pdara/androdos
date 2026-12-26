using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using AndroDos.Core;

/// <summary>Hebrew, English and French: every text in all three, with the same values in it, and no text of one language
/// left in the code or the XAML. That a text of <see cref="Strings"/> has three languages is checked by the compiler.</summary>
static class LanguageTests
{
    private const BindingFlags Everything = BindingFlags.Public | BindingFlags.Static | BindingFlags.DeclaredOnly;
    private static readonly UiLanguage[] Languages = [UiLanguage.Hebrew, UiLanguage.English, UiLanguage.French];

    // Names and words that are the same in every language, as they stand in XAML.
    private static readonly HashSet<string> SameEverywhere = ["AndroDos", "AppContainer", "A", "F-Droid", "• F-Droid", "English", "Français",
        "THIRD-PARTY-NOTICES.txt", "&lt;user&gt;, &lt;machine&gt;, &lt;UserProfile&gt;, &lt;AndroDos&gt;"];

    public static void Add(Action<string, Func<Task>> test)
    {
        void Check(string name, Action run) => test("languages: " + name, () =>
        {
            try { run(); }
            finally { UiLanguages.Use(UiLanguage.Hebrew); }
            return Task.CompletedTask;
        });

        Check("every text exists in Hebrew, English and French, and each is in its own language", TextsAreInTheirLanguage);
        Check("a text with values shows the same values in every language", ValuesAreTheSame);
        Check("XAML names only texts that exist, and every text is used", NamesExist);
        Check("no text is left in one language in the code or the XAML", NothingIsLeft);
        Check("each legal document has its translations, paragraph by paragraph, which say that the Hebrew text binds", LegalTranslations);
        Check("Setup has every text in every language, and calls things as AndroDos does", SetupTexts);
        Check("until the user chooses, Windows decides; a saved choice stays", ChoiceOfLanguage);
        Check("sizes, percents, dates and counts as each language writes them", Formats);
    }

    private static void Assert(bool condition, string message) { if (!condition) throw new Exception(message); }
    private static void None(List<string> wrong) => Assert(wrong.Count == 0, wrong.Count + " wrong:\n  " + string.Join("\n  ", wrong.Take(40)));

    private static bool IsHebrew(char x) => x is >= '\u0590' and <= '\u05ff';
    private static bool IsLatin(char x) => x is >= 'a' and <= 'z' or >= 'A' and <= 'Z' or >= '\u00c0' and <= '\u017f';

    private static IEnumerable<PropertyInfo> Texts => typeof(Strings).GetProperties(Everything).Where(x => x.PropertyType == typeof(string));
    private static IEnumerable<MethodInfo> TextsWithValues => typeof(Strings).GetMethods(Everything).Where(x => x.ReturnType == typeof(string) && !x.IsSpecialName);

    private static T In<T>(UiLanguage language, Func<T> text) { UiLanguages.Use(language); return text(); }

    private static void TextsAreInTheirLanguage()
    {
        var wrong = new List<string>();
        void Look(string name, string[] said)
        {
            string he = said[0], en = said[1], fr = said[2];
            var own = name.StartsWith("Language", StringComparison.Ordinal);  // "עברית" is the word for Hebrew in every language
            if (said.Any(string.IsNullOrWhiteSpace)) wrong.Add(name + ": empty");
            if (!own && en.Any(IsHebrew)) wrong.Add(name + ": Hebrew in English: " + en);
            if (!own && fr.Any(IsHebrew)) wrong.Add(name + ": Hebrew in French: " + fr);
            if (!he.Any(IsHebrew) && he.Any(IsLatin) && he != en) wrong.Add(name + ": no Hebrew in: " + he);
            if (he.Any(IsHebrew) && !own && !en.Any(IsLatin)) wrong.Add(name + ": no English in: " + en);
            if (en != fr && en.Split(' ').Length > 4 && Similar(en, fr)) wrong.Add(name + ": French as the English: " + fr);
            foreach (var (code, text) in new[] { ("en", en), ("fr", fr) })
            {
                if (Regex.IsMatch(text, @"(?<!^)(?<!\n)[ \u00a0]{2,}\S")) wrong.Add($"{name} ({code}): two spaces: {text}");
                if (text.Contains('\'') && !text.Contains("\\'")) wrong.Add($"{name} ({code}): a straight apostrophe: {text}");
                // A Hebrew prefix is written together with the word that follows it ("ל־" before a name): the others need a space.
                if (Edge(text, true) != Edge(he, true) || Edge(text, false) != (he[^1] is '\u05be' ? " " : Edge(he, false))) wrong.Add($"{name} ({code}): other spaces or lines at the ends than in Hebrew");
            }
            if (!name.EndsWith("Filter", StringComparison.Ordinal) && Regex.IsMatch(fr, @"[a-z\u00c0-\u017f»)]([;?!]|:(?![/\\]))(?!\w)")) wrong.Add(name + ": French without a space before the sign: " + fr);
        }
        foreach (var text in Texts) Look(text.Name, [.. Languages.Select(x => In(x, () => (string)text.GetValue(null)!))]);
        foreach (var text in TextsWithValues) Look(text.Name, [.. Languages.Select(x => In(x, () => Say(text, 5)))]);
        foreach (var kind in SiteBlocking.Kinds)
        {
            Look("SiteKind-" + kind, [.. Languages.Select(x => In(x, () => Strings.SiteKind(kind)))]);
            Look("SiteKindText-" + kind, [.. Languages.Select(x => In(x, () => Strings.SiteKindText(kind)))]);
            if (Languages.Any(x => In(x, () => Strings.SiteKindText(kind).Contains("Cloudflare", StringComparison.Ordinal)) != SiteBlocking.AsksService(kind))) wrong.Add($"{kind}: the text beside the switch must say whether Cloudflare is asked");
        }
        None(wrong);
    }

    private static bool Similar(string a, string b) => a.Split(' ').Intersect(b.Split(' ')).Count() > a.Split(' ').Length * 0.8;
    private static string Edge(string text, bool start) => start ? text[..^text.TrimStart().Length] : text[text.TrimEnd().Length..].Replace('\u00a0', ' ');

    /// <summary>The text with a value that can be found again in place of each argument.</summary>
    private static string Say(MethodInfo text, int count) => (string)text.Invoke(null, [.. text.GetParameters().Select((x, i) => Value(x, i, count))])!;

    private static object? Value(ParameterInfo parameter, int index, int count)
    {
        var type = Nullable.GetUnderlyingType(parameter.ParameterType) ?? parameter.ParameterType;
        return type == typeof(int) ? count
            : type == typeof(long) ? 5_000_000L * (index + 1)
            : type == typeof(double) ? 0.5
            : type == typeof(bool) ? true
            : type == typeof(DateOnly) ? new DateOnly(2026, 12, 23)
            : type == typeof(DateTimeOffset) ? new DateTimeOffset(2026, 12, 23, 12, 0, 0, TimeSpan.Zero)
            : type.IsEnum ? Enum.GetValues(type).GetValue(0)
            : "\u2039" + index + "\u203a";
    }

    private static void ValuesAreTheSame()
    {
        var wrong = new List<string>();
        foreach (var text in TextsWithValues)
            foreach (var count in new[] { 0, 1, 2, 5, 21, 1234 })
            {
                var said = Languages.Select(x => In(x, () => Say(text, count))).ToArray();
                string Values(string x) => string.Join(" ", Regex.Matches(x, "\u2039\\d\u203a").Select(y => y.Value).Distinct().Order());
                if (said.Select(Values).Distinct().Count() > 1) wrong.Add($"{text.Name}: other values: {string.Join(" | ", said)}");
                // One and two of something may be words; more is a number everywhere or nowhere.
                if (count > 2 && said.Select(x => Regex.IsMatch(x, count == 1234 ? "1[,.\u00a0]?234" : $@"(?<!\d){count}(?!\d)")).Distinct().Count() > 1)
                    wrong.Add($"{text.Name}: the number {count} is not in every language: {string.Join(" | ", said)}");
            }
        None(wrong);
    }

    private static void NamesExist()
    {
        var known = Texts.Select(x => x.Name).ToHashSet();
        var used = new HashSet<string>();
        var wrong = new List<string>();
        foreach (var file in Sources("*.xaml"))
            foreach (Match name in Regex.Matches(File.ReadAllText(file), @"\{\w+:Text\s+([^}\s]*)\s*\}"))
            {
                used.Add(name.Groups[1].Value);
                if (!known.Contains(name.Groups[1].Value)) wrong.Add($"{Path.GetFileName(file)}: no text {name.Groups[1].Value}");
            }
        foreach (var file in Sources("*.cs"))
            foreach (Match name in Regex.Matches(File.ReadAllText(file), @"\bStrings\.(\w+)|nameof\(\w+\.(\w+)\)")) used.Add(name.Groups[1].Value);
        // Strings calls some of its own texts.
        var own = string.Join("\n", TextFiles().Select(File.ReadAllText));
        foreach (var name in known.Concat(TextsWithValues.Select(x => x.Name)).Distinct())
            if (!used.Contains(name) && Regex.Matches(own, $@"\b{name}\b").Count < 2) wrong.Add("nothing shows the text " + name);
        None(wrong);
    }

    private static void NothingIsLeft()
    {
        var wrong = new List<string>();
        foreach (var file in Sources("*.cs"))
        {
            var name = Path.GetFileName(file);
            if (name == "LegalTexts.cs") continue;  // the Hebrew documents themselves: LegalTranslations
            var code = File.ReadAllText(file);
            foreach (var (line, text) in WithoutComments(code))
                if (text.Any(IsHebrew) || Regex.IsMatch(text, @"""[^""]*\\u05[d-eD-E]")) wrong.Add($"{name}:{line}: {text.Trim()}");
        }
        foreach (var file in Sources("*.xaml"))
        {
            var name = Path.GetFileName(file);
            var xaml = Regex.Replace(File.ReadAllText(file), "<!--.*?-->", x => new string('\n', x.Value.Count(y => y == '\n')), RegexOptions.Singleline);
            var number = 0;
            foreach (var line in xaml.Split('\n'))
            {
                number++;
                if (line.Any(IsHebrew)) wrong.Add($"{name}:{number}: {line.Trim()}");
                foreach (Match shown in Regex.Matches(line, @"(?<![\w.])(Text|Content|Header|ToolTip|Title|Placeholder|AutomationProperties\.(?:Name|HelpText)|\w+:\w+\.Placeholder|CustomText)=""([^""{][^""]*)"""))
                    if (shown.Groups[2].Value.Count(IsLatin) > 0 && !SameEverywhere.Contains(shown.Groups[2].Value.Trim())) wrong.Add($"{name}:{number}: {shown.Value}");
                if (Regex.Match(line, @">([^<>{}]*[A-Za-z]{2}[^<>{}]*)</(?!sys:|s:|x:|FontFamily|Color|Geometry|PathGeometry|StreamGeometry)") is { Success: true } inner && !SameEverywhere.Contains(inner.Groups[1].Value.Trim()))
                    wrong.Add($"{name}:{number}: {inner.Value}");
            }
        }
        None(wrong);
    }

    private static void LegalTranslations()
    {
        var wrong = new List<string>();
        // The Hebrew text writes 21.12.2026, the others 21 December 2026.
        static string Facts(string line) => string.Join(" ", Regex.Matches(Regex.Replace(line, @"[.\-]12[.\-](?=2026)", " "), @"\d+|<\w+>|%\w+%|`\w+`").Select(x => x.Value).Order());
        void Compare(string name, string[] he, string[] other, string code, Func<string, string> screen)
        {
            if (he.Length != other.Length) { wrong.Add($"{name} ({code}): {other.Length} lines, {he.Length} in Hebrew"); return; }
            for (var i = 0; i < he.Length; i++)
            {
                static string Kind(string x) => Regex.Match(x, @"^(#+ |- |• |\d+\.)?").Value;
                if (Kind(he[i]) != Kind(other[i]) || he[i].Trim().Length == 0 != (other[i].Trim().Length == 0)) wrong.Add($"{name} ({code}) line {i}: not the same kind of line: {other[i]}");
                if (Facts(he[i]) != Facts(other[i])) wrong.Add($"{name} ({code}) line {i}: other numbers: {Facts(he[i])} / {Facts(other[i])}: {other[i]}");
                if (other[i].Any(IsHebrew)) wrong.Add($"{name} ({code}) line {i}: Hebrew: {other[i]}");
                // A button or a screen is called by the name it has in that language.
                foreach (Match called in Regex.Matches(he[i], "\"([^\"]+)\""))
                    if (screen(called.Groups[1].Value) is { Length: > 0 } own && !other[i].Replace('\u00a0', ' ').Contains(own, StringComparison.Ordinal))
                        wrong.Add($"{name} ({code}) line {i}: \"{called.Groups[1].Value}\" is \"{own}\" on the screen: {other[i]}");
            }
        }
        // A mark is said of one app; on a filter the same Hebrew word is about many (French: "Ne fonctionnent pas").
        var names = Texts.OrderBy(x => x.Name.StartsWith("Filter", StringComparison.Ordinal)).Select(x => Languages.Select(y => In(y, () => (string)x.GetValue(null)!)).ToArray()).Where(x => x[0].Length < 40).DistinctBy(x => x[0]).ToDictionary(x => x[0], x => x);
        // The report "עובד" is a kind of report there, not the word on a filter.
        Func<string, string> Screen(int language) => he => he != "עובד" && names.TryGetValue(he, out var said) ? said[language].Replace('\u00a0', ' ') : "";

        foreach (var (name, body) in new (string, Func<string>)[]
        {
            ("accessibility", () => AndroDos.Desktop.Services.LegalTexts.AccessibilityBody),
            ("privacy", () => AndroDos.Desktop.Services.LegalTexts.PrivacyBody),
            ("terms", () => AndroDos.Desktop.Services.LegalTexts.TermsOf(beta: true)),
            ("terms of a final version", () => AndroDos.Desktop.Services.LegalTexts.TermsOf(beta: false))
        })
        {
            var said = Languages.Select(x => In(x, body).Split('\n')).ToArray();
            Compare(name, said[0], said[1], "en", Screen(1));
            Compare(name, said[0], said[2], "fr", Screen(2));
            // The window: a date under the title, headings, and the rights only in its footer. Nothing is lost on the way.
            foreach (var text in Languages.Select(x => In(x, body)))
            {
                var read = AndroDos.Desktop.Services.LegalDocument.Read(text);
                static string Letters(string x) => string.Concat(x.Where(char.IsLetterOrDigit));
                if (!read.Updated.Contains("2026", StringComparison.Ordinal) || read.Updated.Length > 130 || text.Contains('©')) wrong.Add($"{name}: first line {read.Updated}");
                if (read.Parts.Count(x => x.Kind == AndroDos.Desktop.Services.LegalPartKind.Heading) != name switch { "privacy" => 14, "accessibility" => 3, _ => 4 }) wrong.Add($"{name}: headings");
                if (Letters(read.Updated + string.Concat(read.Parts.Select(x => x.Text))) != Letters(text)) wrong.Add($"{name}: the window leaves something out");
                if (read.Parts.Any(x => Letters(x.Shown) != Letters(x.Text))) wrong.Add($"{name}: the marks change the text");
                if (name.EndsWith("final version", StringComparison.Ordinal) && Regex.IsMatch(text, "בטא|\\bbeta|bêta", RegexOptions.IgnoreCase)) wrong.Add($"{name}: speaks of a beta");
                if (Regex.IsMatch(text, "עורך דין|lawyer|avocat")) wrong.Add($"{name}: says who approved it");
            }
        }
        foreach (var name in new[] { "ACCESSIBILITY-STATEMENT", "PRIVACY-POLICY", "EULA" })
        {
            string[] Read(string code) => File.ReadAllText(Path.Combine(Repository, "docs", "legal", $"{name}.{code}.md")).ReplaceLineEndings("\n").Split('\n');
            foreach (var (code, language, translation) in new[] { ("en", 1, "This is a translation. The binding text is the Hebrew one"), ("fr", 2, "Ceci est une traduction. Seul le texte en hébreu fait foi") })
            {
                var read = Read(code);
                if (!read[2].Contains(translation, StringComparison.Ordinal)) wrong.Add($"{name} ({code}): does not say that it is a translation");
                Compare(name, Read("he"), [.. read[..2], .. read[4..]], code, Screen(language));
            }
        }
        var banner = Languages.Select(x => In(x, () => AndroDos.Desktop.Services.LegalTexts.TranslationNotice)).ToArray();
        if (banner[0].Length > 0) wrong.Add("the Hebrew text binds and is no translation");
        if (!banner[1].StartsWith("This is a translation. The binding text is the Hebrew one", StringComparison.Ordinal) || !banner[2].StartsWith("Ceci est une traduction. Seul le texte en hébreu", StringComparison.Ordinal))
            wrong.Add("the program does not say that the texts are translations");
        None(wrong);
    }

    private static void SetupTexts()
    {
        var wrong = new List<string>();
        foreach (var file in new[] { "androdos.iss", "androdos-engine.iss" })
        {
            var script = File.ReadAllText(Path.Combine(Repository, "packaging", file)).ReplaceLineEndings("\n");
            var languages = Regex.Matches(script, @"^Name: ""(\w+)""; MessagesFile:", RegexOptions.Multiline).Select(x => x.Groups[1].Value).ToArray();
            // The first is the one for a Windows in another language.
            if (!languages.SequenceEqual(["en", "he", "fr"])) wrong.Add(file + ": the languages are " + string.Join(", ", languages));
            var said = new Dictionary<string, string>();
            foreach (Match text in Regex.Matches(script, @"^(?:(en|he|fr)\.(\w+)|(\w+)_(en|he|fr))=(.*)$", RegexOptions.Multiline))
                said[(text.Groups[2].Value + text.Groups[3].Value) + "." + text.Groups[1].Value + text.Groups[4].Value] = text.Groups[5].Value;
            foreach (var name in said.Keys.Select(x => x[..x.IndexOf('.')]).Distinct())
            {
                string Of(string code) => said.GetValueOrDefault(name + "." + code, "");
                if (new[] { "he", "en", "fr" }.Any(x => Of(x).Length == 0)) { wrong.Add($"{file}: {name} is not in every language"); continue; }
                if (!Of("he").Any(IsHebrew) || Of("en").Any(IsHebrew) || Of("fr").Any(IsHebrew) || Of("en") == Of("fr")) wrong.Add($"{file}: {name} is not in its own language");
                if (new[] { "he", "en", "fr" }.Select(x => string.Join(" ", Regex.Matches(Of(x), "%[0-9n]").Select(y => y.Value).Order())).Distinct().Count() > 1) wrong.Add($"{file}: {name} has other values");
            }
            // What is not a text for the user: the owner's rights in the file's properties, and comments.
            var number = 0;
            foreach (var line in script.Split('\n'))
            {
                number++;
                if (line.Any(IsHebrew) && !Regex.IsMatch(line, @"^(he\.\w+|\w+_he)=|^AppCopyright=|^\s*(;|//)")) wrong.Add($"{file}:{number}: {line.Trim()}");
            }
            foreach (Match asked in Regex.Matches(script, @"CustomMessage\('(\w+)'\)|\{cm:(\w+)\}|InAndroDosLanguage\|(\w+)"))
                if (!said.ContainsKey(asked.Groups[1].Value + asked.Groups[2].Value + asked.Groups[3].Value + ".he")) wrong.Add($"{file}: no text for {asked.Value}");
            if (file != "androdos.iss") continue;
            foreach (var language in Languages)
            {
                var code = UiLanguages.Code(language);
                if (said.GetValueOrDefault("FileMenu." + code) != In(language, () => Strings.OpenInAndroDos)) wrong.Add($"the file menu ({code}) is another one than in AndroDos");
                if (said.GetValueOrDefault("FileKind." + code) != In(language, () => Strings.AppFileKind)) wrong.Add($"the kind of file ({code}) is another one than in AndroDos");
            }
        }
        None(wrong);
    }

    private static void ChoiceOfLanguage()
    {
        UiLanguage Windows(string culture) => UiLanguages.Of(System.Globalization.CultureInfo.GetCultureInfo(culture));
        Assert(Windows("he-IL") == UiLanguage.Hebrew && Windows("fr-CA") == UiLanguage.French && Windows("en-GB") == UiLanguage.English, "Windows' language");
        Assert(Windows("de-DE") == UiLanguage.English && Windows("ar-SA") == UiLanguage.English, "any other Windows gets English");
        // The settings of everyone who used AndroDos before the languages say "he": they keep Hebrew on a Windows in English.
        Assert(UiLanguages.Choose("he", UiLanguage.English) == UiLanguage.Hebrew, "a saved language stays");
        Assert(UiLanguages.Choose(null, UiLanguage.French) == UiLanguage.French && UiLanguages.Choose("xx", UiLanguage.English) == UiLanguage.English, "none chosen: Windows");
        foreach (var language in Languages) Assert(UiLanguages.Parse(UiLanguages.Code(language)) == language, "the code of a language");
        var told = 0;
        void Told() => told++;
        UiLanguages.Changed += Told;
        try
        {
            UiLanguages.Use(UiLanguage.French);
            UiLanguages.Use(UiLanguage.French);
        }
        finally { UiLanguages.Changed -= Told; }
        Assert(told == 1 && UiLanguages.CurrentCode == "fr" && !UiLanguages.RightToLeft, "told once of a change");
    }

    private static void Formats()
    {
        string All(Func<string> text) => string.Join(" | ", Languages.Select(x => In(x, text)));
        void Same(string expected, string got) => Assert(expected == got.Replace('\u00a0', '_'), $"expected {expected}, got {got}");
        Same("0 B | 0 B | 0_o", All(() => UiFormat.Bytes(0)));
        Same("1.5 KB | 1.5 KB | 1,5_Ko", All(() => UiFormat.Bytes(1536)));
        Same("12 MB | 12 MB | 12_Mo", All(() => UiFormat.Bytes(12 << 20)));
        Same("2.25 GB | 2.25 GB | 2,25_Go", All(() => UiFormat.Bytes(9L << 28)));
        Same("24% | 24% | 24_%", All(() => UiFormat.Percent(0.24)));
        Same("03.12.2026 | 3 Dec 2026 | 03/12/2026", All(() => UiFormat.Date(new DateOnly(2026, 12, 3))));
        Same("2026-12-03 | 3 Dec 2026 | 03/12/2026", All(() => UiFormat.Day("2026-12-03")));
        Same("1,250 | 1,250 | 1_250", All(() => UiFormat.Number(1250)));
        Assert(In(UiLanguage.French, () => UiFormat.One(0) && UiFormat.One(1) && !UiFormat.One(2)) && In(UiLanguage.English, () => !UiFormat.One(0) && UiFormat.One(1)), "one or several");
    }

    // ---- The source files ----

    internal static readonly string Repository = FindRepository();

    private static string FindRepository()
    {
        for (var folder = new DirectoryInfo(AppContext.BaseDirectory); folder is not null; folder = folder.Parent)
            if (Directory.Exists(Path.Combine(folder.FullName, "src", "AndroDos.Core"))) return folder.FullName;
        throw new Exception("These tests read the source files, and run from inside the repository.");
    }

    private static IEnumerable<string> TextFiles() => Directory.GetFiles(Path.Combine(Repository, "src", "AndroDos.Core", "Languages"), "Strings*.cs");

    /// <summary>The source files of the program, without the texts themselves and what a build wrote.</summary>
    private static List<string> Sources(string pattern)
    {
        var found = Directory.EnumerateFiles(Path.Combine(Repository, "src"), pattern, SearchOption.AllDirectories)
            .Where(x => !Regex.IsMatch(x, @"[\\/](obj|bin|Languages)[\\/]")).ToList();
        Assert(found.Count > 10, "the source files are not where the test looks");
        return found;
    }

    /// <summary>The lines of C# code without their comments. A // inside a text is not a comment.</summary>
    private static List<(int Line, string Text)> WithoutComments(string code)
    {
        var kept = new StringBuilder();
        for (var i = 0; i < code.Length;)
        {
            int End(string mark, int from) { var at = code.IndexOf(mark, from, StringComparison.Ordinal); return at < 0 ? code.Length : at + mark.Length; }
            if (code[i] == '/' && i + 1 < code.Length && code[i + 1] == '/') { i = Math.Max(i, End("\n", i) - 1); if (code[i] != '\n') break; kept.Append('\n'); i++; continue; }
            if (code[i] == '/' && i + 1 < code.Length && code[i + 1] == '*')
            {
                var end = End("*/", i + 2);
                kept.Append('\n', code[i..end].Count(x => x == '\n'));
                i = end;
                continue;
            }
            if (code[i] == '\'' && Regex.Match(code[i..Math.Min(code.Length, i + 12)], @"^'(\\.[^']*|[^\\'])'") is { Success: true } letter)
            {
                kept.Append(letter.Value);
                i += letter.Length;
                continue;
            }
            if (code[i] == '"')
            {
                int end;
                if (code.AsSpan(i).StartsWith("\"\"\"")) end = End("\"\"\"", i + 3);
                else
                {
                    var verbatim = i > 0 && (code[i - 1] == '@' || (i > 1 && code[i - 1] == '$' && code[i - 2] == '@'));
                    end = i + 1;
                    while (end < code.Length && code[end] != '"') end += !verbatim && code[end] == '\\' ? 2 : 1;
                    end = Math.Min(code.Length, end + 1);
                }
                kept.Append(code, i, end - i);
                i = end;
                continue;
            }
            kept.Append(code[i++]);
        }
        return [.. kept.ToString().Split('\n').Select((x, n) => (n + 1, x))];
    }
}
