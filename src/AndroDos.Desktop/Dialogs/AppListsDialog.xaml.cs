using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

/// <summary>Which apps AndroDos adds and opens (docs/SITES.md, "Apps"): the installed ones by a switch, others by their package. Nothing is kept until "save".</summary>
public partial class AppListsDialog : Window
{
    private readonly BlockedApps before;
    private readonly IReadOnlyList<BlockedAppRow> rows;
    public IReadOnlyList<string> Allowed { get; private set; } = [];
    public IReadOnlyList<string> Refused { get; private set; } = [];

    /// <param name="installed">Name, package and kind of each app in the library.</param>
    public AppListsDialog(BlockedApps blocked, IEnumerable<(string Name, string Package, AppKind Kind)> installed)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        before = blocked;
        rows = [.. installed.Select(x => new BlockedAppRow(x.Name, x.Package, x.Kind, blocked.Why(x.Package, x.Kind) is not null)).OrderBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase)];
        AppsList.ItemsSource = rows;
        NoneText.Visibility = rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        AllowedBox.Text = string.Join(Environment.NewLine, blocked.Allowed.Except(rows.Select(x => x.Package)));
        RefusedBox.Text = string.Join(Environment.NewLine, blocked.Refused.Except(rows.Select(x => x.Package)));
        WindowFit.Apply(this);
        FocusKeeper.ForDialog(this, () => (Control?)AccessibilityAudit.Within<CheckBox>(AppsList).FirstOrDefault() ?? AllowedBox);
    }

    private void Save_Click(object sender, RoutedEventArgs e)
    {
        if (Read(AllowedBox) is not { } allowed || Read(RefusedBox) is not { } refused) return;
        if (allowed.FirstOrDefault(refused.Contains) is { } both) { Wrong(Strings.SiteListsBoth(both), RefusedBox); return; }
        (Allowed, Refused) = AppBlocking.Chosen(before, rows.Select(x => (x.Package, x.Kind, x.Blocked)), allowed, refused);
        DialogResult = true;
    }

    private IReadOnlyList<string>? Read(TextBox box)
    {
        var packages = AppBlocking.Read(box.Text, out var wrong);
        if (packages is null) Wrong(Strings.AppListsWrong(wrong!), box);
        return packages;
    }

    public void ShowWrong(string word) => Wrong(Strings.AppListsWrong(word), AllowedBox);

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
