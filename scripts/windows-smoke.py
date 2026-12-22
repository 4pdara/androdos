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
No accounts, no mock verifier.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import urllib.request
import zipfile

parser = argparse.ArgumentParser()
parser.add_argument("--cli", required=True)
parser.add_argument("--desktop", required=True)
parser.add_argument("--output", required=True)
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


def screenshot_ui(name):
    path = out / (name + ".png")
    proc = subprocess.run([str(Path(args.desktop).resolve()), "--root", str(root), "--smoke-output", str(path)], timeout=60)
    assert proc.returncode == 0 and path.stat().st_size > 10_000
    metadata = json.loads(Path(str(path) + ".json").read_text(encoding="utf-8"))
    assert metadata["WindowRendered"] and metadata["SettingsRendered"] and metadata["LightThemeRendered"] and metadata.get("DarkThemeRendered") is True
    # Every card shows its mark control; Settings shows the compatibility list switch.
    assert metadata.get("MarkButtonsRendered") == metadata["LibraryCount"], metadata
    assert metadata.get("CompatListSwitchRendered") is True, metadata
    # The update offer (made up: nothing is requested) with its button, in light and dark; the beta number is shown.
    assert metadata.get("UpdateOfferRendered") is True and "בטא" in metadata["Version"], metadata
    # The store: nothing is fetched before the user agrees; then seven tested apps of nine (made up) are shown.
    assert metadata.get("StoreWelcomeRendered") is True and metadata.get("StoreCards") == 7, metadata
    assert not (root / "store" / "catalog.json").exists()
    # A running download is in sight wherever the list is scrolled (beta 5 showed it under the last card).
    assert metadata.get("StoreProgressInSight") is True, metadata
    # Ten small touchpad messages scroll as far as the mouse notch they add up to, not ten notches.
    assert metadata["WheelMouse"] >= 16 and abs(metadata["WheelTouchpad"] - metadata["WheelMouse"]) < 2, metadata
    # microG: its switch is shown, off, and nothing of it is on the disk.
    assert metadata.get("MicroGOffByDefault") is True and not (root / "microg").exists(), metadata
    # The open source licences: the file beside the program, and the button on the terms (only there) that opens it.
    shown = metadata["Licences"]
    assert shown["ButtonOnTerms"] and not shown["ButtonOnPrivacy"] and shown["Components"] > 90, shown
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
    return metadata


def require_marked_ui(name, metadata, app):
    """The marked app's card (light, dark), details mark choices and the works report dialog (light, dark)."""
    card = metadata.get("MarkedCard")
    assert metadata.get("MarkedAppCount") == 1 and card, metadata
    assert card["Mark"] == "Works" and card["StatusText"] == "עובד טוב", card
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
    # The microphone, location and camera: this app requests none, so nothing can be chosen; with made-up
    # requests and decisions each row shows its choice.
    assert card["DevicesUnrequested"] == "" and card["DevicesCardRendered"], card
    assert card["Devices"] == "microphone=allowed location=denied camera=ask", card
    # Notifications: an app for API 32 may show them until its user says no; one for API 33 asks.
    assert card["Notifications"] == "allowed/denied=allowed" and card["NotificationsAsked"] == "ask/allowed/denied=ask", card
    text = card["WorksDialogPayload"]
    assert app["Id"] not in text and app["Sha256"] not in text and str(root) not in text, "an identifier is in the works report"
    # Whole windows are large PNGs; a card crop is small (about 240 x 170 pixels, 8-10 KB).
    for suffix, min_width, min_height, min_bytes in ((".card.light.png", 200, 120, 3_000), (".card.dark.png", 200, 120, 3_000),
                                                    (".details.png", 800, 600, 10_000), (".works-dialog.light.png", 480, 450, 10_000),
                                                    (".works-dialog.dark.png", 480, 450, 10_000), (".details-window.png", 800, 600, 10_000),
                                                    (".crash.png", 800, 600, 10_000), (".report-dialog.png", 480, 400, 10_000),
                                                    (".window-mode.light.png", 400, 150, 3_000), (".window-mode.dark.png", 400, 150, 3_000),
                                                    (".devices.light.png", 400, 300, 3_000), (".devices.dark.png", 400, 300, 3_000)):
        shot = out / (name + ".png" + suffix)
        assert shot.exists(), shot
        data = shot.read_bytes()
        assert data[:8] == b"\x89PNG\r\n\x1a\n" and data[12:16] == b"IHDR", shot
        width, height = struct.unpack(">II", data[16:24])
        assert width >= min_width and height >= min_height and len(data) > min_bytes, (shot, width, height, len(data))
    return card


try:
    summary["empty_ui"] = screenshot_ui("androdos-empty")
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
    # The user's decisions about the PC's devices, in the file the engine reads (engine/src/device_access.cpp).
    decided = root / "data" / app["Id"] / "device-access.txt"
    assert json.loads(command("device", app["Id"]).stdout) == {"microphone": "unasked", "location": "unasked", "camera": "unasked"} and not decided.exists()
    command("device", app["Id"], "camera", "denied")
    assert json.loads(command("device", app["Id"], "microphone", "allowed").stdout) == {"microphone": "allowed", "location": "unasked", "camera": "denied"}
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
    summary["store"] = {"apps": refreshed["Apps"], "timestamp": refreshed["Timestamp"], "installed": offered["Package"], "version": offered["Version"]}
    summary["success"] = True
finally:
    (out / "summary.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
