using System.Windows;
using System.Windows.Input;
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
        DraftNoticeText.Text = LegalTexts.DraftBannerText;
        DocBodyBox.Text = documentBody;
        LicencesButton.Visibility = licences ? Visibility.Visible : Visibility.Collapsed;
        System.Windows.Automation.AutomationProperties.SetName(DocBodyBox, documentTitle);
        WindowFit.Apply(this);
        FocusKeeper.ForDialog(this, () => DocBodyBox);
    }

    internal bool LicencesButtonShown => LicencesButton.IsVisible;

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
