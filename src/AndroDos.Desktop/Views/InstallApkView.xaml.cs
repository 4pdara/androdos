using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;
using AndroDos.Core;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Views;

public partial class InstallApkView : UserControl
{
    private string? selectedFilePath;
    private ApkIdentity? verifiedIdentity;
    private bool engineConfigured;
    private string lastErrorDetails = string.Empty;

    public InstallApkView()
    {
        InitializeComponent();
        UpdateStepper(1);
    }

    public event Action<string, string?>? InstallConfirmed;
    public event Action? Cancelled;
    public event Action? ConfigureEngineRequested;
    public event Action<string>? StatusMessage;

    /// <summary>Whether the configured engine translates ARM apps (asks the engine; called off the UI thread).</summary>
    public Func<bool> EngineRunsArm64 { get; set; } = () => false;

    /// <summary>The app opens when it is installed: its file was opened from Windows, not chosen here.</summary>
    public bool ThenOpen { get; private set; }

    /// <summary>The SHA-256 of the inspected APK (a bundle's base APK), as the library keeps it; null until it is verified.</summary>
    public string? VerifiedDigest { get; private set; }

    public void SetEngineConfigured(bool configured)
    {
        engineConfigured = configured;
        EngineMissingBanner.Visibility = configured ? Visibility.Collapsed : Visibility.Visible;
        ConfirmInstallButton.IsEnabled = configured && verifiedIdentity is not null;
    }

    public void Reset()
    {
        Opens(false);
        VerifiedDigest = null;
        selectedFilePath = null;
        verifiedIdentity = null;
        lastErrorDetails = string.Empty;
        PickFilePanel.Visibility = Visibility.Visible;
        VerifyingPanel.Visibility = Visibility.Collapsed;
        VerificationErrorPanel.Visibility = Visibility.Collapsed;
        ReviewPanel.Visibility = Visibility.Collapsed;
        UpdateStepper(1);
    }

    public async Task PromptAndInspectAsync()
    {
        var picker = new OpenFileDialog
        {
            Filter = BundleMessages.PickerFilter,
            Multiselect = false,
            Title = "בחר קובץ APK או חבילת אפליקציה להתקנה"
        };
        var owner = Window.GetWindow(this);
        if (picker.ShowDialog(owner) == true)
        {
            await InspectFileAsync(picker.FileName);
        }
    }

    private void Opens(bool then)
    {
        ThenOpen = then;
        ConfirmInstallButton.Content = then ? "התקן ופתח" : "התקן אפליקציה";
        System.Windows.Automation.AutomationProperties.SetName(ConfirmInstallButton, then ? "התקן את האפליקציה ופתח אותה" : "התקן אפליקציה לספרייה");
    }

    public async Task InspectFileAsync(string filePath, bool thenOpen = false)
    {
        Opens(thenOpen);
        VerifiedDigest = null;
        selectedFilePath = filePath;
        verifiedIdentity = null;
        lastErrorDetails = string.Empty;

        var fileName = Path.GetFileName(filePath);
        ShowVerifying(fileName);
        StatusMessage?.Invoke("בודק שלמות וחתימת APK...");

        try
        {
            if (!AppBundles.IsAppFile(filePath))
            {
                throw new InvalidDataException(BundleMessages.UnsupportedFile);
            }

            // A bundle is opened, its splits for this PC chosen (the density the engine gives
            // apps here) and every chosen APK verified, as the import will do; the extracted
            // copies are deleted here.
            var options = new BundleOptions(DisplayDensity.EngineAndroidDpi());
            var (identity, icon, fileSize, abis, ownName, partsText, digest) = await Task.Run(async () =>
            {
                options = options with { Arm64 = EngineRunsArm64() };
                var sizeText = FormatHelper.GetFileSizeText(filePath);
                if (AppBundles.IsBundle(filePath))
                {
                    using var intake = await AppBundles.OpenAsync(filePath, Path.Combine(Path.GetTempPath(), "AndroDos inspect"),
                        options, ApkVerifier.VerifyAsync);
                    var bundleAbis = string.Join(',', new[] { intake.Base }.Concat(intake.Splits)
                        .SelectMany(x => x.Identity.Abis.Split(',', StringSplitOptions.RemoveEmptyEntries)).Distinct().Order(StringComparer.Ordinal));
                    var own = ApkPresentation.Read(intake.Base.File, intake.Splits.Select(x => x.File));
                    return (intake.Base.Identity, ApkIconLoader.ExtractIconFromApk(intake.Base.File, own), sizeText, bundleAbis,
                        own.Label ?? intake.DisplayName, (string?)BundleMessages.PartsSummary(intake), await ApkFiles.HashAsync(intake.Base.File));
                }
                ApkFiles.InspectArchive(filePath);
                ApkIdentity verified;
                try { verified = await ApkVerifier.VerifyAsync(filePath); }
                catch (Exception e) when (e is InvalidDataException or System.Security.Cryptography.CryptographicException)
                {
                    throw InstallRefusals.Create(InstallRefusal.Unverified, "APK signature verification failed. " + e.Message, e);
                }
                InstallRefusals.RequireRunnableCode(verified.Abis, options.Arm64);
                var stated = ApkPresentation.Read(filePath);
                return (verified, ApkIconLoader.ExtractIconFromApk(filePath, stated), sizeText, verified.Abis, stated.Label, (string?)null, await ApkFiles.HashAsync(filePath));
            });

            if (InstallRefusals.IsTranslated(abis)) partsText = (partsText is null ? "" : partsText + Environment.NewLine) + FormatHelper.TranslatedNote;
            VerifiedDigest = digest;
            ShowReview(fileName, identity, icon, fileSize, abis, ownName, partsText);
        }
        catch (Exception error)
        {
            VerifyingPanel.Visibility = Visibility.Collapsed;
            var refusal = BundleMessages.Describe(error, fileName);
            var unsupported = error.Message == BundleMessages.UnsupportedFile;
            VerificationErrorTitle.Text = refusal?.Title ?? (unsupported ? "סוג הקובץ אינו נתמך" : "לא ניתן לקרוא את הקובץ");
            VerificationErrorSummary.Text = refusal?.Summary ?? (unsupported ? BundleMessages.UnsupportedFile :
                $"לא ניתן היה לקרוא את הקובץ \"{fileName}\". ייתכן שהוא פתוח בתוכנה אחרת, נמחק או הועבר. הקובץ לא הותקן.");
            lastErrorDetails = $"File: {fileName}\nError: {error.Message}";
            VerificationErrorDetails.Text = lastErrorDetails;
            VerificationErrorExpander.IsExpanded = false;
            VerificationErrorPanel.Visibility = Visibility.Visible;
            StatusMessage?.Invoke(VerificationErrorTitle.Text + " — הקובץ לא הותקן.");
        }
    }

    internal void ShowVerifying(string fileName)
    {
        PickFilePanel.Visibility = Visibility.Collapsed;
        VerificationErrorPanel.Visibility = Visibility.Collapsed;
        ReviewPanel.Visibility = Visibility.Collapsed;
        VerifyingFileNameText.Text = fileName;
        VerifyingPanel.Visibility = Visibility.Visible;
        UpdateStepper(2);
    }

    internal void ShowReview(string fileName, ApkIdentity identity, ImageSource? icon, string fileSize, string abis, string? ownName, string? partsText)
    {
        verifiedIdentity = identity;
        var defaultDisplayName = ownName ?? Path.GetFileNameWithoutExtension(fileName);
        SummaryPartsText.Text = partsText ?? string.Empty;
        SummaryPartsText.Visibility = partsText is null ? Visibility.Collapsed : Visibility.Visible;
        SelectedFileNameText.Text = fileName;
        SummaryAppTitle.Text = defaultDisplayName;
        DisplayNameBox.Text = defaultDisplayName;
        SummaryPackageText.Text = identity.Package;
        SummaryVersionText.Text = string.IsNullOrWhiteSpace(identity.VersionName)
            ? identity.VersionCode.ToString()
            : $"{identity.VersionName} ({identity.VersionCode})";
        SummarySizeText.Text = fileSize;
        SummaryAbiText.Text = FormatHelper.DescribeAbis(abis);

        if (icon is not null)
        {
            PreviewIconImage.Source = icon;
            PreviewIconBorder.Visibility = Visibility.Visible;
            PreviewTileBorder.Visibility = Visibility.Collapsed;
        }
        else
        {
            PreviewIconBorder.Visibility = Visibility.Collapsed;
            PreviewTileBorder.Visibility = Visibility.Visible;
            PreviewTileLetter.Text = ApkIconLoader.GetMonogramLetter(defaultDisplayName, identity.Package);
            var paletteIndex = ApkIconLoader.GetPaletteIndex(identity.Package);
            PreviewTileBorder.SetResourceReference(Border.BackgroundProperty, $"Tile{paletteIndex}BgBrush");
            PreviewTileBorder.SetResourceReference(Border.BorderBrushProperty, $"Tile{paletteIndex}BorderBrush");
            PreviewTileLetter.SetResourceReference(TextBlock.ForegroundProperty, $"Tile{paletteIndex}FgBrush");
        }

        SignatureStatusPill.CustomText = $"חתימה תקינה (Scheme v{identity.Scheme})";
        SignerFingerprintText.Text = FormatHelper.FormatSha256(identity.Signers);

        if (identity.Internet)
        {
            NetworkPermissionDesc.Text = "המניפסט מבקש android.permission.INTERNET — המנוע ייתן גישת רשת (internetClient) בתוך AppContainer.";
            NetworkPermissionPill.Kind = StatusPillKind.Info;
            NetworkPermissionPill.CustomText = "מבוקשת במניפסט";
        }
        else
        {
            NetworkPermissionDesc.Text = "האפליקציה אינה מבקשת גישה לרשת — Windows יחסום כל תקשורת רשת.";
            NetworkPermissionPill.Kind = StatusPillKind.Works;
            NetworkPermissionPill.CustomText = "חסומה כברירת מחדל";
        }

        ConfirmInstallButton.IsEnabled = engineConfigured;
        VerifyingPanel.Visibility = Visibility.Collapsed;
        ReviewPanel.Visibility = Visibility.Visible;
        StatusMessage?.Invoke(partsText is null
            ? $"חתימת ה־APK אומתה. בדקו את הפרטים ולחצו על ״{ConfirmInstallButton.Content}״."
            : $"החתימות של כל חלקי החבילה אומתו. בדקו את הפרטים ולחצו על ״{ConfirmInstallButton.Content}״.");
    }

    public void MarkInstalling() => UpdateStepper(3);

    private void UpdateStepper(int step)
    {
        ApplyStepVisual(Step1Badge, Step1Number, Step1Label, "1", step > 1, step == 1);
        ApplyStepVisual(Step2Badge, Step2Number, Step2Label, "2", step > 2, step == 2);
        ApplyStepVisual(Step3Badge, Step3Number, Step3Label, "3", false, step == 3);
    }

    private static void ApplyStepVisual(Border badge, TextBlock num, TextBlock label, string index, bool done, bool current)
    {
        // What the colours and the check mark show, in words.
        System.Windows.Automation.AutomationProperties.SetName(label, label.Text + (done ? " (הושלם)" : current ? " (השלב הנוכחי)" : ""));
        if (done)
        {
            num.Text = "✓";
            badge.SetResourceReference(Border.BackgroundProperty, "StatusWorksBgBrush");
            badge.SetResourceReference(Border.BorderBrushProperty, "StatusWorksBorderBrush");
            num.SetResourceReference(TextBlock.ForegroundProperty, "StatusWorksFgBrush");
            label.SetResourceReference(TextBlock.ForegroundProperty, "StatusWorksFgBrush");
        }
        else if (current)
        {
            num.Text = index;
            badge.SetResourceReference(Border.BackgroundProperty, "AccentPrimaryBrush");
            badge.SetResourceReference(Border.BorderBrushProperty, "AccentPrimaryBrush");
            num.SetResourceReference(TextBlock.ForegroundProperty, "TextOnAccentBrush");
            label.SetResourceReference(TextBlock.ForegroundProperty, "AccentSoftFgBrush");
        }
        else
        {
            num.Text = index;
            badge.Background = System.Windows.Media.Brushes.Transparent;
            badge.SetResourceReference(Border.BorderBrushProperty, "BorderControlBrush");
            num.SetResourceReference(TextBlock.ForegroundProperty, "TextMutedBrush");
            label.SetResourceReference(TextBlock.ForegroundProperty, "TextMutedBrush");
        }
    }

    private async void ChooseFile_Click(object sender, RoutedEventArgs e) => await PromptAndInspectAsync();

    private void ConfirmInstall_Click(object sender, RoutedEventArgs e)
    {
        if (string.IsNullOrWhiteSpace(selectedFilePath) || verifiedIdentity is null) return;
        UpdateStepper(3);
        var displayName = string.IsNullOrWhiteSpace(DisplayNameBox.Text) ? null : DisplayNameBox.Text.Trim();
        InstallConfirmed?.Invoke(selectedFilePath, displayName);
    }

    private void Cancel_Click(object sender, RoutedEventArgs e)
    {
        Reset();
        Cancelled?.Invoke();
    }

    private void ConfigureEngine_Click(object sender, RoutedEventArgs e) => ConfigureEngineRequested?.Invoke();

    private void CopyFingerprint_Click(object sender, RoutedEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(SignerFingerprintText.Text))
        {
            Clipboard.SetText(SignerFingerprintText.Text);
            StatusMessage?.Invoke("טביעת האצבע (SHA-256) הועתקה ללוח.");
        }
    }

    private void CopyErrorDetails_Click(object sender, RoutedEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(lastErrorDetails))
        {
            Clipboard.SetText(lastErrorDetails);
            StatusMessage?.Invoke("הפרטים הטכניים הועתקו ללוח.");
        }
    }

    private void OnFileDragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private async void OnFileDrop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is string[] files && files.Length == 1)
        {
            e.Handled = true;
            await InspectFileAsync(files[0]);
        }
    }
}
