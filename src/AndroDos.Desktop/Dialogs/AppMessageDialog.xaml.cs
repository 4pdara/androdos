using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using AndroDos.Core;
using AndroDos.Desktop.Controls;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Dialogs;

public enum AppDialogTone
{
    Info,
    Warning,
    Error,
    Destructive
}

public partial class AppMessageDialog : Window
{
    public AppMessageDialog(
        string title,
        string message,
        AppDialogTone tone,
        string primaryLabel,
        string? secondaryLabel = null,
        string? technicalDetails = null,
        bool startOnSecondary = false)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();
        Title = "AndroDos — " + title;
        TitleText.Text = title;
        MessageText.Text = message;

        var (iconKey, brushKey) = tone switch
        {
            AppDialogTone.Error or AppDialogTone.Destructive => ("IconStatusBroken", "StatusBrokenBorderBrush"),
            AppDialogTone.Warning => ("IconStatusPartial", "StatusPartialBorderBrush"),
            _ => ("IconInfo", "StatusInfoBorderBrush")
        };

        DialogIconPath.Data = TryFindResource(iconKey) as Geometry;
        DialogIconPath.SetResourceReference(Shape.StrokeProperty, brushKey);

        PrimaryActionButton.Content = primaryLabel;
        if (tone == AppDialogTone.Destructive && TryFindResource("DangerButtonStyle") is Style dangerStyle)
        {
            PrimaryActionButton.Style = dangerStyle;
        }

        if (!string.IsNullOrWhiteSpace(secondaryLabel))
        {
            SecondaryActionButton.Content = secondaryLabel;
            SecondaryActionButton.Visibility = Visibility.Visible;
        }

        // Enter must not delete anything by itself: there the way back is chosen first, as in a window that opened while
        // the user was typing. The chosen button also says the
        // message, because a screen reader reads the button when the dialog opens.
        var chosen = (startOnSecondary || tone == AppDialogTone.Destructive) && SecondaryActionButton.Visibility == Visibility.Visible ? SecondaryActionButton : PrimaryActionButton;
        PrimaryActionButton.IsDefault = chosen == PrimaryActionButton;
        SecondaryActionButton.IsDefault = chosen == SecondaryActionButton;
        System.Windows.Automation.AutomationProperties.SetHelpText(chosen, message);
        WindowFit.Apply(this);
        FocusKeeper.ForDialog(this, () => chosen);

        if (!string.IsNullOrWhiteSpace(technicalDetails))
        {
            TechnicalDetailsText.Text = technicalDetails;
            TechnicalExpander.Visibility = Visibility.Visible;
        }
    }

    public static void ShowInfo(Window? owner, string title, string message)
    {
        var dialog = new AppMessageDialog(title, message, AppDialogTone.Info, Strings.Close);
        ConfigureOwner(dialog, owner);
        dialog.ShowDialog();
    }

    public static void ShowError(Window? owner, string title, string message, string? technicalDetails = null)
    {
        var dialog = new AppMessageDialog(title, message, AppDialogTone.Error, Strings.Close, technicalDetails: technicalDetails);
        ConfigureOwner(dialog, owner);
        dialog.ShowDialog();
    }

    public static bool ConfirmDestructive(Window? owner, string title, string message, string? confirmLabel = null)
    {
        var dialog = new AppMessageDialog(title, message, AppDialogTone.Destructive, confirmLabel ?? Strings.ConfirmRemove, Strings.Cancel);
        ConfigureOwner(dialog, owner);
        return dialog.ShowDialog() == true;
    }

    public static bool Confirm(Window? owner, string title, string message, string confirmLabel, string cancelLabel)
    {
        var dialog = new AppMessageDialog(title, message, AppDialogTone.Info, confirmLabel, cancelLabel);
        ConfigureOwner(dialog, owner);
        return dialog.ShowDialog() == true;
    }

    /// <summary>A question that came by itself, not after the user's click.</summary>
    public static AppMessageDialog Offer(Window owner, string title, string message, string acceptLabel, string laterLabel)
    {
        var dialog = new AppMessageDialog(title, message, AppDialogTone.Info, acceptLabel, laterLabel, startOnSecondary: true);
        ConfigureOwner(dialog, owner);
        return dialog;
    }

    /// <summary>A question without a recommended answer: two equal buttons, and none that Enter presses from elsewhere. True: the first;
    /// false: the second; null: closed without an answer.</summary>
    public static bool? Choose(Window owner, string title, string message, string first, string second, Action<Window>? opening = null)
    {
        var dialog = new AppMessageDialog(title, message, AppDialogTone.Info, first, second) { equal = true };
        dialog.PrimaryActionButton.Style = dialog.SecondaryActionButton.Style;
        dialog.PrimaryActionButton.IsDefault = dialog.SecondaryActionButton.IsDefault = dialog.SecondaryActionButton.IsCancel = false;
        ConfigureOwner(dialog, owner);
        opening?.Invoke(dialog);
        dialog.ShowDialog();
        return dialog.answer;
    }

    private bool equal;
    private bool? answer;

    private static void ConfigureOwner(Window dialog, Window? owner)
    {
        if (owner is not null && owner.IsVisible)
        {
            dialog.Owner = owner;
            dialog.WindowStartupLocation = WindowStartupLocation.CenterOwner;
        }
        else
        {
            dialog.WindowStartupLocation = WindowStartupLocation.CenterScreen;
        }
    }

    private void PrimaryAction_Click(object sender, RoutedEventArgs e)
    {
        answer = true;
        DialogResult = true;
        Close();
    }

    private void SecondaryAction_Click(object sender, RoutedEventArgs e)
    {
        if (equal) answer = false;
        DialogResult = false;
        Close();
    }

    private void CopyTechnical_Click(object sender, RoutedEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(TechnicalDetailsText.Text))
        {
            Clipboard.SetText(TechnicalDetailsText.Text);
        }
    }

    private void Window_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            e.Handled = true;
            DialogResult = false;
            Close();
        }
    }
}
