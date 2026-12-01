using System.IO.Compression;
using AndroDos.Core;

var tests = new List<(string Name, Func<Task> Run)>();
void Test(string name, Func<Task> run) => tests.Add((name, run));
void Assert(bool condition, string message = "Assertion failed") { if (!condition) throw new Exception(message); }
async Task Reject(Func<Task> run)
{
    try { await run(); }
    catch (Exception error) when (error is InvalidDataException or InvalidOperationException) { return; }
    throw new Exception("Expected operation to be rejected.");
}
CommandResult Facts(string signer = "", int exit = 4, int verified = 1, long version = 1) => new(exit,
    $"PACKAGE\tlab.androdos.test\nVERIFIED\t{verified}\nSIGNER\t{(signer == "" ? new string('a', 64) : signer)}\nSCHEME\t2\nVERSIONCODE\t{version}\nVERSIONNAME\t1.0\nABIS\tx86_64\nMINSDK\t23\nTARGETSDK\t35\n", "");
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
Test("valid non-Google signer exit 4 is admitted", () => { Assert(VerificationFacts.Parse(Facts()).Scheme == 2); return Task.CompletedTask; });
Test("exit 0 without VERIFIED is rejected", () => Reject(() => { VerificationFacts.Parse(Facts(exit: 0, verified: 0)); return Task.CompletedTask; }));
Test("failed verifier cannot claim VERIFIED", () => Reject(() => { VerificationFacts.Parse(Facts(exit: 3)); return Task.CompletedTask; }));
Test("missing signer is rejected", () => Reject(() => { VerificationFacts.Parse(Facts("bad")); return Task.CompletedTask; }));
Test("duplicate verification facts are rejected", () => Reject(() => { var good = Facts(); VerificationFacts.Parse(good with { Output = good.Output + "VERIFIED\t0\n" }); return Task.CompletedTask; }));
Test("package path traversal is rejected", () => Reject(() => { var good = Facts(); VerificationFacts.Parse(good with { Output = good.Output.Replace("lab.androdos.test", "../outside") }); return Task.CompletedTask; }));
Test("changed update signer is rejected", () => Reject(() => { VerificationFacts.CheckUpdate(VerificationFacts.Parse(Facts()), VerificationFacts.Parse(Facts(new string('b', 64)))); return Task.CompletedTask; }));
Test("downgrade is rejected", () => Reject(() => { VerificationFacts.CheckUpdate(VerificationFacts.Parse(Facts(version: 2)), VerificationFacts.Parse(Facts())); return Task.CompletedTask; }));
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
Test("failed install never commits catalog", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "failed-install"));
    var fake = new FakeRunner(Facts()) { InstallExit = 1 };
    using var library = new LibraryService(paths, fake);
    var exe = Path.Combine(paths.Root, "winapk-runtime.exe"); File.WriteAllText(exe, "test only");
    library.SaveSettings(new(exe));
    await Reject(async () => { await library.ImportAsync(Fixture(temporary), EngineKind.WinApk); });
    Assert(library.Apps.Count == 0);
    Assert(!Directory.EnumerateFiles(paths.Staging).Any());
});
Test("changed key update blocked before install and original retained", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "key-update"));
    var fake = new FakeRunner(Facts());
    using var library = new LibraryService(paths, fake);
    var exe = Path.Combine(paths.Root, "winapk-runtime.exe"); File.WriteAllText(exe, "test only");
    library.SaveSettings(new(exe));
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.WinApk);
    fake.Verification = Facts(new string('b', 64), version: 2);
    await Reject(async () => { await library.ImportAsync(Fixture(temporary), EngineKind.WinApk); });
    Assert(fake.Installs == 1 && library.Apps.Single().Sha256 == app.Sha256);
});
Test("modified stored APK is blocked before launch", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "tamper"));
    using var library = new LibraryService(paths, new FakeRunner(Facts()));
    var exe = Path.Combine(paths.Root, "winapk-runtime.exe"); File.WriteAllText(exe, "test only");
    library.SaveSettings(new(exe));
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.WinApk);
    File.WriteAllText(paths.Apk(app.Sha256), "changed");
    await Reject(async () => { await library.LaunchAsync(app); });
});
Test("library removal retains engine data and diagnostic export omits app identity", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "removal"));
    using var library = new LibraryService(paths, new FakeRunner(Facts()));
    var exe = Path.Combine(paths.Root, "winapk-runtime.exe"); File.WriteAllText(exe, "test only");
    library.SaveSettings(new(exe));
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.WinApk, "Private application");
    var report = library.ExportDiagnostics(Path.Combine(paths.Root, "diagnostics.json"));
    var text = File.ReadAllText(report);
    Assert(!text.Contains(app.Identity.Package) && !text.Contains(app.DisplayName) && !text.Contains(paths.Root));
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

sealed class FakeRunner(CommandResult verification) : ICommandRunner
{
    public CommandResult Verification { get; set; } = verification;
    public int InstallExit { get; set; }
    public int Installs { get; private set; }
    public Task<CommandResult> RunAsync(CommandSpec command, TimeSpan timeout, CancellationToken token)
    {
        if (command.Arguments.Contains("--verify-apk")) return Task.FromResult(Verification);
        Installs++;
        return Task.FromResult(new CommandResult(InstallExit, "", ""));
    }
}
