using System.ComponentModel;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Automation.Peers;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Shapes;
using AndroDos.Core;
using AndroDos.Desktop.Models;

namespace AndroDos.Desktop.Controls;

/// <summary>
/// Accessible status badge that always pairs a unique geometric icon shape with an
/// explicit label and dynamic high-contrast-safe theme brushes.
/// </summary>
public partial class StatusPill : UserControl
{
    public static readonly DependencyProperty KindProperty = DependencyProperty.Register(
        nameof(Kind),
        typeof(StatusPillKind),
        typeof(StatusPill),
        new PropertyMetadata(StatusPillKind.NotTested, OnVisualChanged));

    public static readonly DependencyProperty CustomTextProperty = DependencyProperty.Register(
        nameof(CustomText),
        typeof(string),
        typeof(StatusPill),
        new PropertyMetadata(string.Empty, OnVisualChanged));

    public StatusPill()
    {
        InitializeComponent();
        ApplyVisual();
        // Its own words follow the language too. Weak: pills come and go with the cards.
        PropertyChangedEventManager.AddHandler(UiText.Shared, OnLanguageChanged, string.Empty);
    }

    private void OnLanguageChanged(object? sender, PropertyChangedEventArgs e) => ApplyVisual();

    public StatusPillKind Kind
    {
        get => (StatusPillKind)GetValue(KindProperty);
        set => SetValue(KindProperty, value);
    }

    public string CustomText
    {
        get => (string)GetValue(CustomTextProperty);
        set => SetValue(CustomTextProperty, value);
    }

    /// <summary>One text for a screen reader, not a group with the same text in it.</summary>
    protected override AutomationPeer OnCreateAutomationPeer() => new PillPeer(this);

    private sealed class PillPeer(StatusPill owner) : FrameworkElementAutomationPeer(owner)
    {
        protected override AutomationControlType GetAutomationControlTypeCore() => AutomationControlType.Text;
        protected override string GetClassNameCore() => nameof(StatusPill);
        protected override List<AutomationPeer>? GetChildrenCore() => null;
    }

    private static void OnVisualChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
    {
        if (d is StatusPill pill) pill.ApplyVisual();
    }

    private void ApplyVisual()
    {
        var (bgKey, borderKey, fgKey, defaultLabel) = Kind switch
        {
            StatusPillKind.Works => ("StatusWorksBgBrush", "StatusWorksBorderBrush", "StatusWorksFgBrush", Strings.StatusWorks),
            StatusPillKind.Partial => ("StatusPartialBgBrush", "StatusPartialBorderBrush", "StatusPartialFgBrush", Strings.StatusPartial),
            StatusPillKind.Broken => ("StatusBrokenBgBrush", "StatusBrokenBorderBrush", "StatusBrokenFgBrush", Strings.StatusBroken),
            StatusPillKind.Running => ("StatusRunningBgBrush", "StatusRunningBorderBrush", "StatusRunningFgBrush", Strings.StatusRunning),
            StatusPillKind.Background => ("StatusInfoBgBrush", "StatusInfoBorderBrush", "StatusInfoFgBrush", Strings.StatusInBackground),
            StatusPillKind.Info => ("StatusInfoBgBrush", "StatusInfoBorderBrush", "StatusInfoFgBrush", Strings.StatusInfo),
            _ => ("StatusUntestedBgBrush", "StatusUntestedBorderBrush", "StatusUntestedFgBrush", Strings.StatusUntested)
        };

        PillBorder.SetResourceReference(Border.BackgroundProperty, bgKey);
        PillBorder.SetResourceReference(Border.BorderBrushProperty, borderKey);
        LabelText.SetResourceReference(TextBlock.ForegroundProperty, fgKey);
        StandardIconPath.SetResourceReference(Shape.StrokeProperty, fgKey);
        DashedCirclePath.SetResourceReference(Shape.StrokeProperty, fgKey);
        FilledIconPath.SetResourceReference(Shape.FillProperty, fgKey);

        StandardIconPath.Visibility = Visibility.Collapsed;
        DashedCirclePath.Visibility = Visibility.Collapsed;
        FilledIconPath.Visibility = Visibility.Collapsed;

        switch (Kind)
        {
            case StatusPillKind.Works:
                StandardIconPath.Data = TryFindResource("IconStatusWorks") as Geometry;
                StandardIconPath.Visibility = Visibility.Visible;
                break;
            case StatusPillKind.Partial:
                StandardIconPath.Data = TryFindResource("IconStatusPartial") as Geometry;
                StandardIconPath.Visibility = Visibility.Visible;
                break;
            case StatusPillKind.Broken:
                StandardIconPath.Data = TryFindResource("IconStatusBroken") as Geometry;
                StandardIconPath.Visibility = Visibility.Visible;
                break;
            case StatusPillKind.Running or StatusPillKind.Background:
                FilledIconPath.Visibility = Visibility.Visible;
                break;
            case StatusPillKind.Info:
                StandardIconPath.Data = TryFindResource("IconInfo") as Geometry;
                StandardIconPath.Visibility = Visibility.Visible;
                break;
            default:
                DashedCirclePath.Visibility = Visibility.Visible;
                StandardIconPath.Data = TryFindResource("IconStatusUntestedMark") as Geometry;
                StandardIconPath.Visibility = Visibility.Visible;
                break;
        }

        var text = string.IsNullOrWhiteSpace(CustomText) ? defaultLabel : CustomText;
        LabelText.Text = text;
        AutomationProperties.SetName(this, text);
    }
}
