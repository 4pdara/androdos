using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Text.Json.Serialization;
using System.Windows.Media;
using AndroDos.Core;
using AndroDos.Desktop.Services;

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
    Background,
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
    /// <summary>Check for a new version while AndroDos is open, at most once a day. Off: only on the user's click.</summary>
    public bool AutoUpdatesEnabled { get; set; } = true;
    public DateTimeOffset? LastUpdateCheckUtc { get; set; }
    /// <summary>The version the update window last told of by itself, and when.</summary>
    public string? UpdateShownVersion { get; set; }
    public DateTimeOffset? UpdateShownUtc { get; set; }
    /// <summary>The version whose list of changes was shown last (or that was installed first).</summary>
    public string? LastSeenVersion { get; set; }
    /// <summary>"he", "en" or "fr" once the user chose; null: the language of Windows. Files from before there was a choice
    /// have "he" in them, so whoever used AndroDos in Hebrew keeps it.</summary>
    [JsonPropertyName("Language")]
    public string? ChosenLanguage { get; set; }
    /// <summary>The language in use: "he", "en" or "fr".</summary>
    [JsonIgnore]
    public string Language
    {
        get => UiLanguages.Code(UiLanguages.Choose(ChosenLanguage, UiLanguages.Windows));
        set => ChosenLanguage = value;
    }
    public bool FirstRunCompleted { get; set; }
    /// <summary>X hides AndroDos behind an icon next to the clock and does not close it.</summary>
    public bool CloseToClock { get; set; }
    public bool DefaultStoragePermission { get; set; } = true;
    public bool DefaultNetworkPermission { get; set; } = true;
    public List<string> PinnedAppIds { get; set; } = [];
    /// <summary>Download the compatibility list (at most once a day). Off: no request is made and the
    /// downloaded list is deleted.</summary>
    public bool CompatibilityListEnabled { get; set; } = true;
    /// <summary>Send every mark to the AndroDos team by itself. Null: the user was not asked yet, and nothing is sent.</summary>
    public bool? SendMarks { get; set; }
    /// <summary>The order of the installed apps and how they are shown (an unknown value is the default).</summary>
    public AppSort AppSort { get; set; }
    public AppsLook AppsLook { get; set; }
    /// <summary>The launch logs from before the manager kept the last use were read (<see cref="AppUse.FromLogs"/>).</summary>
    public bool LastUseTakenFromLogs { get; set; }
    public Dictionary<string, PerAppPreferences> AppSettings { get; set; } = new(StringComparer.Ordinal);

    /// <summary>The app's own choice, else that of all the apps (<see cref="LibraryService.DrawsWithCpu"/>).</summary>
    public bool DrawsWithCpu(ManagedApp app) => (AppSettings.TryGetValue(app.Id, out var own) ? own.Graphics : AppGraphicsOverride.SystemDefault) switch
    {
        AppGraphicsOverride.SoftwareCpu => true,
        AppGraphicsOverride.GpuAuto => false,
        _ => Graphics == GraphicsPreference.SoftwareCpu
    };
}

public sealed class PerAppPreferences
{
    public AppGraphicsOverride Graphics { get; set; } = AppGraphicsOverride.SystemDefault;
    /// <summary>When the user last opened the app; only on this computer, and deleted with the app.</summary>
    [JsonConverter(typeof(LenientTimeJson))]
    public DateTimeOffset? LastUsed { get; set; }
}

/// <summary>
/// View-model item for a single installed application card on the Apps screen.
/// </summary>
public sealed class AppCardItem : INotifyPropertyChanged
{
    private bool isPinned;
    private bool isRunning;
    private bool inBackground;
    private bool hasNotice;
    private AppSort shownSort;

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
    public string MarkAutomationName => Strings.CardMarkName(DisplayName, StatusText, StatusSourceText);
    public string MarkToolTip => Strings.CardMarkTip(StatusText, StatusSourceText);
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
    public DateTimeOffset? LastUsed { get; init; }
    /// <summary>The store has this newer version of the app; null: none that is known.</summary>
    public string? UpdateVersion { get; init; }
    public bool HasUpdate => UpdateVersion is not null;
    /// <summary>An app shown as an icon has room for one badge: that it runs comes first.</summary>
    public bool UpdateOnIcon => HasUpdate && !IsRunning;
    public string UpdateText => UpdateVersion is { } version ? Strings.UpdateAppTo(version) : "";
    /// <summary>The APK, the splits and the data together; null until it was counted.</summary>
    public long? TotalBytes { get; set; }
    public AppFacts Facts => new(App.Id, DisplayName, IsPinned, App.InstalledAt, LastUsed, TotalBytes);

    /// <summary>What the list is ordered by, on the card, so that the order explains itself; nothing for the order by name.</summary>
    public string SortNote => shownSort.Key switch
    {
        AppSortKey.Installed => Strings.InstalledOn(FormatHelper.FormatDate(App.InstalledAt)),
        AppSortKey.LastUsed => LastUsed is { } used ? Strings.OpenedOn(FormatHelper.FormatDate(used)) : Strings.NeverOpened,
        AppSortKey.Size => TotalBytes is { } bytes ? Strings.SizeWithData(FormatHelper.FormatBytes(bytes)) : "",
        _ => ""
    };
    public bool HasSortNote => SortNote.Length > 0;
    public string SortNoteOnCard => " • " + SortNote;

    public void ShowSort(AppSort sort)
    {
        shownSort = sort;
        foreach (var changed in new[] { nameof(HasSortNote), nameof(SortNoteOnCard), nameof(Details), nameof(IconDetails), nameof(IconToolTip) }) OnPropertyChanged(changed);
    }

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
            OnPropertyChanged(nameof(IconDetails));
            OnPropertyChanged(nameof(IconToolTip));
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
            OnPropertyChanged(nameof(UpdateOnIcon));
            OnPropertyChanged(nameof(Details));
            OnPropertyChanged(nameof(IconDetails));
            OnPropertyChanged(nameof(IconToolTip));
        }
    }

    /// <summary>It runs and its window is closed.</summary>
    public bool InBackground
    {
        get => inBackground;
        set
        {
            if (inBackground == value) return;
            inBackground = value;
            OnPropertyChanged();
            OnPropertyChanged(nameof(RunningKind));
            OnPropertyChanged(nameof(Details));
            OnPropertyChanged(nameof(IconDetails));
            OnPropertyChanged(nameof(IconToolTip));
        }
    }

    /// <summary>A notification of it waits for the user: a dot on its icon.</summary>
    public bool HasNotice
    {
        get => hasNotice;
        set
        {
            if (hasNotice == value) return;
            hasNotice = value;
            foreach (var changed in new[] { nameof(HasNotice), nameof(BackgroundRowName), nameof(Details), nameof(IconDetails), nameof(IconToolTip) }) OnPropertyChanged(changed);
        }
    }
    public StatusPillKind RunningKind => InBackground ? StatusPillKind.Background : StatusPillKind.Running;
    public string BackgroundRowName => Strings.BackgroundRowName(DisplayName) + (HasNotice ? ", " + Strings.NewNotification : "");
    public string CloseAutomationName => Strings.CloseNamed(DisplayName);

    public string OpenAutomationName => Strings.OpenNamed(DisplayName);
    public string DetailsAutomationName => Strings.DetailsNamed(DisplayName);
    public string ReportAutomationName => Strings.ReportNamed(DisplayName);
    public string MoreAutomationName => Strings.MoreNamed(DisplayName);
    /// <summary>The same when pinned: a screen reader adds "pressed" or "not pressed" by itself.</summary>
    public string PinAutomationName => Strings.PinNamed(DisplayName);
    /// <summary>What the card shows besides the name, for a screen reader that stands on it.</summary>
    public string Details => string.Join(", ", new[] { HasNotice ? Strings.NewNotification : "", !IsRunning ? "" : InBackground ? Strings.StatusInBackground : Strings.StatusRunning, HasUpdate ? Strings.PillUpdate : "", StatusText, Strings.VersionNamed(VersionText), ApkSizeText, SortNote }.Where(x => x.Length > 0));
    /// <summary>The same for an app shown as an icon, where the pin has no button of its own.</summary>
    public string IconDetails => IsPinned ? Strings.PinnedNamed(Details) : Details;
    public string IconToolTip => DisplayName + "\n" + IconDetails;
    public override string ToString() => DisplayName;
    public string PinToolTip => IsPinned
        ? Strings.PinnedTip
        : Strings.PinTip;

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
        (CompatOrigin.User, AppMark.Works) => Strings.StatusWorksWell,
        (CompatOrigin.User, AppMark.Partial) => Strings.StatusPartial,
        (CompatOrigin.User, AppMark.Broken) => Strings.StatusBroken,
        (CompatOrigin.List, AppMark.Works) => Strings.StatusTestedWorks,
        (CompatOrigin.List, AppMark.Partial) => Strings.StatusPartial,
        _ => Strings.StatusUntested
    };

    public static string Source(EffectiveCompatibility compatibility) => compatibility.Origin switch
    {
        CompatOrigin.User => Strings.SourceYourMark,
        CompatOrigin.List when compatibility.Entry?.Source == CompatSource.Ci => Strings.SourceTested,
        CompatOrigin.List => Strings.SourceReports,
        _ => Strings.SourceNone
    };

    public static string MarkLabel(AppMark mark) => mark switch
    {
        AppMark.Works => Strings.StatusWorksWell,
        AppMark.Partial => Strings.StatusPartial,
        _ => Strings.StatusBroken
    };

    public static StatusPillKind PillOf(CompatibilityStatus status) => status switch
    {
        CompatibilityStatus.Works => StatusPillKind.Works,
        CompatibilityStatus.Partial => StatusPillKind.Partial,
        CompatibilityStatus.Broken => StatusPillKind.Broken,
        _ => StatusPillKind.NotTested
    };
}
