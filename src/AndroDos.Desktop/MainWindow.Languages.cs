using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using AndroDos.Core;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

/// <summary>The switch between the languages while AndroDos is open, for scripts/windows-smoke.py.</summary>
public partial class MainWindow
{
    private sealed record LanguageShown(string Language, bool RightToLeft, bool SidebarOnTheRight, string Status, int Texts, IReadOnlyList<string> Left);

    /// <summary>Hebrew, English and French one after the other on the pages that are already drawn, then the language of the
    /// run again. Left: what still stands there in another language.</summary>
    private async Task<IReadOnlyList<LanguageShown>> CaptureLanguagesAsync(string smokeOutput)
    {
        var before = UiLanguages.Current;
        var properties = typeof(Strings).GetProperties(BindingFlags.Public | BindingFlags.Static).Where(x => x.PropertyType == typeof(string)).ToArray();
        var library = System.IO.Path.GetFileName(this.library.Paths.Root);
        var shown = new List<LanguageShown>();
        var order = new[] { UiLanguage.Hebrew, UiLanguage.English, UiLanguage.French }.OrderBy(x => x == before).ToArray();
        // What each page says in each language, without a value in it.
        var texts = new Dictionary<UiLanguage, HashSet<string>>();
        foreach (var language in order)
        {
            ShowLanguage(language);
            texts[language] = [.. properties.Select(x => (string)x.GetValue(null)!)];
        }
        foreach (var language in order)
        {
            ShowLanguage(language);
            var others = texts.Where(x => x.Key != language).SelectMany(x => x.Value).Where(x => !texts[language].Contains(x)).ToHashSet();
            others.Remove("AndroDos");  // the name is the same in every language; only the Hebrew title of the window adds to it
            var (count, left) = (0, new List<string>());
            foreach (var (page, show) in new (string, Action)[] { ("settings", ShowSettingsPage), ("install", ShowInstallPage), ("store", ShowStorePage), ("library", ShowAppsPage) })
            {
                show();
                await Task.Delay(120);
                foreach (var text in AccessibilityAudit.Within<TextBlock>(this).Where(x => x.IsVisible && x.Text.Length > 0).Select(x => x.Text).Distinct())
                {
                    count++;
                    // The folder of this run has a name in Hebrew.
                    var foreign = language != UiLanguage.Hebrew && !texts[language].Contains(text) && !text.Contains(library, StringComparison.Ordinal) && text.Any(x => x is >= '\u0590' and <= '\u05ff');
                    if (foreign || others.Contains(text)) left.Add(page + ": " + text);
                }
                if (page is "settings" or "library") Capture($"{smokeOutput}.switched-{UiLanguages.CurrentCode}.{page}.png");
            }
            double Middle(FrameworkElement x) => (x.PointToScreen(new Point(0, 0)).X + x.PointToScreen(new Point(x.ActualWidth, 0)).X) / 2;
            shown.Add(new(UiLanguages.CurrentCode, FlowDirection == FlowDirection.RightToLeft, Middle(SidebarPanel) > Middle(MainPane), StatusText.Text, count, left));
        }
        return shown;
    }
}
