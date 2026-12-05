using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;
using AndroDos.Core;

namespace AndroDos.Desktop;

public partial class MainWindow : Window
{
    private readonly LibraryService library;
    private bool busy;
    public MainWindow(string? root, string? smokeOutput)
    {
        InitializeComponent();
        library = new(new AppPaths(root));
        library.Status += value => Dispatcher.InvokeAsync(() => StatusText.Text = value);
        ApplyTheme(library.Settings.Dark);
        Refresh();
        Closed += (_, _) => library.Dispose();
        if (smokeOutput is not null) ContentRendered += async (_, _) =>
        {
            try
            {
                await Task.Delay(500);
                Capture(smokeOutput);
                SelectPanel(SettingsPanel);
                await Task.Delay(150);
                Capture(smokeOutput + ".settings.png");
                ApplyTheme(false);
                SelectPanel(LibraryPanel);
                await Task.Delay(150);
                Capture(smokeOutput + ".light.png");
                JsonFiles.Save(smokeOutput + ".json", new { WindowRendered = true, LibraryCount = AppsList.Items.Count, SettingsRendered = true, LightThemeRendered = true });
                Application.Current.Shutdown(0);
            }
            catch (Exception e)
            {
                File.WriteAllText(smokeOutput + ".error.txt", e.ToString());
                Application.Current.Shutdown(1);
            }
        };
    }
    private void Capture(string path)
    {
        UpdateLayout();
        var surface = (FrameworkElement)Content;
        // Render at the Window root so WPF applies the inherited RTL transform
        // once. Rendering its content directly mirrors all text in the bitmap.
        var bitmap = new RenderTargetBitmap((int)ActualWidth, (int)ActualHeight, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(this);
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(new CroppedBitmap(bitmap,
            new Int32Rect(0, 0, (int)surface.ActualWidth, (int)surface.ActualHeight))));
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        using var output = File.Create(path);
        png.Save(output);
    }
    private void Refresh()
    {
        WinPathText.Text = string.IsNullOrWhiteSpace(library.Settings.WinApkPath) ? "טרם הוגדר מנוע" : library.Settings.WinApkPath;
        GesherPathText.Text = string.IsNullOrWhiteSpace(library.Settings.GesherPath) ? "טרם הוגדרה התקנה" : library.Settings.GesherPath;
        FilterApps();
    }
    private void FilterApps()
    {
        if (library is null || AppsList is null) return;
        var search = SearchBox.Text.Trim();
        var apps = library.Apps.Where(x => x.DisplayName.Contains(search, StringComparison.OrdinalIgnoreCase) ||
            x.Identity.Package.Contains(search, StringComparison.OrdinalIgnoreCase)).OrderBy(x => x.DisplayName).ToList();
        AppsList.ItemsSource = apps;
        EmptyPanel.Visibility = apps.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
    }
    private void SearchChanged(object sender, TextChangedEventArgs e) => FilterApps();
    private void SelectPanel(UIElement panel)
    {
        LibraryPanel.Visibility = SettingsPanel.Visibility = DiagnosticsPanel.Visibility = Visibility.Collapsed;
        panel.Visibility = Visibility.Visible;
    }
    private void ShowLibrary(object sender, RoutedEventArgs e) => SelectPanel(LibraryPanel);
    private void ShowSettings(object sender, RoutedEventArgs e) => SelectPanel(SettingsPanel);
    private void ShowDiagnostics(object sender, RoutedEventArgs e) => SelectPanel(DiagnosticsPanel);
    private async Task Work(Func<Task> action)
    {
        if (busy) return;
        busy = true;
        LibraryPanel.IsEnabled = SettingsPanel.IsEnabled = DiagnosticsPanel.IsEnabled = false;
        BusyBar.Visibility = Visibility.Visible;
        try { await action(); Refresh(); }
        catch (Exception error)
        {
            StatusText.Text = "הפעולה לא הושלמה";
            MessageBox.Show(this, error.Message, "AndroDos", MessageBoxButton.OK, MessageBoxImage.Error);
        }
        finally
        {
            busy = false;
            LibraryPanel.IsEnabled = SettingsPanel.IsEnabled = DiagnosticsPanel.IsEnabled = true;
            BusyBar.Visibility = Visibility.Collapsed;
        }
    }
    private async void ImportClick(object sender, RoutedEventArgs e)
    {
        var picker = new OpenFileDialog { Filter = "Android application (*.apk)|*.apk", Multiselect = false, Title = "בחר אפליקציית אנדרואיד" };
        if (picker.ShowDialog(this) == true) await Import(picker.FileName);
    }
    private async Task Import(string file)
    {
        if (!File.Exists(library.Settings.WinApkPath))
        {
            SelectPanel(SettingsPanel);
            StatusText.Text = "הכן מנוע הרצה או בחר מנוע קיים כדי להתחיל.";
            return;
        }
        var engine = EnginePicker.SelectedIndex == 1 ? EngineKind.Gesher : EngineKind.WinApk;
        await Work(async () => { await library.ImportAsync(file, engine); SelectPanel(LibraryPanel); });
    }
    private void OnDragOver(object sender, DragEventArgs e)
    {
        e.Effects = !busy && e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }
    private async void OnDrop(object sender, DragEventArgs e)
    {
        if (busy || e.Data.GetData(DataFormats.FileDrop) is not string[] files || files.Length != 1) return;
        await Import(files[0]);
    }
    private async void LaunchClick(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is ManagedApp app) await Work(async () => { await library.LaunchAsync(app); });
    }
    private void DetailsClick(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is not ManagedApp app) return;
        var info = app.Identity;
        MessageBox.Show(this,
            $"{app.DisplayName}\n\nPackage: {info.Package}\nVersion: {info.VersionName} ({info.VersionCode})\nEngine: {app.Engine}\nSDK: {info.MinSdk} / {info.TargetSdk}\nNative ABIs: {info.Abis}\nSignature scheme: v{info.Scheme}\n\nSigner SHA-256:\n{info.Signers}\n\nAPK SHA-256:\n{app.Sha256}\n\nחתימה תקינה אינה מבטיחה שהאפליקציה בטוחה.", "פרטי אפליקציה");
    }
    private void ReportClick(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is not ManagedApp app) return;
        var launches = ProblemReport.Launches(library.Paths, app).Take(ProblemReport.MaxLaunches).ToList();
        var crashes = launches.Count(x => x.ExitCode is not null and not 0);
        if (MessageBox.Show(this,
            $"דוח תקלה עבור {app.DisplayName}\n\n" +
            $"הדוח יכלול: שם החבילה והגרסה, המנוע, גרסת Windows, ויומני {launches.Count} ההרצות האחרונות ({crashes} הסתיימו בשגיאה).\n" +
            "הדוח לא יכלול: את קובץ ה־APK, את נתוני האפליקציה, את שם המשתמש ושם המחשב. נתיבים אישיים מוחלפים בסימון.\n\n" +
            "היומנים כוללים את מה שהאפליקציה עצמה כתבה, ולכן כדאי לעבור על הקובץ לפני ששולחים אותו.\n\nליצור את הדוח?",
            "דוח תקלה", MessageBoxButton.YesNo, MessageBoxImage.Information) != MessageBoxResult.Yes) return;
        var picker = new SaveFileDialog { Filter = "Problem report (*.zip)|*.zip",
            FileName = $"androdos-report-{app.Identity.Package}-{DateTime.Now:yyyyMMdd-HHmm}.zip" };
        if (picker.ShowDialog(this) != true) return;
        try
        {
            var file = library.CreateProblemReport(app.Id, picker.FileName);
            StatusText.Text = "דוח התקלה נשמר. אפשר לשלוח את הקובץ למפתחים.";
            Process.Start(new ProcessStartInfo("explorer.exe") { ArgumentList = { "/select,", file }, UseShellExecute = false });
        }
        catch (Exception error)
        {
            MessageBox.Show(this, error.Message, "AndroDos", MessageBoxButton.OK, MessageBoxImage.Error);
        }
    }
    private async void RemoveClick(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.Tag is not ManagedApp app) return;
        if (MessageBox.Show(this, $"להסיר את {app.DisplayName} מהספרייה?\n\nנתוני מנוע ההרצה וקובץ ה־APK השמור יישארו במחשב.",
            "הסרה מהספרייה", MessageBoxButton.YesNo, MessageBoxImage.Question) != MessageBoxResult.Yes) return;
        await Work(async () => { await library.RemoveFromLibraryAsync(app.Id); StatusText.Text = "האפליקציה הוסרה מהספרייה"; });
    }
    private async void SetupRuntime(object sender, RoutedEventArgs e) => await Work(async () =>
    {
        var progress = new Progress<string>(text => StatusText.Text = text);
        var path = await new RuntimeInstaller().InstallAsync(library.Paths, progress);
        library.SaveSettings(library.Settings with { WinApkPath = path });
        StatusText.Text = "מנוע ההרצה מוכן. אפשר להוסיף APK לספרייה.";
    });
    private void ChooseWinApk(object sender, RoutedEventArgs e) => ChooseEngine(false);
    private void ChooseGesher(object sender, RoutedEventArgs e) => ChooseEngine(true);
    private void ChooseEngine(bool gesher)
    {
        var picker = new OpenFileDialog { Filter = gesher ? "Gesher entry point (gesher-app.ps1)|gesher-app.ps1" : "Win.apk runtime (winapk-runtime.exe)|winapk-runtime.exe" };
        if (picker.ShowDialog(this) != true) return;
        var settings = library.Settings;
        library.SaveSettings(gesher ? settings with { GesherPath = picker.FileName } : settings with { WinApkPath = picker.FileName });
        Refresh();
    }
    private void ExportDiagnostics(object sender, RoutedEventArgs e)
    {
        var picker = new SaveFileDialog { Filter = "JSON report (*.json)|*.json", FileName = "androdos-diagnostics.json" };
        if (picker.ShowDialog(this) == true) { library.ExportDiagnostics(picker.FileName); StatusText.Text = "דוח האבחון נשמר במחשב"; }
    }
    private void OpenLogs(object sender, RoutedEventArgs e) => Process.Start(new ProcessStartInfo(library.Paths.Logs) { UseShellExecute = true });
    private void ToggleTheme(object sender, RoutedEventArgs e)
    {
        var settings = library.Settings with { Dark = !library.Settings.Dark };
        library.SaveSettings(settings);
        ApplyTheme(settings.Dark);
    }
    private void ApplyTheme(bool dark)
    {
        string[] keys = ["BackgroundBrush", "PanelBrush", "CardBrush", "TextBrush", "MutedBrush", "AccentBrush"];
        string[] colors = dark ? ["#10151E", "#19212E", "#202B3B", "#F0F5FA", "#B1BFD1", "#76E3BF"]
            : ["#F1F5F4", "#FFFFFF", "#E3EBE8", "#162B27", "#50665F", "#76E3BF"];
        for (var i = 0; i < keys.Length; i++) Application.Current.Resources[keys[i]] = new SolidColorBrush((Color)ColorConverter.ConvertFromString(colors[i]));
    }
}
