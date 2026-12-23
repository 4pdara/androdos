using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

/// <summary>The components that AndroDos ships and their licences, from THIRD-PARTY-NOTICES.txt beside the program.</summary>
public partial class OpenSourceLicencesDialog : Window
{
    private static readonly string NoticesFile = Path.Combine(AppContext.BaseDirectory, OpenSourceNotices.FileName);
    private readonly OpenSourceNotices? notices;

    public OpenSourceLicencesDialog()
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        WindowFit.Apply(this);
        try
        {
            notices = OpenSourceNotices.Load(NoticesFile);
            ComponentsList.ItemsSource = notices.Components;
            ComponentsList.SelectedIndex = 0;
            Loaded += (_, _) => FocusList();
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            LicenceText.SetResourceReference(FlowDirectionProperty, UiText.FlowKey);
            LicenceText.SetResourceReference(LanguageProperty, UiText.LanguageKey);
            LicenceText.Text = Strings.LicencesUnreadable(OpenSourceNotices.FileName, error.Message);
            OpenFileButton.IsEnabled = File.Exists(NoticesFile);
            Loaded += (_, _) => LicenceText.Focus();
        }
    }

    // For the smoke run (MainWindow.Licences.cs).
    internal int ComponentCount => ComponentsList.Items.Count;
    internal string ShownText => LicenceText.Text;
    internal bool ListFocused => ComponentsList.IsKeyboardFocusWithin;
    internal void Select(string id) => ComponentsList.SelectedItem = notices?.Components.FirstOrDefault(x => x.Id == id);

    private void FocusList()
    {
        ComponentsList.UpdateLayout();
        if (ComponentsList.ItemContainerGenerator.ContainerFromIndex(0) is ListBoxItem first) first.Focus();
        else ComponentsList.Focus();
    }

    private void ComponentsList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (notices is null || ComponentsList.SelectedItem is not NoticeComponent component) return;
        LicenceText.Text = notices.Read(component);
        LicenceText.CaretIndex = 0;
        LicenceText.ScrollToHome();
        AutomationProperties.SetName(LicenceText, Strings.LicencesTextFor(component.Name));
    }

    private void OpenFile_Click(object sender, RoutedEventArgs e)
    {
        try { Process.Start(new ProcessStartInfo(NoticesFile) { UseShellExecute = true }); }
        catch (Exception error) when (error is Win32Exception or IOException or InvalidOperationException)
        {
            AppMessageDialog.ShowError(this, Strings.FileNotOpened, Strings.FileIsHere(NoticesFile), error.Message);
        }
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
