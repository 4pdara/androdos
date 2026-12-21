using System.IO;
using System.Reflection;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;
using AndroDos.Core;
using AndroDos.Desktop.Dialogs;
using AndroDos.Desktop.Models;
using ThemeMode = AndroDos.Desktop.Models.ThemeMode;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop;

public partial class MainWindow : Window
{
    private readonly LibraryService library;
    private readonly DesktopPreferencesStore prefsStore;
    private readonly ApkIconLoader iconLoader = new();
    private readonly HashSet<string> runningAppIds = new(StringComparer.Ordinal);
    private readonly DesktopPreferences prefs;
    private bool busy;

    public MainWindow(string? root, string? smokeOutput)
    {
        InitializeComponent();
        Icon = ThemeManager.CreateWindowIcon();

        var paths = new AppPaths(root);
        library = new LibraryService(paths);
        // The engine installer's program folder is found without asking (docs/INSTALLER.md);
        // a folder the user chose in Settings is kept.
        if (!library.EngineConfigured() && EngineBundle.FindInstalled() is { } installed)
            library.SaveSettings(library.Settings with { EngineBundle = installed.Root });
        prefsStore = new DesktopPreferencesStore(paths);
        prefs = prefsStore.Load();

        // Sync initial theme (honouring Windows High Contrast automatically).
        App.Theme.Initialize(prefs.Theme);
        App.Theme.ThemeChanged += OnThemeChanged;

        var version = Assembly.GetExecutingAssembly().GetName().Version;
        var versionLabel = version is not null ? $"{version.Major}.{version.Minor}.{version.Build}" : "0.2.0";
        VersionText.Text = $"גרסה {versionLabel} • Windows x64";

        library.Status += value => Dispatcher.InvokeAsync(() => StatusText.Text = value);

        WireEvents();
        RefreshAll();

        // Show First Run only for interactive first launches (never blocking automated smoke runs).
        if (smokeOutput is null && !prefs.FirstRunCompleted && library.Apps.Count == 0)
        {
            ShowFirstRun();
        }
        else
        {
            ShowAppsPage();
        }

        Closed += (_, _) =>
        {
            App.Theme.ThemeChanged -= OnThemeChanged;
            library.Dispose();
        };

        if (smokeOutput is not null)
        {
            ContentRendered += async (_, _) => await RunSmokeCaptureAsync(smokeOutput);
        }
    }

    private void WireEvents()
    {
        // Apps page events
        AppsPage.InstallRequested += async () =>
        {
            ShowInstallPage();
            await InstallPage.PromptAndInspectAsync();
        };
        AppsPage.ApkFileDropped += async file =>
        {
            ShowInstallPage();
            await InstallPage.InspectFileAsync(file);
        };
        AppsPage.LaunchRequested += async app => await LaunchAppAsync(app);
        AppsPage.DetailsRequested += ShowDetailsPage;
        AppsPage.ReportRequested += OpenReportDialog;
        AppsPage.RemoveRequested += async app => await RemoveAppAsync(app);
        AppsPage.PinToggled += OnPinToggled;
        AppsPage.ConfigureEngineRequested += ShowSettingsPage;
        AppsPage.OpenFirstRunGuideRequested += ShowFirstRun;
        AppsPage.RetryWithSoftwareRenderingRequested += async app =>
        {
            SetAppGraphicsOverride(app, AppGraphicsOverride.SoftwareCpu);
            AppsPage.ClearCrashBanner();
            await LaunchAppAsync(app);
        };

        // Install page events
        InstallPage.InstallConfirmed += async (file, displayName) => await CommitInstallAsync(file, displayName);
        InstallPage.Cancelled += ShowAppsPage;
        InstallPage.ConfigureEngineRequested += ShowSettingsPage;
        InstallPage.StatusMessage += msg => StatusText.Text = msg;

        // App Details page events
        DetailsPage.BackRequested += ShowAppsPage;
        DetailsPage.LaunchRequested += async app => await LaunchAppAsync(app);
        DetailsPage.PinToggled += OnPinToggled;
        DetailsPage.ReportRequested += OpenReportDialog;
        DetailsPage.RemoveRequested += async app => await RemoveAppAsync(app);
        DetailsPage.ClearDataRequested += async app => await ClearAppDataAsync(app);
        DetailsPage.GraphicsOverrideChanged += SetAppGraphicsOverride;
        DetailsPage.StatusMessage += msg => StatusText.Text = msg;

        // Settings page events
        SettingsPage.EngineFolderSelected += OnEngineFolderSelected;
        SettingsPage.ThemeChanged += OnUserThemeSelected;
        SettingsPage.GraphicsChanged += OnGraphicsPreferenceChanged;
        SettingsPage.AutoUpdatesChanged += OnAutoUpdatesChanged;
        SettingsPage.LanguageChanged += OnLanguageChanged;
        SettingsPage.DefaultPermissionsChanged += OnDefaultPermissionsChanged;
        SettingsPage.ExportDiagnosticsRequested += ExportDiagnostics;
        SettingsPage.AccessibilityRequested += OpenAccessibilityDialog;
        SettingsPage.PrivacyRequested += OpenPrivacyDialog;
        SettingsPage.TermsRequested += OpenTermsDialog;
        SettingsPage.StatusMessage += msg => StatusText.Text = msg;

        // First Run overlay events
        FirstRunOverlay.ThemeChanged += OnUserThemeSelected;
        FirstRunOverlay.AutoUpdatesChanged += OnAutoUpdatesChanged;
        FirstRunOverlay.LanguageChanged += OnLanguageChanged;
        FirstRunOverlay.PickFirstApkRequested += async () =>
        {
            CompleteFirstRun();
            ShowInstallPage();
            await InstallPage.PromptAndInspectAsync();
        };
        FirstRunOverlay.ContinueHomeRequested += () =>
        {
            CompleteFirstRun();
            ShowAppsPage();
        };
        FirstRunOverlay.AccessibilityRequested += OpenAccessibilityDialog;
        FirstRunOverlay.PrivacyRequested += OpenPrivacyDialog;
        FirstRunOverlay.TermsRequested += OpenTermsDialog;
    }

    private void OnThemeChanged()
    {
        SettingsPage.BindState(library, prefs, App.Theme.IsHighContrastActive);
    }

    private void RefreshAll()
    {
        var configured = library.EngineConfigured();
        var pinnedSet = new HashSet<string>(prefs.PinnedAppIds, StringComparer.Ordinal);

        // Core has no compatibility database yet: honestly mark every installed app as NotTested ("לא נבדק עדיין").
        var cards = library.Apps.Select(app =>
        {
            var apkPath = library.Paths.Apk(app.Sha256);
            var icon = iconLoader.TryLoadIcon(app.Sha256, apkPath);
            var letter = ApkIconLoader.GetMonogramLetter(app.DisplayName, app.Identity.Package);
            var paletteIndex = ApkIconLoader.GetPaletteIndex(app.Identity.Package);
            var sizeText = FormatHelper.GetFileSizeText(apkPath);
            return new AppCardItem(
                app,
                CompatibilityStatus.NotTested,
                icon,
                letter,
                paletteIndex,
                sizeText,
                pinnedSet.Contains(app.Id),
                runningAppIds.Contains(app.Id));
        }).ToList();

        AppsPage.SetData(cards, configured);
        InstallPage.SetEngineConfigured(configured);
        SettingsPage.BindState(library, prefs, App.Theme.IsHighContrastActive);
        FirstRunOverlay.BindPreferences(prefs);

        // Update sidebar System Status card
        SysEngineValue.Text = configured ? "מוגדר" : "לא הוגדר";
        SysGraphicsValue.Text = prefs.Graphics == GraphicsPreference.SoftwareCpu ? "ציור תוכנה" : "GPU אוטומטי";
        SysUpdatesValue.Text = prefs.AutoUpdatesEnabled ? "אוטומטיים" : "ידניים";

        // Refresh Details page if currently displaying an app
        if (DetailsPage.Visibility == Visibility.Visible && DetailsPage.CurrentApp is ManagedApp shown)
        {
            var latest = library.Apps.FirstOrDefault(x => x.Id == shown.Id);
            if (latest is not null)
            {
                DetailsPage.BindApp(
                    latest,
                    library.Paths,
                    iconLoader,
                    pinnedSet.Contains(latest.Id),
                    runningAppIds.Contains(latest.Id),
                    GetAppGraphicsOverride(latest.Id));
            }
            else
            {
                ShowAppsPage();
            }
        }
    }

    private void ShowFirstRun()
    {
        FirstRunOverlay.BindPreferences(prefs);
        FirstRunOverlay.Visibility = Visibility.Visible;
    }

    private void CompleteFirstRun()
    {
        prefs.FirstRunCompleted = true;
        prefsStore.Save(prefs);
        FirstRunOverlay.Visibility = Visibility.Collapsed;
    }

    private void ShowPage(UIElement activePage)
    {
        FirstRunOverlay.Visibility = Visibility.Collapsed;
        AppsPage.Visibility = Visibility.Collapsed;
        InstallPage.Visibility = Visibility.Collapsed;
        DetailsPage.Visibility = Visibility.Collapsed;
        SettingsPage.Visibility = Visibility.Collapsed;
        activePage.Visibility = Visibility.Visible;
    }

    private void ShowAppsPage()
    {
        NavApps.IsChecked = true;
        ShowPage(AppsPage);
    }

    private void ShowInstallPage()
    {
        NavInstall.IsChecked = true;
        InstallPage.SetEngineConfigured(library.EngineConfigured());
        ShowPage(InstallPage);
    }

    private void ShowDetailsPage(ManagedApp app)
    {
        NavApps.IsChecked = true;
        var pinned = prefs.PinnedAppIds.Contains(app.Id);
        DetailsPage.BindApp(
            app,
            library.Paths,
            iconLoader,
            pinned,
            runningAppIds.Contains(app.Id),
            GetAppGraphicsOverride(app.Id));
        ShowPage(DetailsPage);
    }

    private void ShowSettingsPage()
    {
        NavSettings.IsChecked = true;
        SettingsPage.BindState(library, prefs, App.Theme.IsHighContrastActive);
        ShowPage(SettingsPage);
    }

    private async Task WorkAsync(Func<Task> action, string errorTitle)
    {
        if (busy) return;
        busy = true;
        SidebarPanel.IsEnabled = false;
        MainPane.IsEnabled = false;
        BusyBar.Visibility = Visibility.Visible;
        try
        {
            await action();
            RefreshAll();
        }
        catch (Exception error)
        {
            StatusText.Text = "הפעולה לא הושלמה";
            var refusal = BundleMessages.Describe(error, string.Empty);
            AppMessageDialog.ShowError(this, refusal?.Title ?? errorTitle, refusal?.Summary ?? error.Message);
        }
        finally
        {
            busy = false;
            SidebarPanel.IsEnabled = true;
            MainPane.IsEnabled = true;
            BusyBar.Visibility = Visibility.Collapsed;
        }
    }

    private async Task CommitInstallAsync(string filePath, string? displayName)
    {
        if (!library.EngineConfigured())
        {
            ShowSettingsPage();
            StatusText.Text = "בחר את תיקיית מנוע AndroDos כדי להשלים התקנה.";
            return;
        }

        await WorkAsync(async () =>
        {
            InstallPage.MarkInstalling();
            // Bundles: the splits for the density the engine gives apps on this PC
            // (its primary monitor's scale; Windows 100% = Android mdpi).
            library.BundleOptions = new BundleOptions(DisplayDensity.EngineAndroidDpi());
            var installed = await library.ImportAsync(filePath, EngineKind.AndroDos, displayName);
            InstallPage.Reset();
            ShowAppsPage();
            StatusText.Text = $"האפליקציה \"{installed.DisplayName}\" נוספה לספרייה (מצב: לא נבדק עדיין).";
        }, "לא ניתן להתקין את האפליקציה");
    }

    private async Task LaunchAppAsync(ManagedApp app)
    {
        await WorkAsync(async () =>
        {
            var launch = await library.LaunchAsync(app);
            runningAppIds.Add(app.Id);
            AppsPage.ClearCrashBanner();
            _ = TrackLaunchCompletionAsync(app, launch);
        }, $"לא ניתן לפתוח את \"{app.DisplayName}\"");
    }

    private async Task TrackLaunchCompletionAsync(ManagedApp app, AppLaunch launch)
    {
        var exitCode = await launch.Completion;
        await Dispatcher.InvokeAsync(() =>
        {
            runningAppIds.Remove(app.Id);
            RefreshAll();
            if (exitCode != 0)
            {
                AppsPage.ShowCrashBanner(app, exitCode);
                StatusText.Text = $"האפליקציה \"{app.DisplayName}\" נסגרה באופן לא צפוי (קוד יציאה: {exitCode}).";
            }
            else
            {
                StatusText.Text = $"האפליקציה \"{app.DisplayName}\" נסגרה.";
            }
        });
    }

    private async Task RemoveAppAsync(ManagedApp app)
    {
        var confirmed = AppMessageDialog.ConfirmDestructive(
            this,
            $"הסרת \"{app.DisplayName}\" מהספרייה",
            $"להסיר את \"{app.DisplayName}\" מהספרייה?\n\nנתוני מנוע ההרצה וקובץ ה־APK השמור יישארו במחשב.",
            "כן, הסר");
        if (!confirmed) return;

        await WorkAsync(async () =>
        {
            await library.RemoveFromLibraryAsync(app.Id);
            prefs.PinnedAppIds.Remove(app.Id);
            prefs.AppSettings.Remove(app.Id);
            prefsStore.Save(prefs);
            if (DetailsPage.Visibility == Visibility.Visible && DetailsPage.CurrentApp?.Id == app.Id)
            {
                ShowAppsPage();
            }
            StatusText.Text = $"האפליקציה \"{app.DisplayName}\" הוסרה מהספרייה.";
        }, "לא ניתן להסיר את האפליקציה");
    }

    private async Task ClearAppDataAsync(ManagedApp app)
    {
        var confirmed = AppMessageDialog.ConfirmDestructive(
            this,
            $"ניקוי נתוני \"{app.DisplayName}\"",
            $"למחוק את כל הנתונים המקומיים השמורים בתיקיית האפליקציה \"{app.DisplayName}\"?\n\nפעולה זו אינה ניתנת לביטול, אך האפליקציה עצמה תישאר בספרייה.",
            "כן, נקה נתונים");
        if (!confirmed) return;

        await WorkAsync(async () =>
        {
            var dataDir = library.Paths.Data(app);
            await Task.Run(() =>
            {
                if (Directory.Exists(dataDir))
                {
                    foreach (var entry in Directory.EnumerateFileSystemEntries(dataDir))
                    {
                        if (Directory.Exists(entry)) Directory.Delete(entry, true);
                        else File.Delete(entry);
                    }
                }
            });
            DetailsPage.RefreshDataUsage();
            StatusText.Text = $"נתוני האפליקציה \"{app.DisplayName}\" נוקו.";
        }, "לא ניתן לנקות את נתוני האפליקציה");
    }

    private void OpenReportDialog(ManagedApp? app)
    {
        var dialog = new ReportProblemDialog(library, app) { Owner = this };
        dialog.ShowDialog();
    }

    private void OnPinToggled(ManagedApp app, bool isPinned)
    {
        if (isPinned)
        {
            if (!prefs.PinnedAppIds.Contains(app.Id)) prefs.PinnedAppIds.Add(app.Id);
        }
        else
        {
            prefs.PinnedAppIds.Remove(app.Id);
        }
        prefsStore.Save(prefs);
        StatusText.Text = isPinned
            ? $"\"{app.DisplayName}\" הוצמדה לראש הרשימה."
            : $"ההצמדה של \"{app.DisplayName}\" הוסרה.";
        RefreshAll();
    }

    private AppGraphicsOverride GetAppGraphicsOverride(string appId) =>
        prefs.AppSettings.TryGetValue(appId, out var entry) ? entry.Graphics : AppGraphicsOverride.SystemDefault;

    private void SetAppGraphicsOverride(ManagedApp app, AppGraphicsOverride mode)
    {
        if (!prefs.AppSettings.TryGetValue(app.Id, out var entry))
        {
            entry = new PerAppPreferences();
            prefs.AppSettings[app.Id] = entry;
        }
        entry.Graphics = mode;
        prefsStore.Save(prefs);
        StatusText.Text = "העדפת הגרפיקה עבור האפליקציה נשמרה.";
    }

    private void OnEngineFolderSelected(string folder)
    {
        try
        {
            var bundle = EngineBundle.Open(folder);
            library.SaveSettings(library.Settings with { EngineBundle = bundle.Root });
            SettingsPage.ClearEngineError();
            StatusText.Text = "מנוע AndroDos הוגדר בהצלחה.";
            RefreshAll();
        }
        catch (Exception error) when (error is InvalidOperationException or InvalidDataException or IOException or UnauthorizedAccessException)
        {
            SettingsPage.ShowEngineError(error.Message);
            StatusText.Text = "תיקיית המנוע שנבחרה אינה תקינה.";
        }
    }

    private void OnUserThemeSelected(ThemeMode mode)
    {
        prefs.Theme = mode;
        prefsStore.Save(prefs);
        App.Theme.SetMode(mode);

        // Keep Core's Settings.Dark aligned for backwards compatibility with older configs.
        var darkFlag = mode == AndroDos.Desktop.Models.ThemeMode.Dark || (mode == AndroDos.Desktop.Models.ThemeMode.System && ThemeManager.IsWindowsDarkMode());
        if (library.Settings.Dark != darkFlag)
        {
            library.SaveSettings(library.Settings with { Dark = darkFlag });
        }

        StatusText.Text = App.Theme.IsHighContrastActive
            ? "ניגודיות גבוהה של Windows פעילה."
            : mode switch
            {
                AndroDos.Desktop.Models.ThemeMode.Dark => "ערכת הנושא הוחלפה לכהה.",
                AndroDos.Desktop.Models.ThemeMode.Light => "ערכת הנושא הוחלפה לבהירה.",
                _ => "ערכת הנושא עוקבת אחר Windows."
            };
    }

    private void OnGraphicsPreferenceChanged(GraphicsPreference mode)
    {
        prefs.Graphics = mode;
        prefsStore.Save(prefs);
        SysGraphicsValue.Text = mode == GraphicsPreference.SoftwareCpu ? "ציור תוכנה" : "GPU אוטומטי";
        StatusText.Text = "העדפת הגרפיקה נשמרה.";
    }

    private void OnAutoUpdatesChanged(bool enabled)
    {
        prefs.AutoUpdatesEnabled = enabled;
        prefsStore.Save(prefs);
        SysUpdatesValue.Text = enabled ? "אוטומטיים" : "ידניים";
    }

    private void OnLanguageChanged(string language)
    {
        prefs.Language = language;
        prefsStore.Save(prefs);
    }

    private void OnDefaultPermissionsChanged(bool storage, bool network, bool camera, bool mic)
    {
        prefs.DefaultStoragePermission = storage;
        prefs.DefaultNetworkPermission = network;
        prefs.DefaultCameraPermission = camera;
        prefs.DefaultMicrophonePermission = mic;
        prefsStore.Save(prefs);
    }

    private void ExportDiagnostics()
    {
        var picker = new SaveFileDialog
        {
            Filter = "JSON report (*.json)|*.json",
            FileName = "androdos-diagnostics.json",
            Title = "שמור דוח אבחון מקומי"
        };
        if (picker.ShowDialog(this) != true) return;

        try
        {
            var file = library.ExportDiagnostics(picker.FileName);
            StatusText.Text = "דוח האבחון המקומי נשמר במחשב.";
            AppMessageDialog.ShowInfo(this, "דוח האבחון נשמר", $"דוח האבחון המקומי נשמר ללא שליחה לרשת:\n{file}");
        }
        catch (Exception error)
        {
            AppMessageDialog.ShowError(this, "שגיאה בייצוא דוח אבחון", "לא ניתן לשמור את קובץ האבחון.", error.Message);
        }
    }

    private void OpenAccessibilityDialog() => ShowLegalDialog(LegalTexts.AccessibilityTitle, LegalTexts.AccessibilityBody);
    private void OpenPrivacyDialog() => ShowLegalDialog(LegalTexts.PrivacyTitle, LegalTexts.PrivacyBody);
    private void OpenTermsDialog() => ShowLegalDialog(LegalTexts.TermsTitle, LegalTexts.TermsBody);

    private void ShowLegalDialog(string title, string body)
    {
        var dialog = new LegalDocumentDialog(title, body) { Owner = this };
        dialog.ShowDialog();
    }

    private void NavApps_Click(object sender, RoutedEventArgs e) => ShowAppsPage();
    private void NavInstall_Click(object sender, RoutedEventArgs e) => ShowInstallPage();
    private void NavSettings_Click(object sender, RoutedEventArgs e) => ShowSettingsPage();
    private void NavReport_Click(object sender, RoutedEventArgs e) => OpenReportDialog(DetailsPage.Visibility == Visibility.Visible ? DetailsPage.CurrentApp : null);
    private void SidebarAccessibility_Click(object sender, RoutedEventArgs e) => OpenAccessibilityDialog();
    private void SidebarPrivacy_Click(object sender, RoutedEventArgs e) => OpenPrivacyDialog();

    private void Window_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        // Compact sidebar width automatically at narrow logical widths / 200% DPI scaling.
        var targetWidth = e.NewSize.Width < 860 ? 206.0 : 246.0;
        if (Math.Abs(SidebarColumn.Width.Value - targetWidth) > 0.5)
        {
            SidebarColumn.Width = new GridLength(targetWidth);
        }
    }

    private void Window_DragOver(object sender, DragEventArgs e)
    {
        e.Effects = !busy && e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private async void Window_Drop(object sender, DragEventArgs e)
    {
        if (busy || e.Data.GetData(DataFormats.FileDrop) is not string[] files || files.Length != 1) return;
        e.Handled = true;
        if (FirstRunOverlay.Visibility == Visibility.Visible) CompleteFirstRun();
        ShowInstallPage();
        await InstallPage.InspectFileAsync(files[0]);
    }

    private async void Window_PreviewKeyDown(object sender, KeyEventArgs e)
    {
        if (busy || FirstRunOverlay.Visibility == Visibility.Visible) return;

        var ctrl = (Keyboard.Modifiers & ModifierKeys.Control) == ModifierKeys.Control;
        var alt = (Keyboard.Modifiers & ModifierKeys.Alt) == ModifierKeys.Alt;

        if (ctrl && e.Key == Key.O)
        {
            e.Handled = true;
            ShowInstallPage();
            await InstallPage.PromptAndInspectAsync();
        }
        else if (ctrl && e.Key == Key.F)
        {
            e.Handled = true;
            ShowAppsPage();
            await Dispatcher.InvokeAsync(AppsPage.FocusSearchBox);
        }
        else if (ctrl && e.Key == Key.OemComma)
        {
            e.Handled = true;
            ShowSettingsPage();
        }
        else if (ctrl && e.Key is Key.D1 or Key.NumPad1)
        {
            e.Handled = true;
            ShowAppsPage();
        }
        else if (ctrl && e.Key is Key.D2 or Key.NumPad2)
        {
            e.Handled = true;
            ShowInstallPage();
        }
        else if (ctrl && e.Key is Key.D3 or Key.NumPad3)
        {
            e.Handled = true;
            ShowSettingsPage();
        }
        else if (ctrl && e.Key == Key.R)
        {
            e.Handled = true;
            OpenReportDialog(DetailsPage.Visibility == Visibility.Visible ? DetailsPage.CurrentApp : null);
        }
        else if (e.Key == Key.F5)
        {
            e.Handled = true;
            RefreshAll();
        }
        else if ((alt && e.Key == Key.System && e.SystemKey == Key.Right) || (e.Key == Key.Escape && DetailsPage.Visibility == Visibility.Visible))
        {
            if (DetailsPage.Visibility == Visibility.Visible)
            {
                e.Handled = true;
                ShowAppsPage();
            }
        }
    }

    private async Task RunSmokeCaptureAsync(string smokeOutput)
    {
        try
        {
            await Task.Delay(500);
            ShowAppsPage();
            Capture(smokeOutput);

            ShowSettingsPage();
            await Task.Delay(150);
            Capture(smokeOutput + ".settings.png");

            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Dark);
            ShowAppsPage();
            await Task.Delay(150);
            Capture(smokeOutput + ".dark.png");
            var darkApplied = App.Theme.IsEffectiveDark;

            App.Theme.SetMode(AndroDos.Desktop.Models.ThemeMode.Light);
            ShowAppsPage();
            await Task.Delay(150);
            Capture(smokeOutput + ".light.png");

            JsonFiles.Save(smokeOutput + ".json", new
            {
                WindowRendered = true,
                LibraryCount = AppsPage.DisplayedAppCount,
                SettingsRendered = true,
                LightThemeRendered = !App.Theme.IsEffectiveDark,
                DarkThemeRendered = darkApplied
            });
            Application.Current.Shutdown(0);
        }
        catch (Exception e)
        {
            File.WriteAllText(smokeOutput + ".error.txt", e.ToString());
            Application.Current.Shutdown(1);
        }
    }

    private void Capture(string path)
    {
        UpdateLayout();
        var surface = (FrameworkElement)Content;
        // Render at the Window root so WPF applies the inherited RTL transform
        // once. Rendering its content directly mirrors all text in the bitmap.
        var pixelWidth = Math.Max(1, (int)ActualWidth);
        var pixelHeight = Math.Max(1, (int)ActualHeight);
        var bitmap = new RenderTargetBitmap(pixelWidth, pixelHeight, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(this);
        var cropWidth = Math.Clamp((int)surface.ActualWidth, 1, bitmap.PixelWidth);
        var cropHeight = Math.Clamp((int)surface.ActualHeight, 1, bitmap.PixelHeight);
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(new CroppedBitmap(
            bitmap,
            new Int32Rect(0, 0, cropWidth, cropHeight))));
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        using var output = File.Create(path);
        png.Save(output);
    }
}
