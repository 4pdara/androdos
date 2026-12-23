namespace AndroDos.Core;

/// <summary>Every text that AndroDos shows, by what it says. A text with a value in it is a method. XAML takes them by name
/// ({l:Text Close}); tests/AndroDos.Tests/LanguageTests.cs checks those names and that no text stays in one language.</summary>
public static partial class Strings
{
    private static string T(string he, string en, string fr) => UiLanguages.Pick(he, en, fr);
}
