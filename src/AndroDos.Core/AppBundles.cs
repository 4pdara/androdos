using System.IO.Compression;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AndroDos.Core;

/// <summary>Why an APK or a bundle was refused (the desktop app shows each in Hebrew). Unsafe is the
/// archive's structure (names, manifest, not an APK); TooLarge a size limit; Unverified the signature.</summary>
public enum InstallRefusal
{
    NotZip, Encrypted, Unsafe, NoApk, NoBase, TwoBases, DuplicateSplit, OtherPackage, OtherSigner, OtherVersion,
    NoX86Code, ExpansionFiles, TooManyParts, Unverified, TooLarge,
    /// <summary>The APK is a split of an app, not the app.</summary>
    PartOnly,
    /// <summary>The app's base APK says that it does not work without splits that are not there.</summary>
    PartsMissing,
    /// <summary>Another key than the installed app's; or an older version than it.</summary>
    SignerChanged, OlderVersion,
    /// <summary>The settings refuse such apps, or this one (<see cref="AppBlocking"/>).</summary>
    BlockedBrowser, BlockedVpn, BlockedApp
}

/// <summary>The app is in the library in this very version. SameFile: from this very file; otherwise another build with
/// the same version number, which the user may want in its place.</summary>
public sealed class AlreadyInstalledException(ManagedApp app, bool sameFile) : InvalidOperationException("This version of the app is already installed.")
{
    public ManagedApp App { get; } = app;
    public bool SameFile { get; } = sameFile;
}

/// <summary>The ARM code an app needs translated, or an engine translates: each value has what comes before it as well.
/// Arm64 is arm64-v8a; Arm32 is armeabi-v7a, and the older armeabi.</summary>
public enum ArmCode { None, Arm64, Arm32 }

/// <summary>A refusal is an <see cref="InvalidDataException"/> whose Data names the <see cref="InstallRefusal"/>.</summary>
public static class InstallRefusals
{
    private const string Key = "AndroDos.InstallRefusal";
    public static InvalidDataException Create(InstallRefusal reason, string message, Exception? inner = null)
    {
        var error = new InvalidDataException(message, inner);
        error.Data[Key] = reason;
        return error;
    }
    /// <summary>Refuses what is only a part of an app, as Android does (INSTALL_FAILED_MISSING_SPLIT): a split by itself, or a
    /// base without the splits it asks for. A site that offers an app of many files lets one of them be downloaded alone.</summary>
    /// <param name="parts">The manifests of the APKs that are to be installed together.</param>
    public static void RequireWhole(IReadOnlyList<BinaryXml.ManifestFacts> parts)
    {
        if (parts.All(x => x.Split != "")) throw Create(InstallRefusal.PartOnly, "The file is the split " + parts[0].Split + " of " + parts[0].Package + ", not the app.");
        static IEnumerable<string> Types(string list) => list.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        var missing = parts.SelectMany(x => Types(x.RequiredSplitTypes)).Except(parts.SelectMany(x => Types(x.SplitTypes))).Distinct().Order(StringComparer.Ordinal).ToList();
        if (missing.Count > 0) throw Create(InstallRefusal.PartsMissing, "The app needs parts that are not in the file: " + string.Join(", ", missing) + ".");
        if (parts.Count == 1 && parts[0].SplitRequired) throw Create(InstallRefusal.PartsMissing, "The app needs split APKs, and the file has none.");
    }
    public static InvalidDataException NoRunnableCode(IEnumerable<string> abis, ArmCode arm) => Create(InstallRefusal.NoX86Code,
        "The app's native code is only for " + string.Join(", ", abis.Distinct().Order(StringComparer.Ordinal)) + arm switch
        {
            ArmCode.Arm32 => ". AndroDos runs x86_64 code, and ARM code by translation; it does not run 32-bit x86 code.",
            ArmCode.Arm64 => ". AndroDos runs x86_64 code, and arm64-v8a code by translation; this engine does not run 32-bit code.",
            _ => ". AndroDos runs x86_64 code; this engine does not translate ARM code.",
        });
    /// <summary>The ABIs the engine can run, in the order in which it chooses one for an app (HostAppAbi.java).</summary>
    public static IEnumerable<string> RunnableAbis(ArmCode arm)
    {
        yield return "x86_64";
        if (arm >= ArmCode.Arm64) yield return "arm64-v8a";
        if (arm < ArmCode.Arm32) yield break;
        yield return "armeabi-v7a";
        yield return "armeabi";
    }
    /// <summary>Refuses an app with native code this engine cannot run (<see cref="ApkIdentity.Abis"/>): x86_64 runs as it is,
    /// ARM code is translated by an engine that can (<see cref="EngineCapabilities.Arm"/>), 32-bit x86 code does not run.</summary>
    public static void RequireRunnableCode(string abis, ArmCode arm)
    {
        var all = Split(abis);
        if (all.Length > 0 && !RunnableAbis(arm).Any(all.Contains)) throw NoRunnableCode(all, arm);
    }
    /// <summary>The app has ARM code and no x86_64 code: it runs translated (experimental).</summary>
    public static bool IsTranslated(string? abis) => Split(abis ?? "") is var all && !all.Contains("x86_64") && RunnableAbis(ArmCode.Arm32).Any(all.Contains);
    private static string[] Split(string abis) => abis.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
    /// <summary>The refusal an exception (or one it wraps) carries, if any.</summary>
    public static InstallRefusal? Of(Exception? error)
    {
        for (; error is not null; error = error.InnerException)
            if (error.Data[Key] is InstallRefusal reason) return reason;
        return null;
    }
}

/// <summary>What the bundle intake chooses for this PC.</summary>
/// <param name="Dpi">The screen density in Android dots per inch (160 = mdpi = Windows 100%).</param>
/// <param name="Languages">Language splits to keep, besides the base's own resources.</param>
/// <param name="Arm">The ARM code the engine translates: chosen where a module has no x86_64 code.</param>
/// <param name="First">The language apps start in here; a bundle without it says so (<see cref="BundleIntake.MissingLanguage"/>).</param>
public sealed record BundleOptions(int Dpi = BundleOptions.DefaultDpi, IReadOnlyList<string>? Languages = null, ArmCode Arm = ArmCode.None, string? First = null)
{
    /// <summary>xhdpi: the default where no density is given (the manager and the command line give the engine's, DisplayDensity).</summary>
    public const int DefaultDpi = 320;
    public static readonly IReadOnlyList<string> DefaultLanguages = ["he", "en", "fr"];
    public IReadOnlyList<string> ChosenLanguages => Languages ?? DefaultLanguages;
    /// <summary>The density and the languages the engine gives apps on this PC: those of Windows besides he, en and fr.</summary>
    public static BundleOptions ForThisPc() => new(DisplayDensity.EngineAndroidDpi(),
        DefaultLanguages.Union(WindowsLanguages.All).ToList(), First: WindowsLanguages.All[0]);
    /// <summary>Windows DPI (96 = 100%) to Android density (160 = mdpi).</summary>
    public static int AndroidDpi(double windowsDpi) => (int)Math.Clamp(Math.Round(windowsDpi / 96 * 160), 120, 640);
}

/// <param name="File">The extracted APK in the intake's staging folder.</param>
/// <param name="Entry">Its name inside the bundle (for messages and logs only).</param>
/// <param name="Split">The manifest's split name; empty for the base APK.</param>
/// <param name="Role">base, abi, density, language, feature or other.</param>
public sealed record BundlePart(string File, string Entry, string Split, string Role, ApkIdentity Identity);

/// <summary>A verified bundle: the base APK and the split APKs chosen for this PC, extracted to
/// <see cref="Folder"/>, which <see cref="Dispose"/> deletes.</summary>
public sealed class BundleIntake(string kind, string displayName, BundlePart @base, IReadOnlyList<BundlePart> splits,
    int totalApks, IReadOnlyList<string> skipped, string folder, string? missingLanguage = null) : IDisposable
{
    /// <summary>apks, apkm or xapk.</summary>
    public string Kind { get; } = kind;
    /// <summary>The app's name from the bundle's own metadata (info.json, manifest.json, meta.sai_v2.json), else the file name.</summary>
    public string DisplayName { get; } = displayName;
    public BundlePart Base { get; } = @base;
    public IReadOnlyList<BundlePart> Splits { get; } = splits;
    /// <summary>Every APK the bundle holds (base included).</summary>
    public int TotalApks { get; } = totalApks;
    /// <summary>Split names not chosen for this PC.</summary>
    public IReadOnlyList<string> Skipped { get; } = skipped;
    public string Folder { get; } = folder;
    /// <summary>The user's language ("he"), when the bundle has parts for languages and nothing in this one: the app will
    /// be in another language, whatever Windows says (Moovit's bundle of 35 APKs without a Hebrew one). Else null.</summary>
    public string? MissingLanguage { get; } = missingLanguage;
    public int ChosenApks => 1 + Splits.Count;
    public void Dispose()
    {
        try { if (Directory.Exists(Folder)) Directory.Delete(Folder, true); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { /* Staging is cleaned on the next run. */ }
    }
}

/// <summary>
/// App bundles: .apks (bundletool and SAI), .apkm (APKMirror) and .xapk (APKPure). The bundle is
/// opened as a ZIP (size, entry-count and name checks as for an APK; nothing is executed), every
/// APK in it is extracted under a numbered name, the base APK is the one whose manifest has no
/// split name, and the splits this PC needs are chosen as Play would deliver them to the engine's
/// device: the x86_64 ABI split (or an ARM one without it, where the engine translates it; 32-bit x86 code is refused), the density nearest the
/// screen, the languages he, en and fr and those of Windows, and every feature split with its own configuration splits.
/// Every chosen APK is verified with AndroDos's own verifier and must have the base's package,
/// signer and versionCode; the engine then installs the set as PackageManager does
/// (art/framework/SPLIT-APK.md).
/// </summary>
public static class AppBundles
{
    public static readonly IReadOnlyList<string> Extensions = [".apks", ".apkm", ".xapk"];
    public const int MaxEntries = 10_000, MaxApkEntries = 500;
    /// <summary>The engine places at most 64 APKs (base included).</summary>
    public const int MaxChosen = 64;
    public const long MaxBundleBytes = 4 * ApkFiles.MaxBytes;
    private const int MaxMetadataBytes = 1024 * 1024;

    public static bool IsBundle(string path) => Extensions.Contains(Path.GetExtension(path).ToLowerInvariant());
    public static bool IsAppFile(string path) => IsBundle(path) || Path.GetExtension(path).Equals(".apk", StringComparison.OrdinalIgnoreCase);

    private static readonly Dictionary<string, int> Densities = new()
    {
        ["ldpi"] = 120, ["mdpi"] = 160, ["tvdpi"] = 213, ["hdpi"] = 240, ["xhdpi"] = 320, ["xxhdpi"] = 480, ["xxxhdpi"] = 640
    };
    private static readonly HashSet<string> Abis = ["armeabi", "armeabi_v7a", "arm64_v8a", "x86", "x86_64", "mips", "mips64", "riscv64"];

    /// <summary>
    /// Chooses the splits for this PC from the bundle's split names (the base is not among them).
    /// Returns each chosen split with its role; throws a NoX86Code refusal (<see cref="InstallRefusals"/>) when a
    /// module's ABI splits hold no code this engine runs. One app runs one ABI: x86_64 when every module has it.
    /// </summary>
    public static IReadOnlyList<(string Split, string Role)> ChooseSplits(IEnumerable<string> splitNames, BundleOptions options)
    {
        var names = splitNames.ToList();
        var features = names.Where(x => Parse(x).Module is null).ToHashSet(StringComparer.Ordinal);
        // (A configuration split of a feature module the bundle does not hold has nothing to configure.)
        var chosen = new List<(string, string)>();
        foreach (var feature in names.Where(features.Contains)) chosen.Add((feature, "feature"));
        var languages = options.ChosenLanguages.Select(Language).ToHashSet(StringComparer.Ordinal);
        var modules = names.Select(x => Parse(x)).Where(x => x.Module is not null).GroupBy(x => x.Module!)
            .Where(x => x.Key == "" || features.Contains(x.Key)).ToList();
        // One ABI for the whole app: the first that every module with native code has.
        var code = modules.Select(m => m.Select(x => x.Qualifier).Where(Abis.Contains).ToList()).Where(x => x.Count > 0).ToList();
        var runs = InstallRefusals.RunnableAbis(options.Arm).Select(x => x.Replace('-', '_')).FirstOrDefault(x => code.All(m => m.Contains(x)))
            ?? throw InstallRefusals.NoRunnableCode(code.First(m => !m.Contains("x86_64")).Select(x => x.Replace('_', '-')), options.Arm);
        foreach (var module in modules)
        {
            var configs = module.ToList();
            var abis = configs.Where(x => Abis.Contains(x.Qualifier)).ToList();
            if (abis.Count > 0)
            {
                chosen.Add((abis.First(x => x.Qualifier == runs).Name, "abi"));
            }
            var densities = configs.Where(x => Densities.ContainsKey(x.Qualifier)).ToList();
            if (densities.Count > 0)
            {
                var nearest = densities.OrderBy(x => Math.Abs(Densities[x.Qualifier] - options.Dpi))
                    .ThenByDescending(x => Densities[x.Qualifier]).First();
                chosen.Add((nearest.Name, "density"));
            }
            foreach (var config in configs.Where(x => !Abis.Contains(x.Qualifier) && !Densities.ContainsKey(x.Qualifier)))
            {
                if (IsLanguage(config.Qualifier))
                {
                    if (languages.Contains(Language(config.Qualifier))) chosen.Add((config.Name, "language"));
                }
                else chosen.Add((config.Name, "other")); // e.g. texture formats: kept, the resources choose.
            }
        }
        return chosen;
    }

    private sealed record SplitName(string Name, string? Module, string Qualifier);
    private static SplitName Parse(string split)
    {
        if (split.StartsWith("config.", StringComparison.Ordinal)) return new(split, "", split["config.".Length..]);
        var at = split.IndexOf(".config.", StringComparison.Ordinal);
        return at > 0 ? new(split, split[..at], split[(at + ".config.".Length)..]) : new(split, null, "");
    }
    private static bool IsLanguage(string qualifier) => !Abis.Contains(qualifier) && !Densities.ContainsKey(qualifier)
        && Regex.IsMatch(qualifier, "^[a-z]{2,3}([-_][A-Za-z0-9]+)*$");
    /// <summary>Whether the parts hold languages, but not this one (English is what the base of nearly every app has).</summary>
    public static bool LacksLanguage(IEnumerable<string> splitNames, string language)
    {
        var languages = splitNames.Select(Parse).Where(x => x.Module is not null && IsLanguage(x.Qualifier)).Select(x => Language(x.Qualifier)).ToHashSet();
        return languages.Count > 0 && Language(language) != "en" && !languages.Contains(Language(language));
    }
    internal static string Language(string qualifier)
    {
        var code = qualifier.Split('-', '_')[0].ToLowerInvariant();
        return code switch { "iw" => "he", "in" => "id", "ji" => "yi", _ => code };
    }

    /// <summary>Opens, checks, chooses and verifies a bundle; see the class summary. The caller disposes the result.</summary>
    /// <param name="staging">A folder for the extracted APKs (a new subfolder is made in it).</param>
    public static async Task<BundleIntake> OpenAsync(string source, string staging, BundleOptions options,
        Func<string, CancellationToken, Task<ApkIdentity>> verify, CancellationToken token = default)
    {
        var kind = Path.GetExtension(source).TrimStart('.').ToLowerInvariant();
        if (!IsBundle(source)) throw new InvalidDataException("Choose an .apk, .apks, .apkm or .xapk file.");
        var folder = Path.Combine(staging, "bundle-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(folder);
        try { return await OpenCoreAsync(source, kind, folder, options, verify, token); }
        catch
        {
            try { Directory.Delete(folder, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
            throw;
        }
    }

    private static string NotPlainAdvice(string kind) => kind == "apkm"
        ? " Newer APKMirror .apkm files are encrypted for APKMirror's own installer: open the file with the APKMirror Installer app, or download the app as a plain APK or an unencrypted bundle."
        : " Download the app as a plain APK or an unencrypted .apks, .apkm or .xapk bundle.";

    private static async Task<BundleIntake> OpenCoreAsync(string source, string kind, string folder, BundleOptions options,
        Func<string, CancellationToken, Task<ApkIdentity>> verify, CancellationToken token)
    {
        await using var input = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (input.Length > MaxBundleBytes) throw InstallRefusals.Create(InstallRefusal.TooLarge, "The bundle is larger than 4 GB.");
        var magic = new byte[4];
        var read = await input.ReadAtLeastAsync(magic, 4, false, token);
        input.Position = 0;
        if (read < 4 || magic[0] != 'P' || magic[1] != 'K' || magic[2] is not (3 or 5) || magic[3] is not (4 or 6))
            throw InstallRefusals.Create(InstallRefusal.NotZip, "The file is not a ZIP app bundle." + NotPlainAdvice(kind));
        ZipArchive zip;
        try { zip = new ZipArchive(input, ZipArchiveMode.Read, true); }
        catch (InvalidDataException e) { throw InstallRefusals.Create(InstallRefusal.NotZip, "The file is not a readable ZIP app bundle." + NotPlainAdvice(kind), e); }
        using (zip)
        {
            if (zip.Entries.Count > MaxEntries) throw InstallRefusals.Create(InstallRefusal.Unsafe, "The bundle has too many entries.");
            // Exact duplicates are refused; names that differ only by case are distinct ZIP entries
            // (as on Android). Nothing here becomes a path: APKs are extracted under numbered names.
            var names = new HashSet<string>(StringComparer.Ordinal);
            long total = 0;
            foreach (var entry in zip.Entries)
            {
                var name = entry.FullName.Replace('\\', '/');
                if (name.StartsWith('/') || name.Contains(':') || name.Split('/').Any(x => x is ".." or ".") || !names.Add(name))
                    throw InstallRefusals.Create(InstallRefusal.Unsafe, "Ambiguous or unsafe bundle entry name.");
                total = checked(total + entry.Length);
                if (entry.Length > ApkFiles.MaxBytes || total > MaxBundleBytes)
                    throw InstallRefusals.Create(InstallRefusal.TooLarge, "Bundle expanded size limit exceeded.");
                if (entry.IsEncrypted)
                    throw InstallRefusals.Create(InstallRefusal.Encrypted, "The bundle's entries are encrypted." + NotPlainAdvice(kind));
            }
            // Expansion (OBB) files: Android/obb/<package>/main.<version>.<package>.obb in an XAPK.
            var obb = zip.Entries.Where(x => x.FullName.Replace('\\', '/').StartsWith("Android/obb/", StringComparison.OrdinalIgnoreCase)
                || x.FullName.EndsWith(".obb", StringComparison.OrdinalIgnoreCase)).ToList();
            var metadata = Metadata(zip, kind);
            if (obb.Any(x => x.Length > 0 || !x.FullName.EndsWith('/')) || metadata.Expansions)
                throw InstallRefusals.Create(InstallRefusal.ExpansionFiles,
                    "The bundle holds expansion (OBB) files under Android/obb. Expansion files are not supported yet.");
            // bundletool's standalones/ hold whole APKs for old devices, not parts of the split set.
            var apkEntries = zip.Entries.Where(x => x.FullName.EndsWith(".apk", StringComparison.OrdinalIgnoreCase) && x.Length > 0
                && !x.FullName.Replace('\\', '/').StartsWith("standalones/", StringComparison.OrdinalIgnoreCase)).ToList();
            if (apkEntries.Count == 0) throw InstallRefusals.Create(InstallRefusal.NoApk, "The bundle holds no APK.");
            if (apkEntries.Count > MaxApkEntries) throw InstallRefusals.Create(InstallRefusal.Unsafe, "The bundle holds too many APKs.");
            // Extract under numbered names (an entry name never becomes a path), then read each manifest.
            var parts = new List<(string File, string Entry, BinaryXml.ManifestFacts Facts)>();
            for (var i = 0; i < apkEntries.Count; i++)
            {
                token.ThrowIfCancellationRequested();
                var file = Path.Combine(folder, i.ToString("D3") + ".apk");
                await using (var stream = apkEntries[i].Open())
                await using (var output = new FileStream(file, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    var buffer = new byte[81920];
                    long copied = 0;
                    int count;
                    while ((count = await stream.ReadAsync(buffer, token)) > 0)
                    {
                        copied += count;
                        if (copied > ApkFiles.MaxBytes) throw InstallRefusals.Create(InstallRefusal.TooLarge, "APK size limit exceeded.");
                        await output.WriteAsync(buffer.AsMemory(0, count), token);
                    }
                }
                try
                {
                    ApkFiles.InspectArchive(file);
                    parts.Add((file, apkEntries[i].FullName, ApkFiles.ReadManifest(file)));
                }
                catch (Exception e) when (e is InvalidDataException or IOException)
                {
                    throw InstallRefusals.Create(InstallRefusals.Of(e) ?? InstallRefusal.Unsafe, apkEntries[i].FullName + " is not a valid APK. " + e.Message, e);
                }
            }
            var bases = parts.Where(x => x.Facts.Split == "").ToList();
            if (bases.Count == 0) throw InstallRefusals.Create(InstallRefusal.NoBase, "The bundle has no base APK: every APK in it is a split.");
            if (bases.Count > 1) throw InstallRefusals.Create(InstallRefusal.TwoBases,
                "The bundle holds more than one base APK: " + string.Join(", ", bases.Select(x => x.Entry)) + ".");
            var splits = parts.Where(x => x.Facts.Split != "").ToList();
            var duplicate = splits.GroupBy(x => x.Facts.Split, StringComparer.Ordinal).FirstOrDefault(x => x.Count() > 1);
            if (duplicate is not null) throw InstallRefusals.Create(InstallRefusal.DuplicateSplit,
                "The split " + duplicate.Key + " is in the bundle more than once.");
            var chosen = ChooseSplits(splits.Select(x => x.Facts.Split), options);
            if (chosen.Count + 1 > MaxChosen) throw InstallRefusals.Create(InstallRefusal.TooManyParts, "The app needs more than 64 APKs.");
            async Task<BundlePart> Verified((string File, string Entry, BinaryXml.ManifestFacts Facts) part, string role)
            {
                try { return new(part.File, part.Entry, part.Facts.Split, role, await verify(part.File, token)); }
                catch (Exception e) when (e is InvalidDataException or IOException or System.Security.Cryptography.CryptographicException)
                {
                    throw InstallRefusals.Create(InstallRefusal.Unverified, "APK signature verification failed for " + part.Entry + ". " + e.Message, e);
                }
            }
            var basePart = await Verified(bases[0], "base");
            var chosenParts = new List<BundlePart>();
            foreach (var (split, role) in chosen)
            {
                var part = await Verified(splits.Single(x => x.Facts.Split == split), role);
                var identity = part.Identity;
                if (identity.Package != basePart.Identity.Package)
                    throw InstallRefusals.Create(InstallRefusal.OtherPackage, "The split " + split + " belongs to " + identity.Package +
                        ", not to " + basePart.Identity.Package + ".");
                if (identity.Signers != basePart.Identity.Signers)
                    throw InstallRefusals.Create(InstallRefusal.OtherSigner, "The split " + split + " is signed by a different key than the base APK.");
                if (identity.VersionCode != basePart.Identity.VersionCode)
                    throw InstallRefusals.Create(InstallRefusal.OtherVersion, "The split " + split + " has versionCode " + identity.VersionCode +
                        ", the base APK " + basePart.Identity.VersionCode + ".");
                chosenParts.Add(part);
            }
            InstallRefusals.RequireWhole([bases[0].Facts, .. splits.Where(x => chosen.Any(c => c.Split == x.Facts.Split)).Select(x => x.Facts)]);
            // Native code in the chosen set (base and splits) must include code this engine runs.
            InstallRefusals.RequireRunnableCode(string.Join(',', new[] { basePart }.Concat(chosenParts).Select(x => x.Identity.Abis)), options.Arm);
            var keep = chosenParts.Select(x => x.File).Append(basePart.File).ToHashSet(StringComparer.Ordinal);
            foreach (var part in parts.Where(x => !keep.Contains(x.File))) File.Delete(part.File);
            var skipped = splits.Select(x => x.Facts.Split).Except(chosen.Select(x => x.Split)).Order(StringComparer.Ordinal).ToList();
            var displayName = metadata.Name ?? Path.GetFileNameWithoutExtension(source);
            var missing = options.First is { } first && LacksLanguage(splits.Select(x => x.Facts.Split), first)
                && !ApkPresentation.HasLanguage(basePart.File, first) ? Language(first) : null;
            return new BundleIntake(kind, displayName, basePart, chosenParts, parts.Count, skipped, folder, missing);
        }
    }

    private sealed record BundleMetadata(string? Name, bool Expansions);

    /// <summary>The app name from the bundle's own description, and whether an XAPK lists expansion files.
    /// Optional and untrusted: a missing or malformed file changes nothing else.</summary>
    private static BundleMetadata Metadata(ZipArchive zip, string kind)
    {
        JsonElement? Read(string name)
        {
            var entry = zip.Entries.FirstOrDefault(x => x.FullName.Equals(name, StringComparison.OrdinalIgnoreCase));
            if (entry is null || entry.Length is 0 or > MaxMetadataBytes) return null;
            try
            {
                using var stream = entry.Open();
                using var document = JsonDocument.Parse(stream, new JsonDocumentOptions { MaxDepth = 16 });
                return document.RootElement.ValueKind == JsonValueKind.Object ? document.RootElement.Clone() : null;
            }
            catch (Exception e) when (e is JsonException or InvalidDataException or IOException) { return null; }
        }
        string? Text(JsonElement? element, string property) =>
            element is { } value && value.TryGetProperty(property, out var text) && text.ValueKind == JsonValueKind.String ? Clean(text.GetString()) : null;
        switch (kind)
        {
            case "apkm":
                return new(Text(Read("info.json"), "app_name"), false);
            case "xapk":
                var manifest = Read("manifest.json");
                var expansions = manifest is { } m && m.TryGetProperty("expansions", out var list) &&
                    list.ValueKind == JsonValueKind.Array && list.GetArrayLength() > 0;
                return new(Text(manifest, "name"), expansions);
            default:
                return new(Text(Read("meta.sai_v2.json"), "label") ?? Text(Read("meta.sai_v1.json"), "label"), false);
        }
    }

    private static string? Clean(string? name)
    {
        if (name is null) return null;
        var text = new string(name.Where(c => !char.IsControl(c) && c is not ('\u200e' or '\u200f' or '\u202a' or '\u202b' or '\u202c' or '\u202d' or '\u202e')).ToArray()).Trim();
        if (text.Length > 80) text = text[..80].Trim();
        return text.Length == 0 ? null : text;
    }
}
