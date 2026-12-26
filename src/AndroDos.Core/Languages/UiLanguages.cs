using System.Globalization;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

public enum UiLanguage { Hebrew, English, French }

/// <summary>The language of AndroDos's own texts. The texts are in <see cref="Strings"/>, all three languages of a text
/// side by side: one that is missing does not compile, and there is no language file that a folder could lack.</summary>
public static class UiLanguages
{
    /// <summary>The engine reads it for the questions it asks; an engine that does not know it follows Windows.</summary>
    public const string EngineVariable = "ANDRODOS_UI_LANGUAGE";

    /// <summary>The language of Windows, read before anything changes the culture of the threads.</summary>
    public static UiLanguage Windows { get; } = Of(CultureInfo.CurrentUICulture);

    public static UiLanguage Current { get; private set; } = Windows;

    /// <summary>Raised after <see cref="Use"/> changed the language, on the thread that changed it.</summary>
    public static event Action? Changed;

    public static void Use(UiLanguage language)
    {
        if (Current == language) return;
        Current = language;
        Changed?.Invoke();
    }

    /// <summary>Hebrew and French for a Windows in those languages, English for any other.</summary>
    public static UiLanguage Of(CultureInfo culture) => Parse(culture.TwoLetterISOLanguageName) ?? UiLanguage.English;

    /// <summary>"he", "en" or "fr", as the settings keep it; anything else: no language.</summary>
    public static UiLanguage? Parse(string? code) => code switch
    {
        "he" or "iw" => UiLanguage.Hebrew,
        "en" => UiLanguage.English,
        "fr" => UiLanguage.French,
        _ => null
    };

    /// <summary>What the user chose, else the language of Windows.</summary>
    public static UiLanguage Choose(string? chosen, UiLanguage windows) => Parse(chosen) ?? windows;

    public static string Code(UiLanguage language) => language switch { UiLanguage.Hebrew => "he", UiLanguage.French => "fr", _ => "en" };
    public static string CurrentCode => Code(Current);
    public static bool RightToLeft => Current == UiLanguage.Hebrew;

    /// <summary>For a screen reader (which voice to use) and for the texts of .NET and WPF themselves.</summary>
    public static CultureInfo Culture => CultureInfo.GetCultureInfo(Current switch { UiLanguage.Hebrew => "he-IL", UiLanguage.French => "fr-FR", _ => "en-US" });

    /// <summary>The text of the current language.</summary>
    public static string Pick(string he, string en, string fr) => Current switch
    {
        UiLanguage.Hebrew => MarksDirections ? Directed(he) : he,
        UiLanguage.French => FrenchSpaces(fr),
        _ => en
    };

    /// <summary>The windows turn it on: their texts then carry the invisible marks of <see cref="Directed"/>. A console and a file get the plain text.</summary>
    public static bool MarksDirections { get; set; }

    /// <summary>Hebrew with invisible marks for the screen. WPF turns brackets around English words in a Hebrew line the wrong
    /// way ("(Ctrl+O)", "AA (WCAG 2.2 AA)", "(.zip)") and puts a unit before its number ("KB 262.8").</summary>
    public static string Directed(string text)
    {
        if (!text.Any(c => c is >= '\u0590' and <= '\u05FF')) return text;
        // A size and a key with its Ctrl are one English piece; so is a bracket with nothing Hebrew in it. Every bracket belongs to the Hebrew around it.
        text = Regex.Replace(text, @"(?<![\d.])\d[\d.,]* (?:KB|MB|GB|B)\b(?: APK\b)?|\b(?:Ctrl|Alt|Shift|Win)\+(?:[A-Za-z0-9]+|,)", "\u202A$0\u202C");
        text = text.Replace("+,\u202C", "+,\u200E\u202C", StringComparison.Ordinal);  // the comma of Ctrl+, stays after the plus
        text = Regex.Replace(text, @"\([^()\u0590-\u05FF]*[A-Za-z][^()\u0590-\u05FF]*\)", "\u202A$0\u202C");
        return Regex.Replace(Regex.Replace(text, @"\u202A?\(", "\u200F$0"), @"\)\u202C?", "$0\u200F");
    }

    /// <summary>A text of a language from outside <see cref="Strings"/> (the lists of changes), as it is shown.</summary>
    public static string Written(string text, UiLanguage language) => language == UiLanguage.French ? FrenchSpaces(text) : text;

    // French has a space before : ; ? ! and inside « », and a line must not break there. Written as ordinary spaces in Strings.
    private static string FrenchSpaces(string text) => text
        .Replace(" :", "\u00a0:").Replace(" ;", "\u00a0;").Replace(" ?", "\u00a0?").Replace(" !", "\u00a0!").Replace("« ", "«\u00a0").Replace(" »", "\u00a0»").Replace(" %", "\u00a0%");
}

/// <summary>Sizes, percents, dates and counts as each language writes them.</summary>
public static class UiFormat
{
    /// <summary>1.5 MB; in French 1,5 Mo.</summary>
    public static string Bytes(long bytes)
    {
        var french = UiLanguages.Current == UiLanguage.French;
        string Of(double value, string format, string unit) =>
            value.ToString(format, french ? UiLanguages.Culture : CultureInfo.InvariantCulture) + (french ? "\u00a0" + unit.Replace('B', 'o') : " " + unit);
        if (bytes < 1024) return Of(Math.Max(0, bytes), "0", "B");
        var kb = bytes / 1024.0;
        if (kb < 1024) return Of(kb, "0.#", "KB");
        var mb = kb / 1024.0;
        return mb < 1024 ? Of(mb, "0.#", "MB") : Of(mb / 1024.0, "0.##", "GB");
    }

    /// <summary>0.24 is 24%; in French with a space before the sign.</summary>
    public static string Percent(double part) =>
        Math.Round(part * 100, MidpointRounding.AwayFromZero).ToString("0", CultureInfo.InvariantCulture) + (UiLanguages.Current == UiLanguage.French ? "\u00a0%" : "%");

    /// <summary>23.12.2026, 23 Dec 2026, 23/12/2026: a day that nobody reads as a month.</summary>
    public static string Date(DateTimeOffset date) => Date(DateOnly.FromDateTime(date.ToLocalTime().Date));
    public static string Date(DateOnly date) =>
        date.ToString(UiLanguages.Pick("dd.MM.yyyy", "d MMM yyyy", "dd/MM/yyyy"), CultureInfo.InvariantCulture);

    /// <summary>A day from a data file (2026-12-23). In Hebrew as it is there.</summary>
    public static string Day(string? day) =>
        UiLanguages.Current != UiLanguage.Hebrew && DateOnly.TryParseExact(day, "yyyy-MM-dd", CultureInfo.InvariantCulture, DateTimeStyles.None, out var date) ? Date(date) : day ?? "";

    /// <summary>1,250; in French 1 250.</summary>
    public static string Number(int number) =>
        number.ToString("#,0", CultureInfo.InvariantCulture).Replace(",", UiLanguages.Current == UiLanguage.French ? "\u00a0" : ",");

    /// <summary>One of something or several. In French nothing is also singular (0 fichier).</summary>
    public static bool One(int count) => count == 1 || (count == 0 && UiLanguages.Current == UiLanguage.French);
}
