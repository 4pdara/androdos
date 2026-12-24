using System.Windows;
using System.Windows.Controls;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

public partial class MainWindow
{
    /// <summary>What the smoke run saw of the terms' licences button and of the licences dialog.</summary>
    private sealed record LicencesShown(bool ButtonOnTerms, bool ButtonOnPrivacy, int[] LegalHeadings, bool LegalRendered, int Components, bool ListFocused, bool FdkAac, bool LongestShown, bool LightRendered, bool DarkRendered);

    /// <summary>The terms with their button, and the licences dialog in light and dark, as the user opens them.</summary>
    private async Task<LicencesShown> CaptureLicencesAsync(string smokeOutput)
    {
        var privacy = new LegalDocumentDialog(LegalTexts.PrivacyTitle, LegalTexts.PrivacyBody) { Owner = this };
        privacy.Show();
        await Task.Delay(300);
        var onPrivacy = privacy.LicencesButtonShown;
        var rendered = CaptureWindow(privacy, smokeOutput + ".privacy.png");
        privacy.Close();

        var statement = new LegalDocumentDialog(LegalTexts.AccessibilityTitle, LegalTexts.AccessibilityBody) { Owner = this };
        statement.Show();
        await Task.Delay(300);
        rendered &= CaptureWindow(statement, smokeOutput + ".statement.png");
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
        await Task.Delay(300);
        rendered &= CaptureWindow(statement, smokeOutput + ".statement.dark.png");
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
        await Task.Delay(150);
        statement.Close();

        var terms = new LegalDocumentDialog(LegalTexts.TermsTitle, LegalTexts.TermsBody, licences: true) { Owner = this };
        terms.Show();
        await Task.Delay(300);
        var onTerms = terms.LicencesButtonShown && CaptureWindow(terms, smokeOutput + ".terms.png");
        int[] headings = [privacy.Headings, statement.Headings, terms.Headings];
        terms.Close();

        var dialog = new OpenSourceLicencesDialog { Owner = this };
        dialog.Show();
        dialog.Activate();
        await Task.Delay(400);
        var focused = dialog.ListFocused;
        dialog.Select("fdk-aac");
        await Task.Delay(300);
        var fdkAac = dialog.ShownText.Contains("Software License for The Fraunhofer FDK AAC Codec Library for Android", StringComparison.Ordinal);
        var light = CaptureWindow(dialog, smokeOutput + ".licences.light.png");
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
        await Task.Delay(300);
        var dark = CaptureWindow(dialog, smokeOutput + ".licences.dark.png") && App.Theme.IsEffectiveDark;
        // The longest text (OpenJDK's, some 400,000 characters) must open too.
        dialog.Select("openjdk");
        await Task.Delay(300);
        var longest = dialog.ShownText.Contains("\"CLASSPATH\" EXCEPTION TO THE GPL", StringComparison.OrdinalIgnoreCase);
        var count = dialog.ComponentCount;
        dialog.Close();
        App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
        await Task.Delay(150);
        return new(onTerms, onPrivacy, headings, rendered, count, focused, fdkAac, longest, light, dark);
    }
}
