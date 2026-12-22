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
/// Compatibility values matching the approved design. An app's status comes from the user's own
/// mark, else from the downloaded compatibility list (AndroDos.Core <see cref="Compatibility.Resolve"/>),
/// else NotTested ("לא נבדק עדיין").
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
    /// <summary>Check for a new version at start, at most once a day. Off: only on the user's click.</summary>
    public bool AutoUpdatesEnabled { get; set; } = true;
    public DateTimeOffset? LastUpdateCheckUtc { get; set; }
    /// <summary>The version whose list of changes was shown last (or that was installed first).</summary>
    public string? LastSeenVersion { get; set; }
    public string Language { get; set; } = "he";
    public bool FirstRunCompleted { get; set; }
    public bool DefaultStoragePermission { get; set; } = true;
    public bool DefaultNetworkPermission { get; set; } = true;
    public List<string> PinnedAppIds { get; set; } = [];
    /// <summary>Download the compatibility list (at most once a day). Off: no request is made and the
    /// downloaded list is deleted.</summary>
    public bool CompatibilityListEnabled { get; set; } = true;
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
        EffectiveCompatibility compatibility,
        ImageSource? icon,
        string monogramLetter,
        int paletteIndex,
        string apkSizeText,
        bool isPinned,
        bool isRunning)
    {
        App = app;
        Compatibility = compatibility;
        Status = CompatibilityText.StatusOf(compatibility);
        Icon = icon;
        MonogramLetter = monogramLetter;
        PaletteIndex = paletteIndex;
        ApkSizeText = apkSizeText;
        this.isPinned = isPinned;
        this.isRunning = isRunning;
    }

    public ManagedApp App { get; }
    public EffectiveCompatibility Compatibility { get; }
    public CompatibilityStatus Status { get; }
    public AppMark? UserMark => App.Mark;
    /// <summary>The badge's words: "עובד טוב" (your mark), "נבדק ועובד" (the list), "לא נבדק עדיין"...</summary>
    public string StatusText => CompatibilityText.Label(Compatibility);
    public string StatusSourceText => CompatibilityText.Source(Compatibility);
    public string MarkAutomationName => $"סימון תאימות עבור {DisplayName}. מצב נוכחי: {StatusText}, {StatusSourceText}. לחצו כדי לסמן";
    public string MarkToolTip => $"{StatusText} ({StatusSourceText}). לחצו כדי לסמן אם האפליקציה עובדת.";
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
            OnPropertyChanged(nameof(Details));
        }
    }

    public string OpenAutomationName => $"פתח את {DisplayName}";
    public string DetailsAutomationName => $"פתח פרטים עבור {DisplayName}";
    public string ReportAutomationName => $"דווח על תקלה ב־{DisplayName}";
    public string MoreAutomationName => $"פעולות נוספות עבור {DisplayName}";
    /// <summary>The same when pinned: a screen reader adds "pressed" or "not pressed" by itself.</summary>
    public string PinAutomationName => $"הצמד לראש הרשימה את {DisplayName}";
    /// <summary>What the card shows besides the name, for a screen reader that stands on it.</summary>
    public string Details => string.Join(", ", new[] { IsRunning ? "פועל כעת" : "", StatusText, "גרסה " + VersionText, ApkSizeText }.Where(x => x.Length > 0));
    public override string ToString() => DisplayName;
    public string PinToolTip => IsPinned
        ? "מוצמד לראש הרשימה — לחצו להסרת הצמדה"
        : "הצמד לראש הרשימה";

    public event PropertyChangedEventHandler? PropertyChanged;

    private void OnPropertyChanged([CallerMemberName] string? propertyName = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
}

/// <summary>Hebrew words for an app's compatibility status and where it comes from.</summary>
public static class CompatibilityText
{
    public static CompatibilityStatus StatusOf(EffectiveCompatibility compatibility) => compatibility.Mark switch
    {
        AppMark.Works => CompatibilityStatus.Works,
        AppMark.Partial => CompatibilityStatus.Partial,
        AppMark.Broken => CompatibilityStatus.Broken,
        _ => CompatibilityStatus.NotTested
    };

    public static string Label(EffectiveCompatibility compatibility) => (compatibility.Origin, compatibility.Mark) switch
    {
        (CompatOrigin.User, AppMark.Works) => "עובד טוב",
        (CompatOrigin.User, AppMark.Partial) => "עובד חלקית",
        (CompatOrigin.User, AppMark.Broken) => "לא עובד",
        (CompatOrigin.List, AppMark.Works) => "נבדק ועובד",
        (CompatOrigin.List, AppMark.Partial) => "עובד חלקית",
        _ => "לא נבדק עדיין"
    };

    public static string Source(EffectiveCompatibility compatibility) => compatibility.Origin switch
    {
        CompatOrigin.User => "הסימון שלך",
        CompatOrigin.List when compatibility.Entry?.Source == CompatSource.Ci => "מרשימת התאימות: נבדק בבדיקות האוטומטיות של AndroDos",
        CompatOrigin.List => "מרשימת התאימות: לפי דיווחי משתמשים",
        _ => "אין סימון ואין נתון ברשימת התאימות"
    };

    public static string MarkLabel(AppMark mark) => mark switch
    {
        AppMark.Works => "עובד טוב",
        AppMark.Partial => "עובד חלקית",
        _ => "לא עובד"
    };

    public static StatusPillKind PillOf(CompatibilityStatus status) => status switch
    {
        CompatibilityStatus.Works => StatusPillKind.Works,
        CompatibilityStatus.Partial => StatusPillKind.Partial,
        CompatibilityStatus.Broken => StatusPillKind.Broken,
        _ => StatusPillKind.NotTested
    };
}
