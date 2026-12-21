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
    public event Action<ManagedApp>? ClearDataRequested;
    public event Action<ManagedApp, AppGraphicsOverride>? GraphicsOverrideChanged;
    public event Action<string>? StatusMessage;
    /// <summary>The user chose a mark (null: clear it).</summary>
    public event Action<ManagedApp, AppMark?>? MarkRequested;
    public event Action<ManagedApp>? WorksReportRequested;

    public void BindApp(
        ManagedApp app,
        AppPaths paths,
        ApkIconLoader iconLoader,
        bool isPinned,
        bool isRunning,
        AppGraphicsOverride graphicsOverride,
        EffectiveCompatibility compatibility)
    {
        currentApp = app;
        syncing = true;
        try
        {
            var info = app.Identity;
            var apkPath = paths.Apk(app.Sha256);
            currentDataPath = paths.Data(app);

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
            InstalledDateMeta.Text = $"הותקנה ב־{FormatHelper.FormatHebrewDate(app.ImportedAt)}";

            var icon = iconLoader.TryLoadIcon(app.Sha256, apkPath);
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
            CompatibilityExplanationText.Text = FormatHelper.IsArmOnlyAbi(info.Abis)
                ? explanation + $" שימו לב: קובץ ה־APK כולל קוד ARM בלבד ({info.Abis}), שאינו נתמך עדיין במנוע x64."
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
            KvSignatureEngineText.Text = $"APK Signature Scheme v{info.Scheme} • מנוע {app.Engine}";

            SignerShaText.Text = FormatHelper.FormatSha256(info.Signers);
            ApkShaText.Text = FormatHelper.FormatSha256(app.Sha256);
        }
        finally
        {
            syncing = false;
        }
    }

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
