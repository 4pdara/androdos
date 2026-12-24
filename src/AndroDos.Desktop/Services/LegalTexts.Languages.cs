using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>The legal documents in the language of AndroDos. The Hebrew ones bind; the others are translations and say so
/// under the title.</summary>
public static class LegalTexts
{
    /// <summary>Empty in Hebrew.</summary>
    public static string TranslationNotice => UiLanguages.Pick("", EnglishLegalTexts.Banner, FrenchLegalTexts.Banner);
    public static string AccessibilityTitle => UiLanguages.Pick(HebrewLegalTexts.AccessibilityTitle, EnglishLegalTexts.AccessibilityTitle, FrenchLegalTexts.AccessibilityTitle);
    public static string AccessibilityBody => UiLanguages.Pick(HebrewLegalTexts.AccessibilityBody, EnglishLegalTexts.AccessibilityBody, FrenchLegalTexts.AccessibilityBody);
    public static string PrivacyTitle => UiLanguages.Pick(HebrewLegalTexts.PrivacyTitle, EnglishLegalTexts.PrivacyTitle, FrenchLegalTexts.PrivacyTitle);
    public static string PrivacyBody => PrivacyWith(SiteRecord.Shown);
    /// <summary>The policy names the sites that the store offers, and only them; without any, that section is not there.</summary>
    public static string PrivacyWith(IReadOnlyList<SiteRecord> sites) => UiLanguages.Pick(HebrewLegalTexts.PrivacyBody, EnglishLegalTexts.PrivacyBody, FrenchLegalTexts.PrivacyBody)
        + (sites.Count == 0 ? "" : "\n\n" + Strings.SitesPrivacy(string.Join(", ", sites.Select(x => x.Name)), string.Join(", ", sites.Select(x => x.Domains[0]))).ReplaceLineEndings("\n"));
    public static string TermsTitle => UiLanguages.Pick(HebrewLegalTexts.TermsTitle, EnglishLegalTexts.TermsTitle, FrenchLegalTexts.TermsTitle);
    public static string TermsBody => UiLanguages.Pick(HebrewLegalTexts.TermsBody, EnglishLegalTexts.TermsBody, FrenchLegalTexts.TermsBody);
}
