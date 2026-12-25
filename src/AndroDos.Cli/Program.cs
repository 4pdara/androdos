using System.Text.Json;
using AndroDos.Core;

Console.OutputEncoding = System.Text.Encoding.UTF8;
try
{
    var arguments = args.ToList();
    string? root = null;
    var rootIndex = arguments.IndexOf("--root");
    if (rootIndex >= 0)
    {
        if (rootIndex + 1 >= arguments.Count) throw new ArgumentException("--root requires a path.");
        root = arguments[rootIndex + 1];
        arguments.RemoveRange(rootIndex, 2);
    }
    // The density the engine gives apps on this PC (160 x the primary monitor's DPI / 96).
    var options = BundleOptions.ForThisPc();
    var dpiIndex = arguments.IndexOf("--dpi");
    if (dpiIndex >= 0)
    {
        if (dpiIndex + 1 >= arguments.Count || !int.TryParse(arguments[dpiIndex + 1], out var dpi) || dpi is < 120 or > 640)
            throw new ArgumentException("--dpi requires an Android density from 120 to 640 (160 = mdpi, 320 = xhdpi).");
        options = options with { Dpi = dpi };
        arguments.RemoveRange(dpiIndex, 2);
    }
    if (arguments.Count == 0) throw new ArgumentException(
        "Commands: verify APK | bundle FILE | configure-engine FOLDER | import FILE [AndroDos] | list | launch ID | remove ID | mark ID works|partial|broken|clear | window ID auto|phone|tablet|regular|fullscreen|reset | notifications ID [allowed|denied|ask] | background ID [on|off|open|close] | device ID [microphone|location|camera|bluetooth allowed|denied|ask] | report ID FILE.zip [NOTE] | store refresh | store search TEXT | store install PACKAGE | diagnostics FILE. Optional --root DIRECTORY, --dpi DENSITY.\n" +
        "FILE is an .apk or an app bundle (.apks, .apkm, .xapk); bundle shows the base and the splits chosen for this PC (density --dpi, default the engine's on this PC: 160 x the primary monitor's DPI / 96; x86_64, or ARM code where the configured engine translates it; he, en, fr and the languages of Windows) without importing.\n" +
        "configure-engine takes the AndroDos engine bundle folder: AndroDos.Engine.exe, runtime\\, framework.jar and framework.jar.sha256. " +
        "window sets the app's window mode (auto: phone, on its side for landscape-locked apps, regular for tablet-only apps; phone 412x915 dp; tablet 1280x800 dp; regular; fullscreen); reset returns it to its mode's size.\n" +
        "launch runs: AndroDos.Engine.exe run-app RUNTIME APK FRAMEWORK SHA256 DATA_ROOT APP_ID --window MODE [--internet] [--split SPLIT.apk ...].");
    using var library = new LibraryService(new AppPaths(root)) { BundleOptions = options };
    library.Status += text => Console.Error.WriteLine(text);
    string Arg(int index) => arguments.Count > index ? arguments[index] : throw new ArgumentException("Missing command argument.");
    void Print(object value) => Console.WriteLine(JsonSerializer.Serialize(value, JsonFiles.Options));
    switch (arguments[0])
    {
        case "verify":
            // AndroDos's own APK Signature Scheme v2/v3 verification and manifest identity.
            Print(await ApkVerifier.VerifyAsync(Arg(1)));
            break;
        case "bundle":
            // The bundle intake (AppBundles) without importing: what would be installed, or why it is refused.
            using (var intake = await AppBundles.OpenAsync(Arg(1), library.Paths.Staging,
                options with { Arm = library.EngineConfigured() ? library.EngineTranslates(EngineBundle.Open(library.Settings.EngineBundle)) : ArmCode.None }, ApkVerifier.VerifyAsync))
                Print(new { intake.Kind, intake.DisplayName, Base = intake.Base.Identity, intake.TotalApks, intake.ChosenApks,
                    Splits = intake.Splits.Select(x => new { x.Split, x.Role, x.Entry }), intake.Skipped, intake.MissingLanguage });
            break;
        case "configure-engine":
            // The AndroDos engine bundle (see EngineBundle); checked before it is saved.
            var bundle = EngineBundle.Open(Arg(1));
            library.SaveSettings(library.Settings with { EngineBundle = bundle.Root });
            Print(new { Configured = true, bundle.Engine, bundle.Runtime, bundle.Framework, bundle.FrameworkSha256 });
            break;
        case "import":
            var engine = arguments.Count > 2 ? Enum.Parse<EngineKind>(Arg(2), true) : EngineKind.AndroDos;
            if (!Enum.IsDefined(engine)) throw new ArgumentException("Unknown engine.");
            Print(await library.ImportAsync(Arg(1), engine));
            break;
        case "list": Print(library.Apps); break;
        case "launch":
            var app = library.Apps.Single(x => x.Id == Arg(1));
            var launch = await library.LaunchAsync(app);
            Print(new { launch.Process.Id, Requested = true, launch.Log, NetworkAccess = app.Identity.Internet, FunctionalSuccess = "not determined" });
            // The engine's proof (stdout) and run log (stderr) are recorded in the logs folder.
            return await launch.Completion;
        case "remove": Print(new { RemovedFromLibrary = true, EverythingDeleted = await library.RemoveFromLibraryAsync(Arg(1)) }); break;
        case "mark":
            // The user's own mark for an app (shown in the manager; it wins over the compatibility list).
            AppMark? mark = Arg(2).ToLowerInvariant() switch
            {
                "works" => AppMark.Works, "partial" => AppMark.Partial, "broken" => AppMark.Broken, "clear" => null,
                _ => throw new ArgumentException("mark takes works, partial, broken or clear.")
            };
            Print(await library.SetMarkAsync(Arg(1), mark));
            break;
        case "window":
            // The app's window mode, or "reset": the next run opens at the mode's size, not the one the user gave the window.
            var windowed = library.Apps.SingleOrDefault(x => x.Id == Arg(1)) ?? throw new ArgumentException("The application is not in the library.");
            if (Arg(2).Equals("reset", StringComparison.OrdinalIgnoreCase))
                Print(new { windowed.Id, Window = windowed.WindowMode.ToString(), PlacementReset = library.ResetWindowPlacement(windowed) });
            else
            {
                var changed = await library.SetWindowModeAsync(windowed.Id, AppWindowModes.Parse(Arg(2)));
                Print(new { changed.Id, Window = changed.WindowMode.ToString(), Engine = AppWindowModes.EngineName(changed.WindowMode) });
            }
            break;
        case "ads":
            // docs/ADS.md: ads block|show for all apps, or for one: ads APP_ID block|show
            var one = Arg(1).ToLowerInvariant() is "block" or "show" ? null : Arg(1);
            var shows = Arg(one is null ? 1 : 2).ToLowerInvariant() switch { "show" => true, "block" => false, _ => throw new ArgumentException("ads takes block or show.") };
            if (one is null) library.SaveSettings(library.Settings with { BlockAds = !shows });
            else await library.SetShowsAdsAsync(one, shows);
            Print(new { App = one, ShowsAds = shows });
            break;
        case "sites":
            // docs/SITES.md: sites | sites KIND on|off | sites youtube on|off | sites allow|refuse|forget DOMAIN
            if (arguments.Count > 1)
            {
                var (word, now) = (Arg(1).ToLowerInvariant(), library.Settings);
                var blocked = SiteBlocking.Of(now);
                if (word is "allow" or "refuse" or "forget")
                {
                    var domain = SiteBlocking.Domain(Arg(2)) ?? throw new ArgumentException("That is not the address of a site.");
                    IEnumerable<string> With(IReadOnlyList<string> list, bool mine) => mine ? list.Append(domain).Distinct() : list.Where(x => x != domain);
                    now = now with { SitesAllowed = SiteBlocking.Join(With(blocked.Allowed, word == "allow")), SitesRefused = SiteBlocking.Join(With(blocked.Refused, word == "refuse")) };
                }
                else
                {
                    var on = Arg(2).ToLowerInvariant() switch { "on" => true, "off" => false, _ => throw new ArgumentException("sites takes on or off.") };
                    if (word == "youtube") now = now with { SafeYouTube = on };
                    else if (!SiteBlocking.Kinds.Contains(word)) throw new ArgumentException("sites takes one of: " + string.Join(", ", SiteBlocking.Kinds) + ", youtube, allow, refuse, forget.");
                    else now = now with { SiteKinds = SiteBlocking.Join(SiteBlocking.Kinds.Where(x => x == word ? on : blocked.Kinds.Contains(x))) };
                    // The manager asks for the user's agreement here; at the command line the word itself is one, once it is told what it means.
                    if (on && SiteBlocking.AsksService(word)) Console.Error.WriteLine("The names of the sites that apps open are now checked with Cloudflare (docs/SITES.md).");
                }
                library.SaveSettings(now);
            }
            Print(SiteBlocking.Of(library.Settings));
            break;
        case "block":
            // docs/SITES.md, "Apps" and "The lock": block | block browsers on|off | block allow|refuse|forget PACKAGE | block lock|unlock
            if (arguments.Count > 1)
            {
                var (word, now) = (Arg(1).ToLowerInvariant(), library.Settings);
                if (word is "lock" or "unlock")
                {
                    if (!OperatingSystem.IsWindows()) throw new PlatformNotSupportedException("The lock is Windows' own.");
                    if (word == "unlock") library.SaveSettings(now);  // what was locked stays as the user's own choice
                    if (!await BlockingLock.SetAsync(word == "lock" ? BlockingLock.Text(now) : null)) throw new InvalidOperationException(Strings.LockNotChanged);
                }
                else
                {
                    var blocked = AppBlocking.Of(now);
                    if (word == "browsers") now = now with { BlockBrowsers = Arg(2).ToLowerInvariant() switch { "on" => true, "off" => false, _ => throw new ArgumentException("block browsers takes on or off.") } };
                    else if (word is "allow" or "refuse" or "forget")
                    {
                        var package = AppBlocking.Package(Arg(2)) ?? throw new ArgumentException("That is not the package of an app.");
                        IEnumerable<string> With(IReadOnlyList<string> list, bool mine) => mine ? list.Append(package).Distinct() : list.Where(x => x != package);
                        now = now with { AppsAllowed = SiteBlocking.Join(With(blocked.Allowed, word == "allow")), AppsRefused = SiteBlocking.Join(With(blocked.Refused, word == "refuse")) };
                    }
                    else throw new ArgumentException("block takes browsers, allow, refuse, forget, lock or unlock.");
                    library.SaveSettings(now);
                }
            }
            Print(new { Apps = AppBlocking.Of(library.Settings), Locked = library.LockedBlocking() is not null });
            break;
        case "device":
            // The user's decisions about the PC's microphone, location, camera and Bluetooth for an app (docs: DEVICE-ACCESS.md).
            var owner = library.Apps.SingleOrDefault(x => x.Id == Arg(1)) ?? throw new ArgumentException("The application is not in the library.");
            if (arguments.Count > 2)
                DeviceAccess.Set(library.Paths, owner, DeviceAccess.Parse(Arg(2)), Arg(3).ToLowerInvariant() switch
                {
                    "allowed" => DeviceDecision.Allowed, "denied" => DeviceDecision.Denied, "ask" => DeviceDecision.Unasked,
                    _ => throw new ArgumentException("device takes allowed, denied or ask.")
                });
            Print(DeviceAccess.Read(library.Paths, owner).ToDictionary(x => DeviceAccess.EngineName(x.Key), x => x.Value.ToString().ToLowerInvariant()));
            break;
        case "notifications":
            // notifications ID [allowed|denied|ask]: whether an app may show notifications in Windows.
            var notifier = library.Apps.SingleOrDefault(x => x.Id == Arg(1)) ?? throw new ArgumentException("The application is not in the library.");
            if (arguments.Count > 2)
                AppNotifications.Set(library.Paths, notifier, Arg(2).ToLowerInvariant() switch
                {
                    "allowed" => DeviceDecision.Allowed, "denied" => DeviceDecision.Denied, "ask" => DeviceDecision.Unasked,
                    _ => throw new ArgumentException("notifications takes allowed, denied or ask.")
                });
            Print(new { notifications = AppNotifications.Read(library.Paths, notifier).ToString().ToLowerInvariant() });
            break;
        case "background":
            // background ID [on|off|open|close]: whether the X keeps the app running, and the app that runs (BACKGROUND-HOST.md).
            var kept = library.Apps.SingleOrDefault(x => x.Id == Arg(1)) ?? throw new ArgumentException("The application is not in the library.");
            bool? done = arguments.Count < 3 ? null : Arg(2).ToLowerInvariant() switch
            {
                "on" => Choose(true), "off" => Choose(false),
                "open" => AppBackground.Open(library.Paths, kept), "close" => AppBackground.Close(library.Paths, kept),
                _ => throw new ArgumentException("background takes on, off, open or close.")
            };
            bool Choose(bool on) { AppBackground.Set(library.Paths, kept, on); return true; }
            Print(new { KeepsRunning = AppBackground.Read(library.Paths, kept), Running = AppBackground.IsRunning(library.Paths, kept),
                Hidden = AppBackground.IsHidden(library.Paths, kept), Done = done });
            break;
        case "report":
            // report <app-id> <target.zip> [note]: explicit problem report for one app, to send to the developers.
            Print(new { File = library.CreateProblemReport(Arg(1), Arg(2), arguments.Count > 3 ? Arg(3) : null) });
            break;
        case "store":
            // The sources' catalog (docs/STORE.md), exactly as the manager's store page uses it.
            var store = new StoreService(library.Paths);
            if (Arg(1) == "refresh")
            {
                var fresh = await store.RefreshAsync(DateTimeOffset.UtcNow, force: true);
                Print(new { fresh.Timestamp, fresh.IndexSha256, Apps = StoreService.OnePerApp(fresh.Apps, library.Apps, null).Count, Sources = fresh.Apps.GroupBy(x => x.Source).ToDictionary(x => x.Key, x => x.Count()), Failed = fresh.Failed.Select(x => x.Source.Name + ": " + x.Error.Message) });
                break;
            }
            var catalog = store.Load() ?? throw new InvalidOperationException("Run store refresh first.");
            var apps = StoreService.OnePerApp(catalog.Apps, library.Apps, null);
            if (Arg(1) == "search")
                Print(apps.Where(x => (x.Name + "\n" + x.Package + "\n" + x.Author).Contains(Arg(2), StringComparison.OrdinalIgnoreCase)).Take(50));
            else if (Arg(1) == "install")
            {
                var offered = apps.SingleOrDefault(x => x.Package == Arg(2)) ?? throw new ArgumentException("The store does not have this package.");
                var file = await store.DownloadAsync(offered);
                try { Print(await library.ImportAsync(file, EngineKind.AndroDos, offered.Name)); }
                finally { File.Delete(file); }
            }
            else throw new ArgumentException("Unknown store command.");
            break;
        case "diagnostics": Print(new { File = library.ExportDiagnostics(Arg(1)) }); break;
        default: throw new ArgumentException("Unknown command.");
    }
    return 0;
}
catch (Exception error)
{
    Console.Error.WriteLine(error.Message);
    return 1;
}
