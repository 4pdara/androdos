using AndroDos.Core;

namespace AndroDos.Desktop.Services;

/// <summary>Titles and explanations for each class of install refusal (<see cref="InstallRefusal"/>):
/// archive structure, signature, ABI, size, and the bundle-specific ones of <see cref="AppBundles"/>.</summary>
public static class BundleMessages
{
    public static string PickerFilter => Strings.ApkFilter;

    public static string UnsupportedFile => Strings.FileKindText;

    /// <summary>The title and explanation for a refused bundle, or null when the error is not a bundle refusal.</summary>
    public static (string Title, string Summary)? Describe(Exception error, string fileName)
    {
        var apkm = fileName.EndsWith(".apkm", StringComparison.OrdinalIgnoreCase);
        var bundle = AppBundles.IsBundle(fileName);
        return InstallRefusals.Of(error) switch
        {
            InstallRefusal.NotZip or InstallRefusal.Encrypted when apkm => (Strings.ApkmNotOpened,
                Strings.ApkmEncrypted),
            InstallRefusal.NotZip or InstallRefusal.Encrypted => (Strings.BundleNotOpened,
                Strings.BundleEncrypted),
            InstallRefusal.NoApk => (Strings.BundleEmpty, Strings.BundleEmptyText),
            InstallRefusal.NoBase => (Strings.BundleNoBase,
                Strings.BundleNoBaseText),
            InstallRefusal.TwoBases => (Strings.BundleInvalid, Strings.BundleTwoBases),
            InstallRefusal.DuplicateSplit => (Strings.BundleInvalid, Strings.BundleTwice),
            InstallRefusal.OtherPackage => (Strings.BundleMixed, Strings.BundleMixedText),
            InstallRefusal.OtherSigner => (Strings.BundleSigners,
                Strings.BundleSignersText),
            InstallRefusal.OtherVersion => (Strings.BundleVersions, Strings.BundleVersionsText),
            InstallRefusal.NoX86Code => (Strings.WrongProcessor,
                Strings.WrongProcessorText),
            InstallRefusal.PartOnly => (Strings.PartOnly, Strings.PartOnlyText),
            InstallRefusal.PartsMissing => (Strings.PartsMissing, Strings.PartsMissingText),
            InstallRefusal.SignerChanged => (Strings.SignerChanged, Strings.OriginOtherInstalled),
            InstallRefusal.OlderVersion => (Strings.OlderVersion, Strings.OlderVersionText),
            InstallRefusal.BlockedBrowser => (Strings.AppBlocked, Strings.BlockedBrowserText),
            InstallRefusal.BlockedVpn => (Strings.AppBlocked, Strings.BlockedVpnText),
            InstallRefusal.BlockedApp => (Strings.AppBlocked, Strings.BlockedAppText),
            InstallRefusal.ExpansionFiles => (Strings.ObbNotSupported,
                Strings.ObbNotSupportedText),
            InstallRefusal.TooManyParts => (Strings.TooManyParts, Strings.TooManyPartsText),
            InstallRefusal.Unsafe => (Strings.BadStructure,
                Strings.BadStructureText),
            InstallRefusal.TooLarge => (Strings.FileTooLarge,
                Strings.FileTooLargeText),
            InstallRefusal.Unverified => (bundle ? Strings.BundleBadSignature : Strings.FileBadSignature,
                bundle ? Strings.UnverifiedBundle : fileName.Length == 0 ? Strings.UnverifiedFile : Strings.UnverifiedNamed(fileName)),
            _ => null
        };
    }

    /// <summary>How many of the bundle's APKs were chosen for this PC, and what they are.</summary>
    public static string PartsSummary(BundleIntake intake)
    {
        var details = new List<string> { Strings.PartBase };
        var abi = intake.Splits.FirstOrDefault(x => x.Role == "abi");
        if (abi is not null) details.Add(abi.Split.Contains("arm", StringComparison.Ordinal) && !abi.Split.EndsWith("x86_64", StringComparison.Ordinal) ? Strings.PartArm : Strings.PartX64);
        if (intake.Splits.Any(x => x.Role == "density")) details.Add(Strings.PartDensity);
        var languages = intake.Splits.Count(x => x.Role == "language");
        if (languages > 0) details.Add(Strings.PartLanguages(languages));
        var features = intake.Splits.Count(x => x.Role == "feature");
        if (features > 0) details.Add(Strings.PartFeatures(features));
        var other = intake.Splits.Count(x => x.Role == "other");
        if (other > 0) details.Add(Strings.PartOthers(other));
        var chosen = Strings.PartsChosen(intake.Kind.ToUpperInvariant(), intake.ChosenApks, intake.TotalApks, string.Join(", ", details));
        return intake.MissingLanguage is { } language ? chosen + Environment.NewLine + Strings.PartLanguageMissing(WindowsLanguages.Name(language)) : chosen;
    }
}
