using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using AndroDos.Core;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Views;

public partial class AppDetailsView : UserControl
{
    private ManagedApp? currentApp;
    private string currentDataPath = string.Empty;
    private AppPaths? currentPaths;
    private bool syncing;

    public AppDetailsView()
    {
        InitializeComponent();
    }

    public ManagedApp? CurrentApp => currentApp;

    public event Action? BackRequested;
    public event Action<ManagedApp>? LaunchRequested;
    public event Action<ManagedApp, bool>? PinToggled;
    public event Action<ManagedApp>? ReportRequested;
    public event Action<ManagedApp>? RemoveRequested;
    public event Action<ManagedApp>? CopyFilesRequested;
    public event Action<ManagedApp>? OpenFilesRequested;
    public event Action<ManagedApp>? ClearDataRequested;
    public event Action<ManagedApp, AppGraphicsOverride>? GraphicsOverrideChanged;
    public event Action<string>? StatusMessage;
    /// <summary>The user chose a mark (null: clear it).</summary>
    public event Action<ManagedApp, AppMark?>? MarkRequested;
    public event Action<ManagedApp>? WorksReportRequested;
    /// <summary>The user chose a window mode.</summary>
    public event Action<ManagedApp, AppWindowMode>? WindowModeRequested;
    /// <summary>The user asked to forget the window size and position kept from earlier runs.</summary>
    public event Action<ManagedApp>? WindowResetRequested;
    /// <summary>The user decided about the microphone, location or camera for the app.</summary>
    public event Action<ManagedApp, AppDevice, DeviceDecision>? DeviceDecisionRequested;
    /// <summary>The user decided about the app's notifications.</summary>
    public event Action<ManagedApp, DeviceDecision>? NotificationDecisionRequested;

    public void BindApp(
        ManagedApp app,
        AppPaths paths,
        ApkIconLoader iconLoader,
        bool isPinned,
        bool isRunning,
        AppGraphicsOverride graphicsOverride,
        EffectiveCompatibility compatibility,
        bool windowPlacementSaved = false)
    {
        currentApp = app;
        syncing = true;
        try
        {
            var info = app.Identity;
            var apkPath = paths.Apk(app.Sha256);
            currentDataPath = paths.Data(app);
            currentPaths = paths;

            AppNameTitle.Text = app.DisplayName;
            var status = CompatibilityText.StatusOf(compatibility);
            StatusBadge.Kind = CompatibilityText.PillOf(status);
            StatusBadge.CustomText = CompatibilityText.Label(compatibility);
            MarkWorksRadio.IsChecked = app.Mark == AppMark.Works;
            MarkPartialRadio.IsChecked = app.Mark == AppMark.Partial;
            MarkBrokenRadio.IsChecked = app.Mark == AppMark.Broken;
            MarkNoneRadio.IsChecked = app.Mark is null;
            SendWorksReportButton.Visibility = app.Mark is AppMark.Works or AppMark.Partial ? Visibility.Visible : Visibility.Collapsed;
            RunningBadge.Visibility = isRunning ? Visibility.Visible : Visibility.Collapsed;

            PackageIdMeta.Text = info.Package;
            VersionMeta.Text = string.IsNullOrWhiteSpace(info.VersionName)
                ? info.VersionCode.ToString()
                : $"{info.VersionName} ({info.VersionCode})";
            var apkSize = FormatHelper.GetFileSizeText(apkPath);
            SizeMeta.Text = apkSize;
            InstalledDateMeta.Text = $"הותקנה ב־{FormatHelper.FormatHebrewDate(app.InstalledAt)}"
                + (app.FirstImportedAt is null ? "" : $", עודכנה ב־{FormatHelper.FormatHebrewDate(app.ImportedAt)}");

            var icon = iconLoader.TryLoadIcon(app, paths);
            if (icon is not null)
            {
                AppIconImage.Source = icon;
                AppIconBorder.Visibility = Visibility.Visible;
                AppTileBorder.Visibility = Visibility.Collapsed;
            }
            else
            {
                AppIconBorder.Visibility = Visibility.Collapsed;
                AppTileBorder.Visibility = Visibility.Visible;
                AppTileLetter.Text = ApkIconLoader.GetMonogramLetter(app.DisplayName, info.Package);
                var paletteIndex = ApkIconLoader.GetPaletteIndex(info.Package);
                AppTileBorder.SetResourceReference(Border.BackgroundProperty, $"Tile{paletteIndex}BgBrush");
                AppTileBorder.SetResourceReference(Border.BorderBrushProperty, $"Tile{paletteIndex}BorderBrush");
                AppTileLetter.SetResourceReference(TextBlock.ForegroundProperty, $"Tile{paletteIndex}FgBrush");
            }

            UpdatePinVisual(isPinned);

            var explanation = compatibility.Origin switch
            {
                CompatOrigin.User => $"סימנת את האפליקציה כ״{CompatibilityText.Label(compatibility)}״. הסימון שלך גובר על רשימת התאימות, ואפשר לשנות או לנקות אותו כאן.",
                CompatOrigin.List when compatibility.Entry?.Source == CompatSource.Ci =>
                    $"לפי רשימת התאימות של AndroDos (עודכנה {compatibility.Entry.Updated}): \"{CompatibilityText.Label(compatibility)}\". הגרסה והחותם של קובץ ה־APK שלך זהים לאלה שנבדקו בבדיקות האוטומטיות.",
                CompatOrigin.List =>
                    $"לפי רשימת התאימות של AndroDos (עודכנה {compatibility.Entry?.Updated}): \"{CompatibilityText.Label(compatibility)}\", לפי דיווחים של משתמשים על אותה אפליקציה ואותו חותם.",
                _ => "לאפליקציה זו אין עדיין נתוני תאימות מאומתים ב־AndroDos ולכן היא מסומנת כ״לא נבדק עדיין״. אחרי שתנסו אותה, אפשר לסמן כאן איך היא עובדת. אם נתקלתם בבעיה, אפשר ליצור דוח תקלה."
            };
            CompatibilityExplanationText.Text = FormatHelper.HasNoX64Code(info.Abis)
                ? explanation + $" שימו לב: קובץ ה־APK נבנה ל־ARM או ל־32 ביט בלבד ({info.Abis}), ולכן האפליקציה לא תיפתח ב־AndroDos."
                : explanation;

            if (info.Internet)
            {
                NetworkPermCaption.Text = "האפליקציה ביקשה android.permission.INTERNET במניפסט, ולכן מקבלת גישת רשת בתוך AppContainer.";
                NetworkPermPill.Kind = StatusPillKind.Info;
                NetworkPermPill.CustomText = "מופעל (לפי מניפסט)";
            }
            else
            {
                NetworkPermCaption.Text = "האפליקציה אינה מבקשת גישה לרשת במניפסט — Windows חוסם כל גישה לאינטרנט.";
                NetworkPermPill.Kind = StatusPillKind.Works;
                NetworkPermPill.CustomText = "חסום";
            }

            BindWindowMode(app.WindowMode, windowPlacementSaved);
            RefreshDevices();

            GraphicsOverrideCombo.SelectedIndex = graphicsOverride switch
            {
                AppGraphicsOverride.GpuAuto => 1,
                AppGraphicsOverride.SoftwareCpu => 2,
                _ => 0
            };

            var dataBytes = FormatHelper.GetDirectorySizeBytes(currentDataPath);
            DataFolderLabel.Text = $"תיקיית נתוני האפליקציה ({apkSize} APK • {FormatHelper.FormatBytes(dataBytes)} נתונים מקומיים)";
            DataFolderPathText.Text = currentDataPath;

            KvPackageText.Text = info.Package;
            KvSdkText.Text = $"SDK {info.MinSdk} / SDK {info.TargetSdk}";
            KvAbiText.Text = FormatHelper.DescribeAbis(info.Abis);
            KvSignatureEngineText.Text = $"{(info.Scheme == 1 ? "חתימת JAR ישנה (v1)" : $"APK Signature Scheme v{info.Scheme}")} • מנוע {app.Engine}";

            SignerShaText.Text = FormatHelper.FormatSha256(info.Signers);
            ApkShaText.Text = FormatHelper.FormatSha256(app.Sha256);
        }
        finally
        {
            syncing = false;
        }
    }

    /// <summary>Reads the decisions again: the engine's question may have been answered meanwhile.</summary>
    public void RefreshDevices()
    {
        if (currentApp is not { } app || currentPaths is not { } paths) return;
        try
        {
            var permissions = ApkFiles.ReadManifest(paths.Apk(app.Sha256)).Permissions;
            BindDevices(DeviceAccess.Requested(permissions), DeviceAccess.Read(paths, app));
            BindNotifications(AppNotifications.Asks(app), permissions.Contains(AppNotifications.Permission), AppNotifications.Read(paths, app));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            BindDevices(null, null);
            BindNotifications(false, false, null);
        }
    }

    /// <summary>The app's notifications. Asks: an app for Android 13 or newer, which shows none before its user
    /// agreed, and none at all when its manifest does not request them. Without a decision nothing can be chosen.</summary>
    public void BindNotifications(bool asks, bool requested, DeviceDecision? decision)
    {
        var before = syncing;
        syncing = true;
        try
        {
            var open = decision is not null && (requested || !asks);
            NotificationsAskRadio.IsChecked = open && decision == DeviceDecision.Unasked;
            NotificationsAllowedRadio.IsChecked = open && decision == DeviceDecision.Allowed;
            NotificationsDeniedRadio.IsChecked = open && decision == DeviceDecision.Denied;
            NotificationsAskRadio.Visibility = asks ? Visibility.Visible : Visibility.Collapsed;
            NotificationAccessChoices.Visibility = open ? Visibility.Visible : Visibility.Collapsed;
            NotificationAccessCaption.Text = decision is null ? "לא ניתן לקרוא את ההחלטה השמורה."
                : !open ? "האפליקציה הזו לא מבקשת להציג התראות, ולכן הן חסומות."
                : NotificationExplanation(decision.Value);
        }
        finally { syncing = before; }
    }

    private static string NotificationExplanation(DeviceDecision decision) => decision switch
    {
        DeviceDecision.Allowed => "האפליקציה יכולה להציג התראות ב־Windows כשהיא פועלת. אפשר לכבות גם בהגדרות ההתראות של Windows.",
        DeviceDecision.Denied => "האפליקציה לא מציגה התראות ב־Windows.",
        _ => "אין התראות עד שתחליטו: AndroDos ישאל כשהאפליקציה תבקש."
    };

    private void NotificationRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var decision = sender == NotificationsAllowedRadio ? DeviceDecision.Allowed
            : sender == NotificationsDeniedRadio ? DeviceDecision.Denied : DeviceDecision.Unasked;
        NotificationAccessCaption.Text = NotificationExplanation(decision);
        NotificationDecisionRequested?.Invoke(currentApp, decision);
    }

    /// <summary>For the smoke run: the choices on screen and the chosen one.</summary>
    public string NotificationChoicesText => !NotificationAccessChoices.IsVisible ? "" : (NotificationsAskRadio.IsVisible ? "ask/" : "") + "allowed/denied=" +
        (NotificationsAllowedRadio.IsChecked == true ? "allowed" : NotificationsDeniedRadio.IsChecked == true ? "denied" : NotificationsAskRadio.IsChecked == true ? "ask" : "none");

    /// <summary>The three devices: what the app asks for and what the user decided. Without the facts (a file that
    /// cannot be read) nothing can be chosen.</summary>
    public void BindDevices(IReadOnlySet<AppDevice>? requested, IReadOnlyDictionary<AppDevice, DeviceDecision>? decisions)
    {
        var before = syncing;
        syncing = true;
        try
        {
            foreach (var device in DeviceAccess.All)
            {
                var row = DeviceRow(device);
                var known = requested is not null && decisions is not null;
                var wanted = known && requested!.Contains(device);
                var decision = known ? decisions![device] : DeviceDecision.Unasked;
                row.Ask.IsChecked = wanted && decision == DeviceDecision.Unasked;
                row.Allowed.IsChecked = wanted && decision == DeviceDecision.Allowed;
                row.Denied.IsChecked = wanted && decision == DeviceDecision.Denied;
                row.Choices.Visibility = wanted ? Visibility.Visible : Visibility.Collapsed;
                row.Caption.Text = !known ? "לא ניתן לקרוא את ההחלטה השמורה."
                    : !wanted ? "האפליקציה הזו לא מבקשת גישה, ולכן היא חסומה."
                    : DeviceExplanation(decision);
            }
        }
        finally { syncing = before; }
    }

    private static string DeviceExplanation(DeviceDecision decision) => decision switch
    {
        DeviceDecision.Allowed => "מותר כשהאפליקציה פועלת. אפשר לבטל בכל רגע, והביטול חל מהשימוש הבא.",
        DeviceDecision.Denied => "חסום, והאפליקציה לא תישאל שוב.",
        _ => "חסום עד שתחליטו: AndroDos ישאל בפעם הראשונה שהאפליקציה תבקש."
    };

    private (RadioButton Ask, RadioButton Allowed, RadioButton Denied, WrapPanel Choices, TextBlock Caption) DeviceRow(AppDevice device) => device switch
    {
        AppDevice.Microphone => (MicrophoneAskRadio, MicrophoneAllowedRadio, MicrophoneDeniedRadio, MicrophoneAccessChoices, MicrophoneAccessCaption),
        AppDevice.Location => (LocationAskRadio, LocationAllowedRadio, LocationDeniedRadio, LocationAccessChoices, LocationAccessCaption),
        _ => (CameraAskRadio, CameraAllowedRadio, CameraDeniedRadio, CameraAccessChoices, CameraAccessCaption)
    };

    private void DeviceRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        foreach (var device in DeviceAccess.All)
        {
            var row = DeviceRow(device);
            var decision = sender == row.Ask ? DeviceDecision.Unasked : sender == row.Allowed ? DeviceDecision.Allowed
                : sender == row.Denied ? DeviceDecision.Denied : (DeviceDecision?)null;
            if (decision is null) continue;
            row.Caption.Text = DeviceExplanation(decision.Value);
            DeviceDecisionRequested?.Invoke(currentApp, device, decision.Value);
        }
    }

    /// <summary>For the smoke run: the chosen decision of each device whose choices are on screen.</summary>
    public string DeviceChoicesText => string.Join(' ', DeviceAccess.All.Select(x => (Device: x, Row: DeviceRow(x))).Where(x => x.Row.Choices.IsVisible)
        .Select(x => DeviceAccess.EngineName(x.Device) + "=" + (x.Row.Allowed.IsChecked == true ? "allowed" : x.Row.Denied.IsChecked == true ? "denied"
            : x.Row.Ask.IsChecked == true ? "ask" : "none")));
    public FrameworkElement PermissionsCardElement => PermissionsCard;
    public void BringPermissionsIntoView() => PermissionsCard.BringIntoView();

    private void BindWindowMode(AppWindowMode mode, bool placementSaved)
    {
        WindowAutoRadio.IsChecked = mode == AppWindowMode.Automatic;
        WindowPhoneRadio.IsChecked = mode == AppWindowMode.Phone;
        WindowTabletRadio.IsChecked = mode == AppWindowMode.Tablet;
        WindowRegularRadio.IsChecked = mode == AppWindowMode.Regular;
        WindowFullScreenRadio.IsChecked = mode == AppWindowMode.FullScreen;
        WindowModeExplanationText.Text = WindowModeExplanation(mode);
        WindowPlacementText.Text = placementSaved
            ? "שמרנו את הגודל והמיקום שנתתם לחלון, והם ישוחזרו בפתיחה הבאה במצב הזה."
            : "אם תשנו את גודל החלון או תזיזו אותו, הפתיחה הבאה תשחזר את הגודל והמיקום.";
        ResetWindowButton.IsEnabled = placementSaved;
    }

    public static string WindowModeExplanation(AppWindowMode mode) => mode switch
    {
        AppWindowMode.Phone => "טלפון: חלון לאורך בגודל 412 על 915 dp, כמו טלפון נפוץ.",
        AppWindowMode.Tablet => "טאבלט: חלון לרוחב בגודל 1280 על 800 dp.",
        AppWindowMode.Regular => "חלון רגיל: 1280 על 800 dp, במקום ש־Windows בוחרת, כמו בגרסאות הקודמות.",
        AppWindowMode.FullScreen => "מסך מלא: כל המסך, בלי מסגרת. סוגרים את האפליקציה עם Alt+F4.",
        _ => "אוטומטי: האפליקציה נפתחת בחלון בגודל טלפון. משחק או אפליקציה שנעולים לתצוגה לרוחב נפתחים בגודל טלפון לרוחב, ואפליקציה שנועדה רק לטאבלטים נפתחת בחלון רגיל."
    };

    /// <summary>For the smoke run: the window mode choices and the reset control are on screen.</summary>
    public bool WindowModeChoicesRendered => WindowModeChoicesPanel.IsVisible && WindowAutoRadio.IsVisible && WindowPhoneRadio.IsVisible
        && WindowTabletRadio.IsVisible && WindowRegularRadio.IsVisible && WindowFullScreenRadio.IsVisible && ResetWindowButton.IsVisible;
    public string CheckedWindowModeText => WindowAutoRadio.IsChecked == true ? "Automatic"
        : WindowPhoneRadio.IsChecked == true ? "Phone"
        : WindowTabletRadio.IsChecked == true ? "Tablet"
        : WindowRegularRadio.IsChecked == true ? "Regular"
        : WindowFullScreenRadio.IsChecked == true ? "FullScreen" : "";
    public bool WindowResetEnabled => ResetWindowButton.IsEnabled;
    public FrameworkElement WindowModeCardElement => WindowModeCard;
    public void BringWindowModeIntoView() => WindowModeCard.BringIntoView();

    /// <summary>For the smoke run: the mark choices are on screen.</summary>
    public bool MarkChoicesRendered => MarkChoicesPanel.IsVisible && MarkWorksRadio.IsVisible && MarkPartialRadio.IsVisible
        && MarkBrokenRadio.IsVisible && MarkNoneRadio.IsVisible;
    public string CheckedMarkText => MarkWorksRadio.IsChecked == true ? "Works"
        : MarkPartialRadio.IsChecked == true ? "Partial"
        : MarkBrokenRadio.IsChecked == true ? "Broken"
        : MarkNoneRadio.IsChecked == true ? "None" : "";
    public void BringMarkChoicesIntoView() => MarkGroupLabel.BringIntoView(new Rect(0, -120, 10, 320));

    public void SetRunningState(bool isRunning)
    {
        RunningBadge.Visibility = isRunning ? Visibility.Visible : Visibility.Collapsed;
    }

    public void RefreshDataUsage()
    {
        if (currentApp is null || string.IsNullOrWhiteSpace(currentDataPath)) return;
        var dataBytes = FormatHelper.GetDirectorySizeBytes(currentDataPath);
        DataFolderLabel.Text = $"תיקיית נתוני האפליקציה ({SizeMeta.Text} APK • {FormatHelper.FormatBytes(dataBytes)} נתונים מקומיים)";
    }

    private void UpdatePinVisual(bool isPinned)
    {
        PinToggle.IsChecked = isPinned;
        PinToggleLabel.Text = isPinned ? "מוצמד לראש הרשימה" : "הצמד לראש הרשימה";
    }

    private void OnViewSizeChanged(object sender, SizeChangedEventArgs e)
    {
        TechKvGrid.Columns = e.NewSize.Width < 560 ? 1 : 2;
    }

    private void BackButton_Click(object sender, RoutedEventArgs e) => BackRequested?.Invoke();

    private void Launch_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) LaunchRequested?.Invoke(currentApp);
    }

    private void PinToggle_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is null) return;
        var pinned = PinToggle.IsChecked == true;
        UpdatePinVisual(pinned);
        PinToggled?.Invoke(currentApp, pinned);
    }

    private void Report_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) ReportRequested?.Invoke(currentApp);
    }

    private void MarkRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        AppMark? mark = sender == MarkWorksRadio ? AppMark.Works
            : sender == MarkPartialRadio ? AppMark.Partial
            : sender == MarkBrokenRadio ? AppMark.Broken
            : null;
        if (mark == currentApp.Mark) return;
        MarkRequested?.Invoke(currentApp, mark);
    }

    private void WindowModeRadio_Checked(object sender, RoutedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var mode = sender == WindowPhoneRadio ? AppWindowMode.Phone
            : sender == WindowTabletRadio ? AppWindowMode.Tablet
            : sender == WindowRegularRadio ? AppWindowMode.Regular
            : sender == WindowFullScreenRadio ? AppWindowMode.FullScreen
            : AppWindowMode.Automatic;
        if (mode == currentApp.WindowMode) return;
        WindowModeExplanationText.Text = WindowModeExplanation(mode);
        WindowModeRequested?.Invoke(currentApp, mode);
    }

    private void ResetWindow_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) WindowResetRequested?.Invoke(currentApp);
    }

    private void SendWorksReport_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) WorksReportRequested?.Invoke(currentApp);
    }

    private void Remove_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) RemoveRequested?.Invoke(currentApp);
    }

    private void GraphicsOverrideCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (syncing || currentApp is null) return;
        var next = GraphicsOverrideCombo.SelectedIndex switch
        {
            1 => AppGraphicsOverride.GpuAuto,
            2 => AppGraphicsOverride.SoftwareCpu,
            _ => AppGraphicsOverride.SystemDefault
        };
        GraphicsOverrideChanged?.Invoke(currentApp, next);
    }

    private void OpenDataFolder_Click(object sender, RoutedEventArgs e)
    {
        if (string.IsNullOrWhiteSpace(currentDataPath)) return;
        try
        {
            Directory.CreateDirectory(currentDataPath);
            Process.Start(new ProcessStartInfo(currentDataPath) { UseShellExecute = true });
        }
        catch (Exception error)
        {
            StatusMessage?.Invoke("לא ניתן לפתוח את תיקיית הנתונים: " + error.Message);
        }
    }

    private void CopyFiles_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) CopyFilesRequested?.Invoke(currentApp);
    }

    private void OpenFiles_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) OpenFilesRequested?.Invoke(currentApp);
    }

    private void ClearAppData_Click(object sender, RoutedEventArgs e)
    {
        if (currentApp is not null) ClearDataRequested?.Invoke(currentApp);
    }

    private void CopySignerHash_Click(object sender, RoutedEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(SignerShaText.Text))
        {
            Clipboard.SetText(SignerShaText.Text);
            StatusMessage?.Invoke("טביעת האצבע של החותם הועתקה ללוח.");
        }
    }

    private void CopyApkHash_Click(object sender, RoutedEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(ApkShaText.Text))
        {
            Clipboard.SetText(ApkShaText.Text);
            StatusMessage?.Invoke("מזהה ה־SHA-256 של קובץ ה־APK הועתק ללוח.");
        }
    }
}
