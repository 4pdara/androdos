using System.Windows;
using System.Windows.Input;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

public partial class LegalDocumentDialog : Window
{
    public LegalDocumentDialog(string documentTitle, string documentBody)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        Title = "AndroDos — " + documentTitle;
        DocTitleText.Text = documentTitle;
        DraftNoticeText.Text = LegalTexts.DraftBannerText;
        DocBodyBox.Text = documentBody;
    }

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
