using System.Windows;
using System.Windows.Controls;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Controls;

/// <summary>
/// Attached properties for stock WPF TextBox styling (placeholder copy and inline validation error state).
/// </summary>
public static class TextBoxHelper
{
    public static readonly DependencyProperty PlaceholderProperty = DependencyProperty.RegisterAttached(
        "Placeholder",
        typeof(string),
        typeof(TextBoxHelper),
        new PropertyMetadata(string.Empty));

    public static readonly DependencyProperty IsErrorProperty = DependencyProperty.RegisterAttached(
        "IsError",
        typeof(bool),
        typeof(TextBoxHelper),
        new PropertyMetadata(false));

    /// <summary>Set by the style of every field. WPF keeps the colour a field's text was measured with: when the theme changes while
    /// the field's page is hidden, the text can come back in the colour of the theme before (black on black in high contrast).
    /// The first time the field is seen after such a change, its text is measured and drawn anew.</summary>
    public static readonly DependencyProperty FollowsThemeProperty = DependencyProperty.RegisterAttached(
        "FollowsTheme", typeof(bool), typeof(TextBoxHelper), new PropertyMetadata(false, OnFollowsThemeChanged));
    private static readonly DependencyProperty DrawnWithProperty = DependencyProperty.RegisterAttached(
        "DrawnWith", typeof(int), typeof(TextBoxHelper), new PropertyMetadata(-1));

    public static bool GetFollowsTheme(DependencyObject obj) => (bool)obj.GetValue(FollowsThemeProperty);
    public static void SetFollowsTheme(DependencyObject obj, bool value) => obj.SetValue(FollowsThemeProperty, value);

    private static void OnFollowsThemeChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is not TextBox box) return;
        box.IsVisibleChanged -= OnFieldShown;
        if ((bool)e.NewValue) box.IsVisibleChanged += OnFieldShown;
    }

    private static void OnFieldShown(object sender, DependencyPropertyChangedEventArgs e)
    {
        var box = (TextBox)sender;
        if (!box.IsVisible || (int)box.GetValue(DrawnWithProperty) == ThemeManager.Applied) return;
        box.SetValue(DrawnWithProperty, ThemeManager.Applied);
        // A change of a property that WPF measures text by, and back: nothing else sets it, and there is no public call for this.
        box.FontStretch = FontStretches.Expanded;
        box.ClearValue(Control.FontStretchProperty);
    }

    public static string GetPlaceholder(DependencyObject obj) => (string)obj.GetValue(PlaceholderProperty);
    public static void SetPlaceholder(DependencyObject obj, string value) => obj.SetValue(PlaceholderProperty, value);

    public static bool GetIsError(DependencyObject obj) => (bool)obj.GetValue(IsErrorProperty);
    public static void SetIsError(DependencyObject obj, bool value) => obj.SetValue(IsErrorProperty, value);
}
