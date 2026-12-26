using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using AndroDos.Core;
using AndroDos.Desktop.Models;
using ThemeMode = AndroDos.Desktop.Models.ThemeMode;

namespace AndroDos.Desktop.Views;

public partial class FirstRunView : UserControl
{
    private bool syncing;

    public FirstRunView()
    {
        InitializeComponent();
        if (!Product.IsBeta) BetaPill.Visibility = Visibility.Collapsed;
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
            LanguageCombo.SelectedIndex = (int)UiLanguages.Current;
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
        PlaceLinks();
    }

    /// <summary>The links beside the two buttons where both fit in one row, else below them: French is longer.</summary>
    private void PlaceLinks()
    {
        static double Width(Panel panel) => panel.Children.Cast<UIElement>().Sum(child =>
        {
            child.Measure(new Size(double.PositiveInfinity, double.PositiveInfinity));
            return child.DesiredSize.Width;
        });
        var below = FooterGrid.ActualWidth > 0 && Width(FooterActions) + Width(FooterLinks) + 12 > FooterGrid.ActualWidth;
        Grid.SetRow(FooterLinks, below ? 1 : 0);
        Grid.SetColumn(FooterLinks, below ? 0 : 1);
        Grid.SetColumnSpan(FooterLinks, below ? 2 : 1);
        FooterLinks.Margin = new Thickness(below ? 0 : 12, 0, 0, 8);
    }

    /// <summary>After a change of the language: the same screen with texts of another length.</summary>
    public void ShowLanguage() => Dispatcher.BeginInvoke(PlaceLinks, DispatcherPriority.Loaded);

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
