using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

/// <summary>The user's own lists of sites (docs/SITES.md): always allowed, and always blocked. Nothing is kept until "save".</summary>
public partial class SiteListsDialog : Window
{
    public IReadOnlyList<string> Allowed { get; private set; } = [];
    public IReadOnlyList<string> Refused { get; private set; } = [];

    public SiteListsDialog(BlockedSites sites)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        AllowedBox.Text = string.Join(Environment.NewLine, sites.Allowed);
        RefusedBox.Text = string.Join(Environment.NewLine, sites.Refused);
        WindowFit.Apply(this);
        FocusKeeper.ForDialog(this, () => AllowedBox);
    }

    private void Save_Click(object sender, RoutedEventArgs e)
    {
        if (Read(AllowedBox) is not { } allowed || Read(RefusedBox) is not { } refused) return;
        if (allowed.FirstOrDefault(refused.Contains) is { } both) { Wrong(Strings.SiteListsBoth(both), RefusedBox); return; }
        (Allowed, Refused) = (allowed, refused);
        DialogResult = true;
    }

    private IReadOnlyList<string>? Read(TextBox box)
    {
        var domains = SiteBlocking.Read(box.Text, out var wrong);
        if (domains is null) Wrong(wrong is null ? Strings.SiteListsLong : Strings.SiteListsWrong(wrong), box);
        return domains;
    }

    public void ShowWrong(string word) => Wrong(Strings.SiteListsWrong(word), AllowedBox);

    private void Wrong(string message, TextBox where)
    {
        WrongText.Text = message;
        WrongBanner.Visibility = Visibility.Visible;
        WrongBanner.BringIntoView();
        where.Focus();
    }

    private void Close_Click(object sender, RoutedEventArgs e) => Close();

    private void Window_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Escape) return;
        e.Handled = true;
        Close();
    }
}
