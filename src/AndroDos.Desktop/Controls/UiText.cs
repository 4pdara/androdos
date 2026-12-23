using System.ComponentModel;
using System.Globalization;
using System.Reflection;
using System.Windows;
using System.Windows.Data;
using System.Windows.Markup;
using AndroDos.Core;

namespace AndroDos.Desktop.Controls;

/// <summary>{l:Text Close}: a text of <see cref="Strings"/> in XAML. A binding, so it changes with the language at once.</summary>
public sealed class TextExtension : Binding
{
    public TextExtension(string key) : base("[" + key + "]")
    {
        Source = UiText.Shared;
        Mode = BindingMode.OneWay;
    }
}

/// <summary>Gives the windows the language of AndroDos: the texts of XAML, the direction, and the language that a screen
/// reader reads in. Every window takes the direction and the language from the resources of the program.</summary>
public sealed class UiText : INotifyPropertyChanged
{
    public const string FlowKey = "UiFlow", LanguageKey = "UiLanguage", TechnicalAlignmentKey = "UiTechnicalAlignment";

    public static UiText Shared { get; } = new();

    private readonly Dictionary<string, PropertyInfo> texts =
        typeof(Strings).GetProperties(BindingFlags.Public | BindingFlags.Static).Where(x => x.PropertyType == typeof(string)).ToDictionary(x => x.Name);

    private UiText() { }

    /// <summary>LanguageTests checks every name that XAML uses.</summary>
    public string this[string key] => texts.TryGetValue(key, out var text) ? (string)text.GetValue(null)! : key;

    public event PropertyChangedEventHandler? PropertyChanged;

    public static FlowDirection Flow => UiLanguages.RightToLeft ? FlowDirection.RightToLeft : FlowDirection.LeftToRight;

    /// <summary>Now and after every change of the language. Before the first window.</summary>
    public static void Attach(Application application)
    {
        void Apply()
        {
            // The texts of WPF itself (the menu of a text box) and of .NET. Numbers and the order of names stay as Windows has them.
            CultureInfo.CurrentUICulture = CultureInfo.DefaultThreadCurrentUICulture = UiLanguages.Culture;
            // For the engine, which inherits it. One of another version does not know it and follows Windows.
            Environment.SetEnvironmentVariable(UiLanguages.EngineVariable, UiLanguages.CurrentCode);
            application.Resources[FlowKey] = Flow;
            // A left-to-right value (a version, a name) in its own direction still starts where the words around it start.
            application.Resources[TechnicalAlignmentKey] = UiLanguages.RightToLeft ? TextAlignment.Right : TextAlignment.Left;
            application.Resources[LanguageKey] = XmlLanguage.GetLanguage(UiLanguages.Culture.IetfLanguageTag);
            Shared.PropertyChanged?.Invoke(Shared, new(Binding.IndexerName));
        }
        Apply();
        UiLanguages.Changed += Apply;
    }
}
