"""Exercise the shipped CLI, AndroDos's own APK verifier and the rendered WPF UI.

A real F-Droid APK (signed by F-Droid with the official tools) must verify
with the known signer, and a modified copy must be refused. Without a
configured AndroDos engine bundle, import is refused and the library stays
empty. With a placeholder bundle (the bundle layout, not a working engine:
the engine bundle is packaged in M6), the verified APK is imported, listed and
rendered, a modified copy is refused, a changed stored copy is blocked before
the engine would start, and library removal keeps the stored APK. The user's
mark ("עובד טוב") is set with the CLI and the manager must render it: the card
in light and dark, the details page's mark choices and the "works" report
dialog in light and dark (nothing is sent: the smoke run makes no requests). The app's
window mode is set to phone with the CLI and a kept window size is left where the engine
keeps it: the details page must render the window mode choices with phone checked and
the reset control enabled (light and dark), and the CLI's reset must delete the kept
size. No engine
run happens here; the engine's run-app is qualified in the engine workflows.
Accessibility (docs/ui/DESIGN.md, section 5) has two parts of its own, each with an empty library: the manager
walks through its screens and dialogs by itself (require_accessible_ui), and a UI Automation client reads it
from outside and presses real keys (require_accessible_from_outside). The order of the apps and the icon grid are
chosen with keys in the first, and rendered in light and dark in the screenshots.
The screenshots of an empty and of a full library and both parts about accessibility are made in Hebrew, in English and
in French, with the same demands, and each screenshot run switches between the three while the window is open.
No accounts, no mock verifier.
"""
import argparse
import hashlib
import http.server
import json
from pathlib import Path
import struct
import subprocess
import sys
import threading
import urllib.request
import zipfile

parser = argparse.ArgumentParser()
parser.add_argument("--cli", required=True)
parser.add_argument("--desktop", required=True)
parser.add_argument("--output", required=True)
parser.add_argument("--axe", help="AndroDos.Axe.exe: Microsoft's accessibility rules over every screen as well")
args = parser.parse_args()
out = Path(args.output).resolve()
out.mkdir(parents=True, exist_ok=True)
root = out / "test-profile with spaces שלום"
cli = [str(Path(args.cli).resolve()), "--root", str(root)]
summary = {}
# The open source licences are beside the program, unchanged, and cover every library in it.
subprocess.run([sys.executable, str(Path(__file__).with_name("third-party-notices.py")), "--published", str(Path(args.desktop).resolve().parent)], check=True)


def command(*items, success=True):
    proc = subprocess.run(cli + list(items), capture_output=True, text=True, encoding="utf-8", timeout=600)
    (out / (items[0] + "-stdout.txt")).write_text(proc.stdout, encoding="utf-8")
    (out / (items[0] + "-stderr.txt")).write_text(proc.stderr, encoding="utf-8")
    if success:
        assert proc.returncode == 0, (items, proc.returncode, proc.stderr)
    else:
        assert proc.returncode != 0, "The negative case was unexpectedly accepted"
    return proc


LANGUAGES = ("he", "en", "fr")
# A final version (one without "-beta.N") nowhere calls itself a beta.
BETA = "-beta." in (Path(__file__).resolve().parents[1] / "Directory.Build.props").read_text(encoding="utf-8").split("<AndroDosVersionName>")[1].split("<")[0]
# What the window says in each language, as in src/AndroDos.Core/Languages. A space that does not break a line is written as a space.
WORDS = {
    "he": {"sort": "מיון: שם, מא׳ עד ת׳", "beta": "בטא", "works": "עובד טוב", "now": "השפה הוחלפה לעברית.",
           "download": "מוריד את אפליקציה 3", "dark": "ערכת הנושא הוחלפה לכהה"},
    "en": {"sort": "Sort: Name, A to Z", "beta": "beta", "works": "Works well", "now": "The language is now English.",
           "download": "Downloading App 3", "dark": "The theme changed to dark"},
    "fr": {"sort": "Tri : Nom, De A à Z", "beta": "bêta", "works": "Fonctionne bien", "now": "La langue est maintenant le français.",
           "download": "Téléchargement d’Application 3", "dark": "Le thème est passé au mode sombre"},
}


def plain(text):
    return text.replace("\u00a0", " ")


def screenshot_ui(name, language="he"):
    path = out / (name + ".png")
    proc = subprocess.run([str(Path(args.desktop).resolve()), "--root", str(root), "--smoke-output", str(path), "--language", language], timeout=60)
    assert proc.returncode == 0 and path.stat().st_size > 10_000
    metadata = json.loads(Path(str(path) + ".json").read_text(encoding="utf-8"))
    assert metadata["WindowRendered"] and metadata["SettingsRendered"] and metadata["LightThemeRendered"] and metadata.get("DarkThemeRendered") is True
    # Every card shows its mark control; Settings shows the compatibility list switch.
    assert metadata.get("MarkButtonsRendered") == metadata["LibraryCount"], metadata
    assert metadata.get("CompatListSwitchRendered") is True, metadata
    # Marks are not sent before the user agreed.
    assert metadata.get("SendMarks") == "off", metadata
    # The order of the apps (by name until the user chooses) and the icon grid: every app as an icon, then the cards again.
    arranged = metadata["Arrangement"]
    assert plain(arranged["SortName"]).startswith(WORDS[language]["sort"]) and arranged["Icons"] == metadata["LibraryCount"], arranged
    assert arranged["IconRendered"] and arranged["SortNoteShown"] and arranged["BackToCards"], arranged
    for shot in (".sorted.png", ".icons.png", ".icons.dark.png"):
        assert Path(str(path) + shot).stat().st_size > 10_000, shot
    # The update offer (made up: nothing is requested) with its button, in light and dark; the beta number is shown, in a beta.
    assert metadata.get("UpdateOfferRendered") is True and (WORDS[language]["beta"] in metadata["Version"]) == BETA, metadata
    # The store: nothing is fetched before the user agrees; then seven tested apps of nine (made up) are shown.
    assert metadata.get("StoreWelcomeRendered") is True and metadata.get("StoreCards") == 7, metadata
    assert not (root / "store" / "catalog.json").exists()
    # A running download is in sight wherever the list is scrolled (beta 5 showed it under the last card).
    assert metadata.get("StoreProgressInSight") is True, metadata
    assert metadata.get("StoreSearchInSight") is True, metadata  # with the list scrolled to its end
    # Ten small touchpad messages scroll as far as the mouse notch they add up to, not ten notches.
    assert metadata["WheelMouse"] >= 16 and abs(metadata["WheelTouchpad"] - metadata["WheelMouse"]) < 2, metadata
    # microG: its switch is shown, off, and nothing of it is on the disk.
    assert metadata.get("MicroGOffByDefault") is True and metadata.get("MicroGAccountHidden") is True and metadata.get("MicroGAccountRendered") is True and not (root / "microg").exists(), metadata
    # The open source licences: the file beside the program, and the button on the terms (only there) that opens it.
    shown = metadata["Licences"]
    assert shown["ButtonOnTerms"] and not shown["ButtonOnPrivacy"] and shown["Components"] > 90, shown
    # The legal texts are laid out as documents, with headings that a screen reader can go through.
    assert shown["LegalHeadings"] == [14, 3, 4] and shown["LegalRendered"], shown
    assert shown["ListFocused"] and shown["FdkAac"] and shown["LongestShown"] and shown["LightRendered"] and shown["DarkRendered"], shown
    # The list of changes: its button in the settings, this version's after an update, and all of them.
    changes = metadata["ReleaseNotes"]
    assert changes["ButtonInSettings"] and changes["AllOffered"] and len(changes["AfterUpdate"]) == 1, changes
    assert changes["All"][0] == changes["AfterUpdate"][0] and changes["All"][-1] == "0.2.0-beta.5" and changes["Changes"] > 15, changes
    assert changes["LightRendered"] and changes["DarkRendered"], changes
    # WCAG 1.4.3 (IS 5568, level AA): text on every button, in light and dark.
    assert 4.5 <= metadata["LowestButtonTextContrast"] < 21.1, metadata["LowestButtonTextContrast"]
    assert metadata["LowestToolTipContrast"] >= 4.5, metadata["LowestToolTipContrast"]
    for shot in (".settings-update.png", ".settings-update.dark.png"):
        assert Path(str(path) + shot).stat().st_size > 10_000, shot
    # The language of the run, and the switch to each of the others in the open window: nothing is left in the language before,
    # and the window turns around.
    assert metadata["Language"] == language and [x["Language"] for x in metadata["Languages"]] == [x for x in LANGUAGES if x != language] + [language], metadata["Languages"]
    for shown in metadata["Languages"]:
        assert not shown["Left"] and shown["Texts"] > 60 and plain(shown["Status"]) == WORDS[shown["Language"]]["now"], shown
        assert shown["RightToLeft"] is shown["SidebarOnTheRight"] is (shown["Language"] == "he"), shown
    return metadata


SCREENS = ["first run", "empty library", "library", "sidebar", "library, nothing found", "apps as icons", "an app that does not open", "library after a crash", "library after an app that needs Google", "library with apps in the background", "library with updates of apps", "sidebar with updates of apps", "app details", "remove an app",
           "problem report", "works report", "sending marks", "install", "install, a file that was refused", "install, while a file is checked", "install, before it is added",
           "store, first visit", "store", "status bar", "store, nothing found", "a site in the store", "a site without a browser", "install, a file from a site", "install, another signer, asked by an app",
           "install, a part of an app", "settings", "terms", "accessibility statement", "open source licences", "list of changes",
           "changes after an update", "an error", "a new version", "a question", "the question about ads", "agreeing to a check of sites", "my sites", "my apps", "locking the blocking", "settings, the blocking is locked", "agreeing to a Google account", "notifications of closed apps", "settings in the smallest window", "library in the smallest window",
           "apps as icons in the smallest window", "library with large text", "apps as icons with large text", "store with large text", "settings with large text", "problem report with large text", "a deletion with large text"]
# What a screen reader must be told without being asked: a crash, errors, progress (not every percent), results.
ANNOUNCED = {
    "he": ["נסגרה באופן לא צפוי", "לא ניתן לקרוא את הקובץ", "בודק שלמות קובץ", "החתימות של כל חלקי החבילה אומתו", "לא נמצאו אפליקציות",
           "סומנה כ״עובד טוב״", "אינה חבילת מנוע שלמה", "24% מתוך", "בוטלה", "מוריד את העדכון… 10%", "זו הגרסה העדכנית ביותר",
           "הרשימה מסודרת לפי תאריך התקנה, מהחדש לישן", "הרשימה מסודרת לפי גודל", "האפליקציות מוצגות כסמלים"],
    "en": ["closed unexpectedly", "The file could not be read", "Checking the file’s integrity", "The signatures of all the bundle’s parts were verified", "No apps match",
           "was marked as “Works well”", "is not a complete engine package", "24% of", "was cancelled", "Downloading the update… 10%", "This is the latest version",
           "The list is sorted by Date installed: Newest first", "The list is sorted by Size", "The apps are shown as icons"],
    "fr": ["s’est fermée de façon inattendue", "Impossible de lire le fichier", "Vérification de l’intégrité du fichier", "Les signatures de tous les éléments du lot sont vérifiées", "Aucune application ne correspond",
           "est marquée « Fonctionne bien »", "n’est pas un moteur complet", "24 % sur", "est annulé", "Téléchargement de la mise à jour… 10 %", "C’est la dernière version",
           "La liste est triée par Date d’installation : De la plus récente", "La liste est triée par Taille", "Les applications sont affichées en icônes"],
}


def require_accessible_ui(language):
    """Every screen and dialog, with made-up apps (AccessibilityAudit.cs, MainWindow.Accessibility.cs): names, headings, texts that
    are not exposed, contrast (light, dark, high contrast), focus order from right to left (left to right in English and French), every control reached with Tab,
    nothing that loses or traps the focus, visible focus, target size, Enter and Esc, and where the focus is afterwards."""
    path = out / ("accessibility.json" if language == "he" else "accessibility.%s.json" % language)
    path.unlink(missing_ok=True)
    command = [str(Path(args.desktop).resolve()), "--root", str(out / ("accessibility profile " + language)), "--accessibility-output", str(path), "--language", language]
    # Microsoft's rules too, over each screen as it stands (once: the languages have the same controls).
    axe, scan, scanned = args.axe and language == "he", out / "accessibility-scan.txt", out / "axe.json"
    for left in (scan, scanned) if axe else ():
        left.unlink(missing_ok=True)
    proc = subprocess.Popen(command + (["--accessibility-scan", str(scan)] if axe else []))
    scanner = subprocess.Popen([str(Path(args.axe).resolve()), str(proc.pid), str(scan), str(scanned)]) if axe else None
    try:
        proc.wait(timeout=1200 if axe else 240)
        assert scanner is None or scanner.wait(timeout=60) == 0, "the scanner failed"
    finally:
        for running in filter(None, (proc, scanner)):
            if running.poll() is None:
                running.kill()
    error = Path(str(path) + ".error.txt")
    assert proc.returncode == 0, error.read_text(encoding="utf-8") if error.exists() else proc.returncode
    result = json.loads(path.read_text(encoding="utf-8"))
    problems = [screen["Screen"] + ": " + problem for screen in result["Screens"] for problem in screen["Problems"]] + result["Focus"]
    assert not problems, "\n".join([language + ":"] + problems)
    assert result["Complete"] is True and [x["Screen"] for x in result["Screens"]] == SCREENS, [x["Screen"] for x in result["Screens"]]
    if axe:
        scans = json.loads(scanned.read_text(encoding="utf-8"))
        assert [x["Screen"] for x in scans] == SCREENS and all(x["Windows"] and not x["Failed"] for x in scans), [(x["Screen"], x["Windows"], x["Failed"]) for x in scans if x["Failed"] or not x["Windows"]]
        # Named with its size but not counted: the part of WPF's own scroll bar between its arrow and its thumb, which is as high as
        # the page is scrolled. The wheel, the keys, the arrows and the thumb all do what it does. Anything else is a failure.
        def scroll_bar_part(p):
            return (p["Rule"], p["ClassName"]) == ("BoundingRectangleSizeReasonable", "RepeatButton") and p["AutomationId"] in ("PageUp", "PageDown", "PageLeft", "PageRight") \
                and p["Parent"] in ("VerticalScrollBar", "HorizontalScrollBar")
        def told(screen, p):
            return "%s: %s: %s %s %r in %r, %s" % (screen, p["Rule"], p["ControlType"], p["AutomationId"] or p["ClassName"], p["Name"], p["Parent"], p["Bounds"])
        found = [(x["Screen"], p) for x in scans for p in x["Problems"]]
        print("Axe.Windows, %d screens in %d ms; not counted (WPF's own scroll bar): %s" % (len(scans), sum(x["Milliseconds"] for x in scans), [told(s, p) for s, p in found if scroll_bar_part(p)]), flush=True)
        broken = [told(s, p) for s, p in found if not scroll_bar_part(p)]
        assert not broken, "Axe.Windows:\n" + "\n".join(broken)
    # The walk itself is not empty: each screen has controls, and the busy ones as many as they show.
    stops = {x["Screen"]: x["TabStops"] for x in result["Screens"]}
    assert min(stops.values()) >= 1 and stops["library"] > 25 and stops["app details"] > 30 and stops["settings"] > 20 and stops["store"] > 60, stops
    # The icons are one stop with the arrows inside; 200 of them are drawn at once (they are not virtualised).
    assert 8 < stops["apps as icons"] < 20, stops
    assert 0 < result["ManyAppsMilliseconds"] < 2000, result["ManyAppsMilliseconds"]
    unsaid = [x for x in ANNOUNCED[language] if not any(x in plain(said) for said in result["Announced"])]
    assert not unsaid and sum(WORDS[language]["download"] in plain(x) for x in result["Announced"]) <= 4, (unsaid, result["Announced"])
    return {"screens": len(SCREENS), "milliseconds_for_200_icons": result["ManyAppsMilliseconds"], "controls": sum(x["Controls"] for x in result["Screens"]), "tab_stops": sum(stops.values()), "announced": result["Announced"]}


def require_accessible_from_outside(version, language):
    """scripts/uia-audit.cs: names of all controls on the four pages, real Tab keys around the window, and an announcement.
    The language is the one the user's settings say."""
    profile = out / ("accessibility from outside " + language)
    profile.mkdir(exist_ok=True)
    # As a user who finished the first run and turned the daily requests off. The order and the look are damaged: only they are lost.
    (profile / "desktop-ui.json").write_text(json.dumps({"FirstRunCompleted": True, "AutoUpdatesEnabled": False, "CompatibilityListEnabled": False, "LastSeenVersion": version, "Language": language,
                                                         "AppSort": {"Key": 1}, "AppsLook": "wheel"}), encoding="utf-8")
    script = out / "uia-audit.ps1"
    script.write_text("""param([int]$Process)
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$code = [IO.File]::ReadAllText('%s', [Text.Encoding]::UTF8)
Add-Type -TypeDefinition $code -ReferencedAssemblies UIAutomationClient, UIAutomationTypes, WindowsBase
[UiaAudit]::Run($Process, @('LibraryNav', 'StoreNav', 'InstallNav', 'SettingsNav'), 'ThemeDarkRadio', 20)
""" % str(Path(__file__).resolve().with_name("uia-audit.cs")).replace("'", "''"), encoding="utf-8-sig")
    manager = subprocess.Popen([str(Path(args.desktop).resolve()), "--root", str(profile)])
    try:
        proc = subprocess.run(["powershell", "-NoProfile", "-MTA", "-ExecutionPolicy", "Bypass", "-File", str(script), "-Process", str(manager.pid)],
                              capture_output=True, timeout=120)
    finally:
        manager.kill()
        manager.wait(timeout=20)
    lines = proc.stdout.decode("utf-8", "replace").lstrip("\ufeff").splitlines()
    (out / ("uia-audit.txt" if language == "he" else "uia-audit.%s.txt" % language)).write_text("\n".join(lines) + "\n" + proc.stderr.decode("utf-8", "replace"), encoding="utf-8")
    assert proc.returncode == 0, proc.stderr.decode("utf-8", "replace")
    assert not [x for x in lines if x.startswith("PROBLEM")], "\n" + "\n".join(lines)
    pages = {x.split()[1]: int(x.split()[2]) for x in lines if x.startswith("PAGE")}
    assert len(pages) == 4 and min(pages.values()) >= 8 and pages["SettingsNav"] > 25, pages
    assert any(x.startswith("SAID") and WORDS[language]["dark"] in plain(x) for x in lines), lines
    keys = next(x for x in lines if x.startswith("KEYS")).split()[1]
    # "none": Windows did not bring the window to the front, so no key was pressed. The walk inside the manager is still required.
    assert keys == "none" or int(keys) > 20, keys
    return {"pages": pages, "real_tab_keys": keys}


def require_site_pages(apk, language):
    """A site inside the store (SiteStoreView.xaml.cs, MainWindow.SiteCheck.cs), with the real WebView2 and two small servers on this
    computer in place of the site and of the address its files come from. No site is contacted: AndroDos takes no other address here."""
    good, asked = apk.read_bytes(), []
    page = """<!doctype html><title>page</title><body style="background:#dff">
<a id=foreign href="https://foreign.invalid/page">another site</a> <a id=away href=/away>another site after a redirect</a>
<a id=window href=/second target=_blank>new window</a> <a id=program href="androdos-check:run">program</a>
<a id=exe href=/setup.exe>exe</a> <a id=double href=/double>app.apk.exe</a> <a id=apk href=/app.apk>app</a>
<a id=moved href=/moved>app from another address</a> <a id=broken href=/broken.apk>damaged app</a>"""

    class Site(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked.append((self.server.server_port, self.path))
            name, body, kind = None, page.encode(), "text/html; charset=utf-8"
            place = self.path.split("?")[0]
            if place in ("/away", "/moved"):
                self.send_response(302)
                self.send_header("Location", "http://127.0.0.1:%d/%s" % (files.server_port, "page" if place == "/away" else "app.apk"))
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            if place == "/setup.exe": name, body = "setup.exe", b"MZ not a program"
            if place == "/double": name, body = "app.apk.exe", b"MZ not a program"
            if place == "/app.apk": name, body = "RPN app.apk", good
            if place == "/broken.apk": name, body = "broken.apk", good[:1000] + b"changed" + good[1007:]
            if name: kind = "application/vnd.android.package-archive" if name.endswith(".apk") else "application/octet-stream"
            self.send_response(200)
            self.send_header("Content-Type", kind)
            self.send_header("Content-Length", str(len(body)))
            if name: self.send_header("Content-Disposition", 'attachment; filename="%s"' % name)
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_): pass

    site, files = (http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site) for _ in range(2))
    for server in (site, files): threading.Thread(target=server.serve_forever, daemon=True).start()
    path = out / ("site.%s.json" % language)
    path.unlink(missing_ok=True)
    home = "http://127.0.0.1:%d/" % site.server_port
    try:
        proc = subprocess.run([str(Path(args.desktop).resolve()), "--root", str(out / ("site profile " + language)), "--site-output", str(path), "--site-address", home, "--language", language], timeout=400)
        error = Path(str(path) + ".error.txt")
        assert proc.returncode == 0, (error.read_text(encoding="utf-8") if error.exists() else proc.returncode, json.loads(path.read_text(encoding="utf-8")) if path.exists() else None, asked)
        # Any other address is refused before anything is opened.
        for other in ("https://example.com/", "http://192.0.2.1/", "http://127.0.0.1@example.com/"):
            refused = out / "site-refused.json"
            assert subprocess.run([str(Path(args.desktop).resolve()), "--root", str(out / "site profile refused"), "--site-output", str(refused), "--site-address", other], timeout=60).returncode == 1, other
            assert "Not a server on this computer" in Path(str(refused) + ".error.txt").read_text(encoding="utf-8")
    finally:
        for server in (site, files): server.shutdown(); server.server_close()
    result = json.loads(path.read_text(encoding="utf-8"))
    assert result["Complete"] is True, result
    # Nothing before the click; then the site's own search for the typed words, as one value.
    assert result["DataBeforeClick"] is False and result["FirstAddress"] == home + "search?q=clock%20%26%20%3Cb%3E", result
    assert next(x for x in asked if x[0] == site.server_port)[1] == "/search?q=clock%20%26%20%3Cb%3E", asked
    assert "clock & <b>" in result["RowText"] and "clock & <b>" in result["ButtonName"], result
    # Other sites: only in the user's browser, once for each click, and none of what the page tried by itself.
    assert result["Outside"] == ["https://foreign.invalid/page", "http://127.0.0.1:%d/page" % files.server_port], result
    assert result["AfterForeignLink"].startswith(home) and result["AfterForeignRedirect"].startswith(home) and result["AfterPopup"] == home + "second", result
    # Files: no program, no file without a click; the app comes to the page before the installation and is deleted after it.
    assert result["StagedAfterRefusals"] == 0 and len(result["Asked"]) == 1 and result["Permission"].startswith("denied"), result
    assert result["Package"] == result["RedirectedPackage"] == "com.ath0.rpn" and result["StagedWhileReviewed"] == 1, result
    assert result["Origin"] and "127.0.0.1" in result["OriginFrom"] and "RPN app.apk" in result["ProgressSaid"], result
    assert result["RefusedFile"] and result["StagedAfterLeaving"] == result["StagedAfterRefusedFile"] == result["StagedAtEnd"] == 0, result
    assert result["WordsKept"] and result["NoBrowserShown"], result
    # "none": Windows did not bring the window to the front, so no click was made.
    assert result["MousePlace"] in ("left", "none"), result["MousePlace"]
    for shot in (".results.png", ".around.png", ".page.png", ".install.png", ".no-browser.png"):
        assert Path(str(path) + shot).stat().st_size > 1_000, shot
    return {x: result[x] for x in ("BrowserVersion", "MousePlace", "FirstAddress", "Outside", "Permission")}


def require_marked_ui(name, metadata, app, language="he"):
    """The marked app's card (light, dark), details mark choices and the works report dialog (light, dark)."""
    card = metadata.get("MarkedCard")
    assert metadata.get("MarkedAppCount") == 1 and card, metadata
    assert card["Mark"] == "Works" and card["StatusText"] == WORDS[language]["works"], card
    assert card["CardLightRendered"] and card["CardDarkRendered"], card
    assert card["DetailsMarkChoicesRendered"] and card["DetailsCheckedMark"] == "Works", card
    assert card["WorksDialogLightRendered"] and card["WorksDialogDarkRendered"] and card["WorksDialogFields"] == 9, card
    payload = json.loads(card["WorksDialogPayload"])
    assert list(payload) == ["appLabel", "appPackage", "versionCode", "versionName", "signerSha256", "mark",
                             "windows", "managerVersion", "engineVersion"], payload
    identity = app["Identity"]
    assert payload["appPackage"] == identity["Package"] and payload["versionCode"] == str(identity["VersionCode"]), payload
    assert payload["signerSha256"] == identity["Signers"] and payload["mark"] == "works" and payload["windows"].startswith("Windows "), payload
    assert payload["engineVersion"] == "bundle", payload
    # The window mode card: five choices, phone checked, reset enabled (a kept size exists).
    assert card["WindowModeChoicesRendered"] and card["WindowModeChecked"] == "Phone" and card["WindowResetEnabled"], card
    assert card["WindowModeCardLightRendered"] and card["WindowModeCardDarkRendered"], card
    # The microphone, location, camera and Bluetooth: this app requests none, so nothing can be chosen; with made-up
    # requests and decisions each row shows its choice.
    assert card["DevicesUnrequested"] == "" and card["DevicesCardRendered"], card
    assert card["Devices"] == "microphone=allowed location=denied camera=ask bluetooth=allowed", card
    # Files of pictures for the webcam's place: one held sideways, a see-through one, a large one, and a text.
    assert card["PictureFiles"] == "turned 32x64 100 001; clear 111 010; large 1920x480; refused", card["PictureFiles"]
    # Notifications: an app for API 32 may show them until its user says no; one for API 33 asks.
    assert card["Notifications"] == "allowed/denied=allowed" and card["NotificationsAsked"] == "ask/allowed/denied=ask", card
    # Keeping the app running in the background: off until the user turns it on, kept in the engine's file, Close while
    # it runs so, off again; an engine that cannot do it leaves the switch disabled. Then the list on the apps page.
    assert card["KeepRunning"] == "off on=True on,close off=False off,disabled", card
    assert card["InBackground"] == app["DisplayName"] + "|" and card["BackgroundRendered"], card
    text = card["WorksDialogPayload"]
    assert app["Id"] not in text and app["Sha256"] not in text and str(root) not in text, "an identifier is in the works report"
    # Whole windows are large PNGs; a card crop is small (about 240 x 170 pixels, 8-10 KB).
    for suffix, min_width, min_height, min_bytes in ((".card.light.png", 200, 120, 3_000), (".card.dark.png", 200, 120, 3_000),
                                                    (".details.png", 800, 600, 10_000), (".works-dialog.light.png", 480, 450, 10_000),
                                                    (".works-dialog.dark.png", 480, 450, 10_000), (".details-window.png", 800, 600, 10_000),
                                                    (".crash.png", 800, 600, 10_000), (".report-dialog.png", 480, 400, 10_000),
                                                    (".window-mode.light.png", 400, 150, 3_000), (".window-mode.dark.png", 400, 150, 3_000),
                                                    (".devices.light.png", 400, 300, 3_000), (".devices.dark.png", 400, 300, 3_000),
                                                    (".background.light.png", 400, 120, 3_000), (".background.dark.png", 400, 120, 3_000),
                                                    (".background-apps.light.png", 400, 60, 2_000), (".background-apps.dark.png", 400, 60, 2_000),
                                                    (".background-apps.png", 800, 600, 10_000)):
        shot = out / (name + ".png" + suffix)
        assert shot.exists(), shot
        data = shot.read_bytes()
        assert data[:8] == b"\x89PNG\r\n\x1a\n" and data[12:16] == b"IHDR", shot
        width, height = struct.unpack(">II", data[16:24])
        assert width >= min_width and height >= min_height and len(data) > min_bytes, (shot, width, height, len(data))
    return card


try:
    summary["empty_ui"] = screenshot_ui("androdos-empty")
    summary["empty_ui_in_other_languages"] = [screenshot_ui("androdos-empty." + x, x) for x in LANGUAGES[1:]]
    apk = out / "RPN original.apk"
    expected = "52e1f234710ebdf087e6760d0a0e4ff5d969f142b44ab61d1ce05ff526bd2bda"
    last_error = None
    for base in ["https://f-droid.org/repo/", "https://ftp.fau.de/fdroid/repo/"]:
        try:
            urllib.request.urlretrieve(base + "com.ath0.rpn_18.apk", apk)
            assert hashlib.sha256(apk.read_bytes()).hexdigest() == expected
            last_error = None
            break
        except Exception as error:
            last_error = error
    if last_error:
        raise last_error
    identity = json.loads(command("verify", str(apk)).stdout)
    # Same facts the previously pinned external verifier reported for this APK.
    # RPN requests VIBRATE only, so it would run without network access.
    assert identity == {"Package": "com.ath0.rpn", "VersionCode": 18, "VersionName": "2.0.4",
                        "Signers": "79c38d747ee9775d40a7d6911b31a0ccc7ce61c31b1d9bdef083723ec01e9ebb",
                        "Scheme": 3, "Abis": "", "MinSdk": 15, "TargetSdk": 32, "Internet": False}, identity
    summary["own_verifier_identity"] = identity
    # Valid ZIP and same manifest, but an invalidated APK signature.
    changed = out / "modified.apk"
    changed.write_bytes(apk.read_bytes())
    with zipfile.ZipFile(changed, "a") as archive:
        archive.writestr("assets/androdos-negative-control.txt", "deliberately altered")
    command("verify", str(changed), success=False)
    flipped = bytearray(apk.read_bytes()); flipped[1000] ^= 1
    (out / "flipped.apk").write_bytes(bytes(flipped))
    assert "do not match the signed digest" in command("verify", str(out / "flipped.apk"), success=False).stderr
    summary["modified_signature_blocked"] = True
    refused = command("import", str(apk), success=False)
    assert "engine is not configured" in refused.stderr, refused.stderr
    assert json.loads(command("list").stdout) == []
    summary["import_without_engine_refused"] = True
    # The engine bundle layout with placeholder contents: AndroDos.Engine.exe,
    # runtime\, framework.jar and its SHA-256. An incomplete bundle is refused.
    bundle = out / "placeholder engine bundle"
    (bundle / "runtime").mkdir(parents=True, exist_ok=True)
    (bundle / "AndroDos.Engine.exe").write_text("placeholder: not an engine", encoding="utf-8")
    (bundle / "framework.jar").write_bytes(b"placeholder framework")
    assert "framework.jar.sha256" in command("configure-engine", str(bundle), success=False).stderr
    (bundle / "framework.jar.sha256").write_text(hashlib.sha256(b"placeholder framework").hexdigest() + "  framework.jar\n", encoding="utf-8")
    configured = json.loads(command("configure-engine", str(bundle)).stdout)
    assert configured["Configured"] and configured["FrameworkSha256"] == hashlib.sha256(b"placeholder framework").hexdigest(), configured
    summary["engine_bundle"] = "placeholder layout (engine runs are qualified in the engine workflows)"
    negative = command("import", str(changed), success=False)
    assert "signature verification failed" in negative.stderr
    app = json.loads(command("import", str(apk)).stdout)
    assert app["Identity"]["Package"] == "com.ath0.rpn" and app["Identity"]["Internet"] is False
    assert app["Engine"] == 2 and app["Sha256"] == expected
    summary["verified_import"] = app
    assert len(json.loads(command("list").stdout)) == 1
    summary["populated_ui"] = screenshot_ui("androdos-library")
    assert summary["populated_ui"]["LibraryCount"] == 1 and summary["populated_ui"]["MarkedAppCount"] == 0
    # The user's own mark: stored in the catalog by name, rendered by the manager, cleared again.
    marked = json.loads(command("mark", app["Id"], "works").stdout)
    assert marked["Mark"] == "Works" and marked["Id"] == app["Id"], marked
    command("mark", app["Id"], "excellent", success=False)
    # The window mode: phone, stored by name; a kept window size where the engine keeps it
    # (DATA_ROOT\ID\window-placement.txt, written by run-app after the user resized the window).
    windowed = json.loads(command("window", app["Id"], "phone").stdout)
    assert windowed == {"Id": app["Id"], "Window": "Phone", "Engine": "phone"}, windowed
    assert json.loads(command("list").stdout)[0]["Window"] == "Phone"
    command("window", app["Id"], "maximized", success=False)
    placement = root / "data" / app["Id"] / "window-placement.txt"
    placement.write_text("androdos-window-placement 1 mode=phone x=40 y=30 width=500 height=640 dpi=96\n", encoding="utf-8")
    summary["marked_ui"] = screenshot_ui("androdos-marked")
    summary["marked_ui_checked"] = require_marked_ui("androdos-marked", summary["marked_ui"], app)
    summary["marked_ui_in_other_languages"] = {x: require_marked_ui("androdos-marked." + x, screenshot_ui("androdos-marked." + x, x), app, x) for x in LANGUAGES[1:]}
    # The user's decisions about the PC's devices, in the file the engine reads (engine/src/device_access.cpp).
    decided = root / "data" / app["Id"] / "device-access.txt"
    assert json.loads(command("device", app["Id"]).stdout) == {"microphone": "unasked", "location": "unasked", "camera": "unasked", "bluetooth": "unasked"} and not decided.exists()
    command("device", app["Id"], "camera", "denied")
    assert json.loads(command("device", app["Id"], "microphone", "allowed").stdout) == {"microphone": "allowed", "location": "unasked", "camera": "denied", "bluetooth": "unasked"}
    assert decided.read_bytes() == b"microphone=allowed\ncamera=denied\n"
    command("device", app["Id"], "screen", "allowed", success=False)
    command("device", app["Id"], "camera", "ask")
    command("device", app["Id"], "microphone", "ask")
    assert decided.read_bytes() == b""
    summary["device_decisions_round_trip"] = True
    # Notifications, in the file the engine reads (engine/src/notifications.cpp).
    decided = root / "data" / app["Id"] / "notifications.txt"
    assert json.loads(command("notifications", app["Id"]).stdout) == {"notifications": "allowed"} and not decided.exists()
    assert json.loads(command("notifications", app["Id"], "denied").stdout) == {"notifications": "denied"}
    assert decided.read_bytes() == b"notifications=denied\n"
    command("notifications", app["Id"], "maybe", success=False)
    assert json.loads(command("notifications", app["Id"], "ask").stdout) == {"notifications": "allowed"} and not decided.exists()
    summary["notification_decision_round_trip"] = True
    # What the X of the app's window does, in the file the engine reads (engine/src/background_text.cpp).
    decided = root / "data" / app["Id"] / "background.txt"
    state = {"KeepsRunning": False, "Running": False, "Hidden": False}
    def background(*arguments):
        said = json.loads(command("background", app["Id"], *arguments).stdout)
        return {x: said[x] for x in state}
    assert background() == state and not decided.exists()
    assert background("on") == {**state, "KeepsRunning": True} and decided.read_bytes() == b"close=background\n"
    command("background", app["Id"], "maybe", success=False)
    assert background("off") == state and not decided.exists()
    summary["background_choice_round_trip"] = True
    reset = json.loads(command("window", app["Id"], "reset").stdout)
    assert reset == {"Id": app["Id"], "Window": "Phone", "PlacementReset": True} and not placement.exists(), reset
    assert json.loads(command("window", app["Id"], "reset").stdout)["PlacementReset"] is False
    assert json.loads(command("window", app["Id"], "auto").stdout)["Engine"] == "auto"
    assert "Window" not in json.loads(command("list").stdout)[0]
    summary["window_mode_round_trip"] = True
    cleared = json.loads(command("mark", app["Id"], "clear").stdout)
    assert "Mark" not in cleared and "Mark" not in json.loads(command("list").stdout)[0], cleared
    summary["user_mark_round_trip"] = True
    # Tamper with the managed snapshot and confirm failure before runtime start.
    cached = root / "apks" / (app["Sha256"] + ".apk")
    original = cached.read_bytes()
    cached.write_bytes(b"tampered")
    blocked = command("launch", app["Id"], success=False)
    assert "has changed" in blocked.stderr
    assert not list((root / "logs").glob("*-launch-*")), "The engine was started for a changed APK"
    cached.write_bytes(original)
    summary["stored_apk_tampering_blocked"] = True
    command("diagnostics", str(out / "diagnostics.json"))
    assert "com.ath0.rpn" not in (out / "diagnostics.json").read_text()
    assert json.loads((out / "diagnostics.json").read_text(encoding="utf-8"))["EngineConfigured"] is True
    # Removing an app takes its data and its stored APK with it, as a phone uninstalls.
    data = root / "data" / app["Id"]
    data.mkdir(parents=True, exist_ok=True)
    (data / "left.txt").write_text("the app's file", encoding="utf-8")
    command("remove", app["Id"])
    assert json.loads(command("list").stdout) == []
    assert not cached.exists() and not data.exists(), "Removing an app left its files"
    summary["library_removal_deletes_app_files"] = True
    # The store against the real F-Droid: the signed index, a search, and an app downloaded, checked and imported.
    refreshed = json.loads(command("store", "refresh").stdout)
    assert refreshed["Apps"] > 3000, refreshed
    found = {x["Package"]: x for x in json.loads(command("store", "search", "olauncher").stdout)}
    offered = found["app.olauncher"]
    bought = json.loads(command("store", "install", "app.olauncher").stdout)
    assert bought["Sha256"] == offered["Sha256"] and bought["Identity"]["Signers"] == offered["Signer"], (offered, bought)
    assert (root / "apks" / (offered["Sha256"] + ".apk")).stat().st_size == offered["Bytes"]
    command("store", "install", "org.example.not.there", success=False)
    # The second source: its own signed list, and an app that only it has.
    assert not refreshed["Failed"] and refreshed["Sources"]["izzy"] > 900 and refreshed["Apps"] < sum(refreshed["Sources"].values()), refreshed
    second = command("store", "install", "moe.henry_zhr.force_dark")
    assert json.loads(second.stdout)["Identity"]["Package"] == "moe.henry_zhr.force_dark", second.stdout
    summary["store"] = {"apps": refreshed["Apps"], "sources": refreshed["Sources"], "timestamp": refreshed["Timestamp"], "installed": offered["Package"], "version": offered["Version"]}
    summary["site_in_the_store"] = {x: require_site_pages(apk, x) for x in ("he", "en")}
    # All three languages before it fails: a run on Windows tells everything it found.
    summary["accessibility"], problems = {}, []
    for x in LANGUAGES:
        try:
            summary["accessibility"][x] = require_accessible_ui(x)
        except AssertionError as error:
            problems.append(str(error))
    assert not problems, "\n".join(problems)
    summary["accessibility_from_outside"] = {x: require_accessible_from_outside(summary["empty_ui"]["ReleaseNotes"]["All"][0], x) for x in LANGUAGES}
    summary["success"] = True
finally:
    (out / "summary.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
