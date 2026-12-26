using System.Diagnostics;
using System.IO.Compression;
using System.Security.Cryptography;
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

// For the system apps gate (scripts/system-app-processes-windows-tests.py): the manager's import of delivered Google
// packages, with a list of our own fixtures in place of the built-in one, which has nothing in it yet.
// --google-import LOCK DELIVERED ROOT: one JSON line, exit 0 when installed and 3 when refused.
if (args.Length == 4 && args[0] == "--google-import")
{
    Console.OutputEncoding = System.Text.Encoding.UTF8;
    var google = new GooglePackages(new AppPaths(args[3]), GoogleLock.Parse(File.ReadAllText(args[1])));
    try
    {
        await google.ImportAsync(args[2]);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new { google.Installed, google.SystemApps.Folder, google.SystemApps.ManifestSha256 }));
        return google.Installed ? 0 : 1;
    }
    catch (GooglePackagesException refused)
    {
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new { google.Installed, Refused = refused.Reason.ToString(), refused.Files, refused.Text,
            Kept = Directory.Exists(google.Root) || Directory.EnumerateFileSystemEntries(Path.Combine(args[3], "staging")).Any() }));
        return 3;
    }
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
        using var stream = zip.CreateEntry(name).Open();
        stream.Write(name == "AndroidManifest.xml" ? TestApk.Manifest("lab.androdos.fixture", 1, "1.0", 24, 35) : "test-data-only-not-a-real-APK"u8);
    }
    return path;
}
// The tests of what the program says were written in Hebrew; LanguageTests goes through all three languages.
UiLanguages.Use(UiLanguage.Hebrew);
LanguageTests.Add(Test);
var temporary = Path.Combine(Path.GetTempPath(), "AndroDos-tests-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(temporary);
SiteStoreTests.Add(Test, temporary);
// F-Droid's own signed entry.jar of 20 December 2026 (f-droid.org/repo/entry.jar), as served.
var fdroidEntry = Convert.FromBase64String("UEsDBBQAAAAIAGWnlF3KCB62CgMAAJAHAAAKAAAAZW50cnkuanNvbnWUWW4cRwyGr2LoOYm5F5m33CBXYG2OEkgOIscwYujuYRvWeIRpzfLQ/Kurvvq5fL37dP+wnj7lw993v77DFq1+xhBBP727+7z+ebr/+FgKQ30q8pBffvuwjqVST/ePc32ph693j/lwRO/efwv9/Jl++fOpXqw1T38kqR0aLYqdQnsTeWwdxk0du+22MN1WJE7GsYgOBdxHA+tI6JKy7Ntu9/8d5zSPAAivyOO/D7/n+Cs/rKcSFBWeKzrv9376RlZ3UlE2ZQF4zXosev9KP6EWycnEojrFZMUa29cywljoQUVh0ga33GHTJvlqlsoTN0zosK+oUcrYpnRDjdz8oD5YTFxEie0N1ot+wlokvJ2kg2uANug7co2EXXSwvfe2DIdtSLMxZHOLYWRThFqmXrMyibbgW1Zye2ENQIo6C99gvegnrDDryD6h8r8SmnaA5Mhi0i440sGlsr/A98ay3CdCdNDtMrL3fs1K0oLkjBXjO6tBGQfYIM5Zf+gnrGtPF5WoUmUg3TEpoq+9IeaGZhg+BozKDXq2KguEupPb3ChGnNes6HBsdcuKemEt7Cjvnd5gvegnrL3BDp6V2eTdJ01euVXKoxBuND2lj8pKQh87A7PNVv1WBjeH3V6z1mWN5YQV6YVV0Kz6mdsbrBf9hLXUMTi5t9G4/ovReLRRPEirar2NqgTDrPDuSnXsKJd1QK/2Gn7FGsfYcrhFBb7Yao28ejjkDdSLfoLq06t9OOZy1JpWAMTYlxQOso+cTauJbOiKOYmaLI3dE6oUYtQMuUJ1R2qkN6hh/EIaxEpVOW801g/9jHR336IOy+Ya003VkgQ42/CsykCukSAwRo1QzzJcVlLMrqNmVx15NWYL39stqZN+J61ib+Bczp2T/tBPSHHWVJrSknnbkfyQ5syo5WDV+C63aUlVZrVZtqTZqXasl9jdXqdf9LDllrRq4oW00sNQX3+D9KKfDSvdalO1xieFz7171EiSiixAEczBmsOBrNLtFrqnjOYSZfRh9xXpsUROsi8Iz8/P/wNQSwMEFAAACAgAZaeUXWb1r5W0AAAAzgAAABMAAABNRVRBLUlORi9DSUFSQU5HLlNGXcy7DoIwAEDRnYR/6Kgx1aLxERIHfFYIouIDxkpLU4zFtEWFr9c4ut3c4cSCS2IqxeCZKS1K6QKni2xrrhgxjMJZ/Rug5UmqSkHbthVjD/aHI7gQnGkDQyJF/g0XxLuBVx2XF6fxJ+/khTt7QysfvR94hfQpZSd61RlK13R8m9qWbW3JnbmASaPqbqFL+U+7QI3yLIgOXq9xnknGg3G+DYM04o8sinWCCdo0uNjxcO2nP/EDUEsDBBQAAAgIAGWnlF3Tn51xJwQAAEYFAAAUAAAATUVUQS1JTkYvQ0lBUkFORy5SU0EzaGJ1YuPUavNo+87LyM60oInV2KCJVZ+JkdGQ34CXjTOhzYMxlZmFiZGVwYAboZBxQRNzkkETc5xBE5PbAmYmRiYmFh/PswwgLVA1jKxALYWG3AacbMyhLGzCTKHehgIGfCAOhzB7aF52Xn55nqGgAT9IhF2YIzy1JCO1KKkSpogLoQgqwo0QkTQQB4kwCws4ZyYWJeYpuJfmlORlpmYXG8iJ8xoaGJgbGRuaGxoYmUSJ8xqbGxoZWEC5A+GkJkYl5IABhiVzEyM/A1Cci6mJkZFh2oXSJzWMfhVKJ+Zfq6+MVVaw0+pw/mq95NnG/fH6Fx6pTm5KP3/q+e8v/yKT3dbv+sLOf3vit/w995U9Ft9UMQjQUPnBKr4x7NcGDs69J54Z7l+5/oruBNfV8dcu9c4T4fojzDCxWnL7sSP3vTx9Pn4/7ZV8grfYKfW66fp5/pyu8U5Vy6KCw+zbN5ud0pG85PJn9zLxXdyST/Mue/3jVrXaKad/W6jw487Hh5UV1N92JC0U+lCQp+zzyWyi9+TZ56fOUHyzadnBhvAHBfdMNFhyp2wsfXhj9vWpT009Z3HKRx+LqrxqueKKxcQ3AQ4Razb1cFhah0tsLWNYJPiC+csyk6dH61V37jjipJN/k4mZkYERLekwgwKG48n7zHkz2NPrv6YH3yp+v8mSN+rRwTrfbROv3q+qTvjDLvWU86ij9/Ort0ruawi+sDXLOLJg4+oT3vOX38z2uW+we1mr+FqtyY+MNzhN1zoQauXBePL1g+qvdftmWdvmplmmqvEFfN7xJXdDsHjiM2aHRXvvmKhxNk//u9TBZWFdkEvI/BmZWxJOxeUpZudn6W6I4PbgWbT+2Ztst3e3zi9Z5crcwfnmwdHpbcHXTsSn99VHKYZd3He3UbxULmXJhjsXHT6zcDNJKK64afW2l3GX2e2cJnMlwX/XRW4uVmNn7rl/NXVv0Pw/yUVCqxYdUnmvtI35zbnf0R8ftB6ceGWT/3OnjVWbv8b65bO+N2xiXAJMJQuA2dGgcgBSLiJTI5cDqEmZpYmRQe6V/X+306EGcydV/Ne5ylK+PJF7R5m/0MlVf4rT7QMEVWf4O9ULNp7+9eV/5bbeE9lCSfqvHk8qXOS/a2re7TmndTOmslW8air2UIn7O+fX6sawYN9NMt+07u9gkJn6Yrk1v2TiJfHI/2rZnf4vNhXPrt6w1mNmfti2QA6rST6Ti3ef37OC646X0omDadqVLz/ee3YlYeG13BiB2U7WZ3rbLBL7W6vuLNi7OyVn5u+a1q+Gjzd9PrbX8mLO30XXDl5dv1egeGfQRa0dGieZOLa1qh6Szp792UafkenDnZYwBjaXjzo9a/acPraHndE+6jvz089Wl8ofJ1qGzXyS4zvJJoXhppPYTOXX59b3+QEAUEsDBBQAAAgIAGWnlF0KaYbEagAAAGsAAAAUAAAATUVUQS1JTkYvTUFOSUZFU1QuTUbzTczLTEstLtENSy0qzszPs1Iw1DPg5eLl8kvMTbVSSM0rKarUyyrOz+PlCvZw1DUyNdN1yUwHarBSSDH3SzL29U0yL3ZzCshLySuKqDLxqfLTNnP2c7SMyCwwd0kNzHf1c4owjbQFmQgAUEsBAhQDFAAAAAgAZaeUXcoIHrYKAwAAkAcAAAoAAAAAAAAAAAAAAKSBAAAAAGVudHJ5Lmpzb25QSwECFAAUAAAICABlp5RdZvWvlbQAAADOAAAAEwAAAAAAAAAAAAAAAAAyAwAATUVUQS1JTkYvQ0lBUkFORy5TRlBLAQIUABQAAAgIAGWnlF3Tn51xJwQAAEYFAAAUAAAAAAAAAAAAAAAAABcEAABNRVRBLUlORi9DSUFSQU5HLlJTQVBLAQIUABQAAAgIAGWnlF0KaYbEagAAAGsAAAAUAAAAAAAAAAAAAAAAAHAIAABNRVRBLUlORi9NQU5JRkVTVC5NRlBLBQYAAAAABAAEAP0AAAAMCQAAAAA=");
Test("store: F-Droid's signed entry verifies with the pinned key only, and any change is refused", async () =>
{
    var entry = FDroidIndex.ReadEntry(fdroidEntry);
    Assert(entry is { Timestamp: 1797797630992, IndexName: "/index-v2.json", IndexBytes: 78990098, IndexSha256: "2e29fa42ff2289f5c637581b6f7e1a86e9a1d31ce226375088c706b12184a4e6" });
    await Reject(() => { FDroidIndex.ReadEntry(fdroidEntry, new string('a', 64)); return Task.CompletedTask; });
    // Each signed part rewritten: the entry, the manifest that names its digest, the signature file, the signature.
    byte[] Rewrite(string part, Func<byte[], byte[]> change)
    {
        var output = new MemoryStream();
        using (var source = new ZipArchive(new MemoryStream(fdroidEntry)))
        using (var target = new ZipArchive(output, ZipArchiveMode.Create, true))
            foreach (var item in source.Entries)
            {
                using var buffer = new MemoryStream();
                using (var input = item.Open()) input.CopyTo(buffer);
                using var written = target.CreateEntry(item.FullName).Open();
                written.Write(item.FullName == part ? change(buffer.ToArray()) : buffer.ToArray());
            }
        return output.ToArray();
    }
    Assert(FDroidIndex.ReadEntry(Rewrite("none", x => x)) == entry, "repacked unchanged");
    string Forged() => Convert.ToBase64String(SHA256.HashData("forged"u8));
    foreach (var bad in new[]
    {
        Rewrite("entry.json", x => [.. x, (byte)' ']),
        Rewrite("META-INF/MANIFEST.MF", x => System.Text.Encoding.ASCII.GetBytes(System.Text.RegularExpressions.Regex.Replace(System.Text.Encoding.ASCII.GetString(x), "Digest: .*", "Digest: " + Forged()))),
        Rewrite("META-INF/CIARANG.SF", x => { x[^10] ^= 1; return x; }),
        Rewrite("META-INF/CIARANG.RSA", x => { x[^5] ^= 1; return x; }),
        fdroidEntry[..^100], [],
    })
        await Reject(() => { FDroidIndex.ReadEntry(bad); return Task.CompletedTask; });
});
Test("store: the index gives each app's newest version this engine runs; downloads are held to it", async () =>
{
    var key = TestApk.Rsa();
    byte[] Apk(int version, string abi) => TestApk.Sign(TestApk.Zip(TestApk.Manifest("org.example.notes", version, version + ".0", 24, 35), ($"lib/{abi}/libx.so", "x"u8.ToArray())), key);
    var good = Apk(5, "x86_64");
    object Version(int code, string[]? abis = null, string? name = null) => new
    {
        added = 1790000000000,
        file = new { name = name ?? $"/org.example.notes_{code}.apk", sha256 = Convert.ToHexStringLower(SHA256.HashData(good)), size = good.Length },
        manifest = new { versionName = code + ".0", versionCode = code, usesSdk = new { minSdkVersion = 24, targetSdkVersion = 35 }, signer = new { sha256 = new[] { key.CertificateSha256 } }, nativecode = abis ?? [] },
        antiFeatures = new { Ads = new { } },
    };
    var metadata = new Dictionary<string, object>
    {
        ["name"] = new Dictionary<string, string> { ["en-US"] = "Notes", ["he"] = "פתקים\u202e", ["fr-FR"] = "Notes en français" }, ["summary"] = new Dictionary<string, string> { ["en-US"] = "Short" },
        ["categories"] = new[] { "Note" }, ["license"] = "MIT", ["sourceCode"] = "javascript:alert(1)", ["preferredSigner"] = key.CertificateSha256,
    };
    var index = System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(new
    {
        packages = new Dictionary<string, object>
        {
            ["org.example.notes"] = new { metadata, versions = new { a = Version(4), b = Version(5, ["arm64-v8a", "x86_64"]), c = Version(6, ["arm64-v8a"]) } },
            ["org.example.armonly"] = new { metadata = new { }, versions = new { a = Version(1, ["arm64-v8a"]), b = Version(2, ["arm64-v8a", "armeabi-v7a"]), c = Version(3, ["armeabi-v7a"]) } },
            ["org.example.narrow"] = new { metadata = new { }, versions = new { a = Version(1, ["armeabi"]), b = Version(2, ["armeabi-v7a", "x86"]), c = Version(3, ["x86"]) } },
            ["org.example.path"] = new { metadata = new { }, versions = new { a = Version(1, null, "/../../x.apk") } },
            ["org.example.broken"] = new { metadata = Array.Empty<int>(), versions = new { a = new { } } },
        },
    });
    var read = FDroidIndex.ReadIndex(index);
    var app = read[0];
    // A version with x86_64 code comes before a newer one without, arm64-v8a before 32-bit ARM code; 32-bit x86 code alone is offered by no engine.
    Assert(read.Count == 3 && app.Arm == ArmCode.None && read[1] is { Package: "org.example.armonly", VersionCode: 2, Translated: true, Arm: ArmCode.Arm64 }
        && read[2] is { Package: "org.example.narrow", VersionCode: 2, Translated: true, Arm: ArmCode.Arm32, Identity.Abis: "armeabi-v7a" }, string.Join("\n", read));
    Assert(app is { Package: "org.example.notes", Name: "פתקים", Version: "5.0", VersionCode: 5, Group: StoreGroup.Tools, SourceCode: "", Internet: false } && app.Notes.SequenceEqual(["Ads"]), app.ToString());
    string Shown(StoreApp x)
    {
        var said = new List<string>();
        foreach (var language in new[] { UiLanguage.English, UiLanguage.French, UiLanguage.Hebrew }) { UiLanguages.Use(language); said.Add(x.ShownName + "/" + x.ShownSummary); }
        return string.Join(' ', said);
    }
    // The user's language where the index has it, else English; the same after the catalog was kept.
    var kept = System.Text.Json.JsonSerializer.Deserialize<StoreApp>(System.Text.Json.JsonSerializer.Serialize(app))!;
    Assert(Shown(app) == "Notes/Short Notes en français/Short פתקים/Short" && Shown(kept) == Shown(app) && Shown(read[1]) == "org.example.armonly/ org.example.armonly/ org.example.armonly/", Shown(app));
    var paths = new AppPaths(Path.Combine(temporary, "store"));
    var served = good;
    var service = new StoreService(paths, (url, _) => Task.FromResult<Stream>(new MemoryStream(url == "https://f-droid.org/repo/entry.jar" ? fdroidEntry : url.EndsWith("_5.apk") ? served : index)));
    var file = await service.DownloadAsync(app);
    Assert(File.ReadAllBytes(file).SequenceEqual(good));
    File.Delete(file);
    // "502 Bad Gateway" and a connection that broke: asked again, from the start. "404" is an answer.
    foreach (var (failures, status, asks) in new[] { (2, System.Net.HttpStatusCode.BadGateway, 3), (3, System.Net.HttpStatusCode.BadGateway, 3), (1, System.Net.HttpStatusCode.NotFound, 1) })
    {
        var asked = 0;
        var weak = new StoreService(paths, (_, _) => ++asked <= failures
            ? asked == 2 ? Task.FromResult<Stream>(new BrokenStream(good.AsSpan(0, 100).ToArray())) : throw new HttpRequestException("no", null, status)
            : Task.FromResult<Stream>(new MemoryStream(good))) { RetryWaits = [TimeSpan.Zero, TimeSpan.Zero] };
        string? got = null;
        try { got = await weak.DownloadAsync(app); } catch (HttpRequestException) { }
        Assert(asked == asks && got is null == failures >= asks && (got is null || File.ReadAllBytes(got).SequenceEqual(good)), $"{status} {failures} times: asked {asked}");
        if (got is not null) File.Delete(got);
    }
    // A server that goes silent in the middle of the file is asked again; the user who gives up is not made to wait.
    var silent = 0;
    using var giveUp = new CancellationTokenSource();
    StoreService Silent(int times, TimeSpan limit) => new(paths, (_, _) => Task.FromResult<Stream>(++silent <= times ? new SilentStream(good.AsSpan(0, 100).ToArray()) : new MemoryStream(good)))
        { RetryWaits = [TimeSpan.Zero, TimeSpan.Zero], IdleLimit = limit };
    var after = await Silent(2, TimeSpan.FromMilliseconds(50)).DownloadAsync(app);
    Assert(silent == 3 && File.ReadAllBytes(after).SequenceEqual(good), $"a silent server was asked {silent} times");
    File.Delete(after);
    silent = 0; giveUp.CancelAfter(50);
    try { await Silent(9, TimeSpan.FromMinutes(1)).DownloadAsync(app, null, giveUp.Token); Assert(false, "went on after the user gave up"); } catch (OperationCanceledException) { }
    Assert(silent == 1, "asked again after the user gave up");
    served = Apk(5, "arm64-v8a");
    await Reject(() => service.DownloadAsync(app));
    // The right digest, but a signer the index does not name.
    served = good;
    await Reject(() => service.DownloadAsync(app with { Signer = new string('b', 64) }));
    Assert(!Directory.EnumerateFiles(paths.Staging, "store-*").Any(), "a refused download was kept");
    // The signed entry names another index than the one served: refused, and nothing is stored.
    await Reject(() => service.RefreshAsync(DateTimeOffset.UtcNow));
    Assert(service.Load() is null);
    // A kept, newer index is not replaced by an older signed one.
    Directory.CreateDirectory(service.Folder);
    File.WriteAllText(Path.Combine(service.Folder, "catalog.json"), System.Text.Json.JsonSerializer.Serialize(new StoreCatalog(1797797630993, "x", DateTimeOffset.UtcNow.AddDays(-2), [app])));
    await Reject(() => service.RefreshAsync(DateTimeOffset.UtcNow));
    Assert(service.Load()!.Apps.Single() is { VersionCode: 5, Name: "פתקים" }, "the kept catalog");
    ManagedApp Owned(long version, string signer) => new(new string('1', 32), app.Identity with { VersionCode = version, Signers = signer }, EngineKind.AndroDos, new string('0', 64), "x", DateTimeOffset.UtcNow);
    // The store's kept icon, for the installed app of the same signer only.
    var pictured = new StoreCatalog(1, "x", DateTimeOffset.UtcNow, [app with { Icon = "/x/icon.png", IconSha256 = new string('d', 64) }]);
    Assert(service.KeptIcon(pictured, app.Identity) is null);
    var picture = Path.Combine(service.Folder, "icons", new string('d', 64) + ".png");
    Directory.CreateDirectory(Path.GetDirectoryName(picture)!);
    File.WriteAllBytes(picture, [1]);
    Assert(service.KeptIcon(pictured, app.Identity) == picture && service.KeptIcon(pictured, app.Identity with { Signers = new string('b', 64) }) is null, "the kept icon");
    // Two sources: each app once, and the key of the installed app decides which source updates it.
    var developer = new string('e', 64);
    var theirs = app with { Source = "izzy", Signer = developer, VersionCode = 9 };
    StoreApp Shown1(IReadOnlyList<ManagedApp> own, params StoreApp[] all) => StoreService.OnePerApp(all, own, null).Single();
    Assert(Shown1([], theirs, app).Source == "fdroid" && Shown1([Owned(4, developer)], app, theirs) is { Source: "izzy", VersionCode: 9 } && Shown1([Owned(4, app.Signer)], app, theirs).Source == "fdroid", "one listing for each package");
    Assert(Shown1([], app, app with { Source = "izzy", VersionCode = 6 }) is { Source: "izzy", VersionCode: 6 } && Shown1([], app with { Translated = true }, theirs).Source == "izzy", "the same key: the newer version; else the one that is not translated");
    // The same app under another package name; another app of the same name stays.
    var code = app with { SourceCode = "https://example.org/Notes" };
    var twin = code with { Source = "izzy", Package = "org.example.notes.fdroid", SourceCode = "https://example.org/notes.git" };
    Assert(StoreService.OnePerApp([code, twin], [], null).Single() == code && StoreService.OnePerApp([code, twin with { SourceCode = "https://example.org/other" }], [], null).Count == 2, "twins");
    Assert(StoreService.Updates(pictured with { Apps = [app, theirs] }, [Owned(4, developer)]).Single().Offered.Source == "izzy", "the update of the same key");
    // One source that does not answer leaves the other's apps, and says so.
    var both = new StoreService(new AppPaths(Path.Combine(temporary, "store-two")), (url, _) => url.StartsWith("https://apt.izzysoft.de/") ? throw new HttpRequestException("no", null, System.Net.HttpStatusCode.NotFound)
        : throw new InvalidOperationException(url));
    Directory.CreateDirectory(both.Folder);
    File.WriteAllText(Path.Combine(both.Folder, "catalog.json"), System.Text.Json.JsonSerializer.Serialize(new StoreCatalog(1, "x", DateTimeOffset.UtcNow, [app])));
    Assert(both.Load() is { Missing: [{ Id: "izzy" }], Apps.Count: 1 }, "a list of one source");
    Assert(await both.RefreshAsync(DateTimeOffset.UtcNow) is { Failed: [{ Source.Id: "izzy" }], Missing.Count: 1, Apps.Count: 1 }, "one source did not answer");
    Assert(StoreService.Updates(service.Load(), [Owned(4, app.Signer), Owned(5, app.Signer), Owned(4, new string('c', 64))]).Single().Installed.Identity.VersionCode == 4, "updates only for the same signer");
    var forArm = pictured with { Apps = [app with { Translated = true }] };
    Assert(StoreService.Updates(forArm, [Owned(4, app.Signer)]).Count == 1 && StoreService.Updates(forArm, [Owned(4, app.Signer)], ArmCode.None).Count == 0, "no update that the engine cannot run");
});
Test("microG: off by default, pinned files only, passed to an engine that knows its rules", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "microg"));
    var micro = new MicroG(paths);
    Assert(!new Settings().MicroG && !new Settings().MicroGAccount && !micro.Installed);
    // The manifest the engine pins, as scripts/microg-windows-tests.py and the engine build it from the same files.
    Assert(MicroG.Manifest(false).Split('\n') is ["androdos-system-apps 2", "package com.android.vending priv-app/FakeStore com.android.vending", "package com.google.android.gms priv-app/GmsCore com.google.android.gms",
        var settings, var store, var core, ""] && settings.EndsWith($" {MicroG.SettingsFile(false).Length} etc/microg.xml") && store.EndsWith("4219114 priv-app/FakeStore/FakeStore.apk") && core.StartsWith("file 9538d04e") && core.EndsWith("108649515 priv-app/GmsCore/GmsCore.apk"));
    // Nothing is registered with Google without the user's agreement, and the device is never another's.
    foreach (var account in new[] { false, true })
    {
        var written = System.Xml.Linq.XDocument.Parse(MicroG.SettingsFile(account)).Root!.Elements().ToDictionary(x => x.Attribute("name")!.Value, x => x.Attribute("value")?.Value ?? x.Value);
        Assert(written.Count == 3 && written["device_profile"] == "native" && written["checkin_enable_service"] == (account ? "true" : "false") && written["gcm_enable_mcs_service"] == written["checkin_enable_service"]);
        Assert(MicroG.SettingsFile(account).All(char.IsAscii) && !MicroG.SettingsFile(account).Contains('\r'));
    }
    var body = UpdateTestFile();
    MicroG.Package[] small = [new("com.google.android.gms", "GmsCore", 7, body.Length, Convert.ToHexStringLower(SHA256.HashData(body)))];
    Task<ApkIdentity> Signed(string file, CancellationToken token) => Task.FromResult(new ApkIdentity("com.google.android.gms", 7, "1", MicroG.Signer, 2, "", 19, 29));
    var asked = new List<string>();
    // The first source fails, the second serves the file.
    await micro.InstallAsync(null, (url, _) => { asked.Add(url); return asked.Count == 1 ? throw new HttpRequestException("down") : Task.FromResult<Stream>(new MemoryStream(body)); }, Signed, small);
    Assert(asked.Count == 2 && asked[0].StartsWith("https://microg.org/") && asked[1].StartsWith("https://github.com/microg/GmsCore/releases/download/"));
    Assert(File.ReadAllBytes(Path.Combine(micro.Folder, "priv-app/GmsCore/GmsCore.apk")).SequenceEqual(body) && !micro.Installed, "not the real files, so not installed");
    Assert(File.ReadAllText(Path.Combine(micro.Folder, "etc/microg.xml")) == MicroG.SettingsFile(false) && !micro.HasData);
    // The user's choice, and an installation of an earlier version, whose manifest was another: the packages stay.
    foreach (var (account, before) in new[] { (true, ""), (false, "androdos-system-apps 1\n") })
    {
        if (before != "") { File.WriteAllText(Path.Combine(micro.Folder, "system-apps.sha256"), before); File.Delete(Path.Combine(micro.Folder, "etc/microg.xml")); }
        var folder = micro.SystemApps(account);
        Assert(folder == micro.SystemApps(account) && folder.ManifestSha256 == Convert.ToHexStringLower(SHA256.HashData(File.ReadAllBytes(Path.Combine(micro.Folder, "system-apps.sha256")))));
        Assert(File.ReadAllText(Path.Combine(micro.Folder, "system-apps.sha256")) == MicroG.Manifest(account) && File.ReadAllText(Path.Combine(micro.Folder, "etc/microg.xml")) == MicroG.SettingsFile(account));
        Assert(Directory.GetFiles(micro.Folder, "*", SearchOption.AllDirectories).Length == 3, "exactly the listed files and the manifest");
    }
    Directory.CreateDirectory(Path.Combine(micro.Data, "com.google.android.gms", "first"));
    Assert(micro.HasData && micro.RemoveData() && !micro.HasData && Directory.Exists(micro.Folder), "accounts go, the files stay");
    Directory.CreateDirectory(micro.Data);
    Assert(micro.Remove() && !Directory.Exists(micro.Root) && !micro.HasData);
    var changed = (byte[])body.Clone(); changed[1] ^= 1;
    try { await micro.InstallAsync(null, (_, _) => Task.FromResult<Stream>(new MemoryStream(changed)), Signed, small); Assert(false, "changed file accepted"); } catch (IOException) { }
    await Reject(() => micro.InstallAsync(null, (_, _) => Task.FromResult<Stream>(new MemoryStream(body)), (f, t) => Task.FromResult(Signed(f, t).Result with { Signers = new string('b', 64) }), small));
    Assert(!Directory.Exists(micro.Root) && Directory.GetFileSystemEntries(paths.Staging).Length == 0, "nothing is kept after a refusal");
});
// art/google/gms-inputs.lock.json with one package, as scripts/gms-lock-entries.py writes it.
string GoogleList(byte[] apk, string change = "", string with = "")
{
    var text = "{\"schema\":1,\"packages\":[{\"file\":\"play.apk\",\"package\":\"com.google.android.gms\",\"version_code\":7,\"bytes\":" + apk.Length + ",\"sha256\":\"" +
        Convert.ToHexStringLower(SHA256.HashData(apk)) + "\",\"signer_sha256\":[\"" + new string('a', 64) + "\"],\"directory\":\"priv-app/GmsCore\",\"user\":\"com.google.uid.shared\",\"persistent\":true}]," +
        "\"configuration\":[{\"file\":\"google.xml\",\"path\":\"etc/sysconfig/google.xml\",\"bytes\":3,\"sha256\":\"" + Convert.ToHexStringLower(SHA256.HashData("abc"u8.ToArray())) + "\"}]}";
    Assert(change == "" || text.Contains(change));
    return change == "" ? text : text.Replace(change, with);
}
Test("Google packages: nothing is offered while the list is empty, and only a pinned file is accepted", async () =>
{
    Assert(GoogleLock.Current.IsEmpty, "the built-in list pins packages now: docs/GOOGLE-SERVICES.md has the steps for that day");
    var paths = new AppPaths(Path.Combine(temporary, "google"));
    var none = new GooglePackages(paths);
    Assert(!none.Offered && !none.Installed && !new Settings().Google);
    await Reject(() => none.ImportAsync(temporary));
    var body = UpdateTestFile();
    var list = GoogleLock.Parse(GoogleList(body));
    Assert(list.Manifest.Split('\n') is ["androdos-system-apps 2", "package com.google.android.gms priv-app/GmsCore com.google.uid.shared persistent", var etc, var apk, ""]
        && etc.EndsWith(" 3 etc/sysconfig/google.xml") && apk.EndsWith(" " + body.Length + " priv-app/GmsCore/play.apk"), list.Manifest);
    // A list that is incomplete or could write elsewhere is refused as a whole.
    foreach (var (change, with) in new[] { ("play.apk", "../play.apk"), ("priv-app/GmsCore", "etc/GmsCore"), ("etc/sysconfig/google.xml", "etc/init/google.xml"), (new string('a', 64), "a"),
                 ("\"bytes\":3", "\"bytes\":0"), ("\"persistent\":true", "\"persistent\":1"), ("\"user\":", "\"owner\":"), ("\"schema\":1", "\"schema\":2"), ("com.google.uid.shared", "com.google uid") })
        await Reject(() => { GoogleLock.Parse(GoogleList(body, change, with)); return Task.CompletedTask; });
    var google = new GooglePackages(paths, list);
    var delivered = Directory.CreateDirectory(Path.Combine(temporary, "delivered")).FullName;
    async Task<GooglePackagesException> Refused(GoogleRefusal reason, string file)
    {
        try { await google.ImportAsync(delivered); }
        catch (GooglePackagesException refused)
        {
            Assert(refused.Reason == reason && refused.Files.Contains(file) && refused.Text.Contains(file), refused.Message);
            Assert(!google.Installed && !Directory.Exists(google.Root) && Directory.GetFileSystemEntries(paths.Staging).Length == 0, "nothing is kept after a refusal");
            return refused;
        }
        throw new Exception("accepted");
    }
    File.WriteAllBytes(Path.Combine(delivered, "play.apk"), body);
    Assert((await Refused(GoogleRefusal.Missing, "google.xml")).Files.Count == 1);
    File.WriteAllText(Path.Combine(delivered, "google.xml"), "abd");
    await Refused(GoogleRefusal.Changed, "google.xml");
    File.WriteAllText(Path.Combine(delivered, "google.xml"), "abc");
    await Refused(GoogleRefusal.Signer, "play.apk");  // the pinned bytes, but not an APK that is signed
    // Never inside a source tree.
    Directory.CreateDirectory(Path.Combine(temporary, "source", ".git"));
    try { await new GooglePackages(new AppPaths(Path.Combine(temporary, "source", "data")), list).ImportAsync(delivered); Assert(false, "installed in a repository"); }
    catch (GooglePackagesException refused) { Assert(refused.Reason == GoogleRefusal.Place); }
});
Test("Google packages and microG exclude one another, and go only to an engine that can run them", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "google-launch"));
    var google = new GooglePackages(paths, GoogleLock.Parse(GoogleList(UpdateTestFile())));
    using var library = new LibraryService(paths) { Google = google, EngineSupportsMicroG = _ => true, EngineSupportsSystemProcesses = _ => true };
    await Reject(() => { library.SaveSettings(new Settings(MicroG: true, Google: true)); return Task.CompletedTask; });
    // As installed: the engine is what checks the bytes at each run.
    foreach (var (path, bytes) in new[] { ("priv-app/GmsCore/play.apk", google.List.Packages[0].Bytes), ("etc/sysconfig/google.xml", 3L) })
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(google.Folder, path))!);
        File.WriteAllBytes(Path.Combine(google.Folder, path), new byte[bytes]);
    }
    File.WriteAllText(Path.Combine(google.Folder, "system-apps.sha256"), google.List.Manifest);
    foreach (var package in MicroG.Packages)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(library.MicroG.Folder, package.SystemPath))!);
        using var file = File.Create(Path.Combine(library.MicroG.Folder, package.SystemPath));
        file.SetLength(package.Bytes);
    }
    File.WriteAllText(Path.Combine(library.MicroG.Folder, "system-apps.sha256"), MicroG.Manifest(false));
    var engine = new EngineBundle("", "", "", "", "");
    Assert(google.Installed && library.MicroG.Installed);
    Assert(library.SystemApps(new Settings(), engine) is null);
    Assert(library.SystemApps(new Settings(Google: true), engine) == new SystemAppsFolder(google.Folder, google.List.ManifestSha256));
    Assert(library.SystemApps(new Settings(MicroG: true), engine) == library.MicroG.SystemApps(false));
    Assert(library.SystemApps(new Settings(MicroG: true, MicroGAccount: true), engine) == library.MicroG.SystemApps(true) && library.MicroG.SystemApps(true) != library.MicroG.SystemApps(false));
    Assert(library.SystemApps(new Settings(MicroGAccount: true), engine) is null, "no account without microG");
    // Notifications of closed apps: only with the account, and only an engine that can.
    var push = new Settings(MicroG: true, MicroGAccount: true, MicroGPush: true);
    library.EngineWakesApps = _ => true;
    Assert(push.WakesApps && !new Settings().MicroGPush && !(push with { MicroGAccount = false }).WakesApps && !(push with { MicroG = false }).WakesApps);
    Assert(library.SystemApps(push, engine) == library.MicroG.SystemApps(true, stays: true) && library.MicroG.SystemApps(true, stays: true) != library.MicroG.SystemApps(true));
    Assert(library.SystemApps(push with { MicroGAccount = false }, engine) == library.MicroG.SystemApps(false));
    Assert(MicroG.Manifest(true, stays: true).Split('\n').Where(x => x.EndsWith(" stays")).SequenceEqual(["package com.google.android.gms priv-app/GmsCore com.google.android.gms stays"]));
    library.EngineWakesApps = _ => false;
    Assert(library.SystemApps(push, engine) == library.MicroG.SystemApps(true), "an older engine does not take the word");
    library.EngineSupportsSystemProcesses = _ => false;
    Assert(library.SystemApps(new Settings(Google: true), engine) is null && library.SystemApps(new Settings(MicroG: true, Google: true), engine) is null);
    Directory.CreateDirectory(Path.Combine(google.Data, "com.google.uid.shared", "first"));
    Assert(google.Remove() && !google.Installed && !Directory.Exists(google.Data), "accounts go with the packages");
});
Test("notifications of closed apps: what the engine and Windows start, a run without a window, its log is not a use of the app", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "push background"));
    async Task NotStarted(Func<Task> run)
    {
        try { await run(); }
        catch (IOException) { return; }
        throw new Exception("Expected an engine that does not start.");
    }
    ProcessStartInfo? seen = null;
    using var library = Library(paths, new FakeVerifier(Facts()), info => { seen = info; return null; });
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Chat");
    Assert(!await library.StartSystemAsync("C:\\x\\AndroDos.exe") && seen is null, "nothing starts by itself unless the user chose it");
    await NotStarted(() => library.LaunchAsync(app, woken: true));
    Assert(seen!.ArgumentList[0] == "run-app" && seen.ArgumentList[^1] == "--start-hidden");
    await NotStarted(() => library.LaunchAsync(app));
    Assert(!seen.ArgumentList.Contains("--start-hidden"));

    PushBackground.WriteLauncher(paths, "C:\\תוכניות\\AndroDos.exe");
    var launcher = File.ReadAllText(Path.Combine(paths.DataRoot, ".system", "launcher.txt"));
    Assert(launcher == $"androdos-launcher 1\nC:\\תוכניות\\AndroDos.exe\n--root\n{paths.Root}\n--wake\n", launcher);
    Assert(PushBackground.StartCommand("C:\\x\\AndroDos.exe", "C:\\a b") == "\"C:\\x\\AndroDos.exe\" --root \"C:\\a b\" --background");
    Assert(!PushBackground.IsRunning(paths) && await PushBackground.StopAsync(paths), "nothing to end");
    if (OperatingSystem.IsWindows())
    {
        var close = new EventWaitHandle(false, EventResetMode.ManualReset, AppBackground.EventName(Path.Combine(paths.DataRoot, ".system"), "close"));
        Assert(PushBackground.IsRunning(paths) && !await PushBackground.StopAsync(paths, TimeSpan.FromMilliseconds(300)) && close.WaitOne(0), "it was asked, and did not end");
        close.Dispose();
        Assert(await PushBackground.StopAsync(paths));
    }

    // Its log is in a problem report, but nobody opened the app.
    LogPrivacy.DeleteOf(paths, app.Id);
    File.WriteAllText(Path.Combine(paths.Logs, $"20261224-100000-000-woken-{app.Id}.stderr.txt"), "x");
    File.WriteAllText(Path.Combine(paths.Logs, $"20261224-090000-000-launch-{app.Id}.stderr.txt"), "x");
    Assert(ProblemReport.Launches(paths, app).Select(x => (x.Name[20..25], x.StartedUtc.Hour)).SequenceEqual([("woken", 10), ("launc", 9)]));
    Assert(AppUse.FromLogs(paths)[app.Id].Hour == 9);
    LogPrivacy.DeleteOf(paths, app.Id);
    Assert(!Directory.EnumerateFiles(paths.Logs, "*" + app.Id + "*").Any(), "the logs of an app that was removed");
});
Test("an app that asks to install another: the request, its files, the answer", () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "app installs"));
    var facts = Facts();
    var store = new ManagedApp(Guid.NewGuid().ToString("N"), facts, EngineKind.AndroDos, new string('0', 64), "Store", DateTimeOffset.UtcNow);
    var other = store with { Id = Guid.NewGuid().ToString("N") };
    Directory.CreateDirectory(paths.Data(store));
    AppInstalls.WriteLauncher(paths, store, "C:\\תוכניות\\AndroDos.exe");
    Assert(File.ReadAllText(Path.Combine(paths.Data(store), "installer.txt")) == $"androdos-launcher 1\nC:\\תוכניות\\AndroDos.exe\n--root\n{paths.Root}\n--install-from\n{store.Id}\n");
    Assert(AppInstalls.Asked(["--root", "C:\\a b", "--install-from", store.Id, "7"]) == ("C:\\a b", store.Id, 7));
    foreach (var bad in new string[][] { ["--install-from", store.Id, "7"], ["--root", "r", "--install-from", "..\\x", "7"], ["--root", "r", "--install-from", store.Id, "..\\7"], ["--root", "r", "--install-from", store.Id, "-7"],
                 ["--root", "r", "--install-from", store.Id, "7", "x.apk"], ["--root", "r", "--install-from", store.Id] })
        Assert(AppInstalls.Asked(bad) is null, string.Join(" ", bad));

    string Folder(int number, params string[] files)
    {
        var folder = Path.Combine(paths.Data(store), "installs", number.ToString());
        Directory.CreateDirectory(folder);
        foreach (var file in files) File.WriteAllText(Path.Combine(folder, file), "content of " + file);
        return folder;
    }
    Assert(AppInstalls.Prepare(paths, store.Id, 1) is null, "there is no such request");
    Folder(2, "shown.txt");
    Assert(AppInstalls.Prepare(paths, store.Id, 2) is null, "a request without files");
    var one = Folder(3, "1.apk", "shown.txt");
    Assert(AppInstalls.Prepare(paths, store.Id, 3) == Path.Combine(one, "1.apk"));
    var several = Folder(4, "1.apk", "2.apk", "10.apk");
    using (var held = new FileStream(Path.Combine(several, "1.apk"), FileMode.Open, FileAccess.Read, FileShare.Read)) Assert(AppInstalls.Prepare(paths, store.Id, 4) == Path.Combine(several, "app.apks"));
    var bundle = AppInstalls.Prepare(paths, store.Id, 4)!;  // again, over the first
    using (var zip = System.IO.Compression.ZipFile.OpenRead(bundle))
        Assert(zip.Entries.Select(x => x.FullName).Order(StringComparer.Ordinal).SequenceEqual(["1.apk", "10.apk", "2.apk"]) && new StreamReader(zip.GetEntry("2.apk")!.Open()).ReadToEnd() == "content of 2.apk");

    ManagedApp[] apps = [other, store];
    Assert(AppInstalls.AskerOf(paths, apps, bundle)?.App?.Id == store.Id && AppInstalls.AskerOf(paths, [other], bundle) is null);
    Assert(AppInstalls.AskerOf(paths, apps, Path.Combine(paths.Data(store), "first", "x", "installs", "4", "1.apk")) is null, "the app's own files are not a request");
    Assert(AppInstalls.AskerOf(paths, apps, Path.Combine(temporary, "x.apk")) is null);
    Assert(AppInstalls.Installed(bundle, "com.example.app") && !AppInstalls.Cancelled(bundle), "the first answer stays");
    Assert(File.ReadAllText(Path.Combine(several, "result.txt")) == "installed com.example.app\n");
    Assert(AppInstalls.Refused(Path.Combine(one, "1.apk"), "two\nlines") && File.ReadAllText(Path.Combine(one, "result.txt")) == "failed two lines\n");
    Directory.Delete(one, true);
    Assert(!AppInstalls.Cancelled(Path.Combine(one, "1.apk")), "nobody asks any more");

    // A store that belongs to the system: Google Play, once its files are there.
    AppInstalls.WriteSystemLauncher(paths, GooglePackages.Play, "C:\\AndroDos.exe");
    var home = Path.Combine(paths.DataRoot, ".system", GooglePackages.Play);
    Assert(File.ReadAllText(Path.Combine(home, "installer.txt")) == $"androdos-launcher 1\nC:\\AndroDos.exe\n--root\n{paths.Root}\n--install-from\nsystem:{GooglePackages.Play}\n");
    Assert(AppInstalls.Asked(["--root", "r", "--install-from", "system:" + GooglePackages.Play, "1"]) == ("r", "system:" + GooglePackages.Play, 1));
    foreach (var bad in new[] { "system:", "system:..", "system:com", "system:com..x", "system:com.x\\..", "system:com.x/y", "System:com.x", "system:com.x\n" })
        Assert(AppInstalls.Asked(["--root", "r", "--install-from", bad, "1"]) is null, bad);
    var theirs = Directory.CreateDirectory(Path.Combine(home, "installs", "1")).FullName;
    File.WriteAllText(Path.Combine(theirs, "1.apk"), "x");
    var asked = AppInstalls.Prepare(paths, "system:" + GooglePackages.Play, 1)!;
    Assert(asked == Path.Combine(theirs, "1.apk") && AppInstalls.AskerOf(paths, apps, asked) is { DisplayName: "Google Play", App: null });
    Assert(AppInstalls.AskerOf(paths, apps, Path.Combine(home, "first", "installs", "1", "1.apk")) is null && AppInstalls.AskerOf(paths, apps, Path.Combine(paths.DataRoot, "x", "installs", "1", "1.apk")) is null);
    return Task.CompletedTask;
});
Test("a link that comes back from the browser: what an app takes, what Windows is told, what the program obeys", () =>
{
    const int name = 0x01010003, scheme = 0x01010027, host = 0x01010028;
    (int, string, (int, string)[]) At(int depth, string element, params (int, string)[] attributes) => (depth, element, attributes);
    var view = At(5, "action", (name, "android.intent.action.VIEW"));
    var browsable = At(5, "category", (name, "android.intent.category.BROWSABLE"));
    var file = Path.Combine(temporary, "links.apk");
    File.WriteAllBytes(file, TestApk.Zip(TestApk.Xml(At(1, "manifest"), At(2, "application"),
        At(3, "activity"), At(4, "intent-filter"), At(5, "action", (name, "android.intent.action.MAIN")),
        At(4, "intent-filter"), view, browsable, At(5, "data", (scheme, "com.Example.app")),
        At(4, "intent-filter"), view, At(5, "data", (scheme, "inside")),
        At(3, "activity-alias"), At(4, "intent-filter"), view, browsable, At(5, "data", (scheme, "msauth"), (host, "com.example.app")), At(5, "data", (scheme, "https"), (host, "*.example.com")),
        At(3, "service"), At(4, "intent-filter"), view, browsable, At(5, "data", (scheme, "service")))));
    var links = ApkPresentation.Links(file);
    Assert(links.Select(x => x.Scheme + ":" + string.Join(",", x.Hosts)).SequenceEqual(["com.example.app:", "msauth:com.example.app,*.example.com", "https:com.example.app,*.example.com"]),
        string.Join(" ", links));
    Assert(ApkPresentation.Links(Fixture(temporary)).Count == 0, "a file that cannot be read has no links");

    Assert(AppLinks.Takes(links, "com.example.app:/signed-in?code=1") && AppLinks.Takes(links, "MSAUTH://com.example.app/hash%3D") && AppLinks.Takes(links, "msauth://x@a.example.com:1/"));
    Assert(!AppLinks.Takes(links, "msauth://com.other/hash") && !AppLinks.Takes(links, "msauth://example.com.evil/") && !AppLinks.Takes(links, "other:/x") && !AppLinks.Takes(links, "nothing"));
    foreach (var kind in new[] { "com.example.app", "fb123456", "msauth", "a+b", "msal0123-4567" }) Assert(AppLinks.Allowed(kind), kind);
    foreach (var kind in new[] { "http", "https", "file", "javascript", "mailto", "ms-settings", "search-ms", "shell", "c", "", "1a", "a b", "a\\b", "A" }) Assert(!AppLinks.Allowed(kind), kind);

    const string address = "com.example.app:/signed-in?code=1&state=a%22b";
    Assert(AppLinks.Command("C:\\x\\AndroDos.exe", "C:\\a b") == "\"C:\\x\\AndroDos.exe\" --root \"C:\\a b\" --link \"%1\"");
    Assert(AppLinks.Asked(["--root", "C:\\a b", "--link", address]) == ("C:\\a b", address));
    foreach (var bad in new string[][] { ["--link", address], ["--root", "r", "--link", address, "--end-background"], ["--root", "r", "--link", "https://example.com/"],
                 ["--root", "r", "--link", "file:///C:/x"], ["--root", "r", "--link", "app:/a b"], ["--root", "r", "--link", "app:" + new string('a', 8000)], ["--root", "r", "--wake", address] })
        Assert(AppLinks.Asked(bad) is null, string.Join(" ", bad)[..Math.Min(60, string.Join(" ", bad).Length)]);
    if (OperatingSystem.IsWindows())
    {
        // Told while the app runs, forgotten with its end; what another program has stays as it is.
        using var classes = Microsoft.Win32.Registry.CurrentUser.CreateSubKey(@"Software\Classes");
        var paths = new AppPaths(Path.Combine(temporary, "links"));
        var other = new AppPaths(Path.Combine(temporary, "links of another"));
        File.Copy(file, paths.Apk(new string('b', 64)));
        File.Copy(file, other.Apk(new string('b', 64)));
        var app = new ManagedApp(new string('a', 32), Facts(), EngineKind.AndroDos, new string('b', 64), "Links", DateTimeOffset.UtcNow);
        string? Opens(string kind) { using var key = classes.OpenSubKey(kind + @"\shell\open\command"); return key?.GetValue(null) as string; }
        try
        {
            using (var theirs = classes.CreateSubKey("msauth")) theirs.SetValue("URL Protocol", "theirs");
            AppLinks.Sync(paths, [app], "C:\\x\\AndroDos.exe");
            Assert(Opens("com.example.app") == AppLinks.Command("C:\\x\\AndroDos.exe", paths.Root) && Opens("msauth") is null && Opens("https") is null, "told: " + Opens("com.example.app"));
            AppLinks.Sync(other, [], "C:\\x\\AndroDos.exe");
            Assert(Opens("com.example.app") is not null, "another data folder's");
            AppLinks.Sync(paths, [], "C:\\x\\AndroDos.exe");
            using var gone = classes.OpenSubKey("com.example.app");
            using var left = classes.OpenSubKey("msauth");
            Assert(gone is null && left?.GetValue("URL Protocol") as string == "theirs", "forgotten");
        }
        finally { classes.DeleteSubKeyTree("com.example.app", false); classes.DeleteSubKeyTree("msauth", false); }
    }
    return Task.CompletedTask;
});
Test("the list of changes has this version and is shown once after an update", () =>
{
    var all = ReleaseHistory.All;
    Assert(all[0].Version == Product.VersionName && all[0].Changes.Count > 0, "docs/update-notes has no file for this version");
    Assert(all.Select(x => x.Version).SequenceEqual(all.Select(x => x.Version).OrderByDescending(x => { ProductVersion.TryParse(x, out var v); return v; })), "newest first");
    foreach (var language in new[] { UiLanguage.English, UiLanguage.French })
    {
        UiLanguages.Use(language);
        var translated = ReleaseHistory.All;
        UiLanguages.Use(UiLanguage.Hebrew);
        Assert(translated.Select(x => (x.Version, x.Changes.Count)).SequenceEqual(all.Select(x => (x.Version, x.Changes.Count))), language + ": a list of changes is missing, or has other lines than the Hebrew one");
        Assert(translated.All(x => x.Changes.All(c => !c.Any(y => y is >= '\u0590' and <= '\u05ff'))), language + ": Hebrew in a list of changes");
    }
    Assert(all.Any(x => x.Version == "0.2.0-beta.5") && all.All(x => x.Changes.All(c => c.Length > 0 && !c.StartsWith('•'))));
    ReleaseNotes[] made = [.. new[] { "0.2.0", "0.2.0-beta.10", "0.2.0-beta.9", "0.2.0-beta.8" }.Select(v => ReleaseHistory.Parse(v, "\uFEFF• one\r\n\r\n• two\r\n"))];
    Assert(made[0].Changes.SequenceEqual(["one", "two"]));
    string Shown(string? before, string now, bool used = true) => string.Join(' ', ReleaseHistory.AfterUpdate(made, before, now, used).Select(x => x.Version));
    Assert(Shown("0.2.0-beta.8", "0.2.0-beta.10") == "0.2.0-beta.10 0.2.0-beta.9", "every version since the one before");
    Assert(Shown("0.2.0-beta.10", "0.2.0") == "0.2.0");
    Assert(Shown(null, "0.2.0-beta.9") == "0.2.0-beta.9" && Shown("?", "0.2.0-beta.9") == "0.2.0-beta.9", "the one before is not known");
    Assert(Shown(null, "0.2.0-beta.9", used: false) == "" && Shown("0.2.0-beta.9", "0.2.0-beta.9") == "" && Shown("0.2.0-beta.10", "0.2.0-beta.9") == "", "nothing to show");
    return Task.CompletedTask;
});
// In-app updates (Updates.cs). The envelope was made by scripts/owner/publish-update.py (OpenSSL) with a key made
// for this test and thrown away; its file is 100,000 bytes, (i * 7 + 3) mod 256.
const string UpdateTestKey = "0VOgMVuTHzz9dxmNs/9Rv+nqsJ2tBvmp2JvZ7yS54UI=";
const string UpdateTestEnvelope = """{"schema": "androdos-update/1", "payload": "eyJwcm9kdWN0IjogIkFuZHJvRG9zIiwgInZlcnNpb24iOiAiMC4yLjAtYmV0YS45OSIsICJwdWJsaXNoZWQiOiAiMjAyNi0xMi0yMiIsICJub3RlcyI6ICLXkdeT15nXp9eUOiDXqdeZ16TXldeo15nXnSDXldeq15nXp9eV16DXmdedIiwgImZpbGUiOiB7Im5hbWUiOiAiQW5kcm9Eb3MtU2V0dXAtMC4yLjAtYmV0YS45OS14NjQuZXhlIiwgImJ5dGVzIjogMTAwMDAwLCAic2hhMjU2IjogImQ5NmJhYjZhNTVlZTMyNmJhMjA2ZGQ0YTg1YTZlOTVlMTQzNjBkN2ZhYmJmNDQ4ZjAzZTY4OWMyNDM4MmI3ZDAifX0=", "signature": "oMLlOq1zABRYFd7Do/T7jtR1y6ysC/iDcDv4XogYVRdh3PO8hoh3Nbv+g2jpM9L/sn51Iajr5FcQPTXB5ty0DQ=="}""";
byte[] UpdateTestFile() => Enumerable.Range(0, 100_000).Select(i => (byte)((i * 7 + 3) % 256)).ToArray();
Test("Ed25519 verifies RFC 8032 vectors and refuses changes", () =>
{
    (string Key, string Message, string Signature)[] vectors =
    [
        ("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
         "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"),
        ("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
         "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"),
        ("fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
         "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"),
    ];
    foreach (var (key, message, signature) in vectors)
    {
        byte[] k = Convert.FromHexString(key), m = Convert.FromHexString(message), s = Convert.FromHexString(signature);
        Assert(Ed25519.Verify(k, m, s), "vector " + key);
        Assert(!Ed25519.Verify(k, [.. m, 1], s), "changed message");
        for (var i = 0; i < 64; i += 9) { var c = (byte[])s.Clone(); c[i] ^= 1; Assert(!Ed25519.Verify(k, m, c), "changed signature byte " + i); }
        var other = (byte[])k.Clone(); other[3] ^= 1;
        Assert(!Ed25519.Verify(other, m, s), "another key");
        // S + L is the same scalar, but not canonical (signature malleability): refused.
        var order = System.Numerics.BigInteger.Pow(2, 252) + System.Numerics.BigInteger.Parse("27742317777372353535851937790883648493");
        var high = new System.Numerics.BigInteger(s.AsSpan(32), true) + order;
        var malleable = (byte[])s.Clone(); Array.Clear(malleable, 32, 32); high.TryWriteBytes(malleable.AsSpan(32), out _, true);
        Assert(!Ed25519.Verify(k, m, malleable), "non-canonical S");
    }
    return Task.CompletedTask;
});
Test("open source licences: every component has its texts, and an incomplete file is refused", async () =>
{
    var notices = OpenSourceNotices.Load(Path.Combine(AppContext.BaseDirectory, OpenSourceNotices.FileName));
    Assert(notices.Components.Count > 90 && notices.Texts.Count > 150, "components or texts are missing");
    Assert(notices.Components.Select(x => x.Id).Distinct().Count() == notices.Components.Count, "a component is there twice");
    Assert(notices.Components.All(x => x.Details.Contains("\nSource:    https://") && (x.TextIds.Count > 0 || x.Id is "ca-certificates" or "tzdata")), "a component has no source or no licence");
    Assert(notices.Components.SelectMany(x => x.TextIds).ToHashSet().SetEquals(notices.Texts.Keys), "a licence text belongs to no component");
    // The Fraunhofer licence in full, and where its complete source is.
    var aac = notices.Components.Single(x => x.Id == "fdk-aac");
    var read = notices.Read(aac);
    Assert(aac.Licence == "FDK-AAC" && read.Contains("https://android.googlesource.com/platform/external/aac/+archive/") && read.Contains("3.    NO PATENT LICENSE") && read.Contains("Am Wolfsmantel 33"), "the FDK AAC licence is not complete");
    Assert(notices.Read(notices.Components.Single(x => x.Id == "openjdk")).Contains("\"CLASSPATH\" EXCEPTION TO THE GPL"));
    Assert(notices.Components.Any(x => x.Id == "dotnet-runtime") && notices.Components.Any(x => x.Id == "dotnet-desktop"));

    const string one = "=== COMPONENT a | A ===\n\nLicence:   MIT (SPDX)\n\nLicence texts:\n  T001  A LICENSE\n\n";
    var small = OpenSourceNotices.Parse((one + "=== LICENCE TEXT T001 ===\n\nThe text\n").Replace("\n", "\r\n"));
    Assert(small.Components.Single() is { Name: "A", Licence: "MIT" } && small.Read(small.Components[0]).EndsWith("\n\nThe text\n"));
    foreach (var broken in new[] { "", "text", one, "=== COMPONENT a | A ===\n\nLicence:   MIT (SPDX)\n" })
        await Reject(() => { OpenSourceNotices.Parse(broken); return Task.CompletedTask; });
});
Test("product versions are ordered, a release after its betas", () =>
{
    string[] ordered = ["0.1.9", "0.2.0-beta.4", "0.2.0-beta.5", "0.2.0-beta.10", "0.2.0", "0.2.1-beta.1", "0.10.0"];
    for (var i = 1; i < ordered.Length; i++)
        Assert(ProductVersion.TryParse(ordered[i - 1], out var a) && ProductVersion.TryParse(ordered[i], out var b) && a.CompareTo(b) < 0, ordered[i]);
    foreach (var bad in new[] { "", "0.2", "0.2.0-rc.1", "v0.2.0", "0.2.0-beta.5+x", "0.2.0-beta.5\n" }) Assert(!ProductVersion.TryParse(bad, out _), bad);
    Assert(ProductVersion.TryParse(Product.VersionName, out _), Product.VersionName);
    Assert(Product.IsBeta == Product.VersionName.Contains("-beta.", StringComparison.Ordinal), "a beta says so, a final version does not");
    Assert(Strings.IssueTitle("App", "com.example").Contains("בטא", StringComparison.Ordinal) == Product.IsBeta && Strings.PillarHonest.Contains("בטא", StringComparison.Ordinal) == Product.IsBeta);
    Assert(Product.Display("0.2.0-beta.5") == "0.2.0 בטא 5" && Product.Display("0.2.0") == "0.2.0");
    return Task.CompletedTask;
});
Test("only a manifest signed with an accepted key is an offer", async () =>
{
    var offer = UpdateManifest.Parse(UpdateTestEnvelope, [UpdateTestKey]);
    Assert(offer.Version == "0.2.0-beta.99" && offer.Bytes == 100_000 && offer.Notes.StartsWith("בדיקה") && offer.FileName == "AndroDos-Setup-0.2.0-beta.99-x64.exe");
    Assert(offer.Sha256 == Convert.ToHexStringLower(SHA256.HashData(UpdateTestFile())));
    Assert(UpdateManifest.IsNewer(offer, "0.2.0-beta.5") && !UpdateManifest.IsNewer(offer, "0.2.0-beta.99") && !UpdateManifest.IsNewer(offer, "0.2.0") && !UpdateManifest.IsNewer(offer, "unknown"));
    // The product's own keys do not accept the test's key, and nothing changed is accepted.
    foreach (var (text, keys) in new (string, IReadOnlyList<string>)[]
    {
        (UpdateTestEnvelope, UpdateManifest.ProductKeys), (UpdateTestEnvelope, []), ("{}", [UpdateTestKey]), ("not json", [UpdateTestKey]),
        (UpdateTestEnvelope.Replace("\"payload\": \"ey", "\"payload\": \"ez"), [UpdateTestKey]), (new string(' ', UpdateManifest.MaxBytes + 1), [UpdateTestKey]),
    })
        await Reject(() => { UpdateManifest.Parse(text, keys); return Task.CompletedTask; });
});
// The same with notes in three languages, and another key made for this test and thrown away.
const string UpdateLanguagesKey = "Zm8vrxFiLuc7zLuHNB9d2k0hY3FjXc1A0w9jz4nowg4=";
const string UpdateLanguagesEnvelope = """{"schema": "androdos-update/1", "payload": "eyJwcm9kdWN0IjogIkFuZHJvRG9zIiwgInZlcnNpb24iOiAiMC4yLjAtYmV0YS45OSIsICJwdWJsaXNoZWQiOiAiMjAyNi0xMi0yMyIsICJub3RlcyI6ICLXkdeT15nXp9eUOiDXqdec15XXqSDXqdek15XXqiIsICJub3Rlc19lbiI6ICJUZXN0OiB0aHJlZSBsYW5ndWFnZXMiLCAibm90ZXNfZnIiOiAiRXNzYWkgOiB0cm9pcyBsYW5ndWVzIiwgImZpbGUiOiB7Im5hbWUiOiAiQW5kcm9Eb3MtU2V0dXAtMC4yLjAtYmV0YS45OS14NjQuZXhlIiwgImJ5dGVzIjogMTAwMDAwLCAic2hhMjU2IjogImQ5NmJhYjZhNTVlZTMyNmJhMjA2ZGQ0YTg1YTZlOTVlMTQzNjBkN2ZhYmJmNDQ4ZjAzZTY4OWMyNDM4MmI3ZDAifX0=", "signature": "zAdMxw0fLFNVIrAvN0i7Hnigr71GOEVmzwA5UsT46clVJnabEWf2pBV7vzHJrxfESkjkceIOKEw8RYMR591IBQ=="}""";
Test("the notes of an offer are in the user's language, and Hebrew where the manifest has no other", () =>
{
    string Notes(string envelope, string key)
    {
        var offer = UpdateManifest.Parse(envelope, [key]);
        var said = new List<string>();
        foreach (var language in new[] { UiLanguage.English, UiLanguage.French, UiLanguage.Hebrew }) { UiLanguages.Use(language); said.Add(offer.NotesToShow); }
        return string.Join('|', said);
    }
    var both = Notes(UpdateLanguagesEnvelope, UpdateLanguagesKey);
    Assert(both == "Test: three languages|Essai\u00a0: trois langues|בדיקה: שלוש שפות", both);
    var hebrew = Notes(UpdateTestEnvelope, UpdateTestKey).Split('|');
    Assert(hebrew.Distinct().Count() == 1 && hebrew[0].StartsWith("בדיקה"));
    return Task.CompletedTask;
});
Test("the test update source is only ever this computer", () =>
{
    Assert(UpdateSource.Parse("http://127.0.0.1:8123|" + UpdateTestKey) is { Test: true, BaseUrl: "http://127.0.0.1:8123" });
    foreach (var other in new[] { null, "", "https://example.com|" + UpdateTestKey, "http://127.0.0.1.example.com:80|" + UpdateTestKey, "http://127.0.0.1:80@example.com|" + UpdateTestKey, "http://127.0.0.1:8123|", "http://127.0.0.1:8123/x|" + UpdateTestKey })
        Assert(UpdateSource.Parse(other) is { Test: false, BaseUrl: UpdateSource.RelayBase } source && source.Keys == UpdateManifest.ProductKeys, other ?? "null");
    return Task.CompletedTask;
});
Test("an update is downloaded, checked against the manifest and refused when changed", async () =>
{
    var served = UpdateTestFile();
    var agents = new List<string>();
    var listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
    listener.Start();
    var serving = Task.Run(async () =>
    {
        while (true)
        {
            using var client = await listener.AcceptTcpClientAsync();
            await using var stream = client.GetStream();
            using var reader = new StreamReader(stream, leaveOpen: true);
            var request = await reader.ReadLineAsync() ?? "";
            for (string? line; !string.IsNullOrEmpty(line = await reader.ReadLineAsync());) if (line.StartsWith("User-Agent:")) lock (agents) agents.Add(line);
            var body = request.StartsWith("GET /v1/update/file/AndroDos-Setup-0.2.0-beta.99-x64.exe ") ? served
                : request.StartsWith("GET /v1/update ") ? System.Text.Encoding.UTF8.GetBytes(UpdateTestEnvelope) : null;
            await stream.WriteAsync(System.Text.Encoding.ASCII.GetBytes($"HTTP/1.1 {(body is null ? "404 Not Found" : "200 OK")}\r\nContent-Length: {body?.Length ?? 0}\r\nConnection: close\r\n\r\n"));
            if (body is not null) await stream.WriteAsync(body);
        }
    });
    try
    {
        var folder = Path.Combine(temporary, "updates");
        var updates = new UpdateClient(new("http://127.0.0.1:" + ((System.Net.IPEndPoint)listener.LocalEndpoint).Port, [UpdateTestKey], true), folder);
        Assert(await updates.CheckAsync("0.2.0") is null, "a release is newer than its beta 99");
        var offer = await updates.CheckAsync("0.2.0-beta.5") ?? throw new Exception("no offer");
        Assert(agents.All(x => x == "User-Agent: AndroDos/" + Product.VersionName), string.Join(";", agents));
        // The offer is kept as it was signed, for the next starts; a changed one is not believed.
        var kept = Path.Combine(folder, "offer.json");
        Assert(updates.Last("0.2.0-beta.5") == offer && updates.Last("0.2.0-beta.99") is null, "the offer of the last check");
        updates.RemoveInstalled("0.2.0-beta.5");
        Assert(File.Exists(kept), "an offer that is still newer stays");
        var signed = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(kept))!;
        var bytes = Convert.FromBase64String((string)signed["signature"]!);
        bytes[7] ^= 1;
        signed["signature"] = Convert.ToBase64String(bytes);
        File.WriteAllText(kept, signed.ToJsonString());
        Assert(updates.Last("0.2.0-beta.5") is null, "a changed kept offer was believed");
        updates.RemoveInstalled("0.2.0-beta.5");
        Assert(!File.Exists(kept), "an offer nobody can use is removed");
        var noon = new DateTimeOffset(2026, 12, 24, 12, 0, 0, TimeSpan.Zero);
        Assert(UpdateNotice.Due("2", null, null, noon) && UpdateNotice.Due("2", "1", noon, noon) && !UpdateNotice.Due("2", "2", noon, noon.AddDays(2))
            && UpdateNotice.Due("2", "2", noon, noon.AddDays(3)) && UpdateNotice.Due("2", "2", noon, noon.AddDays(-1)), "when the update window comes");
        served[5000] ^= 1;
        await Reject(() => updates.DownloadAsync(offer));
        Assert(Directory.GetFiles(folder).Length == 0, "a changed download was kept");
        served = [.. UpdateTestFile(), 0];
        await Reject(() => updates.DownloadAsync(offer));
        served = UpdateTestFile();
        File.WriteAllText(Path.Combine(folder, "AndroDos-Setup-0.1.0-x64.exe"), "old");
        var file = await updates.DownloadAsync(offer);
        Assert(UpdateClient.Matches(file, offer) && Directory.GetFiles(folder).Single() == file, "one checked file");
        served = [];
        Assert(await updates.DownloadAsync(offer) == file, "a checked download is used again");
        File.WriteAllText(file, "changed");
        Assert(!UpdateClient.Matches(file, offer), "a changed file is noticed before it runs");
        await Reject(() => { UpdateClient.StartSetup(file, offer); return Task.CompletedTask; });
        File.WriteAllText(Path.Combine(folder, "AndroDos-Setup-0.2.0-beta.4-x64.exe.partial"), "cut");
        updates.RemoveInstalled("0.2.0-beta.98");
        Assert(Directory.GetFiles(folder).Single() == file, "a newer Setup is kept, an interrupted download is not");
        updates.RemoveInstalled("0.2.0-beta.99");
        Assert(Directory.GetFiles(folder).Length == 0, "an installed version's Setup is removed");
    }
    finally { listener.Stop(); }
});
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
Test("unsigned APK is rejected", () => Reject(() => { ApkVerifier.Verify(Write(Unsigned())); return Task.CompletedTask; }));
byte[] Old(int target = 28, string extra = "assets/קובץ בעברית עם שם ארוך מאוד שלא נכנס בשורה אחת של המניפסט.txt") =>
    TestApk.Zip(TestApk.Manifest("lab.androdos.old", 3, "3.0", 14, target), (extra, "old"u8.ToArray()));
Test("an old app with only a JAR (v1) signature is verified as scheme 1", () =>
{
    foreach (var (key, hash) in new[] { (rsa, HashAlgorithmName.SHA256), (rsa, HashAlgorithmName.SHA1), (ec, HashAlgorithmName.SHA256) })
    {
        var identity = ApkVerifier.Verify(Write(TestApk.SignJar(Old(), key, hash)));
        Assert(identity == new ApkIdentity("lab.androdos.old", 3, "3.0", key.CertificateSha256, 1, "", 14, 28), identity.ToString());
    }
    Assert(ApkVerifier.Verify(Write(TestApk.SignJar(Old(), rsa, HashAlgorithmName.SHA1, block: HashAlgorithmName.MD5))).Scheme == 1, "an MD5 with RSA block");
    Assert(ApkVerifier.Verify(Write(TestApk.SignJar(Old(29), rsa, wholeManifest: false))).Scheme == 1, "digests per file only");
    return Task.CompletedTask;
});
Test("a JAR (v1) signature is refused where Android refuses it, and where files are not covered", async () =>
{
    Task Refused(string why, byte[] apk, string message)
    {
        try { ApkVerifier.Verify(Write(apk)); }
        catch (InvalidDataException e) { Assert(e.Message.Contains(message), why + ": " + e.Message); return Task.CompletedTask; }
        throw new Exception("accepted: " + why);
    }
    await Refused("for API 30", TestApk.SignJar(Old(30), rsa), "API 29");
    await Refused("MD5 digests of the files", TestApk.SignJar(Old(), rsa, HashAlgorithmName.MD5), "does not match its signature");
    await Refused("the v2 signature was removed", TestApk.SignJar(Old(), rsa, stripped: "2, 3"), "newer signature was removed");
    await Refused("a file not in the manifest", TestApk.SignJar(Old(), rsa, unlisted: "classes.dex"), "not signed");
    await Refused("a file not in the signature file", TestApk.SignJar(Old(), rsa, unsigned: "classes.dex"), "not signed");
    await Refused("a signed file that is missing", TestApk.SignJar(Old(), rsa, ghost: "assets/ghost"), "missing");
    await Refused("data before the ZIP (Janus)", [.. "dex\n035\0"u8, .. TestApk.SignJar(Old(), rsa)], "");
    // Each file changed, added or replaced after signing.
    byte[] Change(Action<System.IO.Compression.ZipArchive> change)
    {
        var data = new MemoryStream(); data.Write(TestApk.SignJar(Old(), rsa));
        using (var zip = new System.IO.Compression.ZipArchive(data, System.IO.Compression.ZipArchiveMode.Update, true)) change(zip);
        return data.ToArray();
    }
    void Put(System.IO.Compression.ZipArchive zip, string name) { zip.GetEntry(name)?.Delete(); using var stream = zip.CreateEntry(name).Open(); stream.Write("changed"u8); }
    Assert(ApkVerifier.Verify(Write(Change(_ => { }))).Scheme == 1, "written again unchanged");
    foreach (var (name, message) in new[] { ("classes.dex", "do not match the signed digest"), ("assets/new", "not signed"),
        ("META-INF/MANIFEST.MF", "Invalid APK manifest"), ("META-INF/CERT.SF", "does not verify"), ("META-INF/CERT.RSA", "does not verify") })
        await Refused(name, Change(zip => Put(zip, name)), message);
    await Refused("no signature block", Change(zip => zip.GetEntry("META-INF/CERT.RSA")!.Delete()), "not signed");
    await Refused("a second file of the same name", Change(zip => { using var stream = zip.CreateEntry("classes.dex").Open(); stream.Write("second"u8); }), "two files");
    await Refused("a second signer of nothing", Change(zip => { Put(zip, "META-INF/X.SF"); Put(zip, "META-INF/X.RSA"); }), "does not verify");
    // Another key's block, made for another app, beside this app's signature file.
    byte[] block;
    using (var other = new System.IO.Compression.ZipArchive(new MemoryStream(TestApk.SignJar(Old(27), TestApk.Rsa("Other")))))
    using (var stream = other.GetEntry("META-INF/CERT.RSA")!.Open()) { var copy = new MemoryStream(); stream.CopyTo(copy); block = copy.ToArray(); }
    await Refused("another app's block", Change(zip => { zip.GetEntry("META-INF/CERT.RSA")!.Delete(); using var stream = zip.CreateEntry("META-INF/CERT.RSA").Open(); stream.Write(block); }), "does not verify");
});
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
Test("a v3.1 signer rotated from API 33 is the app's signer, and every block must verify", async () =>
{
    var signed = TestApk.Sign(Unsigned(), rsa, v2: false, rotated: ec);
    Assert(ApkVerifier.Verify(Write(signed)) is { Scheme: 3 } identity && identity.Signers == ec.CertificateSha256, "the rotated signer");
    Assert(ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa, rotated: ec))).Signers == ec.CertificateSha256, "with a v2 block of the older signer");
    // An entry that comes twice, as in WhatsApp's own file: the first counts, as on Android, whatever the second says.
    Assert(ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa, rotated: ec, again: ec))).Signers == ec.CertificateSha256, "the same entry twice");
    Assert(ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa, rotated: ec, again: TestApk.Rsa("Other")))).Signers == ec.CertificateSha256, "the first of two");
    await Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa, rotated: ec with { Certificate = rsa.Certificate }, again: ec))); return Task.CompletedTask; });
    // The older block: changed content is refused, and so is a file whose older signer does not verify.
    var changed = (byte[])signed.Clone(); changed[60] ^= 1;
    await Reject(() => { ApkVerifier.Verify(Write(changed)); return Task.CompletedTask; });
    await Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa with { Certificate = ec.Certificate }, v2: false, rotated: ec))); return Task.CompletedTask; });
    await Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), rsa, v2: false, v3: false, rotated: ec))); return Task.CompletedTask; });
    // A v2 block of a signer that is not the older one.
    await Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned(), TestApk.Rsa("Other"), v3Key: rsa, rotated: ec))); return Task.CompletedTask; });
    // The v3.1 block removed (its id changed): the older signer does not apply to this platform.
    var stripped = (byte[])signed.Clone();
    var at = stripped.AsSpan().IndexOf(new byte[] { 0x61, 0xad, 0x93, 0x1b });
    stripped[at] ^= 1;
    await Reject(() => { ApkVerifier.Verify(Write(stripped)); return Task.CompletedTask; });
});
Test("invalid package name in the manifest is rejected", () => Reject(() => { ApkVerifier.Verify(Write(TestApk.Sign(Unsigned("../outside"), rsa))); return Task.CompletedTask; }));
Test("ZIP duplicate names are rejected", () => Reject(() => { ApkFiles.InspectArchive(Fixture(temporary, "AndroidManifest.xml", "AndroidManifest.xml")); return Task.CompletedTask; }));
Test("APK entries that differ only by case are accepted; an exact duplicate is refused as structure", () =>
{
    // Large R8-optimized apps (e.g. a real APKMirror YouTube APK) have res/aB.xml beside res/Ab.xml.
    ApkFiles.InspectArchive(Fixture(temporary, "AndroidManifest.xml", "classes.dex", "res/aB.xml", "res/Ab.xml", "res/AB.xml", "lib/x86_64/libA.so", "lib/x86_64/liba.so"));
    try { ApkFiles.InspectArchive(Fixture(temporary, "AndroidManifest.xml", "res/aB.xml", "res/aB.xml")); throw new Exception("duplicate accepted"); }
    catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.Unsafe && error.Message.Contains("Duplicate"), error.Message); }
    try { ApkFiles.InspectArchive(Fixture(temporary, "AndroidManifest.xml", "res\\aB.xml", "res/aB.xml")); throw new Exception("separator duplicate accepted"); }
    catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.Unsafe); }
    foreach (var bad in new[] { "/abs.xml", "C:/x.xml", "res/../x.xml", "res/./x.xml" })
    {
        try { ApkFiles.InspectArchive(Fixture(temporary, "AndroidManifest.xml", bad)); throw new Exception(bad + " accepted"); }
        catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.Unsafe, bad); }
    }
    var notZip = Path.Combine(temporary, "not-a-zip.apk"); File.WriteAllBytes(notZip, new byte[64]);
    try { ApkFiles.InspectArchive(notZip); throw new Exception("not a zip accepted"); }
    catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.Unsafe); }
    return Task.CompletedTask;
});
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
Test("an app that is installed is not installed again; another build of the same version only when asked", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "again"));
    var fake = new FakeVerifier(Facts());
    using var library = Library(paths, fake);
    var file = Fixture(temporary);
    var app = await library.ImportAsync(file, EngineKind.AndroDos, "One", replaceSame: false);
    async Task<AlreadyInstalledException?> Again(string source, bool replace = false)
    {
        try { await library.ImportAsync(source, EngineKind.AndroDos, "Two", replaceSame: replace); return null; }
        catch (AlreadyInstalledException e) { return e; }
    }
    Assert(await Again(file) is { SameFile: true } same && same.App.Id == app.Id && library.Apps.Single() == app);
    var other = Path.Combine(temporary, "other-build.apk");
    File.Copy(file, other, true);
    File.AppendAllText(other, "another build");
    Assert(await Again(other) is { SameFile: false } && library.Apps.Single() == app && Directory.GetFiles(Path.GetDirectoryName(paths.Apk(app.Sha256))!).Length == 1);
    Assert(await Again(other, true) is null && library.Apps.Single() is { DisplayName: "Two" } now && now.Id == app.Id && now.Sha256 != app.Sha256);
    // Another version is an update, and a stored file that is gone is put back.
    fake.Verification = Facts(version: 2);
    Assert(await Again(file) is null && library.Apps.Single().Identity.VersionCode == 2);
    File.Delete(paths.Apk(library.Apps.Single().Sha256));
    Assert(await Again(file) is null && File.Exists(paths.Apk(library.Apps.Single().Sha256)));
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
Test("software drawing: the engine is told only when the user chose it", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "drawing"));
    var told = new List<string?>();
    using var library = Library(paths, new FakeVerifier(Facts()), info => { told.Add(info.Environment.TryGetValue("ANDRODOS_GPU", out var value) ? value : null); return null; });
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    async Task Launch() { try { await library.LaunchAsync(app); } catch (IOException) { /* nothing is started here */ } }
    await Launch();
    library.DrawsWithCpu = x => x.Id == app.Id;
    await Launch();
    Assert(told.Count == 2 && told[0] == Environment.GetEnvironmentVariable("ANDRODOS_GPU") && told[1] == "0", string.Join(" | ", told));
});
Test("direction of Back and Forward: the engine is told only when the user chose a left-to-right language", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "direction"));
    var told = new List<string?>();
    using var library = Library(paths, new FakeVerifier(Facts()), info => { told.Add(info.Environment.TryGetValue("ANDRODOS_NAVIGATION_DIRECTION", out var value) ? value : null); return null; });
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    async Task Launch(string? language) { library.InterfaceLanguage = () => language; try { await library.LaunchAsync(app); } catch (IOException) { /* nothing is started here */ } }
    foreach (var language in new[] { null, "he", "en", "fr", "he", "xx" }) await Launch(language);
    var before = Environment.GetEnvironmentVariable("ANDRODOS_NAVIGATION_DIRECTION");
    Assert(told.SequenceEqual([before, before, "ltr", "ltr", before, before]), string.Join(" | ", told));
});
Test("run-app command: engine bundle, stored APK, data root, app ID, window mode; --internet only for INTERNET", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "command"));
    var settings = new Settings(Bundle(paths.Root));
    var bundle = EngineBundle.Open(settings.EngineBundle);
    var app = new ManagedApp(Guid.NewGuid().ToString("N"), Facts(), EngineKind.AndroDos, new string('d', 64), "App", DateTimeOffset.UtcNow);
    var command = EngineCommands.App(settings, app, paths.Apk(app.Sha256), paths.DataRoot);
    Assert(command.File == Path.Combine(bundle.Root, "AndroDos.Engine.exe") && command.WorkingDirectory == bundle.Root);
    Assert(command.Arguments.SequenceEqual(["run-app", bundle.Runtime, paths.Apk(app.Sha256), bundle.Framework, new string('c', 64),
        paths.DataRoot, app.Id, "--window", "auto"]), string.Join(" | ", command.Arguments));
    Assert(paths.Data(app) == Path.Combine(paths.DataRoot, app.Id));
    var online = app with { Identity = Facts() with { Internet = true } };
    Assert(EngineCommands.App(settings, online, paths.Apk(app.Sha256), paths.DataRoot).Arguments.SequenceEqual(command.Arguments.Append("--internet")));
    await Reject(() => { EngineCommands.App(settings, app with { Id = "../outside" }, paths.Apk(app.Sha256), paths.DataRoot); return Task.CompletedTask; });
    await Reject(() => { EngineCommands.App(new Settings(), app, paths.Apk(app.Sha256), paths.DataRoot); return Task.CompletedTask; });
});
Test("ads: blocked once the user chose so, but not in an app that the user let out, only with an engine that can and for an app with INTERNET", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "ads"));
    var told = new List<bool>();
    using var library = Library(paths, new FakeVerifier(Facts() with { Internet = true }), info => { told.Add(info.ArgumentList.Contains("--block-ads")); return null; });
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    async Task Launch() { try { await library.LaunchAsync(library.Apps.Single()); } catch (IOException) { /* nothing is started here */ } }
    library.EngineSupportsAdBlocking = _ => true;
    await Launch();  // not asked yet
    Assert(library.Settings.BlockAds is null);
    library.SaveSettings(library.Settings with { BlockAds = true });
    library.EngineSupportsAdBlocking = _ => false;
    await Launch();
    library.EngineSupportsAdBlocking = _ => true;
    await Launch();
    Assert((await library.SetShowsAdsAsync(app.Id, true)).ShowsAds == true);
    await Launch();
    Assert((await library.SetShowsAdsAsync(app.Id, false)).ShowsAds is null && !File.ReadAllText(paths.CatalogFile).Contains("ShowsAds", StringComparison.OrdinalIgnoreCase));
    await Launch();
    library.SaveSettings(library.Settings with { BlockAds = false });
    await Launch();
    Assert(told.SequenceEqual([false, false, true, false, true, false]), string.Join(" | ", told));
    var offline = app with { Identity = Facts() };
    Assert(!EngineCommands.App(library.Settings, offline, paths.Apk(app.Sha256), paths.DataRoot, blockAds: true).Arguments.Contains("--block-ads"));
    string[] Of(string package) => [.. EngineCommands.App(library.Settings, app with { Identity = Facts() with { Internet = true, Package = package } }, paths.Apk(app.Sha256), paths.DataRoot, blockAds: true).Arguments];
    Assert(Of("com.amazon.mShop.android.shopping")[^3..].SequenceEqual(["--block-ads", "--keep-ads-of", "amazon-adsystem.com"]) && !Of("com.amazonish.app").Contains("--keep-ads-of"));

    // What the last run said, on the app's page.
    Assert(AdBlocking.LastRun(paths, app) is null);
    void Log(string time, string text) => File.WriteAllText(Path.Combine(paths.Logs, $"{time}-launch-{app.Id}.stderr.txt"), text);
    Log("20300101-000000-000", "ANDRODOS_ADS not-found=ads.example count=3\n");
    Log("20300101-000001-000", "ANDRODOS_ADS blocked=1\nother\nANDRODOS_ADS not-found=a.applovin.com count=1\nANDRODOS_ADS not-found=a.applovin.com count=2\n");
    Assert(AdBlocking.LastRun(paths, app) == new AdBlocking.Refusals(2, false));
    Log("20300101-000002-000", "ANDRODOS_ADS blocked=1\nANDRODOS_ADS not-found=a.applovin.com count=120\n");
    Assert(AdBlocking.LastRun(paths, app) == new AdBlocking.Refusals(120, true));
    Log("20300101-000003-000", "ANDRODOS_ADS blocked=1\n");
    Assert(AdBlocking.LastRun(paths, app) == new AdBlocking.Refusals(0, false));
    Log("20300101-000004-000", "no word of ads\n");
    Assert(AdBlocking.LastRun(paths, app) is null);
});
Test("sites: the chosen kinds and the user's own lists reach an engine that can block them, for an app with INTERNET", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "sites"));
    var told = new List<string>();
    string[] options = ["--block-sites", "--sites-refused", "--sites-allowed", "--safe-youtube"];
    using var library = Library(paths, new FakeVerifier(Facts() with { Internet = true }), info =>
    {
        var arguments = info.ArgumentList.ToList();
        told.Add(string.Join(' ', arguments.Skip(Math.Max(0, arguments.FindIndex(options.Contains))).Take(arguments.Any(options.Contains) ? 99 : 0)));
        return null;
    });
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    async Task Launch() { try { await library.LaunchAsync(library.Apps.Single()); } catch (IOException) { /* nothing is started here */ } }
    library.EngineSupportsSiteBlocking = _ => true;
    Assert(!SiteBlocking.Of(library.Settings).Any, "something is blocked before the user chose it");
    await Launch();
    library.SaveSettings(library.Settings with { SiteKinds = "around,adults,nonsense" });
    await Launch();
    library.SaveSettings(library.Settings with { SitesAllowed = "work-vpn.example", SitesRefused = "a.example,b.example", SafeYouTube = true });
    await Launch();
    library.EngineSupportsSiteBlocking = _ => false;
    await Launch();
    library.EngineSupportsSiteBlocking = _ => true;
    library.SaveSettings(library.Settings with { SiteKinds = null, SitesRefused = null, SafeYouTube = false });  // what is allowed has nothing to do then
    await Launch();
    Assert(told.SequenceEqual(["", "--block-sites adults,around", "--block-sites adults,around --sites-refused a.example,b.example --sites-allowed work-vpn.example --safe-youtube", "", ""]), string.Join(" | ", told));
    Assert(!EngineCommands.App(library.Settings, app with { Identity = Facts() }, paths.Apk(app.Sha256), paths.DataRoot, sites: new(["adults"], [], [], true)).Arguments.Any(options.Contains));
    // The words are the engine's own.
    var header = File.ReadAllText(Path.Combine(LanguageTests.Repository, "art", "windows", "sites", "site_lists.hpp"));
    foreach (var kind in SiteBlocking.Kinds) Assert(header.Contains('"' + kind + '"', StringComparison.Ordinal), kind);

    // What a user writes or pastes.
    foreach (var (written, domain) in new (string, string?)[] { ("Example.com", "example.com"), (" https://user@www.example.com:8443/a?b=c.d ", "example.com"), ("*.example.co.il", "example.co.il"),
        ("www.il", "www.il"), ("example", null), ("exa mple.com", null), ("-a.com", null), ("a..com", null), ("", null), ("com.", null) })
        Assert(SiteBlocking.Domain(written) == domain, written + ": " + SiteBlocking.Domain(written));
    Assert(SiteBlocking.Domain("מפעל.קום")!.StartsWith("xn--", StringComparison.Ordinal));
    Assert(SiteBlocking.Read("a.example\r\n\r\nhttps://b.example/x, a.example", out var wrong) is ["a.example", "b.example"] && wrong is null);
    Assert(SiteBlocking.Read("a.example\nword", out wrong) is null && wrong == "word");
    Assert(SiteBlocking.Read(string.Join('\n', Enumerable.Range(0, 900).Select(x => $"site{x}.example")), out wrong) is null && wrong is null, "a list longer than the engine takes");

    // What the last run said: counts and kinds, never a name.
    Assert(SiteBlocking.LastRun(paths, app) is null);
    void Log(string time, string text) => File.WriteAllText(Path.Combine(paths.Logs, $"{time}-launch-{app.Id}.stderr.txt"), text);
    Log("20300101-000000-000", "ANDRODOS_SITES blocked=1\nANDRODOS_SITES file=read\n");
    Assert(SiteBlocking.LastRun(paths, app) == new SiteBlocking.Refusals(0, false, false));
    Log("20300101-000001-000", "ANDRODOS_SITES blocked=1\nANDRODOS_SITES refused=gambling count=1\nANDRODOS_SITES refused=no-answer count=2\n");
    Assert(SiteBlocking.LastRun(paths, app) == new SiteBlocking.Refusals(2, false, true));
    Log("20300101-000002-000", "ANDRODOS_SITES refused=service count=1200\n");
    Assert(SiteBlocking.LastRun(paths, app) == new SiteBlocking.Refusals(1200, true, false));
    Log("20300101-000003-000", "nothing of the kind\n");
    Assert(SiteBlocking.LastRun(paths, app) is null);
});
byte[] KindApk(params (int, string, (int, string)[])[] inside) => TestApk.Zip(TestApk.Xml([(1, "manifest", [(0, "lab.androdos.fixture")]), (2, "application", []), .. inside]));
Test("blocked apps: a browser, a VPN app and a chosen one are neither added nor opened, and an allowed one is", async () =>
{
    const int name = 0x01010003, permission = 0x01010006, type = 0x01010026, scheme = 0x01010027, host = 0x01010028, path = 0x0101002c;
    (int, string, (int, string)[]) At(int depth, string element, params (int, string)[] attributes) => (depth, element, attributes);
    (int, string, (int, string)[])[] Opens(params (int, string)[][] data) => [At(3, "activity"), At(4, "intent-filter"), At(5, "action", (name, "android.intent.action.VIEW")),
        At(5, "category", (name, "android.intent.category.BROWSABLE")), .. data.Select(x => At(5, "data", x))];
    AppKind Kind(params (int, string, (int, string)[])[] inside)
    {
        var file = Path.Combine(temporary, "kind.apk");
        File.WriteAllBytes(file, KindApk(inside));
        return AppBlocking.KindOf(file);
    }
    Assert(Kind(Opens([(scheme, "http")], [(scheme, "https")])) == AppKind.Browser);
    Assert(Kind(Opens([(scheme, "https"), (host, "example.com")])) == AppKind.None, "an app for the addresses of its own site");
    Assert(Kind(Opens([(scheme, "https")], [(type, "video/*")])) == AppKind.None, "a player");
    Assert(Kind(Opens([(scheme, "http")], [(host, "*")])) == AppKind.Browser && Kind(Opens([(scheme, "http")], [(host, "*"), (path, ".*\\.mkv")])) == AppKind.None, "a player by the ends of addresses");
    Assert(Kind(Opens([(scheme, "com.example.app")])) == AppKind.None);
    Assert(Kind(At(3, "activity"), At(4, "intent-filter"), At(5, "action", (name, "android.intent.action.MAIN")), At(5, "category", (name, "android.intent.category.APP_BROWSER"))) == AppKind.Browser);
    Assert(Kind(At(3, "service", (permission, "android.permission.BIND_VPN_SERVICE"))) == AppKind.Vpn && Kind(At(3, "service", (permission, "android.permission.BIND_JOB_SERVICE"))) == AppKind.None);
    Assert(Kind([.. Opens([(scheme, "http")]), At(3, "service"), At(4, "intent-filter"), At(5, "action", (name, "android.net.VpnService"))]) == (AppKind.Browser | AppKind.Vpn));

    // The user's own word goes first, and an older file of settings blocks nothing.
    Assert(!AppBlocking.Of(new Settings()).Any && AppBlocking.Of(new Settings(SiteKinds: "around")) is { Vpn: true, Browsers: false });
    var all = new BlockedApps(true, true, ["a.allowed"], ["a.refused"]);
    Assert(all.Why("a.allowed", AppKind.Browser) is null && all.Why("a.refused", AppKind.None) == InstallRefusal.BlockedApp && all.Why("a.b", AppKind.None) is null);
    Assert(all.Why("a.b", AppKind.Browser) == InstallRefusal.BlockedBrowser && all.Why("a.b", AppKind.Vpn) == InstallRefusal.BlockedVpn);
    foreach (var (written, package) in new (string, string?)[] { (" com.example.app ", "com.example.app"), ("https://play.google.com/store/apps/details?id=com.example.app&hl=he", "com.example.app"),
        ("https://f-droid.org/packages/com.example.app/", "com.example.app"), ("https://f-droid.org/he/packages/org.example/", "org.example"), ("example", null), ("https://example.com/", null), ("a.b;c", null) })
        Assert(AppBlocking.Package(written) == package, written + ": " + AppBlocking.Package(written));
    Assert(AppBlocking.Read("com.a\r\ncom.b com.a", out var wrong) is ["com.a", "com.b"] && AppBlocking.Read("com.a word", out wrong) is null && wrong == "word");
    // A choice for each installed app.
    var (open, closed) = AppBlocking.Chosen(new(true, false, ["x.reader", "y.away"], []), [("x.browser", AppKind.Browser, true), ("x.reader", AppKind.Browser, false), ("x.game", AppKind.None, true), ("x.other", AppKind.None, false)], ["y.away"], ["y.never"]);
    Assert(open.SequenceEqual(["y.away", "x.reader"]) && closed.SequenceEqual(["y.never", "x.game"]), string.Join(",", open) + " | " + string.Join(",", closed));
    Assert(AppBlocking.Chosen(new(false, false, ["x.reader"], []), [("x.reader", AppKind.Browser, false)], [], []).Allowed is ["x.reader"], "allowed stays while browsers are not blocked");

    // In the library: adding and opening, from every way there is, for both go through it.
    var paths = new AppPaths(Path.Combine(temporary, "blocked-apps"));
    var started = 0;
    string? locked = null;
    using var library = Library(paths, new FakeVerifier(Facts()), _ => { started++; return null; });
    library.LockedBlocking = () => locked;
    var browser = Path.Combine(temporary, "browser.apk");
    File.WriteAllBytes(browser, KindApk(Opens([(scheme, "http")], [(scheme, "https")])));
    async Task<InstallRefusal?> Refused(Func<Task> work) { try { await work(); return null; } catch (InvalidDataException e) { if (InstallRefusals.Of(e) is { } why) return why; throw; } catch (IOException) { return null; } }
    library.SaveSettings(library.Settings with { BlockBrowsers = true });
    Assert(await Refused(() => library.ImportAsync(browser, EngineKind.AndroDos)) == InstallRefusal.BlockedBrowser && library.Apps.Count == 0);
    library.SaveSettings(library.Settings with { BlockBrowsers = false });
    var app = await library.ImportAsync(browser, EngineKind.AndroDos);
    Assert(await Refused(() => library.LaunchAsync(app)) is null && started == 1);
    library.SaveSettings(library.Settings with { BlockBrowsers = true });
    Assert(await Refused(() => library.LaunchAsync(app)) == InstallRefusal.BlockedBrowser && await Refused(() => library.LaunchAsync(app, woken: true)) == InstallRefusal.BlockedBrowser && started == 1);
    library.SaveSettings(library.Settings with { AppsAllowed = app.Identity.Package });
    Assert(await Refused(() => library.LaunchAsync(app)) is null && started == 2);

    // The lock: what an administrator wrote goes over the user's file, whatever is written in that.
    var chosen = new Settings(SiteKinds: "adults,around", SitesAllowed: "work.example", SitesRefused: "a.example,b.example", SafeYouTube: true, BlockBrowsers: true, AppsAllowed: "a.allowed", AppsRefused: "a.refused,b.refused");
    Assert(BlockingLock.Over(new Settings(Dark: false), BlockingLock.Text(chosen)) == chosen with { Dark = false }, "all that is locked comes back");
    Assert(BlockingLock.Over(chosen, BlockingLock.Text(new Settings())) == new Settings() && BlockingLock.Over(chosen, null) == chosen);
    Assert(!BlockingLock.Text(chosen).Any(x => x is ' ' or '"' or '%' or '\\'));
    locked = BlockingLock.Text(new Settings(SiteKinds: "gambling", AppsRefused: app.Identity.Package));
    Assert(library.Settings is { SiteKinds: "gambling", BlockBrowsers: false, AppsAllowed: null } && await Refused(() => library.LaunchAsync(app)) == InstallRefusal.BlockedApp && started == 2);
    library.SaveSettings(library.Settings with { Dark = false });
    Assert(!library.Settings.Dark, "other settings change while the blocking is locked");
    var kept = false;
    try { library.SaveSettings(library.Settings with { SiteKinds = null }); } catch (InvalidOperationException) { kept = true; }
    Assert(kept && library.Settings.SiteKinds == "gambling");
    var command = BlockingLock.Command("S-1-5-21-1-2-3-1001", locked);
    Assert(command is { UseShellExecute: true, Verb: "runas" } && Path.GetFileName(command.FileName) == "reg.exe" && command.ArgumentList is ["add", @"HKLM\SOFTWARE\Policies\AndroDos\Users\S-1-5-21-1-2-3-1001", "/v", "Blocking", "/t", "REG_SZ", "/d", _, "/f", "/reg:64"]);
    Assert(BlockingLock.Command("S-1-5-21-1", null).ArgumentList is ["delete", @"HKLM\SOFTWARE\Policies\AndroDos\Users\S-1-5-21-1", "/f", "/reg:64"]);
    if (!OperatingSystem.IsWindows() || Environment.GetEnvironmentVariable("GITHUB_ACTIONS") != "true") return;
    // On GitHub's machines the approval is given without a question; on a person's computer this would ask.
    Assert(BlockingLock.Read() is null, "nothing is locked on this machine");
    var longest = BlockingLock.Text(new Settings(SitesRefused: string.Join(',', Enumerable.Range(100, 999).Select(x => $"site{x}.example"))))[..BlockingLock.Longest].TrimEnd('.');
    try
    {
        foreach (var text in new[] { BlockingLock.Text(chosen), longest })
            Assert(await BlockingLock.SetAsync(text) && BlockingLock.Read() == text, "not locked with " + text.Length + " characters");
        using var real = new LibraryService(paths, new FakeVerifier(Facts()).Verify);
        Assert(await BlockingLock.SetAsync(BlockingLock.Text(chosen)) && real.Settings.SiteKinds == "adults,around", "the program reads the real lock");
    }
    finally { Assert(await BlockingLock.SetAsync(null) && BlockingLock.Read() is null, "unlocked again"); }
});
Test("removing an app deletes its data and APK, never what a link leads to; diagnostic export omits app identity", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "removal"));
    var fake = new FakeVerifier(Facts());
    using var library = Library(paths, fake);
    var downloaded = Fixture(temporary);
    var app = await library.ImportAsync(downloaded, EngineKind.AndroDos, "Private application");
    var report = library.ExportDiagnostics(Path.Combine(paths.Root, "diagnostics.json"));
    var text = File.ReadAllText(report);
    Assert(text.Contains("\"EngineConfigured\": true") && !text.Contains(app.Identity.Package) && !text.Contains(app.DisplayName) && !text.Contains(paths.Root));
    var (files, outside) = (Path.Combine(paths.Data(app), "first", "files"), Path.Combine(temporary, "outside the app"));
    Directory.CreateDirectory(files);
    Directory.CreateDirectory(outside);
    File.WriteAllText(Path.Combine(outside, "kept.txt"), "kept");
    File.WriteAllText(Path.Combine(files, "map.mwm"), "map");
    File.SetAttributes(Path.Combine(files, "map.mwm"), FileAttributes.ReadOnly);
    try { Directory.CreateSymbolicLink(Path.Combine(files, "link"), outside); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { } // Windows without developer mode
    // Another app that uses the same APK file keeps it.
    var shared = app with { Id = Guid.NewGuid().ToString("N") };
    JsonFiles.Save(paths.CatalogFile, new[] { app, shared });
    Assert(await library.RemoveFromLibraryAsync(app.Id) && library.Apps.Single().Id == shared.Id && File.Exists(paths.Apk(app.Sha256)) && !Directory.Exists(paths.Data(app)));
    Assert(File.ReadAllText(Path.Combine(outside, "kept.txt")) == "kept");
    Assert(await library.RemoveFromLibraryAsync(shared.Id) && library.Apps.Count == 0 && !File.Exists(paths.Apk(app.Sha256)));
    Assert(File.Exists(downloaded)); // the user's own file stays where it is
    Assert(!Directory.EnumerateFileSystemEntries(paths.DataRoot).Any());
    // What a removal could not delete goes at the next start; an app in the library and other folders stay.
    var kept = await library.ImportAsync(downloaded, EngineKind.AndroDos, "Kept");
    var left = Guid.NewGuid().ToString("N");
    foreach (var folder in new[] { left, ".runtime", "other" }) { Directory.CreateDirectory(Path.Combine(paths.DataRoot, folder)); File.WriteAllText(Path.Combine(paths.DataRoot, folder, "x"), "x"); }
    File.WriteAllLines(Path.Combine(paths.DataRoot, left + ".removed"), [kept.Sha256, new string('a', 64), "..\\outside"]);
    File.WriteAllText(paths.Apk(new string('a', 64)), "unused");
    File.WriteAllText(Path.Combine(paths.DataRoot, kept.Id + ".removed"), "");
    File.WriteAllText(Path.Combine(paths.DataRoot, "other.removed"), "");
    await library.FinishRemovalsAsync();
    Assert(Directory.GetDirectories(paths.DataRoot).Select(Path.GetFileName).Order().SequenceEqual(new[] { ".runtime", kept.Id, "other" }.Order()));
    Assert(File.Exists(paths.Apk(kept.Sha256)) && !File.Exists(paths.Apk(new string('a', 64))) && !Directory.EnumerateFiles(paths.DataRoot, "*.removed").Any());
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
    // Opened again while it still ran and did not answer: the log of the run that was going on tells what it did.
    File.WriteAllText(Path.Combine(paths.Logs, "20261205-111200-000-launch-" + app.Id + ".stderr.txt"), "the run that hung\n");
    var again = Path.Combine(paths.Logs, "20261205-111230-000-launch-" + app.Id);
    File.WriteAllText(again + ".stderr.txt", "ANDRODOS_APP_RUN=waiting for the previous run\nThe app is still running\n");
    JsonFiles.Save(again + ".exit.json", new ProblemReport.LaunchExit(1, DateTimeOffset.UtcNow));
    using var second = ZipFile.OpenRead(library.CreateProblemReport(app.Id, Path.Combine(temporary, "report-again.zip")));
    using var hung = new StreamReader(second.GetEntry("logs/20261205-111200-000.stderr.txt")!.Open());
    Assert(hung.ReadToEnd().Contains("the run that hung") && second.GetEntry("logs/20261205-111230-000.stderr.txt") is not null);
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
// App bundles (.apks, .apkm, .xapk): synthetic bundles of really signed test APKs.
byte[] SignedPart(string? split, TestApk.Key key, string? abi = null, string package = "lab.androdos.bundle", int version = 5) =>
    TestApk.Sign(TestApk.Zip(TestApk.Manifest(package, version, "5.0-test", 24, 35, split),
        abi is null ? [] : [("lib/" + abi + "/libpart.so", "elf-test-only"u8.ToArray())]), key);
string BundleFile(string extension, params (string Name, byte[] Data)[] entries)
{
    var path = Path.Combine(temporary, Guid.NewGuid().ToString("N") + extension);
    using var zip = ZipFile.Open(path, ZipArchiveMode.Create);
    foreach (var (name, data) in entries)
    {
        using var stream = zip.CreateEntry(name, CompressionLevel.NoCompression).Open();
        stream.Write(data);
    }
    return path;
}
(string, byte[])[] TypicalBundle(TestApk.Key key) =>
[
    ("base.apk", SignedPart(null, key)),
    ("split_config.x86_64.apk", SignedPart("config.x86_64", key, "x86_64")),
    ("split_config.arm64_v8a.apk", SignedPart("config.arm64_v8a", key, "arm64-v8a")),
    ("split_config.xhdpi.apk", SignedPart("config.xhdpi", key)),
    ("split_config.mdpi.apk", SignedPart("config.mdpi", key)),
    ("split_config.iw.apk", SignedPart("config.iw", key)),
    ("split_config.de.apk", SignedPart("config.de", key)),
    ("split_camera.apk", SignedPart("camera", key)),
];
async Task<InstallRefusal?> Refusal(string file, BundleOptions? options = null)
{
    try { using var _ = await AppBundles.OpenAsync(file, temporary, options ?? new(), ApkVerifier.VerifyAsync); }
    catch (InvalidDataException error) { return InstallRefusals.Of(error) ?? throw new Exception("Refused without a reason: " + error.Message); }
    return null;
}
Test("bundle split choice: x86_64, nearest density, he/en/fr, every feature with its own configuration splits", () =>
{
    string[] names = ["config.arm64_v8a", "config.x86_64", "config.x86", "config.mdpi", "config.xhdpi", "config.xxhdpi", "config.iw",
        "config.en", "config.fr", "config.de", "config.zh_TW", "feature", "feature.config.x86_64", "feature.config.arm64_v8a",
        "feature.config.xxhdpi", "feature.config.hdpi", "feature.config.he", "orphan.config.x86_64", "config.astc"];
    string Chosen(BundleOptions options) => string.Join(" ", AppBundles.ChooseSplits(names, options).Select(x => x.Split + ":" + x.Role).Order(StringComparer.Ordinal));
    var expected = "config.astc:other config.en:language config.fr:language config.iw:language config.x86_64:abi config.xhdpi:density " +
        "feature.config.hdpi:density feature.config.he:language feature.config.x86_64:abi feature:feature";
    Assert(Chosen(new()) == expected, Chosen(new()));
    Assert(Chosen(new(160)).Contains("config.mdpi:density") && !Chosen(new(160)).Contains("config.xhdpi"), Chosen(new(160)));
    // Between xhdpi (320) and xxhdpi (480) the higher density wins a tie.
    Assert(Chosen(new(400)).Contains("config.xxhdpi:density"), Chosen(new(400)));
    Assert(BundleOptions.AndroidDpi(96) == 160 && BundleOptions.AndroidDpi(192) == 320 && BundleOptions.AndroidDpi(144) == 240);
    // The manager's density is the engine's (HostDisplayManager.densityOf: (DPI x 160 + 48) / 96)
    // for every Windows scale, and of this PC's primary monitor.
    for (var dpi = 96; dpi <= 384; dpi++)
        Assert(BundleOptions.AndroidDpi(dpi) == (dpi * 160 + 48) / 96, "density of " + dpi + " DPI");
    var monitorDpi = DisplayDensity.PrimaryMonitorDpi();
    Assert(monitorDpi >= 96 && DisplayDensity.EngineAndroidDpi() == BundleOptions.AndroidDpi(monitorDpi), "monitor " + monitorDpi);
    Console.WriteLine("primary monitor: " + monitorDpi + " DPI, density " + DisplayDensity.EngineAndroidDpi());
    // 32-bit x86 code does not run in the 64-bit engine (Angry Birds: armeabi-v7a and x86 only).
    try { AppBundles.ChooseSplits(["config.x86", "config.armeabi_v7a"], new()); throw new Exception("32-bit accepted"); }
    catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.NoX86Code && error.Message.Contains("armeabi-v7a, x86"), error.Message); }
    try { AppBundles.ChooseSplits(["config.arm64_v8a", "config.armeabi_v7a", "config.mdpi"], new()); throw new Exception("ARM-only accepted"); }
    catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.NoX86Code && error.Message.Contains("arm64-v8a"), error.Message); }
    // An engine that translates ARM: arm64-v8a where there is no x86_64, one ABI for the whole app; 32-bit ARM code by an engine that translates it too.
    Assert(Chosen(new(Arm: ArmCode.Arm64)) == expected, Chosen(new(Arm: ArmCode.Arm64)));
    string Arm(params string[] splits) => string.Join(" ", AppBundles.ChooseSplits(splits, new(Arm: ArmCode.Arm64)).Where(x => x.Role == "abi").Select(x => x.Split).Order(StringComparer.Ordinal));
    Assert(Arm("config.arm64_v8a", "config.armeabi_v7a", "config.mdpi") == "config.arm64_v8a");
    Assert(Arm("config.arm64_v8a", "config.x86_64", "feature", "feature.config.arm64_v8a") == "config.arm64_v8a feature.config.arm64_v8a");
    try { AppBundles.ChooseSplits(["config.x86", "config.armeabi_v7a"], new(Arm: ArmCode.Arm64)); throw new Exception("32-bit accepted"); }
    catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.NoX86Code && error.Message.Contains("armeabi-v7a, x86"), error.Message); }
    string Arm32(params string[] splits) => string.Join(" ", AppBundles.ChooseSplits(splits, new(Arm: ArmCode.Arm32)).Where(x => x.Role == "abi").Select(x => x.Split).Order(StringComparer.Ordinal));
    Assert(Chosen(new(Arm: ArmCode.Arm32)) == expected, Chosen(new(Arm: ArmCode.Arm32)));
    Assert(Arm32("config.x86", "config.armeabi_v7a", "config.armeabi") == "config.armeabi_v7a" && Arm32("config.armeabi", "config.mdpi") == "config.armeabi");
    Assert(Arm32("config.arm64_v8a", "config.armeabi_v7a") == "config.arm64_v8a");
    // A module that has only 32-bit code takes the whole app with it.
    Assert(Arm32("config.arm64_v8a", "config.armeabi_v7a", "feature", "feature.config.armeabi_v7a") == "config.armeabi_v7a feature.config.armeabi_v7a");
    try { AppBundles.ChooseSplits(["config.x86", "config.mips"], new(Arm: ArmCode.Arm32)); throw new Exception("32-bit x86 accepted"); }
    catch (InvalidDataException error) { Assert(InstallRefusals.Of(error) == InstallRefusal.NoX86Code && error.Message.Contains("mips, x86"), error.Message); }
    return Task.CompletedTask;
});
Test("apks bundle: base and the chosen splits verified and kept, the rest deleted", async () =>
{
    var file = BundleFile(".apks", [.. TypicalBundle(rsa), ("meta.sai_v2.json", "{\"label\":\"Bundled \\u202eApp\"}"u8.ToArray())]);
    string folder;
    using (var intake = await AppBundles.OpenAsync(file, temporary, new(), ApkVerifier.VerifyAsync))
    {
        folder = intake.Folder;
        Assert(intake.Kind == "apks" && intake.DisplayName == "Bundled App" && intake.TotalApks == 8 && intake.ChosenApks == 5, intake.DisplayName);
        Assert(intake.Base.Identity.Package == "lab.androdos.bundle" && intake.Base.Identity.Signers == rsa.CertificateSha256 && intake.Base.Split == "");
        Assert(string.Join(",", intake.Splits.Select(x => x.Split).Order()) == "camera,config.iw,config.x86_64,config.xhdpi");
        Assert(string.Join(",", intake.Skipped) == "config.arm64_v8a,config.de,config.mdpi", string.Join(",", intake.Skipped));
        Assert(intake.Splits.All(x => File.Exists(x.File) && Path.GetDirectoryName(x.File) == folder));
        Assert(Directory.GetFiles(folder).Length == 5, "unchosen APKs were left in staging");
    }
    Assert(!Directory.Exists(folder), "the intake folder was not deleted");
});
Test("bundle languages: those of Windows are kept, and a bundle without the user's says so", async () =>
{
    string[] moovit = ["config.x86_64", "config.arm64_v8a", "config.xhdpi", "config.en", "config.fr", "config.de", "config.pt_BR"];
    Assert(AppBundles.LacksLanguage(moovit, "he") && !AppBundles.LacksLanguage([.. moovit, "config.iw"], "he") && !AppBundles.LacksLanguage(moovit, "pt"));
    // No language parts at all: the base has whatever the app has. English is the base's own.
    Assert(!AppBundles.LacksLanguage(["config.x86_64", "config.xhdpi", "feature"], "he") && !AppBundles.LacksLanguage(["config.de"], "en"));
    Assert(string.Join(" ", WindowsLanguages.Of(["he-IL", "en-US", "en-GB", "pt-BR", "qps-ploc", ""])) == "he en pt" && WindowsLanguages.Of([]).Single() == "en");
    var pc = BundleOptions.ForThisPc();
    Assert(pc.First == WindowsLanguages.All[0] && pc.ChosenLanguages.Take(3).SequenceEqual(BundleOptions.DefaultLanguages) && WindowsLanguages.All.All(pc.ChosenLanguages.Contains));
    Console.WriteLine("languages of this PC: " + string.Join(" ", WindowsLanguages.All));
    var german = AppBundles.ChooseSplits(moovit, new(Languages: ["he", "en", "fr", "de"])).Select(x => x.Split);
    Assert(german.Contains("config.de") && !german.Contains("config.pt_BR"));
    async Task<string?> Missing(string? first)
    {
        using var intake = await AppBundles.OpenAsync(BundleFile(".apks", TypicalBundle(rsa)), temporary, new(First: first), ApkVerifier.VerifyAsync);
        return intake.MissingLanguage;
    }
    Assert(await Missing("he") is null && await Missing("iw") is null && await Missing("fr") == "fr" && await Missing(null) is null);
    foreach (var code in new[] { "he", "fr", "pt" }) Assert(Strings.PartLanguageMissing(WindowsLanguages.Name(code)).Contains(WindowsLanguages.Name(code)) && WindowsLanguages.Name(code) != code);
});
Test("bundletool apks layout: splits/ chosen, standalones/ ignored, toc.pb optional", async () =>
{
    var file = BundleFile(".apks", ("toc.pb", [1, 2, 3]),
        ("splits/base-master.apk", SignedPart(null, ec)), ("splits/base-x86_64.apk", SignedPart("config.x86_64", ec, "x86_64")),
        ("splits/base-xxhdpi.apk", SignedPart("config.xxhdpi", ec)), ("splits/base-he.apk", SignedPart("config.he", ec)),
        ("standalones/standalone-x86_64_xxhdpi.apk", SignedPart(null, ec, "x86_64")));
    using var intake = await AppBundles.OpenAsync(file, temporary, new(480), ApkVerifier.VerifyAsync);
    Assert(intake.TotalApks == 4 && intake.ChosenApks == 4 && intake.Base.Entry == "splits/base-master.apk" && intake.DisplayName == Path.GetFileNameWithoutExtension(file));
});
Test("apkm with info.json and xapk with manifest.json: names from the bundle's metadata", async () =>
{
    var apkm = BundleFile(".apkm", [("info.json", "{\"app_name\":\"Mirror App\",\"pname\":\"lab.androdos.bundle\"}"u8.ToArray()), .. TypicalBundle(rsa)]);
    using (var intake = await AppBundles.OpenAsync(apkm, temporary, new(), ApkVerifier.VerifyAsync))
        Assert(intake.Kind == "apkm" && intake.DisplayName == "Mirror App" && intake.ChosenApks == 5);
    var xapk = BundleFile(".xapk", ("manifest.json", "{\"name\":\"Pure App\",\"package_name\":\"lab.androdos.bundle\",\"expansions\":[]}"u8.ToArray()),
        ("lab.androdos.bundle.apk", SignedPart(null, rsa)), ("config.x86_64.apk", SignedPart("config.x86_64", rsa, "x86_64")),
        ("icon.png", [0x89, 0x50]));
    using (var intake = await AppBundles.OpenAsync(xapk, temporary, new(), ApkVerifier.VerifyAsync))
        Assert(intake.Kind == "xapk" && intake.DisplayName == "Pure App" && intake.Splits.Single().Role == "abi");
});
Test("bundle entries that differ only by case are accepted", async () =>
{
    var file = BundleFile(".apks", [.. TypicalBundle(rsa), ("res/aB.txt", [1]), ("res/Ab.txt", [2])]);
    using var intake = await AppBundles.OpenAsync(file, temporary, new(), ApkVerifier.VerifyAsync);
    Assert(intake.ChosenApks == 5);
});
Test("a part of an app is refused, by itself or without the parts its base asks for; another key and an older version by their names", async () =>
{
    var rsa = TestApk.Rsa();
    var other = TestApk.Rsa("Another");
    byte[] Part(string? split = null, bool required = false, string? needs = null, string? gives = null, int version = 5, string? abi = null, TestApk.Key? key = null) =>
        TestApk.Sign(TestApk.Zip(TestApk.Manifest("lab.androdos.whole", version, "5.0-test", 24, 35, split, required, needs, gives),
            abi is null ? [] : [("lib/" + abi + "/libpart.so", "elf-test-only"u8.ToArray())]), key ?? rsa);
    string Single(byte[] data) { var file = Path.Combine(temporary, Guid.NewGuid().ToString("N") + ".apk"); File.WriteAllBytes(file, data); return file; }
    var facts = ApkFiles.ReadManifest(Single(Part(required: true, needs: "base__abi,base__density")));
    Assert(facts is { SplitRequired: true, RequiredSplitTypes: "base__abi,base__density", SplitTypes: "", Split: "", VersionCode: 5, MinSdk: 24, TargetSdk: 35 }, facts.ToString());
    Assert(ApkFiles.ReadManifest(Single(Part("config.x86_64", gives: "base__abi"))) is { SplitRequired: false, RequiredSplitTypes: "", SplitTypes: "base__abi", Split: "config.x86_64" });
    using var library = new LibraryService(new AppPaths(Path.Combine(temporary, "whole")), ApkVerifier.VerifyAsync) { EngineTranslates = _ => ArmCode.None };
    library.SaveSettings(new Settings(Bundle(library.Paths.Root)));
    async Task<InstallRefusal?> Import(string file) { try { await library.ImportAsync(file, EngineKind.AndroDos); return null; } catch (InvalidDataException e) { return InstallRefusals.Of(e); } }
    Assert(await Import(Single(Part("config.x86_64", gives: "base__abi", abi: "x86_64"))) == InstallRefusal.PartOnly);
    Assert(await Import(Single(Part(required: true))) == InstallRefusal.PartsMissing);
    Assert(await Import(Single(Part(needs: "base__abi"))) == InstallRefusal.PartsMissing);
    Assert(library.Apps.Count == 0);
    Assert(await Import(BundleFile(".apks", ("base.apk", Part(required: true, needs: "base__abi,base__density")), ("a.apk", Part("config.x86_64", gives: "base__abi", abi: "x86_64")))) == InstallRefusal.PartsMissing);
    Assert(await Import(BundleFile(".apks", ("base.apk", Part(required: true, needs: "base__abi,base__density")), ("a.apk", Part("config.x86_64", gives: "base__abi", abi: "x86_64")),
        ("b.apk", Part("config.xhdpi", gives: "base__density")))) is null);
    Assert(library.Apps.Single().Splits!.Length == 2);
    Assert(await Import(Single(Part(version: 4))) == InstallRefusal.OlderVersion && await Import(Single(Part(version: 6, key: other))) == InstallRefusal.SignerChanged);
    Assert(await Import(Single(Part(version: 6))) is null && library.Apps.Single().Identity.VersionCode == 6);
});
Test("bundle refusals: not a ZIP, encrypted, no base, two bases, duplicate split, mixed signers, other package or version, ARM only, OBB, unsafe names", async () =>
{
    var random = Path.Combine(temporary, "encrypted.apkm");
    File.WriteAllBytes(random, RandomNumberGenerator.GetBytes(4096));
    Assert(await Refusal(random) == InstallRefusal.NotZip);
    try { await AppBundles.OpenAsync(random, temporary, new(), ApkVerifier.VerifyAsync); }
    catch (InvalidDataException error) { Assert(error.Message.Contains("APKMirror Installer"), error.Message); }
    // The general purpose flag's encryption bit set on every central directory entry.
    var encrypted = File.ReadAllBytes(BundleFile(".apkm", TypicalBundle(rsa)));
    for (var at = 0; at + 4 <= encrypted.Length; at++)
        if (encrypted[at] == 0x50 && encrypted[at + 1] == 0x4b && encrypted[at + 2] == 1 && encrypted[at + 3] == 2) encrypted[at + 8] |= 1;
    var encryptedFile = Path.Combine(temporary, "flagged.apkm");
    File.WriteAllBytes(encryptedFile, encrypted);
    Assert(await Refusal(encryptedFile) == InstallRefusal.Encrypted);
    Assert(await Refusal(BundleFile(".apks", ("split_config.x86_64.apk", SignedPart("config.x86_64", rsa, "x86_64")))) == InstallRefusal.NoBase);
    Assert(await Refusal(BundleFile(".apks", ("info.json", "{}"u8.ToArray()))) == InstallRefusal.NoApk);
    Assert(await Refusal(BundleFile(".apks", ("a.apk", SignedPart(null, rsa)), ("b.apk", SignedPart(null, rsa)))) == InstallRefusal.TwoBases);
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)), ("a.apk", SignedPart("config.he", rsa)),
        ("b.apk", SignedPart("config.he", rsa)))) == InstallRefusal.DuplicateSplit);
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)),
        ("split_config.x86_64.apk", SignedPart("config.x86_64", ec, "x86_64")))) == InstallRefusal.OtherSigner);
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)),
        ("split_config.he.apk", SignedPart("config.he", rsa, package: "lab.androdos.other")))) == InstallRefusal.OtherPackage);
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)),
        ("split_config.he.apk", SignedPart("config.he", rsa, version: 6)))) == InstallRefusal.OtherVersion);
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)),
        ("split_config.arm64_v8a.apk", SignedPart("config.arm64_v8a", rsa, "arm64-v8a")))) == InstallRefusal.NoX86Code);
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa, "armeabi-v7a")))) == InstallRefusal.NoX86Code);
    foreach (var (abis, needs) in new (string, ArmCode?)[] { ("", ArmCode.None), ("x86_64", ArmCode.None), ("arm64-v8a,x86_64", ArmCode.None), ("armeabi-v7a,x86_64", ArmCode.None),
        ("arm64-v8a", ArmCode.Arm64), ("arm64-v8a,armeabi-v7a", ArmCode.Arm64), ("armeabi-v7a", ArmCode.Arm32), ("armeabi,x86", ArmCode.Arm32), ("x86", null), ("mips", null) })
    foreach (var arm in Enum.GetValues<ArmCode>())
    {
        var refused = needs is null || arm < needs;
        Assert(InstallRefusals.IsTranslated(abis) == (needs is ArmCode.Arm64 or ArmCode.Arm32), abis);
        InvalidDataException? error = null;
        try { InstallRefusals.RequireRunnableCode(abis, arm); } catch (InvalidDataException e) { error = e; }
        Assert(InstallRefusals.Of(error) == (refused ? InstallRefusal.NoX86Code : null), abis);
    }
    Assert(await Refusal(BundleFile(".xapk", ("lab.androdos.bundle.apk", SignedPart(null, rsa)),
        ("Android/obb/lab.androdos.bundle/main.5.lab.androdos.bundle.obb", [1, 2, 3]))) == InstallRefusal.ExpansionFiles);
    Assert(await Refusal(BundleFile(".xapk", ("manifest.json", "{\"expansions\":[{\"file\":\"x.obb\"}]}"u8.ToArray()),
        ("lab.androdos.bundle.apk", SignedPart(null, rsa)))) == InstallRefusal.ExpansionFiles);
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)), ("../outside.apk", SignedPart("config.he", rsa)))) == InstallRefusal.Unsafe);
    var changed = SignedPart("config.he", rsa); changed[40] ^= 1;
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)), ("split_config.he.apk", changed))) == InstallRefusal.Unverified);
    // An unchosen split is not verified: a damaged German split does not block a Hebrew install.
    var german = SignedPart("config.de", rsa); german[40] ^= 1;
    Assert(await Refusal(BundleFile(".apks", ("base.apk", SignedPart(null, rsa)), ("split_config.de.apk", german))) is null);
    Assert(!Directory.EnumerateDirectories(temporary, "bundle-*").Any(), "a refused bundle left its staging folder");
});
string NamedApk(string name)
{
    var folder = Path.Combine(temporary, "named apks");
    if (!Directory.Exists(folder)) ZipFile.ExtractToDirectory(new MemoryStream(NamedApks.Zip), folder);
    return Path.Combine(folder, name);
}
Test("an app's own name and icon: from its resource tables, its splits' included; damage gives none", () =>
{
    var one = ApkPresentation.Read(NamedApk("one.apk"));
    Assert(one.Label == "שם משלה", one.Label ?? "none");
    Assert(one.Icons.Select(x => x.Entry).SequenceEqual(["res/mipmap-xxhdpi-v4/logo.png", "res/mipmap-mdpi-v4/logo.png"]), string.Join(',', one.Icons));
    Assert(ApkPresentation.Read(NamedApk("base.apk")).Label == "Own name");
    Assert(ApkPresentation.Read(NamedApk("base.apk"), [NamedApk("iw.apk")]).Label == "שם משלה");
    var adaptive = ApkPresentation.Read(NamedApk("adaptive.apk"));
    Assert(adaptive is { Icons.Count: 0, Adaptive: true, Drawn: [{ Color: 0xff336699 }, { Picture.Entry: "res/drawable-xhdpi-v4/front.png" }] }, string.Join(" | ", adaptive.Drawn));
    // A shrinker took the ending of the pictures' names away, as in Chrome's own file: their first bytes say what they are.
    var nameless = Path.Combine(temporary, "nameless.apk");
    using (var from = ZipFile.OpenRead(NamedApk("adaptive.apk")))
    using (var to = ZipFile.Open(nameless, ZipArchiveMode.Create))
        foreach (var entry in from.Entries)
        {
            var copy = new MemoryStream();
            using (var stream = entry.Open()) stream.CopyTo(copy);
            var bytes = copy.ToArray();
            if (entry.FullName == "resources.arsc")
                for (int at; (at = bytes.AsSpan().IndexOf("front.png"u8)) >= 0;) bytes[at + 5] = (byte)'_';
            using var written = to.CreateEntry(entry.FullName.Replace("front.png", "front_png")).Open();
            written.Write(bytes);
        }
    Assert(ApkPresentation.Read(nameless) is { Adaptive: true, Drawn: [{ Color: 0xff336699 }, { Picture.Entry: "res/drawable-xhdpi-v4/front_png" }] }, "a picture without an ending");
    Assert(ApkPresentation.Read(Fixture(temporary)) is { Label: null, Icons.Count: 0 });
    // Every byte of the table damaged in turn: never an exception, whatever is found.
    byte[] table;
    using (var zip = ZipFile.OpenRead(NamedApk("one.apk")))
    using (var stream = zip.GetEntry("resources.arsc")!.Open()) { var copy = new MemoryStream(); stream.CopyTo(copy); table = copy.ToArray(); }
    var damaged = Path.Combine(temporary, "damaged.apk");
    for (var i = 0; i < table.Length; i += 3)
    {
        File.Copy(NamedApk("one.apk"), damaged, true);
        using (var zip = ZipFile.Open(damaged, ZipArchiveMode.Update))
        {
            zip.GetEntry("resources.arsc")!.Delete();
            var bytes = (byte[])table.Clone(); bytes[i] ^= 0xff;
            using var stream = zip.CreateEntry("resources.arsc").Open(); stream.Write(bytes);
        }
        ApkPresentation.Read(damaged);
    }
    return Task.CompletedTask;
});
Test("library names: the app's own on import, a chosen one kept, and old installation-file names repaired once", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "named library"));
    var identity = new ApkIdentity("lab.androdos.names", 30700, "3.7.0", new string('a', 64), 2, "", 26, 35);
    using var library = new LibraryService(paths, (_, _) => Task.FromResult(identity));
    library.SaveSettings(new(Bundle(paths.Root)));
    var file = Path.Combine(temporary, "Names-Android-3.7.0-x86_64.apk");
    File.Copy(NamedApk("one.apk"), file, true);
    Assert((await library.ImportAsync(file, EngineKind.AndroDos)).DisplayName == "שם משלה");
    // As beta 4 kept it: the file's name.
    await library.ImportAsync(file, EngineKind.AndroDos, "Names-Android-3.7.0-x86_64");
    Assert(await library.NameAppsAsync() == 1 && library.Apps.Single().DisplayName == "שם משלה");
    Assert(await library.NameAppsAsync() == 0);
    await library.ImportAsync(file, EngineKind.AndroDos, "הנגן שלי");
    Assert(await library.NameAppsAsync() == 0 && library.Apps.Single().DisplayName == "הנגן שלי");
    foreach (var (name, isFile) in new[] { ("VLC-Android-3.7.0-x86_64", true), ("lab.androdos.names_30700", true), ("names_3.7.0 (1)", true), ("VLC", false), ("Names 3.7.0", false), ("K-9", false) })
        Assert(ApkPresentation.IsFileName(name, identity) == isFile, name);
});
Test("bundle import: base and splits stored by SHA-256, catalog round-trip, run-app gets --split for each, tampering and updates checked", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "bundle library"));
    ProcessStartInfo? seen = null;
    using var library = new LibraryService(paths, starter: info => { seen = info; throw new IOException("stand-in: not started"); });
    library.SaveSettings(new(Bundle(paths.Root)));
    var app = await library.ImportAsync(BundleFile(".apkm", [("info.json", "{\"app_name\":\"Mirror App\"}"u8.ToArray()), .. TypicalBundle(rsa)]), EngineKind.AndroDos);
    Assert(app.DisplayName == "Mirror App" && app.IsBundle && app.Splits!.Length == 4 && app.SplitNames!.Length == 4);
    Assert(new[] { app.Sha256 }.Concat(app.Splits!).All(x => File.Exists(paths.Apk(x))), "stored parts missing");
    Assert(!Directory.EnumerateFileSystemEntries(paths.Staging).Any(), "staging not cleaned");
    using (var reopened = new LibraryService(paths))
    {
        var stored = reopened.Apps.Single();
        Assert(stored.Splits!.SequenceEqual(app.Splits!) && stored.SplitNames!.SequenceEqual(app.SplitNames!) && stored.Sha256 == app.Sha256);
    }
    var command = EngineCommands.App(library.Settings, app, paths.Apk(app.Sha256), paths.DataRoot, app.Splits!.Select(paths.Apk).ToList());
    Assert(command.Arguments[2] == paths.Apk(app.Sha256) &&
        command.Arguments.Skip(7).SequenceEqual(new[] { "--window", "auto" }.Concat(app.Splits!.SelectMany(x => new[] { "--split", paths.Apk(x) }))),
        string.Join(" | ", command.Arguments));
    try { await library.LaunchAsync(app); } catch (IOException) { }
    Assert(seen is not null && seen.ArgumentList.Count(x => x == "--split") == 4 && seen.ArgumentList.Contains(paths.Apk(app.Splits![0])));
    seen = null;
    var original = File.ReadAllBytes(paths.Apk(app.Splits![1]));
    File.WriteAllText(paths.Apk(app.Splits![1]), "changed");
    await Reject(async () => { await library.LaunchAsync(app); });
    Assert(seen is null, "the engine was started with a changed split");
    File.WriteAllBytes(paths.Apk(app.Splits![1]), original);
    // Updates: same package, same signer, version not lower.
    (string, byte[])[] Version(int version, TestApk.Key key) => [("base.apk", SignedPart(null, key, version: version)),
        ("split_config.x86_64.apk", SignedPart("config.x86_64", key, "x86_64", version: version))];
    await Reject(async () => { await library.ImportAsync(BundleFile(".apks", Version(4, rsa)), EngineKind.AndroDos); });
    await Reject(async () => { await library.ImportAsync(BundleFile(".apks", Version(6, TestApk.Rsa("Other"))), EngineKind.AndroDos); });
    var updated = await library.ImportAsync(BundleFile(".apks", Version(6, rsa)), EngineKind.AndroDos, "Updated");
    Assert(updated.Id == app.Id && updated.Identity.VersionCode == 6 && updated.SplitNames!.Single() == "config.x86_64" && library.Apps.Count == 1);
    // A single APK replaces the bundle record and has no splits.
    var single = await library.ImportAsync(Write(SignedPart(null, rsa, "x86_64", version: 7)), EngineKind.AndroDos);
    Assert(single.Id == app.Id && single.Splits is null && !single.IsBundle);
});
Test("catalogs written before bundles load with no splits", () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "old catalog"));
    File.WriteAllText(paths.CatalogFile, "[{\"Id\":\"" + Guid.NewGuid().ToString("N") + "\",\"Identity\":{\"Package\":\"lab.androdos.old\",\"VersionCode\":1," +
        "\"VersionName\":\"1\",\"Signers\":\"" + new string('a', 64) + "\",\"Scheme\":2,\"Abis\":\"\",\"MinSdk\":21,\"TargetSdk\":30,\"Internet\":false}," +
        "\"Engine\":2,\"Sha256\":\"" + new string('d', 64) + "\",\"DisplayName\":\"Old\",\"ImportedAt\":\"2026-12-01T00:00:00+00:00\"}]");
    using var library = new LibraryService(paths);
    var app = library.Apps.Single();
    Assert(app.Splits is null && app.SplitNames is null && !app.IsBundle && app.Identity.Package == "lab.androdos.old");
    Assert(!File.ReadAllText(paths.CatalogFile).Contains("IsBundle"));
    JsonFiles.Save(paths.CatalogFile, library.Apps.ToList());
    Assert(!File.ReadAllText(paths.CatalogFile).Contains("IsBundle"), "IsBundle was stored");
    return Task.CompletedTask;
});
Test("user mark: stored by name, round-trips, old catalogs load with none, updates clear it", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "marks"));
    var fake = new FakeVerifier(Facts());
    using var library = Library(paths, fake);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Notes");
    Assert(app.Mark is null && !File.ReadAllText(paths.CatalogFile).Contains("\"Mark\""), "a new app has a mark");
    var marked = await library.SetMarkAsync(app.Id, AppMark.Partial);
    Assert(marked.Mark == AppMark.Partial && marked.MarkedAt is not null);
    Assert(File.ReadAllText(paths.CatalogFile).Contains("\"Mark\": \"Partial\""), "the mark is not stored by name");
    using (var reopened = new LibraryService(paths)) Assert(reopened.Apps.Single().Mark == AppMark.Partial, "the mark did not round-trip");
    await library.SetMarkAsync(app.Id, AppMark.Works);
    Assert(library.Apps.Single().Mark == AppMark.Works);
    // The same version added again keeps the mark; an update clears it.
    var again = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    Assert(again.Id == app.Id && again.Mark == AppMark.Works, "reimporting the same version dropped the mark");
    fake.Verification = Facts(version: 2);
    var updated = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    Assert(updated.Id == app.Id && updated.Mark is null && updated.MarkedAt is null, "an update kept the old version's mark");
    await library.SetMarkAsync(app.Id, AppMark.Broken);
    await library.SetMarkAsync(app.Id, null);
    Assert(library.Apps.Single().Mark is null && !File.ReadAllText(paths.CatalogFile).Contains("\"Mark\""), "clearing left a mark");
    await Reject(async () => { await library.SetMarkAsync(Guid.NewGuid().ToString("N"), AppMark.Works); });
    // A catalog written before marks (no Mark field) loads with none; an unknown mark name is refused.
    var old = new AppPaths(Path.Combine(temporary, "marks-old"));
    var oldEntry = "{\"Id\":\"" + Guid.NewGuid().ToString("N") + "\",\"Identity\":{\"Package\":\"lab.androdos.old\",\"VersionCode\":1," +
        "\"VersionName\":\"1\",\"Signers\":\"" + new string('a', 64) + "\",\"Scheme\":2,\"Abis\":\"\",\"MinSdk\":21,\"TargetSdk\":30,\"Internet\":false}," +
        "\"Engine\":2,\"Sha256\":\"" + new string('d', 64) + "\",\"DisplayName\":\"Old\",\"ImportedAt\":\"2026-12-01T00:00:00+00:00\"";
    File.WriteAllText(old.CatalogFile, "[" + oldEntry + "}]");
    using (var oldLibrary = new LibraryService(old)) Assert(oldLibrary.Apps.Single().Mark is null);
    File.WriteAllText(old.CatalogFile, "[" + oldEntry + ",\"Mark\":\"Excellent\"}]");
    using (var bad = new LibraryService(old))
    {
        var refused = false;
        try { _ = bad.Apps; } catch (System.Text.Json.JsonException) { refused = true; }
        Assert(refused, "an unknown mark name was accepted");
    }
});
string CompatJson(params string[] entries) => "{\"schema\":\"androdos-compat/1\",\"updated\":\"2026-12-21\",\"entries\":[" + string.Join(",", entries) + "]}";
string Entry(string package = "lab.androdos.test", string version = "\"any\"", string signer = "", string status = "works",
    string source = "ci", string updated = "2026-12-21") =>
    "{\"package\":\"" + package + "\",\"versionCode\":" + version + ",\"signerSha256\":\"" + (signer == "" ? new string('a', 64) : signer) +
    "\",\"status\":\"" + status + "\",\"source\":\"" + source + "\",\"updated\":\"" + updated + "\"}";
Test("compatibility list: package and signer must match, the version when given; a version entry wins over any", () =>
{
    var list = CompatList.Parse(CompatJson(
        Entry(version: "{\"min\":3,\"max\":5}", status: "works"),
        Entry(version: "\"any\"", status: "partial", source: "reports"),
        Entry(package: "lab.androdos.other", status: "works")));
    Assert(list.Entries.Count == 3 && list.Updated == "2026-12-21");
    Assert(list.Match(Facts(version: 4))?.Status == CompatStatus.Works, "the version range entry did not win");
    Assert(list.Match(Facts(version: 3))?.Status == CompatStatus.Works && list.Match(Facts(version: 5))?.Status == CompatStatus.Works, "range bounds");
    var outside = list.Match(Facts(version: 6));
    Assert(outside?.Status == CompatStatus.Partial && outside.AnyVersion && outside.Source == CompatSource.Reports, "any-version fallback");
    Assert(list.Match(Facts(new string('b', 64), version: 4)) is null, "another signer matched");
    Assert(list.Match(Facts(new string('A', 64), version: 4))?.Status == CompatStatus.Works, "signer case should not matter");
    Assert(list.Match(Facts() with { Package = "lab.androdos.test2" }) is null, "a package prefix matched");
    var versionOnly = CompatList.Parse(CompatJson(Entry(version: "{\"min\":1,\"max\":1}")));
    Assert(versionOnly.Match(Facts(version: 2)) is null && versionOnly.Match(Facts(version: 1)) is not null, "version rule");
    // Several signers: sorted and joined as ApkIdentity spells them.
    var two = new string('a', 64) + "," + new string('b', 64);
    Assert(CompatList.Parse(CompatJson(Entry(signer: two))).Match(Facts(two)) is not null);
    // Same specificity: the most recently updated entry, then CI over reports.
    var dated = CompatList.Parse(CompatJson(Entry(status: "partial", updated: "2026-12-01"), Entry(status: "works", source: "reports", updated: "2026-12-20")));
    Assert(dated.Match(Facts())?.Status == CompatStatus.Works, "the newer entry did not win");
    var tie = CompatList.Parse(CompatJson(Entry(status: "partial", source: "reports"), Entry(status: "works", source: "ci")));
    Assert(tie.Match(Facts())?.Source == CompatSource.Ci, "CI did not win a tie");
    return Task.CompletedTask;
});
Test("compatibility list: unknown fields, bad values and other schemas are refused", async () =>
{
    foreach (var bad in new[]
    {
        "[]", "{}", "not json",
        CompatJson(Entry()).Replace("androdos-compat/1", "androdos-compat/2"),
        CompatJson(Entry()).Replace("\"updated\":\"2026-12-21\",\"entries\"", "\"updated\":\"2026-12-21\",\"extra\":1,\"entries\""),
        CompatJson(Entry().Replace("{\"package\"", "{\"note\":\"x\",\"package\"")),
        CompatJson(Entry(package: "not a package")), CompatJson(Entry(package: "single")),
        CompatJson(Entry(signer: new string('g', 64))), CompatJson(Entry(signer: new string('a', 63))),
        CompatJson(Entry(version: "\"all\"")), CompatJson(Entry(version: "{\"min\":5,\"max\":3}")),
        CompatJson(Entry(version: "{\"min\":-1,\"max\":3}")), CompatJson(Entry(version: "{\"min\":1}")),
        CompatJson(Entry(version: "{\"min\":1,\"max\":2,\"step\":1}")), CompatJson(Entry(version: "7")),
        CompatJson(Entry(status: "broken")), CompatJson(Entry(source: "owner")), CompatJson(Entry(updated: "21.12.2026")),
        CompatJson(Entry(updated: "2026-13-40")),
    })
        await Reject(() => { CompatList.Parse(bad); return Task.CompletedTask; });
    Assert(CompatList.Parse(CompatJson()).Entries.Count == 0);
});
Test("the user's mark wins over the list; the list fills in when there is no mark", () =>
{
    var list = CompatList.Parse(CompatJson(Entry(status: "works")));
    var app = new ManagedApp(Guid.NewGuid().ToString("N"), Facts(), EngineKind.AndroDos, new string('d', 64), "Notes", DateTimeOffset.UtcNow);
    var fromList = Compatibility.Resolve(app, list);
    Assert(fromList.Origin == CompatOrigin.List && fromList.Mark == AppMark.Works && fromList.Entry is not null);
    var mine = Compatibility.Resolve(app with { Mark = AppMark.Broken }, list);
    Assert(mine.Origin == CompatOrigin.User && mine.Mark == AppMark.Broken && mine.Entry is null, "the list overrode the user's mark");
    Assert(Compatibility.Resolve(app with { Mark = AppMark.Partial }, null).Mark == AppMark.Partial);
    var none = Compatibility.Resolve(app with { Identity = Facts(new string('b', 64)) }, list);
    Assert(none.Origin == CompatOrigin.None && none.Mark is null, "a list entry for another signer was used");
    Assert(Compatibility.Resolve(app, null).Origin == CompatOrigin.None);
    var partial = Compatibility.Resolve(app, CompatList.Parse(CompatJson(Entry(status: "partial"))));
    Assert(partial.Mark == AppMark.Partial && partial.Origin == CompatOrigin.List);
    return Task.CompletedTask;
});
Test("compatibility cache: at most one download a day, failures and bad lists keep the cache", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "compat-cache"));
    var cache = new CompatCache(paths);
    var start = new DateTimeOffset(2026, 12, 21, 8, 0, 0, TimeSpan.Zero);
    var calls = 0;
    Func<CancellationToken, Task<string>> Serve(string text) => _ => { calls++; return Task.FromResult(text); };
    Func<CancellationToken, Task<string>> Fail = _ => { calls++; throw new System.Net.Http.HttpRequestException("offline"); };
    Assert(cache.Load() is null && cache.Due(start));
    // A failure before any list: nothing cached, and no second try the same day.
    Assert(!await cache.RefreshAsync(Fail, start) && calls == 1 && cache.Load() is null);
    Assert(!await cache.RefreshAsync(Serve(CompatJson(Entry())), start.AddHours(23)) && calls == 1, "tried twice in a day");
    Assert(await cache.RefreshAsync(Serve(CompatJson(Entry())), start.AddDays(1)) && calls == 2);
    Assert(cache.Load()?.Entries.Count == 1 && cache.Current.LastSuccessUtc == start.AddDays(1));
    // A day later: the network fails, the cache stays.
    Assert(!await cache.RefreshAsync(Fail, start.AddDays(2)) && calls == 3 && cache.Load()?.Entries.Count == 1, "a failure removed the cache");
    Assert(cache.Current.LastSuccessUtc == start.AddDays(1) && cache.Current.LastAttemptUtc == start.AddDays(2));
    // A list that does not check out is not stored.
    Assert(!await cache.RefreshAsync(Serve("{\"schema\":\"other\"}"), start.AddDays(3)) && cache.Load()?.Entries.Count == 1, "a bad list replaced the cache");
    Assert(!await cache.RefreshAsync(Serve(CompatJson(Entry(), Entry(package: "lab.androdos.two"))), start.AddDays(3).AddHours(1)) && calls == 4);
    Assert(await cache.RefreshAsync(Serve(CompatJson(Entry(), Entry(package: "lab.androdos.two"))), start.AddDays(4)) && cache.Load()?.Entries.Count == 2);
    // A clock set back is not "a day later" forever: it allows a download.
    Assert(cache.Due(start.AddDays(1)), "a clock set back blocked downloads");
    // A damaged cache file is treated as no list; Clear removes the list and its state.
    File.WriteAllText(cache.ListFile, "{");
    Assert(cache.Load() is null);
    cache.Clear();
    Assert(!File.Exists(cache.ListFile) && !File.Exists(cache.StateFile) && cache.Due(start.AddDays(4)));
});
Test("report of a mark: exactly the listed fields, no identifiers", async () =>
{
    var identity = Facts(new string('A', 64), version: 42) with { VersionName = "4.2\n-beta" };
    var app = new ManagedApp(Guid.NewGuid().ToString("N"), identity, EngineKind.AndroDos, new string('d', 64), "My\tNotes", DateTimeOffset.UtcNow);
    var report = WorksReport.Create(app, AppMark.Works, "Windows 10.0.26100", "0.2.0", "0.2.0.3");
    Assert(string.Join(",", report.Fields().Select(x => x.Key)) ==
        "appLabel,appPackage,versionCode,versionName,signerSha256,mark,windows,managerVersion,engineVersion", "unexpected fields");
    Assert(report.AppLabel == "MyNotes" && report.VersionName == "4.2-beta" && report.VersionCode == "42" && report.SignerSha256 == new string('a', 64) && report.Mark == "works");
    var json = report.ToJson();
    var noUser = Environment.UserName.Length < 3 || !json.Contains(Environment.UserName, StringComparison.OrdinalIgnoreCase);
    var noMachine = Environment.MachineName.Length < 3 || !json.Contains(Environment.MachineName, StringComparison.OrdinalIgnoreCase);
    Assert(!json.Contains(app.Id) && !json.Contains(app.Sha256) && noUser && noMachine, "an identifier is in the report");
    using (var parsed = System.Text.Json.JsonDocument.Parse(json)) Assert(parsed.RootElement.EnumerateObject().Count() == 9);
    Assert(WorksReport.Create(app, AppMark.Partial, "w", "m", "e").Mark == "partial");
    Assert(WorksReport.Create(app with { DisplayName = new string('x', 500) }, AppMark.Works, "w", "m", "e").AppLabel.Length == 120);
    // An app that does not work: with the code of its last failure, and nothing else of the log.
    var broken = WorksReport.Create(app, AppMark.Broken, "w", "m", "e", "NATIVE-C0000005 libgame.so\nשם `x`|@y");
    Assert(broken.Mark == "broken" && broken.Fields()[^1] is { Key: "failure", Value: "NATIVE-C0000005 libgame.so xy" }, broken.ToJson());
    Assert(WorksReport.Create(app, AppMark.Broken, "w", "m", "e").Fields().Count == 9 && WorksReport.Create(app, AppMark.Works, "w", "m", "e", "START").Fields().Count == 9);
    Assert(WorksReport.WindowsBuild().StartsWith("Windows "));
});
Test("marks are sent once each, the last one only, and wait for a connection", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "marks"));
    var marks = new MarkReports(paths);
    var start = DateTimeOffset.UtcNow.AddHours(-1);
    ManagedApp App(string id, AppMark? mark, int minutes, long version = 1) => new(id, Facts(new string('A', 64), version: version), EngineKind.AndroDos,
        new string('d', 64), id, start, Mark: mark, MarkedAt: mark is null ? null : start.AddMinutes(minutes));
    IReadOnlyList<ManagedApp> library = [App("one", AppMark.Works, 2), App("two", AppMark.Broken, 1), App("none", null, 0), App("old", AppMark.Works, -5)];
    var bodies = new List<string>(); var answer = MarkPost.Failed; var allowed = true;
    Task<MarkPass> Send() => marks.SendAsync(() => library, () => allowed, x => WorksReport.Create(x, x.Mark!.Value, "w", "m", "e"),
        (json, _) => { bodies.Add(json); return Task.FromResult(answer); });
    // No connection: one try, everything waits. A mark from before the app's update is about another version and never goes.
    var pass = await Send();
    Assert(pass is { Sent.Count: 0, Waiting: 2, TooMany: false } && bodies.Count == 1, "without a connection");
    answer = MarkPost.TooMany;
    Assert(await Send() is { Waiting: 2, TooMany: true });
    // Not allowed: nothing leaves.
    allowed = false; answer = MarkPost.Sent; bodies.Clear();
    Assert((await Send()).Sent.Count == 0 && bodies.Count == 0, "sent without permission");
    allowed = true;
    pass = await Send();
    Assert(string.Join(",", pass.Sent.Select(x => x.Id)) == "two,one" && pass.Waiting == 0 && bodies.Count == 2 && bodies[0].Contains("\"broken\""), "the marks that waited");
    Assert(marks.IsSent(library[0]) && !marks.IsSent(library[3]) && !marks.IsSent(library[2]));
    // Nothing twice: also after a restart, and when the same mark is chosen again.
    library = [App("one", AppMark.Works, 10), .. library.Skip(1)];
    marks = new MarkReports(paths);
    Assert((await Send()).Sent.Count == 0 && bodies.Count == 2, "a mark was sent twice");
    // A changed mark goes; a new version of the app that is marked again goes.
    library = [App("one", AppMark.Partial, 11), App("two", AppMark.Broken, 12, version: 2), .. library.Skip(2)];
    Assert((await Send()).Sent.Count == 2 && bodies.Count == 4, "a changed mark");
    // One that the relay refuses does not hold the others.
    library = [App("bad", AppMark.Works, 1), App("good", AppMark.Works, 2)]; bodies.Clear();
    pass = await marks.SendAsync(() => library, () => true, x => WorksReport.Create(x, x.Mark!.Value, "w", "m", "e"),
        (json, _) => Task.FromResult(json.Contains("\"bad\"") ? MarkPost.Refused : MarkPost.Sent));
    Assert(pass.Sent.Single().Id == "good" && pass.Waiting == 1, "a refused mark");
    // Removed apps are forgotten, and a damaged file is no reason to fail.
    Assert(!File.ReadAllText(marks.SentFile).Contains("\"one\""), "a removed app is still remembered");
    File.WriteAllText(marks.SentFile, "{");
    Assert(marks.Pending(library).Count == 2);
});
Test("the last failure of an app: only its code, from the version that is installed", () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "last-failure"));
    var installed = new DateTimeOffset(2026, 12, 20, 0, 0, 0, TimeSpan.Zero);
    var app = new ManagedApp("abc", Facts(new string('A', 64)), EngineKind.AndroDos, new string('d', 64), "x", installed);
    void Launch(string day, int exit, string log)
    {
        var name = Path.Combine(paths.Logs, day + "-100000-000-launch-abc");
        File.WriteAllText(name + ".stderr.txt", log);
        JsonFiles.Save(name + ".exit.json", new ProblemReport.LaunchExit(exit, installed));
    }
    Assert(MarkReports.LastFailure(paths, app) == "");
    Launch("20261219", 1, "ANDRODOS_BIONIC_CALLER libold.so+0x1\nAppContainer child exit 3221225477\n");
    Assert(MarkReports.LastFailure(paths, app) == "", "a failure of an earlier version");
    Launch("20261221", 1, "C:\\Users\\someone\\secret\nANDRODOS_BIONIC_CALLER libgame.so+0x1\nAppContainer child exit 3221225477\n");
    Launch("20261222", 0, LaunchOutcomes.FirstFrameLine + "\n");
    Assert(MarkReports.LastFailure(paths, app) == "NATIVE-C0000005 libgame.so", MarkReports.LastFailure(paths, app));
    Launch("20261223", 0, "started\n");
    Assert(MarkReports.LastFailure(paths, app) == "NO-WINDOW");
    return Task.CompletedTask;
});
Test("launch outcome: crash by exit code, no window without the first-frame line", () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "outcome"));
    File.WriteAllText(Path.Combine(paths.Logs, "a.stderr.txt"), "ANDRODOS_CLOCKS x\nANDRODOS_FIRST_FRAME uptime_ms=812\n");
    File.WriteAllText(Path.Combine(paths.Logs, "b.stderr.txt"), "ANDRODOS_APP_PROFILE=created\n");
    File.WriteAllText(Path.Combine(paths.Logs, "c.stderr.txt"), "");
    Assert(LaunchOutcomes.Read(paths, "a", 0) == LaunchOutcome.Ran);
    Assert(LaunchOutcomes.Read(paths, "a", 3) == LaunchOutcome.Crashed);
    File.WriteAllText(Path.Combine(paths.Logs, "again.stderr.txt"), LaunchOutcomes.OpenedRunningLine + "\n");
    Assert(LaunchOutcomes.Read(paths, "again", 0) == LaunchOutcome.Ran);
    Assert(LaunchOutcomes.Read(paths, "b", 0) == LaunchOutcome.NoWindow);
    // An app that found no Google services and closed itself after one frame; one that a user went on using; one that only crashed.
    LaunchOutcome Google(string stats, int exit = 0, string missing = "W GooglePlayServicesUtil: com.example requires the Google Play Store, but it is missing.\n")
    {
        File.WriteAllText(Path.Combine(paths.Logs, "google.stderr.txt"), missing + LaunchOutcomes.FirstFrameLine + " uptime_ms=1\n" + stats + "\n");
        return LaunchOutcomes.Read(paths, "google", exit);
    }
    const string One = "ANDRODOS_FRAME_STATS software=0 hwui=1 renderer=hwui presenter=egl software_ms=none hwui_ms=avg=6.17,n=1 producer=0";
    Assert(Google(One) == LaunchOutcome.NeedsGoogle && Google(One.Replace("hwui=1 ", "hwui=240 ")) == LaunchOutcome.Ran && Google(One.Replace("producer=0", "producer=90")) == LaunchOutcome.Ran);
    Assert(Google(One, missing: "") == LaunchOutcome.Ran && Google("") == LaunchOutcome.Ran && Google(One, exit: 1) == LaunchOutcome.Crashed);
    Assert(LaunchOutcomes.Read(paths, "c", 0) == LaunchOutcome.Unknown && LaunchOutcomes.Read(paths, "missing", 0) == LaunchOutcome.Unknown);
    return Task.CompletedTask;
});
Test("crash summary: the exception and its cause, or the engine's crash line", () =>
{
    Assert(CrashSummary.Find("ANDRODOS_FIRST_FRAME uptime_ms=1\nI/App: java.io.IOException: handled\n") is null);
    Assert(CrashSummary.Find("E/AndroidRuntime: FATAL EXCEPTION: main\r\nE/AndroidRuntime: Process: a.b, PID: 1\r\n"
        + "E/AndroidRuntime: java.lang.RuntimeException: Unable to start\r\nE/AndroidRuntime: \tat a.b.C.d(C.java:1)\r\n"
        + "E/AndroidRuntime: Caused by: java.lang.UnsatisfiedLinkError: No implementation found for int a.b.c()\r\n")
        == "java.lang.RuntimeException: Unable to start\nCaused by: java.lang.UnsatisfiedLinkError: No implementation found for int a.b.c()");
    Assert(CrashSummary.Find("x\n12:ANDRODOS_ENGINE_CRASH pc=1 module=a.dll\ny") == "ANDRODOS_ENGINE_CRASH pc=1 module=a.dll");
    Assert(CrashSummary.Find("ANDRODOS_APP_NATIVE_CRASH signal 11 (SIGSEGV), code 1, fault addr 0x0, arm64, thread \"main\" tid 4\nANDRODOS_APP_NATIVE_CRASH   #00 pc libx.so+0x10")
        == "ANDRODOS_APP_NATIVE_CRASH signal 11 (SIGSEGV), code 1, fault addr 0x0, arm64, thread \"main\" tid 4");
    Assert(CrashSummary.Find("FATAL EXCEPTION: main\njava.lang.Error: " + new string('x', 900))!.Length == 301);
    return Task.CompletedTask;
});
Test("launch failure: every kind of failure is told apart, not only the engine's exit code 1", () =>
{
    static string Java(string exception, string? cause = null) => "E/AndroidRuntime: FATAL EXCEPTION: main\nE/AndroidRuntime: " + exception
        + (cause is null ? "" : "\nE/AndroidRuntime: Caused by: " + cause) + "\nAppContainer child exit 3: \n";
    void Is(string text, FailureKind kind, string code, string? component = null)
    {
        var found = LaunchFailure.Find(text, 1);
        Assert(found == new LaunchFailure(kind, code, component) && found.Text.Length > 10, found.ToString());
    }
    Is("ANDRODOS_ACTIVITY_FAILURE_LINE=122\nFATAL EXCEPTION: main\njava.lang.IllegalStateException: APK has no launcher Activity\n\tat com.androdos.host.HostActivityLauncher.prepare(HostActivityLauncher.java:314)\n", FailureKind.NoScreen, "NO-SCREEN");
    Is(Java("java.lang.IllegalStateException: x"), FailureKind.AppError, "JAVA-IllegalStateException");
    Is(Java("java.lang.RuntimeException: x", "java.lang.UnsatisfiedLinkError: No implementation found for int a.b.c()"), FailureKind.MissingFeature, "MISSING-UnsatisfiedLinkError");
    Is(Java("java.lang.NullPointerException: Attempt to invoke interface method 'boolean android.media.IMediaRouterService.isPlaybackActive(x)' on a null object reference"),
        FailureKind.MissingFeature, "MISSING-NullPointerException");
    Is(Java("java.lang.OutOfMemoryError: Failed to allocate"), FailureKind.Memory, "MEMORY");
    Is(Java("java.io.IOException: write failed: ENOSPC (No space left on device)"), FailureKind.Storage, "STORAGE");
    // The engine's own line, without Android's (engines before 0.2.0.10): the same exception and cause.
    Is("ANDRODOS_ACTIVITY_FAILURE_LINE=146\njava.lang.UnsatisfiedLinkError: No implementation found for void a.b.c()\n\tat a.b.c(Native Method)\nAppContainer child exit 3: \n",
        FailureKind.MissingFeature, "MISSING-UnsatisfiedLinkError");
    Is("FATAL EXCEPTION: pool-1\njava.lang.IllegalStateException: other thread\nANDRODOS_ACTIVITY_FAILURE_LINE=146\nFATAL EXCEPTION: main\njava.lang.SecurityException: x\nAppContainer child exit 3: \n",
        FailureKind.AppError, "JAVA-SecurityException");
    Is("ANDRODOS_FIRST_FRAME uptime_ms=1\nANDRODOS_APP_SYSTEM_EXIT status=1\nAppContainer child exit 1: ", FailureKind.ClosedItself, "SELF-EXIT-1");
    Is("FATAL EXCEPTION: pool-1\njava.lang.IllegalStateException: x\nANDRODOS_APP_SYSTEM_EXIT status=1\nAppContainer child exit 1: ", FailureKind.AppError, "JAVA-IllegalStateException");
    Is("ANDRODOS_BIONIC_CALLER libnesec.so+0x1234\nAppContainer child exit 134: ", FailureKind.NativeAbort, "ABORT", "libnesec.so");
    Is("ANDRODOS_ENGINE_CRASH pc=1 module=? library=libgame.so\nAppContainer child exit 3221225477: ", FailureKind.NativeCrash, "NATIVE-C0000005", "libgame.so");
    Is("AppContainer child exit 139: ", FailureKind.NativeCrash, "SIGNAL-11");
    Is("Cannot open the runtime", FailureKind.NotStarted, "START");
    Is("ANDRODOS_APP_RUN=waiting for the previous run\nThe app is still running\n", FailureKind.StillRunning, "RUNNING");
    Is("ANDRODOS_FIRST_FRAME uptime_ms=1\nAppContainer child exit 9: ", FailureKind.Unknown, "EXIT-9");
    return Task.CompletedTask;
});
Test("a problem report's form names its fields in quotes, as the report service reads them", async () =>
{
    using var form = ReportForm.Create("{\"appName\":\"שלום\"}", [0x50, 0x4b, 3, 4]);
    var text = await form.ReadAsStringAsync();
    Assert(text.Contains("form-data; name=\"meta\"\r\n") && text.Contains("form-data; name=\"report\"; filename=\"report.zip\"\r\n") && !text.Contains("name=meta"), text);
});
Test("log digest: no per-frame lines, repeats counted, the crash is kept in a small result", () =>
{
    var frames = string.Concat(Enumerable.Range(0, 60000).Select(i => $"ANDRODOS_SURFACE_FRAME n={i}\n12-22 17:58:28.028   344   348 W Some: slow {i} ms\n12-22 17:58:28.028   344   348 I Work: step{(char)('a' + i % 26)} done {i}\n"));
    var stack = string.Concat(Enumerable.Range(0, 30).Select(i => $"E AndroidRuntime: \tat a.b.c(SourceFile:{i})\n"));
    var digest = LogDigest.Reduce("ANDRODOS_FIRST_FRAME uptime_ms=1\n" + frames + "E AndroidRuntime: FATAL EXCEPTION: main\n" + stack + frames + "the end\n", 65536);
    Assert(digest.Length < 70000, digest.Length.ToString());
    Assert(digest.StartsWith("ANDRODOS_FIRST_FRAME") && digest.EndsWith("the end\n") && !digest.Contains("SURFACE_FRAME") && digest.Contains("lines omitted]"));
    Assert(digest.Contains("FATAL EXCEPTION") && Enumerable.Range(0, 30).All(i => digest.Contains($"SourceFile:{i})")));
    Assert(LogDigest.Reduce("a 1\na 2\na 3\nb\n", 1000) == "a 1\n[AndroDos: 2 more lines like this]\nb\n" && LogDigest.Reduce("", 10) == "");
    return Task.CompletedTask;
});
Test("app window: known from the run's log once it drew, and nothing when the run ends without one", async () =>
{
    var file = Path.Combine(temporary, "window.stderr.txt");
    var window = new AppWindow();
    using (var log = new RunLog(file, lines: window.Read))
    {
        await log.WriteAsync("I App: ANDRODOS_WINDOW_IDENTITY window=0000000000000001 title=x\nANDRODOS_WINDOW_IDENTITY window=00000000000A".AsMemory());
        Assert(!window.Ready.IsCompleted);
        await log.WriteAsync("0B2C title=Lightning icon_big=48\nANDRODOS_FIRST_FR".AsMemory());
        Assert(!window.Ready.IsCompleted);
        await log.WriteAsync("AME uptime_ms=1\nANDRODOS_WINDOW_IDENTITY window=0000000000000002 title=y\n".AsMemory());
    }
    Assert(await window.Ready.WaitAsync(TimeSpan.FromSeconds(5)) is 0xA0B2C or 2);
    Assert(!window.Closed.IsCompleted);
    window.Read("I App: ANDRODOS_ACTIVITY_STAGE=App-ran-and-closed\nANDRODOS_ACTIVITY_STAGE=App-ran\n");
    Assert(!window.Closed.IsCompleted);
    window.Read("x\nANDRODOS_ACTIVITY_STAGE=App-ran-and-closed\r\n");
    Assert(window.Closed.IsCompleted);
    var none = new AppWindow();
    none.Read("ANDRODOS_WINDOW_IDENTITY window=00000000000A0B2C title=x\n");
    none.Ended();
    Assert(await none.Ready == 0 && !await AppWindow.BringForwardAsync(0, true));
});
Test("app cache: cleared as on a phone, and nothing else", () =>
{
    var clean = new AppPaths(Path.Combine(temporary, "cache-root"));
    var app = new ManagedApp(Guid.NewGuid().ToString("N"), Facts(), EngineKind.AndroDos, new string('d', 64), "Cache", DateTimeOffset.UtcNow);
    string Write(string name, int bytes) { var file = Path.Combine(clean.Data(app), "first", name); Directory.CreateDirectory(Path.GetDirectoryName(file)!); File.WriteAllBytes(file, new byte[bytes]); return file; }
    Assert(AppFiles.ClearCache(clean, app) == (0, true));
    var gone = new[] { Write($"user/0/{app.Id}/cache/a/b.bin", 100), Write($"user/0/{app.Id}/code_cache/c.dex", 20), Write("media/0/Android/data/org.example/cache/p.png", 3) };
    var kept = new[] { Write($"user/0/{app.Id}/files/cache/d", 5), Write($"user/0/{app.Id}/shared_prefs/s.xml", 5), Write("media/0/Android/data/org.example/files/f", 5), Write("media/0/Download/cache/g", 5) };
    File.SetAttributes(gone[0], FileAttributes.ReadOnly);
    var elsewhere = Path.Combine(temporary, "cache-elsewhere");
    Directory.CreateDirectory(elsewhere);
    File.WriteAllText(Path.Combine(elsewhere, "mine.txt"), "x");
    Directory.CreateDirectory(Path.Combine(clean.Data(app), "first", "user", "0", "linked"));
    var links = true;
    try { Directory.CreateSymbolicLink(Path.Combine(clean.Data(app), "first", "user", "0", "linked", "cache"), elsewhere); }
    catch (Exception e) when (e is IOException or UnauthorizedAccessException) { links = false; }  // Windows without developer mode
    Assert(AppFiles.ClearCache(clean, app) == (123, true));
    Assert(!gone.Any(File.Exists) && kept.All(File.Exists) && File.Exists(Path.Combine(elsewhere, "mine.txt")) && Directory.Exists(Path.Combine(clean.Data(app), "first", "user", "0", app.Id, "cache")), "links " + links);
    return Task.CompletedTask;
});
Test("run log: a long run keeps its start and its end, where the crash is", async () =>
{
    var file = Path.Combine(temporary, "long.stderr.txt");
    using (var log = new RunLog(file, 200_000))
    {
        await log.WriteAsync("ANDRODOS_FIRST_FRAME uptime_ms=1\n".AsMemory());
        for (var i = 0; i < 100_000; i++) await log.WriteAsync($"line {i} שורה\n".AsMemory());
        await log.WriteAsync("FATAL EXCEPTION: main\n".AsMemory());
    }
    var text = File.ReadAllText(file);
    Assert(new FileInfo(file).Length <= 200_100 && text.StartsWith("ANDRODOS_FIRST_FRAME") && text.EndsWith("line 99999 שורה\nFATAL EXCEPTION: main\n") && text.Contains("omitted]"));
});
Test("logs: personal details are covered as they are written, a fault stays readable", async () =>
{
    foreach (var (line, want) in new (string, string)[]
    {
        ("12-24 00:01:02.003  5880  2088 I App: user dana.levi+shop@example.co.il signed in", "12-24 00:01:02.003  5880  2088 I App: user <email> signed in"),
        ("D Http: GET https://dana:pw@bank.example/api/v2/accounts?id=123456789&token=abc done", "D Http: GET https://bank.example/api/v2/accounts?<hidden> done"),
        ("I Http: Authorization: Bearer abcdef0123456789", "I Http: Authorization: Bearer <hidden>"),
        ("I Http: Set-Cookie: SID=abc; Path=/", "I Http: Set-Cookie: <hidden>"),
        ("I Auth: {\"access_token\":\"a b\",\"n\":5}", "I Auth: {\"access_token\":<hidden>,\"n\":5}"),
        ("I Auth: password=hunter2, retry=1", "I Auth: password=<hidden>, retry=1"),
        ("I Auth: jwt eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0In0.c2lnbmF0dXJl end", "I Auth: jwt <hidden> end"),
        ("I Pay: card 4580 4580 4580 4581 ok", "I Pay: card 4580 4580 4580 4581 ok"),  // no card number: its last digit is wrong
        ("I Pay: card 4111-1111-1111-1111 ok", "I Pay: card <number> ok"),
        ("I Sms: code sent to 052-1234567", "I Sms: code sent to <phone>"),
        ("I Sms: code sent to +972 52 123 4567.", "I Sms: code sent to <phone>."),
        ("I Auth: national_id=123456782", "I Auth: national_id=<hidden>"),
        ("I Map: lat=32.0853, lon=34.7818", "I Map: lat=<hidden>, lon=<hidden>"),
        // What a fault is found with stays as it is.
        ("ANDRODOS_ENGINE_CRASH pc=000001524474f230 library=libgoogle3.so+0x33bf230", "ANDRODOS_ENGINE_CRASH pc=000001524474f230 library=libgoogle3.so+0x33bf230"),
        ("12-24 00:02:22.876  5880  2088 E AndroidRuntime: \tat android.media.AudioManager.getAudioDevicesForAttributes(AudioManager.java:6639)", "12-24 00:02:22.876  5880  2088 E AndroidRuntime: \tat android.media.AudioManager.getAudioDevicesForAttributes(AudioManager.java:6639)"),
        ("W PackageParser: Problem in package /data/app/1c2ec3049f6546bea92c62bcbbd1ade2/base.apk:", "W PackageParser: Problem in package /data/app/1c2ec3049f6546bea92c62bcbbd1ade2/base.apk:"),
        ("I App: took 1766527342876 ms, object android.os.BinderProxy@1a2b3c, version 1561322594", "I App: took 1766527342876 ms, object android.os.BinderProxy@1a2b3c, version 1561322594"),
        ("E App: java.net.UnknownHostException: https://example.com/feed.xml", "E App: java.net.UnknownHostException: https://example.com/feed.xml"),
    }) Assert(LogPrivacy.Mask(line) == want, LogPrivacy.Mask(line));
    var file = Path.Combine(temporary, "private.stderr.txt");
    using (var log = new RunLog(file))
    {
        // A line comes in pieces, and the last one may have no end.
        foreach (var part in new[] { "I App: mail dana@exa", "mple.com\r\nI App: pass", "word=x\nlast 052-", "1234567" }) await log.WriteAsync(part.AsMemory());
        Assert(new FileInfo(file).Length > 0);
    }
    Assert(File.ReadAllText(file) == "I App: mail <email>\r\nI App: password=<hidden>\nlast <phone>", File.ReadAllText(file));
    var long_ = new string('a', 200_000) + "@";  // no pattern takes long on a line without an end
    var watch = System.Diagnostics.Stopwatch.StartNew();
    LogPrivacy.Mask(long_);
    Assert(watch.ElapsedMilliseconds < 5000, watch.ElapsedMilliseconds.ToString());
});
Test("logs: gone after two weeks and with their app, other files in the folder stay", () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "old-logs"));
    Directory.CreateDirectory(paths.Logs);
    string removed = Guid.NewGuid().ToString("N"), kept = Guid.NewGuid().ToString("N");
    void Write(string name, int days) { var f = Path.Combine(paths.Logs, name); File.WriteAllText(f, "x"); File.SetLastWriteTimeUtc(f, DateTime.UtcNow.AddDays(-days)); }
    foreach (var suffix in new[] { ".stdout.txt", ".stderr.txt", ".exit.json" }) { Write("20261201-101010-001-launch-" + kept + suffix, 20); Write("20261220-101010-001-launch-" + kept + suffix, 2); Write("20261221-101010-001-launch-" + removed + suffix, 1); }
    Write("20261221-101010-001-install-" + removed + ".json", 1);
    Write("my notes.txt", 100);
    Assert(LogPrivacy.DeleteOld(paths, DateTimeOffset.UtcNow) == 3 && LogPrivacy.DeleteOf(paths, removed) == 4 && LogPrivacy.DeleteOf(paths, "..") == 0);
    Assert(Directory.GetFiles(paths.Logs).Length == 4 && File.Exists(Path.Combine(paths.Logs, "my notes.txt")));
    return Task.CompletedTask;
});
Test("app files: copies go to the app's Download folder, nothing is replaced, a linked folder is refused", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "app-files"));
    var app = new ManagedApp(Guid.NewGuid().ToString("N"), Facts(), EngineKind.AndroDos, new string('b', 64), "VLC", DateTimeOffset.UtcNow);
    var file = Path.Combine(temporary, "סרט שלי.mp4");
    File.WriteAllText(file, "one");
    var first = AppFiles.CopyIn(paths, app, [file]).Single();
    File.WriteAllText(file, "two");
    var second = AppFiles.CopyIn(paths, app, [file]).Single();
    Assert(first == Path.Combine(paths.Data(app), "first", "media", "0", "Download", "סרט שלי.mp4") && File.ReadAllText(first) == "one");
    Assert(Path.GetFileName(second) == "סרט שלי (1).mp4" && File.ReadAllText(second) == "two");
    if (!OperatingSystem.IsWindows())  // a link needs no special right there
    {
        var folder = Path.GetDirectoryName(first)!;
        Directory.Delete(folder, true);
        Directory.CreateSymbolicLink(folder, temporary);
        try { AppFiles.CopyIn(paths, app, [file]); throw new Exception("a linked folder was accepted"); } catch (IOException) { }
    }
    await Task.CompletedTask;
});
Test("engine version for reports: installer version, bundle, or not configured", () =>
{
    Assert(EngineBundle.VersionOf("") == "not configured" && EngineBundle.VersionOf(Bundle(temporary)) == "bundle");
    var root = Path.Combine(temporary, "installed-engine-version");
    Directory.CreateDirectory(Path.Combine(root, "engine"));
    Directory.CreateDirectory(Path.Combine(root, "runtime"));
    Directory.CreateDirectory(Path.Combine(root, "framework"));
    File.WriteAllText(Path.Combine(root, "engine", "AndroDos.Engine.exe"), "engine");
    File.WriteAllText(Path.Combine(root, "framework", "framework-1.jar"), "jar");
    File.WriteAllText(Path.Combine(root, "install-manifest.json"),
        "{\"product\":\"AndroDos Engine\",\"version\":\"0.2.0.3\",\"files\":[{\"file\":\"framework/framework-1.jar\",\"sha256\":\"" + new string('d', 64) + "\"}]}");
    Assert(EngineBundle.VersionOf(root) == "0.2.0.3", EngineBundle.VersionOf(root));
    return Task.CompletedTask;
});
Test("a picture in the webcam's place: written as the engine reads it, replaced whole, taken away", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "camera-picture"));
    using var library = Library(paths, new FakeVerifier(Facts()), _ => null);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    Assert(!CameraPicture.IsSet(paths, app) && CameraPicture.Read(paths, app) is null);
    byte[] pixels = [1, 2, 3, 255, 4, 5, 6, 255];
    CameraPicture.Set(paths, app, 1, 2, pixels);
    Assert(Convert.ToHexString(File.ReadAllBytes(paths.CameraPicture(app))) == "41444350" + "01000000" + "02000000" + "010203FF040506FF");
    Assert(CameraPicture.Read(paths, app) is (1, 2, var kept) && kept.SequenceEqual(pixels));
    CameraPicture.Set(paths, app, 2, 1, pixels);
    Assert(CameraPicture.Read(paths, app) is (2, 1, _) && Directory.GetFiles(paths.Data(app), "camera-*").Length == 1);
    foreach (var (width, height) in new[] { (0, 1), (1921, 1), (1, 1), (-2, -1) })
        try { CameraPicture.Set(paths, app, width, height, pixels); throw new Exception(width + " x " + height + " accepted"); } catch (ArgumentException) { }
    File.WriteAllBytes(paths.CameraPicture(app), [65, 68, 67, 80, 1, 0, 0, 0, 9, 0, 0, 0, 1, 1, 1, 1]);
    Assert(CameraPicture.IsSet(paths, app) && CameraPicture.Read(paths, app) is null, "a file that is not as written");
    CameraPicture.Clear(paths, app);
    CameraPicture.Clear(paths, app);
    Assert(!CameraPicture.IsSet(paths, app));
});
Test("microphone, location, camera, Bluetooth: asked by default, kept in the engine's file, only the devices the manifest requests", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "devices"));
    using var library = Library(paths, new FakeVerifier(Facts()), _ => null);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Chat\u202e");
    var file = paths.DeviceAccess(app);
    Assert(file == Path.Combine(paths.DataRoot, app.Id, "device-access.txt"));
    string Shown() => string.Join(' ', DeviceAccess.Read(paths, app).OrderBy(x => x.Key).Select(x => x.Value));
    Assert(!File.Exists(file) && Shown() == "Unasked Unasked Unasked Unasked");
    DeviceAccess.Set(paths, app, AppDevice.Camera, DeviceDecision.Denied);
    DeviceAccess.Set(paths, app, AppDevice.Microphone, DeviceDecision.Allowed);
    Assert(File.ReadAllText(file) == "microphone=allowed\ncamera=denied\n" && Shown() == "Allowed Unasked Denied Unasked");
    DeviceAccess.Set(paths, app, AppDevice.Microphone, DeviceDecision.Unasked);
    DeviceAccess.Set(paths, app, AppDevice.Location, DeviceDecision.Allowed);
    Assert(File.ReadAllText(file) == "location=allowed\ncamera=denied\n" && Shown() == "Unasked Allowed Denied Unasked");
    DeviceAccess.Set(paths, app, AppDevice.Bluetooth, DeviceDecision.Allowed);
    Assert(File.ReadAllText(file) == "location=allowed\ncamera=denied\nbluetooth=allowed\n" && Shown() == "Unasked Allowed Denied Allowed");
    // A file that is not as written decides nothing, as in the engine; the next decision replaces it.
    foreach (var broken in new[] { "microphone=allowed", "microphone=allowed\r\n", "microphone=yes\n", "\n", "camera=denied\ncamera=allowed\n",
                                   "microphone=allowed\nfiles=allowed\n", "location=allowed=x\n", new string('x', 300) + "\n" })
    {
        File.WriteAllText(file, broken);
        Assert(Shown() == "Unasked Unasked Unasked Unasked", broken);
    }
    DeviceAccess.Set(paths, app, AppDevice.Camera, DeviceDecision.Allowed);
    Assert(File.ReadAllText(file) == "camera=allowed\n");
    // Another process has the file open for a moment (the engine writing an answer): waited for.
    var held = new FileStream(file, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
    var release = Task.Run(async () => { await Task.Delay(100); held.Dispose(); });
    Assert(Shown() == "Unasked Unasked Allowed Unasked");
    await release;
    Assert(DeviceAccess.Requested(["android.permission.CAMERA", "android.permission.ACCESS_COARSE_LOCATION", "android.permission.INTERNET"])
        .Order().SequenceEqual([AppDevice.Location, AppDevice.Camera]) && DeviceAccess.Requested(["RECORD_AUDIO"]).Count == 0);
    // Android 12's permissions, and the ones of the apps from before it.
    Assert(DeviceAccess.Requested(["android.permission.BLUETOOTH_CONNECT"]).SetEquals([AppDevice.Bluetooth]) && DeviceAccess.Requested(["android.permission.BLUETOOTH"]).SetEquals([AppDevice.Bluetooth]));
    Assert(DeviceAccess.All.All(x => DeviceAccess.Parse(DeviceAccess.EngineName(x)) == x));
    DeviceAccess.WriteName(paths, app with { DisplayName = "Two\nlines" });
    Assert(File.ReadAllText(paths.EngineAppName(app)) == "Twolines\n" + app.Identity.Package + "\n");
    // Forgotten with the app.
    Assert(await library.RemoveFromLibraryAsync(app.Id) && !File.Exists(file));
});
Test("notifications: shown until refused for API 32, asked first for API 33, in the engine's file", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "notifications"));
    using var library = Library(paths, new FakeVerifier(Facts()), _ => null);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Chat");
    var older = app with { Identity = app.Identity with { TargetSdk = 32 } };
    var newer = app with { Identity = app.Identity with { TargetSdk = 33 } };
    var file = Path.Combine(paths.DataRoot, app.Id, "notifications.txt");
    Assert(!File.Exists(file) && AppNotifications.Read(paths, older) == DeviceDecision.Allowed && AppNotifications.Read(paths, newer) == DeviceDecision.Unasked);
    AppNotifications.Set(paths, older, DeviceDecision.Denied);
    Assert(File.ReadAllText(file) == "notifications=denied\n" && AppNotifications.Read(paths, older) == DeviceDecision.Denied);
    AppNotifications.Set(paths, newer, DeviceDecision.Allowed);
    Assert(File.ReadAllText(file) == "notifications=allowed\n" && AppNotifications.Read(paths, newer) == DeviceDecision.Allowed && !File.Exists(file + ".new"));
    foreach (var broken in new[] { "", "\n", "notifications=allowed", "notifications=allowed\r\n", "notifications=allowed\n\n", "notifications=alloweD\n", "x" })
    {
        File.WriteAllText(file, broken);
        Assert(AppNotifications.Read(paths, older) == DeviceDecision.Denied, broken);
    }
    AppNotifications.Set(paths, newer, DeviceDecision.Unasked);
    AppNotifications.Set(paths, newer, DeviceDecision.Unasked);
    Assert(!File.Exists(file) && AppNotifications.Read(paths, newer) == DeviceDecision.Unasked);
    AppNotifications.Set(paths, newer, DeviceDecision.Denied);
    Assert(await library.RemoveFromLibraryAsync(app.Id) && !File.Exists(file));
});
Test("background: the X closes unless the user chose otherwise, in the engine's file; a running app by its events", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "background"));
    using var library = Library(paths, new FakeVerifier(Facts()), _ => null);
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Chat");
    var file = Path.Combine(paths.DataRoot, app.Id, "background.txt");
    Assert(!File.Exists(file) && !AppBackground.Read(paths, app));
    AppBackground.Set(paths, app, false);
    AppBackground.Set(paths, app, true);
    AppBackground.Set(paths, app, true);
    Assert(File.ReadAllText(file) == "close=background\n" && AppBackground.Read(paths, app) && !File.Exists(file + ".new"));
    foreach (var broken in new[] { "", "close=background", "close=background\r\n", "close=close\n", "CLOSE=background\n", "x" })
    {
        File.WriteAllText(file, broken);
        Assert(!AppBackground.Read(paths, app), broken);
    }
    AppBackground.Set(paths, app, true);
    AppBackground.Set(paths, app, false);
    Assert(!File.Exists(file) && !AppBackground.Read(paths, app));

    // The same as in engine/tests/background_tests.cpp.
    const string folder = "C:\\Users\\\u05D3\u05E0\u05D4\\AppData\\Local\\AndroDos\\data\\0123456789abcdef0123456789abcdef";
    Assert(AppBackground.EventName(folder, "open") == @"Local\AndroDos.App.5412870079557929667.open");
    Assert(AppBackground.EventName(folder.Replace("AppData", "APPDATA"), "open") == AppBackground.EventName(folder, "open"));
    Assert(!AppBackground.IsRunning(paths, app) && !AppBackground.IsHidden(paths, app) && !AppBackground.Open(paths, app) && !AppBackground.Close(paths, app));
    if (OperatingSystem.IsWindows())
    {
        // As an engine holds them.
        using var open = new EventWaitHandle(false, EventResetMode.AutoReset, AppBackground.EventName(paths.Data(app), "open"));
        using var close = new EventWaitHandle(false, EventResetMode.AutoReset, AppBackground.EventName(paths.Data(app), "close"));
        using var hidden = new EventWaitHandle(false, EventResetMode.ManualReset, AppBackground.EventName(paths.Data(app), "hidden"));
        Assert(AppBackground.IsRunning(paths, app) && !AppBackground.IsHidden(paths, app));
        hidden.Set();
        Assert(AppBackground.IsHidden(paths, app) && AppBackground.IsHidden(paths, app) && !open.WaitOne(0));
        Assert(AppBackground.Open(paths, app) && open.WaitOne(0) && !close.WaitOne(0));
        Assert(AppBackground.Close(paths, app) && close.WaitOne(0));
        Assert(!AppBackground.HasNotice(paths, app));  // an older engine has no "notice"
        using (var notice = new EventWaitHandle(false, EventResetMode.ManualReset, AppBackground.EventName(paths.Data(app), "notice")))
            Assert(!AppBackground.HasNotice(paths, app) && notice.Set() && AppBackground.HasNotice(paths, app) && AppBackground.HasNotice(paths, app) && notice.Reset() && !AppBackground.HasNotice(paths, app));
        // An older engine has no "end"; one that never showed a window has only these two.
        Assert(!AppBackground.End(paths, app) && !AppBackground.IsStuck(paths, app));
        using var end = new EventWaitHandle(false, EventResetMode.AutoReset, AppBackground.EventName(paths.Data(app), "end"));
        using var stuck = new EventWaitHandle(false, EventResetMode.ManualReset, AppBackground.EventName(paths.Data(app), "stuck"));
        Assert(!AppBackground.IsStuck(paths, app) && stuck.Set() && AppBackground.IsStuck(paths, app) && AppBackground.IsStuck(paths, app));
        Assert(AppBackground.End(paths, app) && end.WaitOne(0) && !close.WaitOne(0));
    }
    AppBackground.Set(paths, app, true);
    Assert(await library.RemoveFromLibraryAsync(app.Id) && !File.Exists(file));
});
Test("window mode: automatic by default, stored by name, passed to the engine, kept by updates; a new mode or reset deletes the kept size", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "window modes"));
    var fake = new FakeVerifier(Facts());
    ProcessStartInfo? seen = null;
    using var library = Library(paths, fake, info => { seen = info; return null; });
    var settings = library.Settings;
    var app = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos, "Windowed");
    Assert(app.Window is null && app.WindowMode == AppWindowMode.Automatic && !File.ReadAllText(paths.CatalogFile).Contains("\"Window\""));
    string[] Window(ManagedApp a)
    {
        var arguments = EngineCommands.App(settings, a, paths.Apk(a.Sha256), paths.DataRoot).Arguments;
        var at = Array.IndexOf(arguments, "--window");
        Assert(at == 7 && arguments.Count(x => x == "--window") == 1, string.Join(" | ", arguments));
        return [arguments[at], arguments[at + 1]];
    }
    Assert(Window(app).SequenceEqual(["--window", "auto"]));
    foreach (var (mode, name) in new[] { (AppWindowMode.Phone, "phone"), (AppWindowMode.Tablet, "tablet"), (AppWindowMode.Regular, "regular"),
                                          (AppWindowMode.FullScreen, "fullscreen"), (AppWindowMode.Automatic, "auto") })
    {
        var set = await library.SetWindowModeAsync(app.Id, mode);
        Assert(set.WindowMode == mode && library.Apps.Single().WindowMode == mode && Window(set).SequenceEqual(["--window", name]), name);
        Assert(AppWindowModes.Parse(name) == mode && AppWindowModes.EngineName(mode) == name);
    }
    Assert(!File.ReadAllText(paths.CatalogFile).Contains("\"Window\""), "automatic was stored");
    // An engine from before window modes (its doctor report has no window_modes) is run without --window;
    // a file that is not an engine cannot be asked and has none.
    Assert(!EngineCapabilities.WindowModes(EngineBundle.Open(settings.EngineBundle)), "a placeholder engine reported window modes");
    Assert(!EngineCapabilities.BackgroundApps(EngineBundle.Open(settings.EngineBundle)), "a placeholder engine reported background work");
    Assert(!EngineCommands.App(settings, app, paths.Apk(app.Sha256), paths.DataRoot, windowModes: false).Arguments.Contains("--window"));
    foreach (var supported in new[] { true, false })
    {
        library.EngineSupportsWindowModes = _ => supported;
        seen = null;
        try { await library.LaunchAsync(app); } catch (IOException) { }
        Assert(seen is not null && seen.ArgumentList.Contains("--window") == supported &&
            (!supported || seen.ArgumentList[seen.ArgumentList.IndexOf("--window") + 1] == "auto"), "launch with window modes " + supported);
    }
    await library.SetWindowModeAsync(app.Id, AppWindowMode.Phone);
    Assert(File.ReadAllText(paths.CatalogFile).Contains("\"Window\": \"Phone\""), "the mode is not stored by name");
    using (var reopened = new LibraryService(paths)) Assert(reopened.Apps.Single().WindowMode == AppWindowMode.Phone, "the mode did not round-trip");
    // The engine's kept size and position: reset deletes it; setting the same mode keeps it; another mode deletes it.
    var placement = paths.WindowPlacement(app);
    Assert(placement == Path.Combine(paths.DataRoot, app.Id, "window-placement.txt"), placement);
    File.WriteAllText(placement, "androdos-window-placement 1 mode=phone x=10 y=20 width=500 height=640 dpi=96\n");
    Assert(library.HasWindowPlacement(app));
    await library.SetWindowModeAsync(app.Id, AppWindowMode.Phone);
    Assert(File.Exists(placement), "choosing the same mode deleted the kept size");
    Assert(library.ResetWindowPlacement(app) && !File.Exists(placement) && !library.HasWindowPlacement(app) && !library.ResetWindowPlacement(app));
    File.WriteAllText(placement, "androdos-window-placement 1 mode=phone x=10 y=20 width=500 height=640 dpi=96\n");
    await library.SetWindowModeAsync(app.Id, AppWindowMode.Tablet);
    Assert(!File.Exists(placement), "a new mode kept the old mode's size");
    // An update keeps the user's mode; an unknown name or app is refused.
    fake.Verification = Facts(version: 2);
    var updated = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    Assert(updated.Id == app.Id && updated.WindowMode == AppWindowMode.Tablet, "an update dropped the window mode");
    async Task RejectArgument(Func<Task> run)
    {
        try { await run(); }
        catch (ArgumentException) { return; }
        throw new Exception("Expected the argument to be refused.");
    }
    await RejectArgument(() => { AppWindowModes.Parse("maximized"); return Task.CompletedTask; });
    await RejectArgument(async () => { await library.SetWindowModeAsync(app.Id, (AppWindowMode)42); });
    await Reject(async () => { await library.SetWindowModeAsync(Guid.NewGuid().ToString("N"), AppWindowMode.Phone); });
    Assert(library.Apps.Single().WindowMode == AppWindowMode.Tablet, "a refused mode changed the app");
});
static AppFacts Listed(string id, string name, bool pinned = false, int installed = 1, int? used = null, long? size = null) =>
    new(id, name, pinned, new DateTimeOffset(2026, 12, installed, 0, 0, 0, TimeSpan.Zero), used is { } day ? new DateTimeOffset(2026, 12, day, 0, 0, 0, TimeSpan.Zero) : null, size);
static string Ordered(IEnumerable<AppFacts> apps, AppSort sort, string? culture = null) =>
    string.Concat(AppOrder.Sort(apps, sort, x => x, culture is null ? null : System.Globalization.CultureInfo.GetCultureInfo(culture)).Select(x => x.Id));
Test("order of the apps: by name as the language orders it, without case, the same whatever the catalog's order", () =>
{
    AppFacts[] apps = [Listed("1", "תזכורות"), Listed("2", "markor"), Listed("3", "אבטחה"), Listed("4", "Aegis"), Listed("5", "Zulip"), Listed("6", "נגן"), Listed("7", "Éclair")];
    foreach (var culture in new[] { "he-IL", "en-US" })
    {
        var (up, down) = (Ordered(apps, default, culture), Ordered(apps, new(AppSortKey.Name, true), culture));
        // Which script comes first is the language's choice; inside each one the order is the alphabet's.
        Assert(up is "4725361" or "3614725", culture + " " + up);
        Assert(down == string.Concat(up.Reverse()), culture + " " + down);
    }
    // The same name: by ID, in both directions, from any starting order.
    AppFacts[] same = [Listed("b", "Notes"), Listed("c", "notes"), Listed("a", "NOTES")];
    foreach (var sort in Enum.GetValues<AppSortKey>().SelectMany(x => new AppSort[] { new(x), new(x, true) }))
        Assert(Ordered(same, sort) == "abc" && Ordered(same.Reverse(), sort) == "abc", sort.ToString());
    Assert(default(AppSort) == new AppSort(AppSortKey.Name, false) && AppSort.Of(AppSortKey.Name) == default, "the default order");
    return Task.CompletedTask;
});
Test("order of the apps: by date, use and size in both directions; unknown last, pinned first and ordered among themselves", () =>
{
    AppFacts[] apps =
    [
        Listed("1", "ד", installed: 3, used: 9, size: 50), Listed("2", "ג", installed: 1, used: null, size: 700),
        Listed("3", "ב", installed: 2, used: 12, size: null), Listed("4", "א", installed: 4, used: null, size: 0)
    ];
    string Of(AppSortKey key, bool descending) => Ordered(apps, new(key, descending));
    Assert(Of(AppSortKey.Installed, true) == "4132" && Of(AppSortKey.Installed, false) == "2314", "date");
    Assert(Of(AppSortKey.LastUsed, true) == "3142" && Of(AppSortKey.LastUsed, false) == "1342", "never used: last both ways, by name");
    Assert(Of(AppSortKey.Size, true) == "2143" && Of(AppSortKey.Size, false) == "4123", "an unknown size is last; an empty one is a size");
    apps = [.. apps.Select(x => x with { Pinned = x.Id is "1" or "2" })];
    Assert(Of(AppSortKey.Name, false) == "2143" && Of(AppSortKey.Name, true) == "1234", "pinned, name");
    Assert(Of(AppSortKey.Installed, true) == "1243" && Of(AppSortKey.LastUsed, true) == "1234" && Of(AppSortKey.LastUsed, false) == "1234" && Of(AppSortKey.Size, true) == "2143", "pinned");
    // Every order says something else, and what a choice starts with is the useful direction.
    var all = Enum.GetValues<AppSortKey>().SelectMany(x => new AppSort[] { new(x), new(x, true) }).ToList();
    Assert(all.Select(AppSortText.Changed).Distinct().Count() == 8);
    Assert(AppSortText.Changed(AppSort.Of(AppSortKey.Installed)) == "הרשימה מסודרת לפי תאריך התקנה, מהחדש לישן." && AppSort.Of(AppSortKey.Size).Descending);
    return Task.CompletedTask;
});
Test("order and look of the apps are kept in the settings; old, unknown and damaged values are the default", () =>
{
    var file = Path.Combine(temporary, "arranged.json");
    foreach (var sort in Enum.GetValues<AppSortKey>().SelectMany(x => new AppSort[] { new(x), new(x, true) }))
        foreach (var look in Enum.GetValues<AppsLook>())
        {
            var used = new DateTimeOffset(2026, 12, 22, 21, 5, 6, 789, TimeSpan.FromHours(2));
            JsonFiles.Save(file, new Arranged { Sort = sort, Look = look, Used = used, After = 5 });
            var kept = JsonFiles.Load(file, new Arranged());
            Assert(kept.Sort == sort && kept.Look == look && kept.Used == used && kept.After == 5, File.ReadAllText(file));
        }
    Assert(File.ReadAllText(file).Contains("\"size-descending\"") && File.ReadAllText(file).Contains("\"icons\""));
    JsonFiles.Save(file, new Arranged());
    Assert(JsonFiles.Load(file, new Arranged { Used = DateTimeOffset.UtcNow }).Used is null);
    // A file from before, words of a later version, and damage: the default, and what stands after them is still read.
    foreach (var bad in new[] { "", "\"Sort\":X,\"Look\":X,\"Used\":X," })
        foreach (var value in new[] { "null", "7", "true", "\"\"", "\"rating\"", "\"Installed\"", "\"installed-\"", "\"-descending\"", "[1,[2]]", "{\"Key\":{\"a\":1}}", "\"\\ud800\"" })
        {
            File.WriteAllText(file, "{" + bad.Replace("X", value) + "\"After\":5}");
            var read = JsonFiles.Load(file, new Arranged());
            Assert(read.Sort == default && read.Look == AppsLook.Cards && read.Used is null && read.After == 5, value);
        }
    return Task.CompletedTask;
});
Test("last use from the launch logs' names, and an app's size with its splits and data", () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "use and size"));
    string a = new('a', 32), b = new('b', 32);
    foreach (var name in new[] { "20261220-101112-013-launch-" + a + ".stdout.txt", "20261221-080000-000-launch-" + a + ".stderr.txt", "20261219-080000-000-launch-" + a + ".exit.json",
        "20261201-000000-500-launch-" + b + ".stdout.txt", "20261222-000000-000-install-" + b + ".json", "20261399-000000-000-launch-" + b + ".stdout.txt", "x-launch-y.txt" })
        File.WriteAllText(Path.Combine(paths.Logs, name), "");
    var used = AppUse.FromLogs(paths);
    Assert(used.Count == 2 && used[a] == new DateTimeOffset(2026, 12, 21, 8, 0, 0, TimeSpan.Zero) && used[b] == new DateTimeOffset(2026, 12, 1, 0, 0, 0, 500, TimeSpan.Zero));
    var app = new ManagedApp(a, Facts(), EngineKind.AndroDos, new string('1', 64), "App", DateTimeOffset.UtcNow, [new string('2', 64)], ["config.x86_64"]);
    Assert(AppSizes.Total(paths, app) is null, "without its APK the size is not known");
    File.WriteAllBytes(paths.Apk(app.Sha256), new byte[1000]);
    Assert(AppSizes.Total(paths, app) is null, "nor without a split");
    File.WriteAllBytes(paths.Apk(app.Splits![0]), new byte[200]);
    Assert(AppSizes.Total(paths, app) == 1200, "never opened: no data folder yet");
    var deep = Directory.CreateDirectory(Path.Combine(paths.Data(app), "first", "files")).FullName;
    File.WriteAllBytes(Path.Combine(deep, "one"), new byte[30]);
    File.WriteAllBytes(Path.Combine(deep, ".hidden"), new byte[4]);
    Assert(AppSizes.Total(paths, app) == 1234 && AppSizes.Folder(deep, 1) is 30 or 4);
    var placed = Directory.CreateDirectory(Path.Combine(paths.Data(app), "first", "app", a)).FullName;
    File.WriteAllBytes(Path.Combine(placed, "base.apk"), new byte[1000]);
    Assert(AppSizes.Total(paths, app) == 1234, "the APK's second name in the data folder");
    // What a link leads to is not the app's.
    if (!OperatingSystem.IsWindows())
    {
        Directory.CreateSymbolicLink(Path.Combine(deep, "link"), paths.Store);
        Assert(AppSizes.Total(paths, app) == 1234, "a link");
    }
    Assert(AppSizes.Total(paths, app with { Id = "../outside" }) is null);
    return Task.CompletedTask;
});
Test("installation date: an update keeps the first one, also through more updates; old catalogs load", async () =>
{
    var paths = new AppPaths(Path.Combine(temporary, "installed at"));
    var verifier = new FakeVerifier(Facts());
    using var library = Library(paths, verifier);
    var first = await library.ImportAsync(Fixture(temporary), EngineKind.AndroDos);
    Assert(first.FirstImportedAt is null && first.InstalledAt == first.ImportedAt && !File.ReadAllText(paths.CatalogFile).Contains("InstalledAt") && !File.ReadAllText(paths.CatalogFile).Contains("FirstImportedAt"));
    for (var version = 2; version <= 3; version++)
    {
        await Task.Delay(20);
        verifier.Verification = Facts(version: version);
        var updated = await library.ImportAsync(Fixture(temporary, "AndroidManifest.xml", "classes.dex", "v" + version), EngineKind.AndroDos);
        Assert(updated.Id == first.Id && updated.ImportedAt > first.ImportedAt && updated.InstalledAt == first.ImportedAt && library.Apps.Single().InstalledAt == first.ImportedAt, "version " + version);
    }
});
Test("app files opened from Windows: the argument, and handing it to the AndroDos that is open", async () =>
{
    var apk = Path.Combine(Path.GetTempPath(), "אפליקציה שלי.apk");
    Assert(OpenRequests.FileOf([apk]) == apk && OpenRequests.FileOf(["--root", "C.apk", apk]) == apk, "file");
    Assert(OpenRequests.FileOf([]) is null && OpenRequests.FileOf(["--root", apk]) is null && OpenRequests.FileOf(["notes.txt"]) is null && OpenRequests.FileOf([" "]) is null, "no file");
    Assert(OpenRequests.FileOf(["one.XAPK"]) == Path.GetFullPath("one.XAPK"), "a full path");
    var channel = "AndroDos-open-test-" + Guid.NewGuid().ToString("N");
    Assert(!await OpenRequests.SendAsync(channel, apk, TimeSpan.FromMilliseconds(300)), "nobody is open");
    var received = System.Threading.Channels.Channel.CreateUnbounded<string?>();
    using var closing = new CancellationTokenSource();
    var listening = OpenRequests.ListenAsync(channel, x => received.Writer.TryWrite(x), closing.Token);
    using var patience = new CancellationTokenSource(TimeSpan.FromSeconds(20));
    foreach (var sent in new[] { apk, null, apk })
    {
        Assert(await OpenRequests.SendAsync(channel, sent, TimeSpan.FromSeconds(10)), "sent");
        Assert(await received.Reader.ReadAsync(patience.Token) == sent, "received");
    }
    // Anything that is not an app file is dropped, and the next one still arrives.
    Assert(await OpenRequests.SendAsync(channel, "/etc/passwd", TimeSpan.FromSeconds(10)) && await OpenRequests.SendAsync(channel, apk, TimeSpan.FromSeconds(10)));
    Assert(await received.Reader.ReadAsync(patience.Token) == apk, "after a file of another kind");
    closing.Cancel();
    await listening.WaitAsync(patience.Token);
});
Test("marks of direction in a Hebrew line: brackets, sizes and keys stay whole, the words do not change", () =>
{
    static string Plain(string x) => string.Concat(x.Where(c => c is not ('\u200E' or '\u200F' or '\u202A' or '\u202C')));
    foreach (var text in new[] { "גרסת Android (Min / Target SDK)", "התקנת קובץ APK (Ctrl+2 או Ctrl+O)", "הגדרות (Ctrl+3 או Ctrl+,)", "תיקיית נתוני האפליקציה (262.8 KB APK • 0 B נתונים מקומיים)" })
    {
        var shown = UiLanguages.Directed(text);
        Assert(Plain(shown) == text, "the words of " + text);
        Assert(shown.Count(c => c == '\u202A') == shown.Count(c => c == '\u202C'), "every piece ends: " + text);
        Assert(shown.Contains("\u200F", StringComparison.Ordinal) && shown.TrimEnd('\u202C').EndsWith('\u200F'), "the last bracket belongs to the Hebrew: " + text);
    }
    Assert(UiLanguages.Directed("(262.8 KB APK • 0 B נתונים)").Contains("\u202A262.8 KB APK\u202C", StringComparison.Ordinal), "a size is one piece");
    Assert(UiLanguages.Directed("(Ctrl+3 או Ctrl+,)").Contains("\u202ACtrl+,\u200E\u202C", StringComparison.Ordinal), "a key is one piece");
    Assert(UiLanguages.Directed("Settings (Ctrl+3)") == "Settings (Ctrl+3)", "a text without Hebrew stays");
    Assert(!UiLanguages.MarksDirections, "a console gets the plain text");
    return Task.CompletedTask;
});
Test("arrows in the grid of icons: by row and column, to the end of a short last row, never outside", () =>
{
    // 0 1 2 3 / 4 5 6 7 / 8 9
    int At(int index, GridStep step, int count = 10, int columns = 4) => IconGrid.Move(index, count, columns, step);
    Assert(At(0, GridStep.Next) == 1 && At(3, GridStep.Next) == 4 && At(9, GridStep.Next) == 9 && At(4, GridStep.Previous) == 3 && At(0, GridStep.Previous) == 0);
    Assert(At(1, GridStep.Down) == 5 && At(5, GridStep.Down) == 9 && At(7, GridStep.Down) == 9 && At(8, GridStep.Down) == 8);
    Assert(At(9, GridStep.Up) == 5 && At(2, GridStep.Up) == 2 && At(6, GridStep.First) == 0 && At(6, GridStep.Last) == 9);
    Assert(At(0, GridStep.Down, 1) == 0 && At(0, GridStep.Down, 0) == -1 && At(0, GridStep.Down, 3, 0) == 1);
    Assert(IconGrid.Columns(853, 124) == 6 && IconGrid.Columns(40, 124) == 1);
    return Task.CompletedTask;
});
Test("theme colours: WCAG 2.2 AA contrast in light, dark and the contrast themes of Windows 11", () =>
{
    static double Ratio(string first, string second)
    {
        static double Light(string hex)
        {
            var rgb = Convert.FromHexString(hex[^6..]).Select(x => x / 255.0).Select(x => x <= 0.04045 ? x / 12.92 : Math.Pow((x + 0.055) / 1.055, 2.4)).ToArray();
            return 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2];
        }
        double a = Light(first), b = Light(second);
        return (Math.Max(a, b) + 0.05) / (Math.Min(a, b) + 0.05);
    }
    Dictionary<string, string> Brushes(string theme) => System.Xml.Linq.XDocument.Load(Path.Combine(AppContext.BaseDirectory, "Themes", theme + ".xaml")).Descendants()
        .Where(x => x.Name.LocalName == "SolidColorBrush").ToDictionary(x => x.Attributes().Single(a => a.Name.LocalName == "Key").Value, x => x.Attribute("Color")!.Value);
    // Text (4.5) and shapes that carry meaning: borders of controls, icons, the focus ring (3).
    var text = new List<(string Front, string Back)>();
    foreach (var back in new[] { "BgCanvas", "BgNav", "BgSurface", "BgElevated", "BgInput", "BgSubtle", "BgDropZone", "BgHoverSoft" })
        foreach (var front in new[] { "TextPrimary", "TextSecondary", "TextMuted" }) text.Add((front, back));
    foreach (var back in new[] { "BgCanvas", "BgNav", "BgSurface", "BgElevated", "AccentSoftBg" }) text.Add(("AccentSoftFg", back));
    foreach (var back in new[] { "BgHover", "BgPressed" }) text.Add(("TextOnHover", back));
    foreach (var back in new[] { "AccentPrimary", "AccentHover", "AccentPressed" }) text.Add(("TextOnAccent", back));
    foreach (var back in new[] { "DangerPrimary", "DangerHover", "DangerPressed" }) text.Add(("TextOnDanger", back));
    foreach (var back in new[] { "DangerSubtleBg", "BgSurface", "BgElevated" }) text.Add(("DangerSubtleFg", back));
    foreach (var status in new[] { "Works", "Partial", "Broken", "Untested", "Running", "Info" }) text.Add(($"Status{status}Fg", $"Status{status}Bg"));
    for (var i = 0; i < 6; i++) text.Add(($"Tile{i}Fg", $"Tile{i}Bg"));
    var shapes = (from back in new[] { "BgCanvas", "BgNav", "BgSurface", "BgElevated" } from front in new[] { "BorderControl", "FocusRing", "AccentPrimary" } select (front, back)).ToList();
    shapes.Add(("BorderControl", "BgInput"));
    shapes.Add(("BorderDropZone", "BgDropZone"));
    shapes.Add(("FocusHalo", "FocusRing"));
    var low = new List<string>();
    void Check(string theme, Func<string, string> color)
    {
        foreach (var (pairs, least) in new[] { (text, 4.5), (shapes, 3.0) })
            foreach (var (front, back) in pairs)
                if (Ratio(color(front + "Brush"), color(back + "Brush")) is var ratio && ratio < least) low.Add($"{theme}: {front} on {back} {ratio:0.00}");
    }
    foreach (var theme in new[] { "Light", "Dark" }) { var brushes = Brushes(theme); Check(theme, x => brushes[x]); }
    // High contrast takes only system colours; here with the colours each contrast theme starts with.
    var contrast = Brushes("HighContrast");
    foreach (var (theme, window, windowText, hotTrack, highlight, highlightText) in new[]
    {
        ("Aquatic", "202020", "FFFFFF", "75E9FC", "8EE3F0", "263B50"), ("Desert", "FFFAEF", "3D3D3D", "1C5E75", "903909", "FFF5E3"),
        ("Dusk", "2D3236", "FFFFFF", "70EBDE", "A1BFDE", "212D3B"), ("Night sky", "000000", "FFFFFF", "8080FF", "D6B4FD", "2B2B2B")
    })
        Check(theme, x => contrast[x].Split("SystemColors.")[1].Split("ColorKey")[0] switch
        {
            "Window" => window, "WindowText" => windowText, "HotTrack" => hotTrack, "Highlight" => highlight, "HighlightText" => highlightText, var other => throw new Exception(x + " " + other)
        });
    Assert(low.Count == 0, string.Join("; ", low));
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

/// <summary>The order and the look as the manager's settings file holds them, with something after them.</summary>
sealed class Arranged
{
    public AppSort Sort { get; set; }
    public AppsLook Look { get; set; }
    [System.Text.Json.Serialization.JsonConverter(typeof(LenientTimeJson))]
    public DateTimeOffset? Used { get; set; }
    public int After { get; set; }
}
sealed class FakeVerifier(ApkIdentity verification)
{
    public ApkIdentity Verification { get; set; } = verification;
    public int Calls { get; private set; }
    public Task<ApkIdentity> Verify(string apk, CancellationToken token) { Calls++; return Task.FromResult(Verification); }
}

/// <summary>A download whose connection breaks after some bytes.</summary>
/// <summary>Sends what it has and then nothing, until the reader gives up.</summary>
sealed class SilentStream(byte[] bytes) : MemoryStream(bytes)
{
    public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken token = default)
    {
        var read = await base.ReadAsync(buffer, token);
        if (read == 0) await Task.Delay(Timeout.Infinite, token);
        return read;
    }
}
sealed class BrokenStream(byte[] start) : MemoryStream(start)
{
    public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken token = default) =>
        await base.ReadAsync(buffer, token) is > 0 and var read ? read : throw new HttpIOException(HttpRequestError.ResponseEnded);
}
