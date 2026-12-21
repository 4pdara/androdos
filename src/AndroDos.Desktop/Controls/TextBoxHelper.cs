using System.Windows;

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

    public static string GetPlaceholder(DependencyObject obj) => (string)obj.GetValue(PlaceholderProperty);
    public static void SetPlaceholder(DependencyObject obj, string value) => obj.SetValue(PlaceholderProperty, value);

    public static bool GetIsError(DependencyObject obj) => (bool)obj.GetValue(IsErrorProperty);
    public static void SetIsError(DependencyObject obj, bool value) => obj.SetValue(IsErrorProperty, value);
}
