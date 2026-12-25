using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;
using AndroDos.Core;
using AndroDos.Desktop.Models;
using AndroDos.Desktop.Services;

namespace AndroDos.Desktop.Views;

/// <summary>Where a file came from: a site in the store, and the page the user was on; or an app that asks to install it, without an address.</summary>
public sealed record SiteFile(string Site, string? Address);

public partial class InstallApkView : UserControl
{
    private SiteFile? cameFrom;
    private SignerOrigin origin;
    private string? selectedFilePath;
    private ApkIdentity? verifiedIdentity;
    private bool engineConfigured;
    private string lastErrorDetails = string.Empty;
    private int step = 1;
    private Func<string?> parts = () => null;
    private string verifiedAbis = string.Empty;
    private (Exception Error, string FileName)? refused;

    public InstallApkView()
    {
        InitializeComponent();
        UpdateStepper(1);
    }

    public event Action<string, string?>? InstallConfirmed;
    public event Action? Cancelled;
    public event Action? ConfigureEngineRequested;
    public event Action<string>? StatusMessage;
    /// <summary>This page has no more use for the file: it was installed, refused, or left for another one.</summary>
    public event Action<string>? FileLeft;

    /// <summary>The file on this page; null without one.</summary>
    public string? CurrentFile => selectedFilePath;

    /// <summary>Why the file was refused; null when it was not.</summary>
    public string? Refusal => refused is null ? null : VerificationErrorTitle.Text;

    /// <summary>What the signing key says about where an app came from (asked for files from a site).</summary>
    public Func<ApkIdentity, SignerOrigin> OriginOf { get; set; } = _ => SignerOrigin.Unknown;

    /// <summary>What ARM code the configured engine translates (asks the engine; called off the UI thread).</summary>
    public Func<ArmCode> EngineTranslates { get; set; } = () => ArmCode.None;
    /// <summary>The apps that the settings refuse.</summary>
    public Func<BlockedApps> Blocked { get; set; } = () => new(false, false, [], []);

    /// <summary>The app opens when it is installed: its file was opened from Windows, not chosen here.</summary>
    public bool ThenOpen { get; private set; }

    /// <summary>The SHA-256 of the inspected APK (a bundle's base APK), as the library keeps it; null until it is verified.</summary>
    public string? VerifiedDigest { get; private set; }

    public void SetEngineConfigured(bool configured)
    {
        engineConfigured = configured;
        EngineMissingBanner.Visibility = configured ? Visibility.Collapsed : Visibility.Visible;
        ConfirmInstallButton.IsEnabled = configured && verifiedIdentity is not null && origin != SignerOrigin.OtherThanInstalled;
    }

    public void Reset()
    {
        Opens(false);
        VerifiedDigest = null;
        LeaveFile();
        cameFrom = null;
        verifiedIdentity = null;
        refused = null;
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
            Title = Strings.ChooseApkDialog
        };
        var owner = Window.GetWindow(this);
        if (picker.ShowDialog(owner) == true)
        {
            await InspectFileAsync(picker.FileName);
        }
    }

    private void LeaveFile()
    {
        var left = selectedFilePath;
        selectedFilePath = null;
        if (left is not null) FileLeft?.Invoke(left);
    }

    private void Opens(bool then)
    {
        ThenOpen = then;
        ConfirmInstallButton.Content = then ? Strings.InstallAndOpen : Strings.InstallAppButton;
        System.Windows.Automation.AutomationProperties.SetName(ConfirmInstallButton, then ? Strings.InstallAndOpenName : Strings.InstallAppName);
    }

    public async Task InspectFileAsync(string filePath, bool thenOpen = false, SiteFile? from = null)
    {
        Opens(thenOpen);
        VerifiedDigest = null;
        if (selectedFilePath != filePath) LeaveFile();
        selectedFilePath = filePath;
        cameFrom = from;
        verifiedIdentity = null;
        refused = null;
        lastErrorDetails = string.Empty;

        var fileName = Path.GetFileName(filePath);
        ShowVerifying(fileName);
        StatusMessage?.Invoke(Strings.CheckingApk);

        try
        {
            if (!AppBundles.IsAppFile(filePath))
            {
                throw new UnsupportedFileException();
            }

            // A bundle is opened, its splits for this PC chosen (the density the engine gives
            // apps here) and every chosen APK verified, as the import will do; the extracted
            // copies are deleted here.
            var options = BundleOptions.ForThisPc();
            var (identity, icon, fileSize, abis, ownName, partsText, digest) = await Task.Run(async () =>
            {
                options = options with { Arm = EngineTranslates() };
                var sizeText = FormatHelper.GetFileSizeText(filePath);
                if (AppBundles.IsBundle(filePath))
                {
                    using var intake = await AppBundles.OpenAsync(filePath, Path.Combine(Path.GetTempPath(), "AndroDos inspect"),
                        options, ApkVerifier.VerifyAsync);
                    var bundleAbis = string.Join(',', new[] { intake.Base }.Concat(intake.Splits)
                        .SelectMany(x => x.Identity.Abis.Split(',', StringSplitOptions.RemoveEmptyEntries)).Distinct().Order(StringComparer.Ordinal));
                    AppBlocking.Require(Blocked(), intake.Base.Identity.Package, intake.Base.File);
                    var own = ApkPresentation.Read(intake.Base.File, intake.Splits.Select(x => x.File));
                    return (intake.Base.Identity, ApkIconLoader.ExtractIconFromApk(intake.Base.File, own), sizeText, bundleAbis,
                        own.Label ?? intake.DisplayName, (Func<string?>)(() => BundleMessages.PartsSummary(intake)), await ApkFiles.HashAsync(intake.Base.File));
                }
                ApkFiles.InspectArchive(filePath);
                ApkIdentity verified;
                try { verified = await ApkVerifier.VerifyAsync(filePath); }
                catch (Exception e) when (e is InvalidDataException or System.Security.Cryptography.CryptographicException)
                {
                    throw InstallRefusals.Create(InstallRefusal.Unverified, "APK signature verification failed. " + e.Message, e);
                }
                InstallRefusals.RequireWhole([ApkFiles.ReadManifest(filePath)]);
                InstallRefusals.RequireRunnableCode(verified.Abis, options.Arm);
                AppBlocking.Require(Blocked(), verified.Package, filePath);
                var stated = ApkPresentation.Read(filePath);
                return (verified, ApkIconLoader.ExtractIconFromApk(filePath, stated), sizeText, verified.Abis, stated.Label, (Func<string?>)(() => null), await ApkFiles.HashAsync(filePath));
            });

            var chosen = partsText;
            if (InstallRefusals.IsTranslated(abis)) partsText = () => (chosen() is { } known ? known + Environment.NewLine : "") + FormatHelper.TranslatedNote;
            VerifiedDigest = digest;
            ShowReview(fileName, identity, icon, fileSize, abis, ownName, partsText, from);
        }
        catch (Exception error)
        {
            ShowRefused(error, fileName);
            if (from is not null && selectedFilePath == filePath) LeaveFile();
        }
    }

    private sealed class UnsupportedFileException() : NotSupportedException(BundleMessages.UnsupportedFile);

    internal void ShowRefused(Exception error, string fileName)
    {
        VerifyingPanel.Visibility = Visibility.Collapsed;
        ReviewPanel.Visibility = Visibility.Collapsed;
        refused = (error, fileName);
        ShowRefusal();
        lastErrorDetails = $"File: {fileName}\nError: {error.Message}";
        VerificationErrorDetails.Text = lastErrorDetails;
        VerificationErrorExpander.IsExpanded = false;
        VerificationErrorPanel.Visibility = Visibility.Visible;
        StatusMessage?.Invoke(Strings.ErrorNotInstalled(VerificationErrorTitle.Text));
    }

    private void ShowRefusal()
    {
        if (refused is not var (error, fileName)) return;
        var refusal = BundleMessages.Describe(error, fileName);
        VerificationErrorTitle.Text = refusal?.Title ?? (error is UnsupportedFileException ? Strings.FileKindNotSupported : Strings.FileNotRead);
        VerificationErrorSummary.Text = refusal?.Summary ?? (error is UnsupportedFileException ? BundleMessages.UnsupportedFile : Strings.FileNotReadText(fileName));
    }

    /// <summary>The language changed: what was written here by code, again. The name that the user typed stays.</summary>
    public void ShowLanguage()
    {
        Opens(ThenOpen);
        UpdateStepper(step);
        ShowRefusal();
        if (verifiedIdentity is { } identity) ShowReviewTexts(identity);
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

    internal void ShowReview(string fileName, ApkIdentity identity, ImageSource? icon, string fileSize, string abis, string? ownName, Func<string?> partsText, SiteFile? from = null)
    {
        verifiedIdentity = identity;
        cameFrom = from;
        origin = OriginOf(identity);
        (parts, verifiedAbis) = (partsText, abis);
        var defaultDisplayName = ownName ?? Path.GetFileNameWithoutExtension(fileName);
        SelectedFileNameText.Text = fileName;
        SummaryAppTitle.Text = defaultDisplayName;
        DisplayNameBox.Text = defaultDisplayName;
        SummaryPackageText.Text = identity.Package;
        SummaryVersionText.Text = string.IsNullOrWhiteSpace(identity.VersionName)
            ? identity.VersionCode.ToString()
            : $"{identity.VersionName} ({identity.VersionCode})";
        SummarySizeText.Text = fileSize;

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

        SignerFingerprintText.Text = FormatHelper.FormatSha256(identity.Signers);
        ShowReviewTexts(identity);

        ConfirmInstallButton.IsEnabled = engineConfigured && origin != SignerOrigin.OtherThanInstalled;  // refused by the import too
        VerifyingPanel.Visibility = Visibility.Collapsed;
        ReviewPanel.Visibility = Visibility.Visible;
        StatusMessage?.Invoke(partsText() is null
            ? Strings.ReviewApk(ConfirmInstallButton.Content)
            : Strings.ReviewBundle(ConfirmInstallButton.Content));
        // Said last, so that a screen reader does not lose it to the line above.
        if (SignerCheck.IsWarning(origin)) StatusMessage?.Invoke(Strings.Origin(origin));
    }

    /// <summary>What the signing key says: for a file from a site always, with where it is from; for any other file when it is a
    /// warning. A valid signature alone says little.</summary>
    private void ShowOrigin()
    {
        var warning = SignerCheck.IsWarning(origin);
        var shown = warning || cameFrom is not null;
        OriginFromText.Text = cameFrom is not { } from ? "" : from.Address is { } address ? Strings.OriginFrom(from.Site, address) : Strings.AskedByApp(from.Site);
        OriginFromText.Visibility = cameFrom is null ? Visibility.Collapsed : Visibility.Visible;
        OriginText.Text = OriginWarningText.Text = shown ? Strings.Origin(origin) : "";
        OriginPanel.Visibility = shown ? Visibility.Visible : Visibility.Collapsed;
        OriginText.Visibility = warning ? Visibility.Collapsed : Visibility.Visible;
        OriginWarning.Visibility = warning ? Visibility.Visible : Visibility.Collapsed;
        System.Windows.Automation.AutomationProperties.SetHelpText(ConfirmInstallButton, warning ? Strings.Origin(origin) : "");
    }

    private void ShowReviewTexts(ApkIdentity identity)
    {
        ShowOrigin();
        SummaryPartsText.Text = parts() ?? string.Empty;
        SummaryPartsText.Visibility = parts() is null ? Visibility.Collapsed : Visibility.Visible;
        SummaryAbiText.Text = FormatHelper.DescribeAbis(verifiedAbis);
        SignatureStatusPill.CustomText = Strings.SignatureValidScheme(identity.Scheme);
        if (identity.Internet)
        {
            NetworkPermissionDesc.Text = Strings.ManifestAsksNetwork;
            NetworkPermissionPill.Kind = StatusPillKind.Info;
            NetworkPermissionPill.CustomText = Strings.AskedInManifest;
        }
        else
        {
            NetworkPermissionDesc.Text = Strings.ManifestNoNetwork;
            NetworkPermissionPill.Kind = StatusPillKind.Works;
            NetworkPermissionPill.CustomText = Strings.BlockedByDefault;
        }
    }

    public void MarkInstalling() => UpdateStepper(3);

    private void UpdateStepper(int next)
    {
        step = next;
        ApplyStepVisual(Step1Badge, Step1Number, Step1Label, Strings.Step1, "1", step > 1, step == 1);
        ApplyStepVisual(Step2Badge, Step2Number, Step2Label, Strings.Step2, "2", step > 2, step == 2);
        ApplyStepVisual(Step3Badge, Step3Number, Step3Label, Strings.Step3, "3", false, step == 3);
    }

    private static void ApplyStepVisual(Border badge, TextBlock num, TextBlock label, string text, string index, bool done, bool current)
    {
        // What the colours and the check mark show, in words.
        System.Windows.Automation.AutomationProperties.SetName(label, done ? Strings.StepDone(text) : current ? Strings.StepCurrent(text) : text);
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
            StatusMessage?.Invoke(Strings.FingerprintCopied);
        }
    }

    private void CopyErrorDetails_Click(object sender, RoutedEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(lastErrorDetails))
        {
            Clipboard.SetText(lastErrorDetails);
            StatusMessage?.Invoke(Strings.DetailsCopied);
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
