using System.Diagnostics;
using System.IO.Compression;
using AndroDos.Core;

// Stand-in for AndroDos.Engine.exe in the launch tests: prints a proof line on
// stdout and a run log on stderr (with the data root, to check redaction), and
// exits with a crash code.
if (args.Length > 0 && args[0] == "--stand-in-engine")
{
    Console.WriteLine("{\"passed\":false,\"product_run\":true,\"app_id\":\"" + args[7] + "\"}");
    Console.Error.WriteLine("ANDRODOS_APP_PROFILE=created\nANDRODOS_APP_DATA=new\nFATAL EXCEPTION: main at " + args[6]);
    return 7;
}

var tests = new List<(string Name, Func<Task> Run)>();
void Test(string name, Func<Task> run) => tests.Add((name, run));
void Assert(bool condition, string message = "Assertion failed") { if (!condition) throw new Exception(message); }
async Task Reject(Func<Task> run)
{
    try { await run(); }
    catch (Exception error) when (error is InvalidDataException or InvalidOperationException) { return; }
    throw new Exception("Expected operation to be rejected.");
}
ApkIdentity Facts(string signer = "", long version = 1) =>
    new("lab.androdos.test", version, "1.0", signer == "" ? new string('a', 64) : signer, 2, "x86_64", 23, 35);
string Fixture(string root, params string[] names)
{
    var path = Path.Combine(root, Guid.NewGuid().ToString("N") + ".apk");
    using var zip = ZipFile.Open(path, ZipArchiveMode.Create);
    foreach (var name in names.Length == 0 ? ["AndroidManifest.xml", "classes.dex"] : names)
    {
        using var writer = new StreamWriter(zip.CreateEntry(name).Open());
        writer.Write("test-data-only-not-a-real-APK");
    }
    return path;
}
var temporary = Path.Combine(Path.GetTempPath(), "AndroDos-tests-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(temporary);
Test("changed update signer is rejected", () => Reject(() => { VerificationFacts.CheckUpdate(Facts(), Facts(new string('b', 64))); return Task.CompletedTask; }));
Test("downgrade is rejected", () => Reject(() => { VerificationFacts.CheckUpdate(Facts(version: 2), Facts()); return Task.CompletedTask; }));
string Write(byte[] data) { var path = Path.Combine(temporary, Guid.NewGuid().ToString("N") + ".apk"); File.WriteAllBytes(path, data); return path; }
var rsa = TestApk.Rsa(); var ec = TestApk.Ec();
byte[] Unsigned(string package = "lab.androdos.signed", int version = 7) => TestApk.Zip(TestApk.Manifest(package, version, "7.0-test", 24, 35), ("lib/x86_64/libprobe.so", "elf-test-only"u8.ToArray()));
Test("v2+v3 RSA signed APK is verified with manifest identity", () =>
{
    var identity = ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa)));
    Assert(identity == new ApkIdentity("lab.androdos.signed", 7, "7.0-test", rsa.CertificateSha256, 3, "x86_64", 24, 35), identity.ToString());
    return Task.CompletedTask;
});
Test("v2-only ECDSA signed APK is verified as scheme 2", () =>
{
    var identity = ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), ec, v3: false)));
    Assert(identity.Scheme == 2 && identity.Signers == ec.CertificateSha256);
    return Task.CompletedTask;
});
Test("unsigned (or JAR-only) APK is rejected", () => Reject(() => { ApkVerifier.Verify(Write(Unsigned())); return Task.CompletedTask; }));
Test("any changed byte in the signed contents is rejected", async () =>
{
    var signed = TestApk.Sign(Unsigned(), rsa);
    foreach (var at in new[] { 0, 40, signed.Length - 30, signed.Length - 3 })
    {
        var changed = (byte[])signed.Clone(); changed[at] ^= 0x01;
        await Reject(() => { ApkVerifier.Verify(Write(changed)); return Task.CompletedTask; });
    }
});
Test("v2 and v3 blocks with different signers are rejected", () => Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa, v3Key: ec))); return Task.CompletedTask; }));
Test("signature from another key is rejected", () =>
{
    var other = TestApk.Rsa("Other");
    // The certificate of one key with the signature and public key of another.
    var forged = rsa with { Private = other.Private };
    return Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), forged))); return Task.CompletedTask; });
});
Test("invalid package name in the manifest is rejected", () => Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned("../outside"), rsa))); return Task.CompletedTask; }));
Test("ZIP duplicate names are rejected", () => Reject(() => { ApkFiles.InspectArchive(Fixture(temporary, "AndroidManifest.xml", "AndroidManifest.xml")); return Task.CompletedTask; }));
Test("ZIP traversal is rejected", () => Reject(() => { ApkFiles.InspectArchive(Fixture(temporary, "AndroidManifest.xml", "../outside")); return Task.CompletedTask; }));
Test("missing Android manifest is rejected", () => Reject(() => { ApkFiles.InspectArchive(Fixture(temporary, "classes.dex")); return Task.CompletedTask; }));
Test("digest cannot escape managed store", () => Reject(() => { new AppPaths(temporary).Apk("../outside"); return Task.CompletedTask; }));
Test("snapshot survives source modification", async () =>
{
    var source = Fixture(temporary);
    var paths = new AppPaths(Path.Combine(temporary, "snapshot"));
    var snapshot = await ApkFiles.SnapshotAsync(source, paths, default);
    var digest = await ApkFiles.HashAsync(snapshot);
    File.WriteAllText(source, "modified");
    Assert(await ApkFiles.HashAsync(snapshot) == digest);
});
string Bundle(string root)
{
    // A complete engine bundle layout. The launch tests start a stand-in process instead of the engine.
    var bundle = Path.Combine(root, "engine bundle " + Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(Path.Combine(bundle, "runtime"));
    File.WriteAllText(Path.Combine(bundle, "AndroDos.Engine.exe"), "test only");
    File.WriteAllText(Path.Combine(bundle, "framework.jar"), "test only");
    File.WriteAllText(Path.Combine(bundle, "framework.jar.sha256"), new string('c', 64) + "  framework.jar\n");
    return bundle;
}
LibraryService Library(AppPaths paths, FakeVerifier fake, Func<ProcessStartInfo, Process?>? starter = null)
{
    var library = new LibraryService(paths, fake.Verify, starter);
    library.SaveSettings(new(Bundle(paths.Root)));
    return library;
}
Test("import without a configured engine is refused and commits nothing", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "no-engine"));
    var fake = new FakeVerifier(Facts());
    using var library = new LibraryService(paths, fake.Verify);
    var error = "";
    try { await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos); }
    catch (InvalidOperationException e) { error = e.Message; }
    Assert(error == EngineBundle.NotConfigured, error);
    Assert(library.Apps.Count == 0 && fake.Calls == 0);
    Assert(!Directory.EnumerateFiles(paths.Staging).Any() && !Directory.EnumerateFiles(paths.Store).Any());
    Assert(!library.EngineConfigured());
});
Test("incomplete engine bundles are refused", async () =>
{
    foreach (var missing in new[] { "AndroDos.Engine.exe", "runtime", "framework.jar", "framework.jar.sha256" })
    {
        var bundle = Bundle(temporary);
        var path = Path.Combine(bundle, missing);
        if (Directory.Exists(path)) Directory.Delete(path); else File.Delete(path);
        await Reject(() => { EngineBundle.Open(bundle); return Task.CompletedTask; });
    }
    var bad = Bundle(temporary);
    File.WriteAllText(Path.Combine(bad, "framework.jar.sha256"), "not-a-digest");
    await Reject(() => { EngineBundle.Open(bad); return Task.CompletedTask; });
    await Reject(() => { EngineBundle.Open(Path.Combine(temporary, "no such folder")); return Task.CompletedTask; });
    var good = EngineBundle.Open(Bundle(temporary));
    Assert(good.FrameworkSha256 == new string('c', 64) && good.Runtime == Path.Combine(good.Root, "runtime"));
});
Test("the engine installer's folder opens as a bundle", async () =>
{
    var root = Path.Combine(temporary, "installed-engine");
    Directory.CreateDirectory(Path.Combine(root, "engine"));
    Directory.CreateDirectory(Path.Combine(root, "runtime"));
    Directory.CreateDirectory(Path.Combine(root, "framework"));
    File.WriteAllText(Path.Combine(root, "engine", "AndroDos.Engine.exe"), "engine");
    File.WriteAllText(Path.Combine(root, "framework", "framework-1.jar"), "jar");
    var digest = new string('d', 64);
    File.WriteAllText(Path.Combine(root, "install-manifest.json"),
        "{\"files\":[{\"file\":\"framework/framework-1.jar\",\"sha256\":\"" + digest + "\"}]}");
    var found = EngineBundle.FindInstalled(root);
    Assert(found is not null && found.FrameworkSha256 == digest && found.Engine == Path.Combine(root, "engine", "AndroDos.Engine.exe")
        && found.Framework == Path.Combine(root, "framework", "framework-1.jar"), "installed layout not opened");
    File.WriteAllText(Path.Combine(root, "install-manifest.json"), "{\"files\":[]}");
    await Reject(() => { EngineBundle.Open(root); return Task.CompletedTask; });
    Assert(EngineBundle.FindInstalled(root) is null && EngineBundle.FindInstalled(Path.Combine(temporary, "none")) is null);
});
Test("apps of a removed engine are not launched", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "removed-engine"));
    var fake = new FakeVerifier(Facts());
    using var library = Library(paths, fake);
    var app = new ManagedApp(Guid.NewGuid().ToString("N"), Facts(), (EngineKind)1, new string('d', 64), "Old", DateTimeOffset.UtcNow);
    await Reject(async () => { await library.LaunchAsync(app); });
    await Reject(async () => { await library.ImportAsync(Fixture(temporary), (EngineKind)1); });
});
Test("changed key update blocked and original retained", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "key-update"));
    var fake = new FakeVerifier(Facts());
    using var library = Library(paths, fake);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    fake.Verification = Facts(new string('b', 64), version: 2);
    await Reject(async () => { await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos); });
    Assert(library.Apps.Single().Sha256 == app.Sha256 && library.Apps.Single().Engine == EngineKind.AndroDos);
});
Test("modified stored APK is blocked before launch", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "tamper"));
    var fake = new FakeVerifier(Facts());
    var started = 0;
    using var library = Library(paths, fake, _ => { started++; return null; });
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    File.WriteAllText(paths.Apk(app.Sha256), "changed");
    await Reject(async () => { await library.LaunchAsync(app); });
    Assert(started == 0);
});
Test("run-app command: engine bundle, stored APK, data root, app ID; --internet only for INTERNET", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "command"));
    var settings = new Settings(Bundle(paths.Root));
    var bundle = EngineBundle.Open(settings.EngineBundle);
    var app = new ManagedApp(Guid.NewGuid().ToString("N"), Facts(), EngineKind.AndroDos, new string('d', 64), "App", DateTimeOffset.UtcNow);
    var command = EngineCommands.App(settings, app, paths.Apk(app.Sha256), paths.DataRoot);
    Assert(command.File == Path.Combine(bundle.Root, "AndroDos.Engine.exe") && command.WorkingDirectory == bundle.Root);
    Assert(command.Arguments.SequenceEqual(["run-app", bundle.Runtime, paths.Apk(app.Sha256), bundle.Framework, new string('c', 64),
        paths.DataRoot, app.Id]), string.Join(" | ", command.Arguments));
    Assert(paths.Data(app) == Path.Combine(paths.DataRoot, app.Id));
    var online = app with { Identity = Facts() with { Internet = true } };
    Assert(EngineCommands.App(settings, online, paths.Apk(app.Sha256), paths.DataRoot).Arguments.SequenceEqual(command.Arguments.Append("--internet")));
    await Reject(() => { EngineCommands.App(settings, app with { Id = "../outside" }, paths.Apk(app.Sha256), paths.DataRoot); return Task.CompletedTask; });
    await Reject(() => { EngineCommands.App(new Settings(), app, paths.Apk(app.Sha256), paths.DataRoot); return Task.CompletedTask; });
});
Test("library removal retains engine data and diagnostic export omits app identity", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "removal"));
    var fake = new FakeVerifier(Facts());
    using var library = Library(paths, fake);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Private application");
    var report = library.ExportDiagnostics(Path.Combine(paths.Root, "diagnostics.json"));
    var text = File.ReadAllText(report);
    Assert(text.Contains("\"EngineConfigured\": true") && !text.Contains(app.Identity.Package) && !text.Contains(app.DisplayName) && !text.Contains(paths.Root));
    await library.RemoveFromLibraryAsync(app.Id);
    Assert(library.Apps.Count == 0 && File.Exists(paths.Apk(app.Sha256)) && Directory.Exists(paths.Data(app)));
});
Test("shell metacharacters stay in a single argument and credentials are filtered", () =>
{
    Environment.SetEnvironmentVariable("ANDRODOS_TEST_SECRET", "must-not-be-inherited");
    var command = new CommandSpec("runtime.exe", ["--apk", "a & b; $(x).apk"], temporary);
    var info = CommandRunner.StartInfo(command);
    Assert(!info.UseShellExecute && info.ArgumentList[1] == command.Arguments[1]);
    Assert(!info.Environment.ContainsKey("ANDRODOS_TEST_SECRET"));
    Environment.SetEnvironmentVariable("ANDRODOS_TEST_SECRET", null);
    return Task.CompletedTask;
});
Test("problem report has app identity, crash exit and redacted logs but no APK", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "report"));
    using var library = Library(paths, new FakeVerifier(Facts()));
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Crashy");
    var log = Path.Combine(paths.Logs, "20261205-101112-123-launch-" + app.Id);
    File.WriteAllText(log + ".stdout.txt", "started from " + paths.Apk(app.Sha256) + "\n");
    File.WriteAllText(log + ".stderr.txt", "FATAL EXCEPTION: main\njava.lang.IllegalStateException at " + paths.Data(app).Replace('\\', '/') + "\n");
    JsonFiles.Save(log + ".exit.json", new ProblemReport.LaunchExit(-1073741819, DateTimeOffset.UtcNow));
    await Reject(() => { library.CreateProblemReport(app.Id, Path.Combine(temporary, "report.txt")); return Task.CompletedTask; });
    var zipPath = library.CreateProblemReport(app.Id, Path.Combine(temporary, "report.zip"), "Crashes when I tap Save");
    using var zip = ZipFile.OpenRead(zipPath);
    var names = zip.Entries.Select(x => x.FullName).ToList();
    Assert(names.Contains("report.json") && names.Contains("logs/20261205-101112-123.stderr.txt"), string.Join(",", names));
    Assert(!names.Any(x => x.EndsWith(".apk")) && names.Any(x => x.StartsWith("logs/") && x.Contains("install-app")));
    string Read(string name) { using var reader = new StreamReader(zip.GetEntry(name)!.Open()); return reader.ReadToEnd(); }
    var json = Read("report.json");
    Assert(json.Contains("lab.androdos.test") && json.Contains("-1073741819") && json.Contains("\"Crashed\": true") && json.Contains("Crashes when I tap Save"), json);
    var all = string.Concat(zip.Entries.Select(x => Read(x.FullName)));
    Assert(all.Contains("FATAL EXCEPTION") && all.Contains("<AndroDos>"));
    Assert(!all.Contains(paths.Root, StringComparison.OrdinalIgnoreCase) && !all.Contains(paths.Root.Replace('\\', '/'), StringComparison.OrdinalIgnoreCase));
    Assert(!all.Contains(app.DisplayName));
});
Test("launch records the engine's proof and run log, and the problem report includes them", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "launch report"));
    ProcessStartInfo? seen = null;
    // Runs this test program as the engine, with the arguments the manager built.
    Process? StandIn(ProcessStartInfo info)
    {
        seen = info;
        var host = Environment.ProcessPath!;
        var stand = new ProcessStartInfo(host)
        {
            UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = info.WorkingDirectory,
            RedirectStandardOutput = info.RedirectStandardOutput, RedirectStandardError = info.RedirectStandardError,
            StandardOutputEncoding = info.StandardOutputEncoding, StandardErrorEncoding = info.StandardErrorEncoding
        };
        if (Path.GetFileNameWithoutExtension(host) == "dotnet") stand.ArgumentList.Add(typeof(FakeVerifier).Assembly.Location);
        stand.ArgumentList.Add("--stand-in-engine");
        foreach (var argument in info.ArgumentList) stand.ArgumentList.Add(argument);
        return Process.Start(stand);
    }
    using var library = Library(paths, new FakeVerifier(Facts() with { Internet = true }), StandIn);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Engine run");
    var launch = await library.LaunchAsync(app);
    Assert(await launch.Completion.WaitAsync(TimeSpan.FromMinutes(2)) == 7);
    Assert(seen is not null && seen.FileName.EndsWith("AndroDos.Engine.exe") && seen.ArgumentList[0] == "run-app" &&
        seen.ArgumentList[6] == app.Id && seen.ArgumentList[^1] == "--internet" && !seen.UseShellExecute);
    var log = Path.Combine(paths.Logs, launch.Log);
    Assert(File.ReadAllText(log + ".stdout.txt").Contains("\"app_id\":\"" + app.Id + "\""));
    Assert(File.ReadAllText(log + ".stderr.txt").Contains("ANDRODOS_APP_PROFILE=created"));
    var record = ProblemReport.Launches(paths, app).Single();
    Assert(record.ExitCode == 7 && record.Name == launch.Log);
    using var zip = ZipFile.OpenRead(library.CreateProblemReport(app.Id, Path.Combine(temporary, "launch-report.zip")));
    string Read(string name) { using var reader = new StreamReader(zip.GetEntry(name)!.Open()); return reader.ReadToEnd(); }
    var stderr = zip.Entries.Single(x => x.FullName.EndsWith(".stderr.txt")).FullName;
    Assert(Read(stderr).Contains("ANDRODOS_APP_PROFILE=created") && Read(stderr).Contains("<AndroDos>") && !Read(stderr).Contains(paths.Root), Read(stderr));
    var json = Read("report.json");
    Assert(json.Contains("\"ExitCode\": 7") && json.Contains("\"Crashed\": true") && json.Contains("\"RequestsInternet\": true") &&
        json.Contains("\"Engine\": \"AndroDos\""), json);
});
Test("manifest permissions: INTERNET is read by resource ID and maxSdkVersion is honoured", () =>
{
    ApkIdentity Signed(params (string, int?)[] permissions) =>
        ApkVerifier.Verify(Write(TestApk.Sign(TestApk.Zip(TestApk.Manifest("lab.androdos.net", 3, "3.0", 24, 35, permissions)), rsa)));
    var online = Signed(("android.permission.VIBRATE", null), ("android.permission.INTERNET", null));
    Assert(online.Internet && online.Package == "lab.androdos.net" && online.VersionCode == 3 && online.MinSdk == 24 && online.TargetSdk == 35, online.ToString());
    Assert(!Signed(("android.permission.VIBRATE", null)).Internet);
    Assert(!Signed().Internet);
    // Limited to older platforms than the one AndroDos provides: not requested.
    Assert(!Signed(("android.permission.INTERNET", 22)).Internet);
    Assert(Signed(("android.permission.INTERNET", ApkVerifier.PlatformSdk)).Internet);
    return Task.CompletedTask;
});
Test("redactor replaces paths in every spelling and names only as whole words", () =>
{
    var redactor = new Redactor().Add(@"C:\Users\dan", "<UserProfile>").Add("dan", "<user>", word: true);
    var text = redactor.Apply(@"C:\Users\Dan\x C:/Users/dan/y C:\\Users\\dan\\z /mnt/c/Users/dan/w dan: Dangerous danny");
    Assert(text == "<UserProfile>\\x <UserProfile>/y <UserProfile>\\\\z <UserProfile>/w <user>: Dangerous danny", text);
    return Task.CompletedTask;
});
var failed = 0;
try
{
    foreach (var test in tests)
    {
        try { await test.Run(); Console.WriteLine("PASS " + test.Name); }
        catch (Exception error) { failed++; Console.WriteLine("FAIL " + test.Name + ": " + error); }
    }
}
finally { Directory.Delete(temporary, true); }
Console.WriteLine($"{tests.Count - failed}/{tests.Count} passed");
return failed == 0 ? 0 : 1;

sealed class FakeVerifier(ApkIdentity verification)
{
    public ApkIdentity Verification { get; set; } = verification;
    public int Calls { get; private set; }
    public Task<ApkIdentity> Verify(string apk, CancellationToken token) { Calls++; return Task.FromResult(Verification); }
}
