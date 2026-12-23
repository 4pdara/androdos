using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Shapes;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

/// <summary>The list of changes: by itself after an update, with the versions since the one before, and from the
/// settings with all of them.</summary>
public partial class ReleaseNotesDialog : Window
{
    /// <param name="updated">The versions that came with the update; null for the whole list.</param>
    public ReleaseNotesDialog(IReadOnlyList<ReleaseNotes>? updated = null)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        WindowFit.Apply(this);
        if (updated is null) ShowAll();
        else
        {
            ReleaseNotesTitle.Text = "AndroDos עודכן לגרסה " + Product.DisplayVersion;
            ReleaseNotesCaption.Text = "מה חדש. אפשר לחזור לרשימה הזו מההגדרות, תחת \"שפה ועדכונים\".";
            Show(updated);
            AllVersionsButton.Visibility = updated.Count < ReleaseHistory.All.Count ? Visibility.Visible : Visibility.Collapsed;
        }
        // The arrows and Page Down move the list at once; Enter and Esc close.
        Loaded += (_, _) => ReleaseNotesScroller.Focus();
    }

    // For the smoke run (MainWindow.ReleaseNotes.cs).
    internal IReadOnlyList<string> ShownVersions { get; private set; } = [];
    internal int ShownChanges { get; private set; }
    internal bool AllVersionsOffered => AllVersionsButton.IsVisible;

    internal void ShowAll()
    {
        ReleaseNotesTitle.Text = "רשימת השינויים";
        ReleaseNotesCaption.Text = $"מה השתנה בכל גרסה של AndroDos. הגרסה שלך: {Product.DisplayVersion}.";
        Show(ReleaseHistory.All);
        AllVersionsButton.Visibility = Visibility.Collapsed;
    }

    private void Show(IReadOnlyList<ReleaseNotes> versions)
    {
        VersionsPanel.Children.Clear();
        foreach (var version in versions)
        {
            var heading = new TextBlock { Text = "גרסה " + Product.Display(version.Version), Margin = new Thickness(0, 16, 0, 4), TextWrapping = TextWrapping.Wrap };
            heading.SetResourceReference(StyleProperty, "TitleCardTextStyle");
            AutomationProperties.SetHeadingLevel(heading, AutomationHeadingLevel.Level2);
            VersionsPanel.Children.Add(heading);
            foreach (var change in version.Changes)
            {
                var row = new DockPanel { Margin = new Thickness(0, 5, 0, 0) };
                // A shape, not a character: a screen reader reads only the text.
                var dot = new Ellipse { Width = 6, Height = 6, Margin = new Thickness(2, 8, 10, 0), VerticalAlignment = VerticalAlignment.Top };
                dot.SetResourceReference(Shape.FillProperty, "AccentPrimaryBrush");
                DockPanel.SetDock(dot, Dock.Left);
                row.Children.Add(dot);
                row.Children.Add(new TextBlock { Text = change, TextWrapping = TextWrapping.Wrap, FontSize = 14, LineHeight = 21 });
                VersionsPanel.Children.Add(row);
            }
        }
        ReleaseNotesScroller.ScrollToTop();
        ShownVersions = [.. versions.Select(x => x.Version)];
        ShownChanges = versions.Sum(x => x.Changes.Count);
    }

    private void AllVersions_Click(object sender, RoutedEventArgs e)
    {
        ShowAll();
        ReleaseNotesScroller.Focus();
    }

    private void Close_Click(object sender, RoutedEventArgs e) => Close();

    private void Window_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Escape) return;
        e.Handled = true;
        Close();
    }
}
