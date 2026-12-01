"""Exercise the shipped CLI, the real pinned engine, and the rendered WPF UI.

No accounts. No mock engine in this test. Window evidence is distinct from
full calculator functionality, which this test does not claim.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import time
import urllib.request
import zipfile

parser = argparse.ArgumentParser()
parser.add_argument("--cli", required=True)
parser.add_argument("--desktop", required=True)
parser.add_argument("--output", required=True)
parser.add_argument("--engine", choices=["WinApk", "Gesher"], default="WinApk")
parser.add_argument("--gesher")
args = parser.parse_args()
out = Path(args.output).resolve()
out.mkdir(parents=True, exist_ok=True)
root = out / "test-profile with spaces שלום"
cli = [str(Path(args.cli).resolve()), "--root", str(root)]
summary = {}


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
    metadata = json.loads(Path(str(path) + ".json").read_text())
    assert metadata["WindowRendered"] and metadata["SettingsRendered"] and metadata["LightThemeRendered"]
    return metadata


def windows():
    found = []
    callback_type = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    @callback_type
    def callback(hwnd, _):
        if ctypes.windll.user32.IsWindowVisible(hwnd):
            text = ctypes.create_unicode_buffer(1024)
            ctypes.windll.user32.GetWindowTextW(hwnd, text, len(text))
            if text.value == "RPN":
                found.append(hwnd)
        return True

    ctypes.windll.user32.EnumWindows(callback, 0)
    return found


def capture_bmp(hwnd, target):
    user = ctypes.windll.user32
    gdi = ctypes.windll.gdi32
    user.GetWindowDC.restype = wt.HDC
    gdi.CreateCompatibleDC.restype = wt.HDC
    gdi.CreateCompatibleBitmap.restype = wt.HBITMAP
    gdi.SelectObject.restype = wt.HGDIOBJ
    gdi.GetDIBits.argtypes = [wt.HDC, wt.HBITMAP, wt.UINT, wt.UINT, ctypes.c_void_p, ctypes.c_void_p, wt.UINT]
    rect = wt.RECT()
    assert user.GetWindowRect(hwnd, ctypes.byref(rect))
    width, height = rect.right - rect.left, rect.bottom - rect.top
    assert 0 < width < 5000 and 0 < height < 5000
    dc = user.GetWindowDC(hwnd)
    memory = gdi.CreateCompatibleDC(dc)
    bitmap = gdi.CreateCompatibleBitmap(dc, width, height)
    previous = gdi.SelectObject(memory, bitmap)
    try:
        assert user.PrintWindow(hwnd, memory, 2), "PrintWindow did not capture the app"
        gdi.SelectObject(memory, previous)
        header = struct.pack("<IiiHHIIiiII", 40, width, height, 1, 32, 0, width * height * 4, 0, 0, 0, 0)
        info = ctypes.create_string_buffer(header)
        pixels = ctypes.create_string_buffer(width * height * 4)
        assert gdi.GetDIBits(memory, bitmap, 0, height, pixels, info, 0)
        target.write_bytes(struct.pack("<2sIHHI", b"BM", 54 + len(pixels), 0, 0, 54) + header + pixels.raw)
    finally:
        gdi.DeleteObject(bitmap)
        gdi.DeleteDC(memory)
        user.ReleaseDC(hwnd, dc)


try:
    summary["empty_ui"] = screenshot_ui("androdos-empty")
    command("setup-winapk")
    summary["pinned_runtime_download"] = True
    if args.engine == "Gesher":
        assert args.gesher, "--gesher must name the installed gesher-app.ps1"
        command("configure-gesher", str(Path(args.gesher).resolve()))
    summary["engine"] = args.engine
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
    app = json.loads(command("import", str(apk), args.engine).stdout)
    assert app["Identity"]["Package"] == "com.ath0.rpn"
    assert app["Sha256"] == expected
    assert len(app["Identity"]["Signers"]) == 64
    summary["verified_import"] = app
    assert len(json.loads(command("list").stdout)) == 1
    summary["populated_ui"] = screenshot_ui("androdos-library")
    assert summary["populated_ui"]["LibraryCount"] == 1
    # Valid ZIP and same manifest, but an invalidated APK signature.
    changed = out / "modified.apk"
    changed.write_bytes(apk.read_bytes())
    with zipfile.ZipFile(changed, "a") as archive:
        archive.writestr("assets/androdos-negative-control.txt", "deliberately altered")
    negative = command("import", str(changed), args.engine, success=False)
    assert "signature verification failed" in negative.stderr
    assert len(json.loads(command("list").stdout)) == 1
    summary["modified_signature_blocked"] = True
    launch_stdout = (out / "launch-stdout.txt").open("w", encoding="utf-8")
    launch_stderr = (out / "launch-stderr.txt").open("w", encoding="utf-8")
    launch = subprocess.Popen(cli + ["launch", app["Id"]], stdout=launch_stdout, stderr=launch_stderr)
    try:
        deadline = time.monotonic() + 60
        window = None
        while time.monotonic() < deadline:
            candidates = windows()
            if candidates:
                window = candidates[0]
                break
            if launch.poll() is not None:
                raise AssertionError("Launcher exited before an RPN window appeared")
            time.sleep(0.5)
        assert window, "No actual Android application window appeared"
        time.sleep(5)
        capture_bmp(window, out / "rpn-window.bmp")
        summary["android_window_observed"] = True
        summary["calculator_functionality"] = "not asserted; inspect captured window"
        ctypes.windll.user32.PostMessageW(window, 0x0010, 0, 0)
        launch.wait(timeout=30)
    finally:
        if launch.poll() is None:
            subprocess.run(["taskkill", "/PID", str(launch.pid), "/T", "/F"], capture_output=True)
        launch_stdout.close()
        launch_stderr.close()
    # Tamper with the managed snapshot and confirm failure before runtime start.
    cached = root / "apks" / (app["Sha256"] + ".apk")
    original = cached.read_bytes()
    cached.write_bytes(b"tampered")
    blocked = command("launch", app["Id"], success=False)
    assert "has changed" in blocked.stderr
    cached.write_bytes(original)
    summary["stored_apk_tampering_blocked"] = True
    command("diagnostics", str(out / "diagnostics.json"))
    assert "com.ath0.rpn" not in (out / "diagnostics.json").read_text()
    command("remove", app["Id"])
    assert json.loads(command("list").stdout) == []
    assert cached.exists()
    summary["library_removal_retains_engine_data"] = True
    summary["success"] = True
finally:
    (out / "summary.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
