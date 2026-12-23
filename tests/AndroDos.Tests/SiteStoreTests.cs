using AndroDos.Core;
using AndroDos.Desktop.Services;

/// <summary>The sites in the store: which addresses are theirs, what a file from them may be called, where it is kept, and what its key says.
/// The browser itself is checked on Windows (scripts/windows-smoke.py).</summary>
static class SiteStoreTests
{
    private static void Assert(bool condition, string message) { if (!condition) throw new Exception(message); }

    public static void Add(Action<string, Func<Task>> test, string temporary)
    {
        void Check(string name, Action run) => test("sites: " + name, () => { run(); return Task.CompletedTask; });
        Check("a page is inside only on the site's own names over https", Places);
        Check("the search is one value in the site's own address", Searches);
        Check("each site has its switch, and what is off is not named anywhere", Switches);
        Check("a file's name from a page is harmless, and only app files are taken", Names);
        Check("files are kept in folders of their own, and only those are deleted", () => Folders(new AppPaths(Path.Combine(temporary, "sites"))));
        Check("the signing key is compared with the installed app and with known keys", Origins);
    }

    private static void Places()
    {
        void Is(SiteRecord site, SitePlace place, params string[] addresses)
        {
            foreach (var x in addresses) Assert(site.PlaceOf(x) == place, $"{site.Name}: {x} is {site.PlaceOf(x)}, not {place}");
        }
        var (mirror, pure) = (SiteRecord.ApkMirror, SiteRecord.ApkPure);
        Is(mirror, SitePlace.Inside, mirror.Home, mirror.AddressFor("x"), "https://apkmirror.com/apk/", "https://download.apkmirror.com/x?y#z", "HTTPS://WWW.APKMIRROR.COM/", "https://www.apkmirror.com:443/");
        Is(pure, SitePlace.Inside, pure.Home, pure.AddressFor("x"), "https://d.apkpure.com/b/APK/x");
        Is(pure, SitePlace.Files, "https://download.pureapk.com/b/x.apk", "https://winudf.com/");
        Is(mirror, SitePlace.Outside, "https://apkpure.com/", "https://notapkmirror.com/", "https://apkmirror.com.example.com/", "https://www.apkmirror.com:8443/", "https://www.apkmirror.com./",
            "https://example.com/?https://www.apkmirror.com/", "https://example.com/#apkmirror.com", "https://\u0430pkmirror.com/", "https://winudf.com/");
        foreach (var site in SiteRecord.All)
            Is(site, SitePlace.Refused, "http://" + site.Domains[0] + "/", "https://" + site.Domains[0] + "@example.com/", "https://user:word@" + site.Domains[0] + "/", "file:///C:/Windows/system.ini",
                "ms-settings:about", "javascript:alert(1)", "data:text/html,x", "blob:https://" + site.Domains[0] + "/1", "about:blank", "market://details?id=x", "intent://x", "", "nothing", "/search",
                "https://127.0.0.1/", "https://[::1]/", "http://127.0.0.1:80/", "https://" + site.Domains[0] + "/" + new string('a', 9000));
        Assert(mirror.PlaceOf(null) == SitePlace.Refused, "no address");

        // The check on Windows: this computer only, and only that server is inside.
        var local = SiteRecord.Local("http://127.0.0.1:5123/");
        Is(local, SitePlace.Inside, "http://127.0.0.1:5123/", local.AddressFor("a b"));
        Is(local, SitePlace.Outside, "http://127.0.0.1:5124/x", "https://foreign.invalid/");
        Is(local, SitePlace.Refused, "http://example.com/", "http://127.0.0.1.example.com:5123/", "http://x@127.0.0.1:5123/", "file:///x");
        Assert(!local.Offered && !SiteRecord.All.Contains(local), "the local server is not a site");
        foreach (var other in new[] { "https://127.0.0.1/", "http://192.0.2.1/", "http://localhost.example.com/", "http://127.0.0.1@example.com/", "http://127.0.0.1:1/x", "", "apkpure.com" })
        {
            var refused = false;
            try { SiteRecord.Local(other); } catch (ArgumentException) { refused = true; }
            Assert(refused, "a local server: " + other);
        }
        // What is shown is ASCII: a Cyrillic letter cannot stand for a Latin one.
        Assert(SiteRecord.Readable("https://\u0430pkmirror.com/a b").StartsWith("xn--", StringComparison.Ordinal) && SiteRecord.Readable(pure.Home) == "apkpure.com/", "the shown address");
        Assert(SiteRecord.Readable("https://apkpure.com/\u202egpj").All(char.IsAscii) && SiteRecord.Readable("https://apkpure.com/" + new string('a', 900)).Length <= 301, "a long or turned address");
    }

    private static void Searches()
    {
        Assert(SiteRecord.ApkMirror.AddressFor("  my   app ") == "https://www.apkmirror.com/?post_type=app_release&searchtype=apk&s=my%20app", SiteRecord.ApkMirror.AddressFor("  my   app "));
        Assert(SiteRecord.ApkPure.AddressFor("a&b=c#d%") == "https://apkpure.com/search?q=a%26b%3Dc%23d%25", SiteRecord.ApkPure.AddressFor("a&b=c#d%"));
        Assert(SiteRecord.ApkPure.AddressFor("שעון") == "https://apkpure.com/search?q=%D7%A9%D7%A2%D7%95%D7%9F", "Hebrew words");
        foreach (var none in new[] { null, "", "  \t " }) Assert(SiteRecord.ApkPure.AddressFor(none) == "https://apkpure.com/", "without words: the home page");
        var longest = SiteRecord.ApkPure.AddressFor(new string('x', 99) + "\ud83d\ude00\ud83d\ude00");
        Assert(longest.EndsWith("=" + new string('x', 99), StringComparison.Ordinal), "a long search is not cut inside a character: " + longest);
        foreach (var site in SiteRecord.All) Assert(site.PlaceOf(site.AddressFor("../../@example.com")) == SitePlace.Inside, "words do not leave the site");
    }

    private static void Switches()
    {
        Assert(SiteRecord.All.Select(x => x.Name).SequenceEqual(["APKMirror", "APKPure"]), "the order");
        Assert(SiteRecord.All.Select(x => x.Offered).SequenceEqual([SiteRecord.ApkMirrorOffered, SiteRecord.ApkPureOffered]), "a switch for each");
        // APKMirror waits until its whole permission was seen (docs/STORE.md): whoever turns it on changes this line and docs/legal with it.
        Assert(SiteRecord.Shown.SequenceEqual([SiteRecord.ApkPure]), "what is offered now");
        try
        {
            foreach (var language in new[] { UiLanguage.Hebrew, UiLanguage.English, UiLanguage.French })
            {
                UiLanguages.Use(language);
                var without = LegalTexts.PrivacyWith([]);
                Assert(SiteRecord.All.All(x => !without.Contains(x.Name, StringComparison.OrdinalIgnoreCase)) && !without.Contains("\n14.", StringComparison.Ordinal), "no site: no section");
                Assert(LegalTexts.PrivacyBody == LegalTexts.PrivacyWith(SiteRecord.Shown), "the policy is about what is offered");
                foreach (var site in SiteRecord.All)
                {
                    var one = LegalTexts.PrivacyWith([site]);
                    Assert(one.StartsWith(without + "\n\n14. ", StringComparison.Ordinal) && one.Contains($"{site.Name} ({site.Domains[0]})", StringComparison.Ordinal), "one site: its section");
                    Assert(SiteRecord.All.Where(x => x != site).All(x => !one.Contains(x.Name, StringComparison.Ordinal) && !one.Contains(x.Domains[0], StringComparison.Ordinal)), "the other site is not named");
                }
                Assert(LegalTexts.PrivacyWith(SiteRecord.All).Contains("APKMirror, APKPure (apkmirror.com, apkpure.com)", StringComparison.Ordinal), "both sites");
            }
        }
        finally { UiLanguages.Use(UiLanguage.Hebrew); }
        // The written policy names what is offered, and nothing else.
        for (var root = AppContext.BaseDirectory; ; root = Path.GetDirectoryName(root) ?? throw new Exception("no repository"))
        {
            if (!Directory.Exists(Path.Combine(root, "docs", "legal"))) continue;
            foreach (var file in Directory.GetFiles(Path.Combine(root, "docs", "legal"), "PRIVACY-POLICY.*.md"))
                foreach (var site in SiteRecord.All)
                    Assert(File.ReadAllText(file).Contains(site.Name, StringComparison.Ordinal) == site.Offered, $"{Path.GetFileName(file)}: {site.Name}");
            break;
        }
    }

    private static void Names()
    {
        void Is(string? offered, string? kept) => Assert(SiteFiles.SafeName(offered) == kept, $"{offered}: {SiteFiles.SafeName(offered)}, not {kept}");
        Is("My App_1.2.apk", "My App_1.2.apk");
        Is("App.XAPK", "App.xapk");
        Is("a.apks", "a.apks");
        Is("a.apkm", "a.apkm");
        Is("אפליקציה שלי.apk", "אפליקציה שלי.apk");
        foreach (var no in new[] { null, "", ".", "apk", "app.exe", "app.apk.exe", "app.apk ", "app.zip", "app.apk.lnk", "app.apk/", "app.apkx", "app.\u202ekpa", "a.apk\\b.scr" })
            if (no == "app.apk ") Is(no, "app.apk"); else Is(no, null);
        Is(@"C:\Users\x\Downloads\app.apk", "app.apk");
        Is("../../../Startup/app.apk", "app.apk");
        Is(@"..\..\app.apk", "app.apk");
        Is("app.exe:hidden.apk", "app.exe_hidden.apk");
        Is("a<b>c|d?e*f\"g.apk", "a_b_c_d_e_f_g.apk");
        Is("photo\u202egpj.apk", "photogpj.apk");
        Is("a\u0000\u0007\r\n\u200bb.apk", "ab.apk");
        Is(".apk", "app.apk");
        Is(" .. .apk", "app.apk");
        Is("app.apk...", "app.apk");
        foreach (var name in new[] { "con", "NUL", "com1", "LPT9", "aux.x", "conin$", "com\u00b9" }) Is(name + ".apk", "_" + name + ".apk");
        Is("console.apk", "console.apk");
        var cut = SiteFiles.SafeName(new string('a', 99) + "\ud83d\ude00\ud83d\ude00.apk")!;
        Assert(cut == new string('a', 99) + ".apk" && SiteFiles.SafeName(new string('b', 5000) + ".apk")!.Length == 104, "a long name");
        foreach (var name in new[] { "con." + new string('x', 200) + ".apk", "a . . .apk", cut, "x\ud800y.apk" }) Assert(SiteFiles.SafeName(SiteFiles.SafeName(name)) == SiteFiles.SafeName(name), "a safe name stays: " + name);
    }

    private static void Folders(AppPaths paths)
    {
        var (one, two) = (SiteFiles.NewFile(paths, "app.apk"), SiteFiles.NewFile(paths, "app.apk"));
        Assert(one != two && Path.GetFileName(one) == "app.apk" && SiteFiles.IsOurs(paths, one) && one.StartsWith(paths.Staging, StringComparison.Ordinal), "a folder for each file");
        File.WriteAllText(one, "x"); File.WriteAllText(one + ".crdownload", "x"); File.WriteAllText(two, "x");
        SiteFiles.Delete(paths, one);
        Assert(!Directory.Exists(Path.GetDirectoryName(one)) && File.Exists(two), "one file with its folder");
        // A file that the user chose is never deleted, wherever it is.
        var chosen = Path.Combine(paths.Root, "site-" + new string('a', 32), "app.apk");
        var other = Path.Combine(paths.Staging, "site-mine", "app.apk");
        var direct = Path.Combine(paths.Staging, "app.apk");
        foreach (var file in new[] { chosen, other, direct })
        {
            Directory.CreateDirectory(Path.GetDirectoryName(file)!);
            File.WriteAllText(file, "x");
            Assert(!SiteFiles.IsOurs(paths, file), "not ours: " + file);
            SiteFiles.Delete(paths, file);
        }
        SiteFiles.Delete(paths, null);
        SiteFiles.CleanUp(paths);
        Assert(!File.Exists(two) && File.Exists(chosen) && File.Exists(other) && File.Exists(direct), "the cleaning at the start takes only these");
        var refused = false;
        try { SiteFiles.NewFile(paths, "../app.apk"); } catch (ArgumentException) { refused = true; }
        Assert(refused, "only a safe name");
    }

    private static void Origins()
    {
        const string key = "aa11", other = "bb22";
        void Is(SignerOrigin expected, string? installed, params KnownSigner[] known) => Assert(SignerCheck.Compare(key, known, installed) == expected, $"{SignerCheck.Compare(key, known, installed)} instead of {expected}");
        KnownSigner Developer(string x) => new(x, true);
        KnownSigner Known(string x) => new(x, false);
        Is(SignerOrigin.Unknown, null);
        Is(SignerOrigin.SameAsInstalled, "AA11");
        Is(SignerOrigin.SameAsInstalled, key, Known(other));
        Is(SignerOrigin.OtherThanInstalled, other);
        Is(SignerOrigin.OtherThanInstalled, other, Developer(key));
        Is(SignerOrigin.SameAsDeveloper, null, Developer("AA11"), Known(other));
        Is(SignerOrigin.OtherThanDeveloper, null, Developer(other), Known(key));
        Is(SignerOrigin.OtherThanDeveloper, key, Developer(other));
        Is(SignerOrigin.SameAsKnown, null, Known(other), Known(key));
        Is(SignerOrigin.NotComparable, null, Known(other));
        // F-Droid signs most apps itself: another key than its own is no warning. IzzyOnDroid has the developers' own files.
        StoreApp App(string source, string signer) => new("org.example.app", "App", "", "", StoreGroup.Tools, "", "", "1", 1, 1, "/x.apk", "", signer, 24, 35, false, "", null, null, []) { Source = source };
        var catalog = new StoreCatalog(1, "", DateTimeOffset.UtcNow, [App("fdroid", other), App("izzy", key)]);
        Assert(SignerCheck.Compare(key, SignerCheck.KnownFor("org.example.app", catalog, null)) == SignerOrigin.SameAsDeveloper, "the developer's key");
        Assert(SignerCheck.Compare(other, SignerCheck.KnownFor("org.example.app", catalog, null)) == SignerOrigin.OtherThanDeveloper, "not the developer's key");
        Assert(SignerCheck.Compare(key, SignerCheck.KnownFor("org.example.app", catalog with { Apps = [App("fdroid", other)] }, null)) == SignerOrigin.NotComparable, "F-Droid's key");
        Assert(SignerCheck.KnownFor("org.example.other", catalog, null).Count == 0 && SignerCheck.KnownFor("org.example.app", null, null).Count == 0, "another package");
        Assert(Enum.GetValues<SignerOrigin>().Select(Strings.Origin).Distinct().Count() == 7 && Enum.GetValues<SignerOrigin>().Where(SignerCheck.IsWarning).Count() == 2, "each says something else");
    }
}
