using System.Windows;
using System.Windows.Controls;
using AndroDos.Desktop.Models;
using ThemeMode = AndroDos.Desktop.Models.ThemeMode;

namespace AndroDos.Desktop.Views;

public partial class FirstRunView : UserControl
{
    private bool syncing;

    public FirstRunView()
    {
        InitializeComponent();
    }

    public event Action<ThemeMode>? ThemeChanged;
    public event Action<bool>? AutoUpdatesChanged;
    public event Action<string>? LanguageChanged;
    public event Action? PickFirstApkRequested;
    public event Action? ContinueHomeRequested;
    public event Action? AccessibilityRequested;
    public event Action? PrivacyRequested;
    public event Action? TermsRequested;

    public void BindPreferences(DesktopPreferences prefs)
    {
        syncing = true;
        try
        {
            ThemeSystemRadio.IsChecked = prefs.Theme == ThemeMode.System;
            ThemeLightRadio.IsChecked = prefs.Theme == ThemeMode.Light;
            ThemeDarkRadio.IsChecked = prefs.Theme == ThemeMode.Dark;
            AutoUpdatesCheck.IsChecked = prefs.AutoUpdatesEnabled;
            LanguageCombo.SelectedIndex = prefs.Language switch
            {
                "en" => 1,
                "fr" => 2,
                _ => 0
            };
        }
        finally
        {
            syncing = false;
        }
    }

    private void OnViewSizeChanged(object sender, SizeChangedEventArgs e)
    {
        var narrow = e.NewSize.Width < 700;
        PillarsGrid.Columns = narrow ? 1 : 3;
        PrefsGrid.Columns = narrow ? 1 : 2;
    }

    private void ThemeRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        var mode = sender == ThemeSystemRadio ? ThemeMode.System
            : sender == ThemeDarkRadio ? ThemeMode.Dark
            : ThemeMode.Light;
        ThemeChanged?.Invoke(mode);
    }

    private void AutoUpdatesCheck_Changed(object sender, RoutedEventArgs e)
    {
        if (syncing) return;
        AutoUpdatesChanged?.Invoke(AutoUpdatesCheck.IsChecked == true);
    }

    private void LanguageCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (syncing) return;
        if (LanguageCombo.SelectedItem is ComboBoxItem item && item.Tag is string lang)
        {
            LanguageChanged?.Invoke(lang);
        }
    }

    private void PickFirstApk_Click(object sender, RoutedEventArgs e) => PickFirstApkRequested?.Invoke();
    private void ContinueHome_Click(object sender, RoutedEventArgs e) => ContinueHomeRequested?.Invoke();
    private void AccessibilityLink_Click(object sender, RoutedEventArgs e) => AccessibilityRequested?.Invoke();
    private void PrivacyLink_Click(object sender, RoutedEventArgs e) => PrivacyRequested?.Invoke();
    private void TermsLink_Click(object sender, RoutedEventArgs e) => TermsRequested?.Invoke();
}
