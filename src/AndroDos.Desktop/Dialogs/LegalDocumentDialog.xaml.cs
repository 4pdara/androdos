using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Shapes;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

public partial class LegalDocumentDialog : Window
{
    public LegalDocumentDialog(string documentTitle, string documentBody, bool licences = false)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        Title = "AndroDos — " + documentTitle;
        DocTitleText.Text = documentTitle;
        TranslationText.Text = LegalTexts.TranslationNotice;
        TranslationText.Visibility = TranslationText.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        Show(LegalDocument.Read(documentBody));
        LicencesButton.Visibility = licences ? Visibility.Visible : Visibility.Collapsed;
        AutomationProperties.SetName(DocScroller, documentTitle);
        WindowFit.Apply(this);
        FocusKeeper.ForDialog(this, () => DocScroller);
    }

    // For the smoke run (MainWindow.Licences.cs).
    internal bool LicencesButtonShown => LicencesButton.IsVisible;
    internal int Headings { get; private set; }
    internal bool TextFocused => DocScroller.IsKeyboardFocused;

    private void Show(LegalDocument document)
    {
        UpdatedText.Text = document.Updated;
        foreach (var part in document.Parts)
        {
            var text = new TextBlock { Text = part.Shown, TextWrapping = TextWrapping.Wrap };
            if (part.Shown != part.Text) AutomationProperties.SetName(text, part.Text);
            if (part.Kind == LegalPartKind.Heading)
            {
                text.SetResourceReference(StyleProperty, "TitleCardTextStyle");
                text.Margin = new Thickness(0, DocPanel.Children.Count == 0 ? 8 : 24, 0, 2);
                AutomationProperties.SetHeadingLevel(text, AutomationHeadingLevel.Level2);
                DocPanel.Children.Add(text);
                Headings++;
                continue;
            }
            (text.FontSize, text.LineHeight) = (14, 22);
            if (part.Kind == LegalPartKind.Paragraph)
            {
                text.Margin = new Thickness(0, 8, 0, 0);
                DocPanel.Children.Add(text);
                continue;
            }
            var row = new DockPanel { Margin = new Thickness(0, 7, 0, 0) };
            // A shape, not a character: a screen reader reads only the text.
            var dot = new Ellipse { Width = 6, Height = 6, Margin = new Thickness(2, 8, 12, 0), VerticalAlignment = VerticalAlignment.Top };
            dot.SetResourceReference(Shape.FillProperty, "AccentPrimaryBrush");
            DockPanel.SetDock(dot, Dock.Left);
            row.Children.Add(dot);
            row.Children.Add(text);
            DocPanel.Children.Add(row);
        }
    }

    private void Licences_Click(object sender, RoutedEventArgs e) => new OpenSourceLicencesDialog { Owner = this }.ShowDialog();

    private void Close_Click(object sender, RoutedEventArgs e) => Close();

    private void Window_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            e.Handled = true;
            Close();
        }
    }
}
