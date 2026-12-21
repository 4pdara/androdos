using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows.Media;
using AndroDos.Core;

namespace AndroDos.Desktop.Models;

public enum ThemeMode
{
    System,
    Light,
    Dark
}

public enum GraphicsPreference
{
    GpuAuto,
    SoftwareCpu
}

public enum AppGraphicsOverride
{
    SystemDefault,
    GpuAuto,
    SoftwareCpu
}

/// <summary>
/// Compatibility values matching the approved design.
/// Because Core does not carry a compatibility database yet, all installed apps
/// default honestly to NotTested ("לא נבדק עדיין").
/// </summary>
public enum CompatibilityStatus
{
    Works,
    Partial,
    Broken,
    NotTested
}

public enum StatusPillKind
{
    Works,
    Partial,
    Broken,
    NotTested,
    Running,
    Info
}

public enum StatusFilterKind
{
    All,
    Works,
    Partial,
    Broken,
    NotTested
}

/// <summary>
/// Desktop-only UI preferences stored alongside Core's settings.json (in desktop-ui.json)
/// so AndroDos.Core's Settings record and CLI remain untouched.
/// </summary>
public sealed class DesktopPreferences
{
    public ThemeMode Theme { get; set; } = ThemeMode.Light;
    public GraphicsPreference Graphics { get; set; } = GraphicsPreference.GpuAuto;
    public bool AutoUpdatesEnabled { get; set; } = true;
    public string Language { get; set; } = "he";
    public bool FirstRunCompleted { get; set; }
    public bool DefaultStoragePermission { get; set; } = true;
    public bool DefaultNetworkPermission { get; set; } = true;
    public bool DefaultCameraPermission { get; set; }
    public bool DefaultMicrophonePermission { get; set; }
    public List<string> PinnedAppIds { get; set; } = [];
    public Dictionary<string, PerAppPreferences> AppSettings { get; set; } = new(StringComparer.Ordinal);
}

public sealed class PerAppPreferences
{
    public AppGraphicsOverride Graphics { get; set; } = AppGraphicsOverride.SystemDefault;
}

/// <summary>
/// View-model item for a single installed application card on the Apps screen.
/// </summary>
public sealed class AppCardItem : INotifyPropertyChanged
{
    private bool isPinned;
    private bool isRunning;

    public AppCardItem(
        ManagedApp app,
        CompatibilityStatus status,
        ImageSource? icon,
        string monogramLetter,
        int paletteIndex,
        string apkSizeText,
        bool isPinned,
        bool isRunning)
    {
        App = app;
        Status = status;
        Icon = icon;
        MonogramLetter = monogramLetter;
        PaletteIndex = paletteIndex;
        ApkSizeText = apkSizeText;
        this.isPinned = isPinned;
        this.isRunning = isRunning;
    }

    public ManagedApp App { get; }
    public CompatibilityStatus Status { get; }
    public ImageSource? Icon { get; }
    public bool HasIcon => Icon is not null;
    public string MonogramLetter { get; }
    public int PaletteIndex { get; }
    public string DisplayName => App.DisplayName;
    public string Package => App.Identity.Package;
    public string VersionText => string.IsNullOrWhiteSpace(App.Identity.VersionName)
        ? App.Identity.VersionCode.ToString()
        : App.Identity.VersionName;
    public string ApkSizeText { get; }

    public StatusPillKind PillKind => Status switch
    {
        CompatibilityStatus.Works => StatusPillKind.Works,
        CompatibilityStatus.Partial => StatusPillKind.Partial,
        CompatibilityStatus.Broken => StatusPillKind.Broken,
        _ => StatusPillKind.NotTested
    };

    public bool IsPinned
    {
        get => isPinned;
        set
        {
            if (isPinned == value) return;
            isPinned = value;
            OnPropertyChanged();
            OnPropertyChanged(nameof(PinAutomationName));
            OnPropertyChanged(nameof(PinToolTip));
        }
    }

    public bool IsRunning
    {
        get => isRunning;
        set
        {
            if (isRunning == value) return;
            isRunning = value;
            OnPropertyChanged();
        }
    }

    public string OpenAutomationName => $"פתח את {DisplayName}";
    public string DetailsAutomationName => $"פתח פרטים עבור {DisplayName}";
    public string ReportAutomationName => $"דווח על תקלה ב־{DisplayName}";
    public string MoreAutomationName => $"פעולות נוספות עבור {DisplayName}";
    public string PinAutomationName => IsPinned
        ? $"הסר הצמדה עבור {DisplayName}"
        : $"הצמד לראש הרשימה — {DisplayName}";
    public string PinToolTip => IsPinned
        ? "מוצמד לראש הרשימה — לחצו להסרת הצמדה"
        : "הצמד לראש הרשימה";

    public event PropertyChangedEventHandler? PropertyChanged;

    private void OnPropertyChanged([CallerMemberName] string? propertyName = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
}
