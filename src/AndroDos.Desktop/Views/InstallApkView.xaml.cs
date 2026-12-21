using System.IO;
using System.Windows;
using System.Windows.Controls;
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

    public void SetEngineConfigured(bool configured)
    {
        engineConfigured = configured;
        EngineMissingBanner.Visibility = configured ? Visibility.Collapsed : Visibility.Visible;
        ConfirmInstallButton.IsEnabled = configured && verifiedIdentity is not null;
    }

    public void Reset()
    {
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
            Filter = "Android application (*.apk)|*.apk",
            Multiselect = false,
            Title = "בחר קובץ APK להתקנה"
        };
        var owner = Window.GetWindow(this);
        if (picker.ShowDialog(owner) == true)
        {
            await InspectFileAsync(picker.FileName);
        }
    }

    public async Task InspectFileAsync(string filePath)
    {
        selectedFilePath = filePath;
        verifiedIdentity = null;
        lastErrorDetails = string.Empty;

        var fileName = Path.GetFileName(filePath);
        PickFilePanel.Visibility = Visibility.Collapsed;
        VerificationErrorPanel.Visibility = Visibility.Collapsed;
        ReviewPanel.Visibility = Visibility.Collapsed;
        VerifyingFileNameText.Text = fileName;
        VerifyingPanel.Visibility = Visibility.Visible;
        UpdateStepper(2);
        StatusMessage?.Invoke("בודק שלמות וחתימת APK...");

        try
        {
            if (!Path.GetExtension(filePath).Equals(".apk", StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("יש לבחור קובץ APK יחיד (.apk). חבילות מפוצלות אינן נתמכות עדיין.");
            }

            var (identity, icon, fileSize) = await Task.Run(async () =>
            {
                ApkFiles.InspectArchive(filePath);
                var verified = await ApkVerifier.VerifyAsync(filePath);
                var extractedIcon = ApkIconLoader.ExtractIconFromApk(filePath);
                var sizeText = FormatHelper.GetFileSizeText(filePath);
                return (verified, extractedIcon, sizeText);
            });

            verifiedIdentity = identity;
            var defaultDisplayName = Path.GetFileNameWithoutExtension(filePath);
            SelectedFileNameText.Text = fileName;
            SummaryAppTitle.Text = defaultDisplayName;
            DisplayNameBox.Text = defaultDisplayName;
            SummaryPackageText.Text = identity.Package;
            SummaryVersionText.Text = string.IsNullOrWhiteSpace(identity.VersionName)
                ? identity.VersionCode.ToString()
                : $"{identity.VersionName} ({identity.VersionCode})";
            SummarySizeText.Text = fileSize;
            SummaryAbiText.Text = FormatHelper.DescribeAbis(identity.Abis);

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

            if (FormatHelper.IsArmOnlyAbi(identity.Abis))
            {
                ArmOnlyWarningText.Text =
                    $"האפליקציה כוללת קוד למעבדי ARM בלבד ({identity.Abis}). " +
                    "AndroDos מריץ כרגע אפליקציות Java/Kotlin או קבצי x86_64 על מחשבי Windows x64, ועדיין אינו כולל תרגום ARM.";
                ArmOnlyWarningCard.Visibility = Visibility.Visible;
            }
            else
            {
                ArmOnlyWarningCard.Visibility = Visibility.Collapsed;
            }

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
            StatusMessage?.Invoke("חתימת ה־APK אומתה. בדקו את הפרטים ולחצו על ״התקן אפליקציה״.");
        }
        catch (Exception error)
        {
            VerifyingPanel.Visibility = Visibility.Collapsed;
            VerificationErrorSummary.Text =
                $"הקובץ \"{fileName}\" כנראה פגום, חתום בשיטת v1 בלבד, או שונה לאחר שנחתם. מטעמי אבטחה, AndroDos אינו מתקין קבצים ללא חתימה מאומתת.";
            lastErrorDetails = $"File: {fileName}\nError: {error.Message}";
            VerificationErrorDetails.Text = lastErrorDetails;
            VerificationErrorExpander.IsExpanded = false;
            VerificationErrorPanel.Visibility = Visibility.Visible;
            StatusMessage?.Invoke("בדיקת החתימה נכשלה — הקובץ לא הותקן.");
        }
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
