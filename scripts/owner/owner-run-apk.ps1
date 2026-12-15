# SPDX-License-Identifier: Apache-2.0
# AndroDos owner test (M3): run an APK you extracted yourself from your own
# phone through run-app on this PC, and write a redacted report.
# Saved as UTF-8 with a byte-order mark (Windows PowerShell 5.1).
#
#   powershell -ExecutionPolicy Bypass -File .\owner-run-apk.ps1 -Apk C:\path\base.apk
#   powershell -ExecutionPolicy Bypass -File .\owner-run-apk.ps1 -Apk C:\path\folder-with-base-and-splits
#   powershell -ExecutionPolicy Bypass -File .\owner-run-apk.ps1 -Apk C:\path\base.apk C:\path\split_config.x86_64.apk
#
# The app opens in a window; use it, then close the window. The script waits
# for the engine to end and writes owner-apk-report.json next to this script:
# the package, its version, the APK's SHA-256, its native ABIs, the Google
# Play services parts its manifest and code name (push, Maps, sign-in,
# Play Integrity, SafetyNet), what the engine reported (AppContainer, exit,
# window, first frame, CPU time, memory) and the first failure, reduced to
# exception class names and code frames. Exception messages and every other
# log text are left out: they can hold your data. The report holds no user
# name, computer name or path.
#
# This script never uploads anything and opens no network connection itself.
# The app gets no network access unless you add -Internet (the Windows
# internetClient capability for its AppContainer); then it talks to its own
# servers as on a phone. The engine's full logs stay next to this script
# (owner-apk-*.log): they can hold your data; do not send them unless you
# have read them.
#
# A folder with base.apk and split APKs (as an app installed from Google Play
# is stored on the phone), or base.apk followed by its split APKs: run-app
# installs them together as PackageManager does (art/framework/SPLIT-APK.md):
# the set is checked (one package and versionCode, signatures that match,
# each split once, the splits the base requires), the splits' resources,
# code and native libraries are the app's. A set the engine refuses is
# reported (install_refused: PackageManager's status and message, file names
# only). The report lists every split.
#
# -AutoClose N (CI): click the middle of the window and press a key after N
# seconds, then close it, as a user would.
#
# -DataRoot <folder>: keep the apps' data there instead of
# %LOCALAPPDATA%\AndroDos owner apps (the installed product's own data folder).
param([Parameter(Mandatory=$true, Position=0)][string]$Apk, [switch]$Internet, [switch]$Fresh, [int]$AutoClose = 0, [string]$DataRoot = '',
      [Parameter(ValueFromRemainingArguments=$true)][string[]]$SplitApks = @())
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$engine = Join-Path $here 'engine\AndroDos.Engine.exe'
$runtime = Join-Path $here 'runtime'
$framework = Get-ChildItem -LiteralPath (Join-Path $here 'framework') -File | Select-Object -First 1
foreach ($path in @($engine, $runtime, $framework.FullName)) {
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing bundle file: $(Split-Path -Leaf $path)" }
}
Get-ChildItem -LiteralPath $here -Recurse -File | Unblock-File

$apkItem = Get-Item -LiteralPath $Apk
$splits = @()
if ($apkItem.PSIsContainer) {
    $base = Join-Path $apkItem.FullName 'base.apk'
    if (-not (Test-Path -LiteralPath $base)) { throw 'The folder has no base.apk: a split APK set needs its base APK (Missing base APK).' }
    if ($SplitApks.Count -gt 0) { throw 'Give the split APKs in the folder or after base.apk, not both.' }
    $splits = @(Get-ChildItem -LiteralPath $apkItem.FullName -File -Filter '*.apk' | Where-Object { $_.Name -ne 'base.apk' -and $_.Extension -ceq '.apk' })
    $apkPath = $base
} else {
    $apkPath = $apkItem.FullName
    $splits = @($SplitApks | ForEach-Object { Get-Item -LiteralPath $_ })
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
if (-not ('AndroDosOwnerApk1' -as [type])) {
Add-Type -ReferencedAssemblies System.IO.Compression, System.IO.Compression.FileSystem -TypeDefinition @'
using System; using System.Collections.Generic; using System.IO; using System.IO.Compression; using System.Runtime.InteropServices; using System.Text;
public static class AndroDosOwnerApk1 {
    // The binary manifest's string pool and the <manifest> element's package
    // and versionCode (Android's AXML: RES_XML_TYPE, string pool, start tags).
    public static string[] Manifest(string apk) {
        byte[] x;
        using (ZipArchive zip = ZipFile.OpenRead(apk)) {
            ZipArchiveEntry e = zip.GetEntry("AndroidManifest.xml");
            if (e == null || e.Length > 16 * 1024 * 1024) throw new InvalidDataException("No AndroidManifest.xml");
            using (Stream s = e.Open()) using (MemoryStream m = new MemoryStream()) { s.CopyTo(m); x = m.ToArray(); }
        }
        List<string> strings = new List<string>();
        string package = null; long versionCode = -1;
        int at = 8;
        while (at + 8 <= x.Length) {
            int type = BitConverter.ToUInt16(x, at), header = BitConverter.ToUInt16(x, at + 2), size = BitConverter.ToInt32(x, at + 4);
            if (size < 8 || at + size > x.Length) break;
            if (type == 0x0001) {
                int count = BitConverter.ToInt32(x, at + 8); int flags = BitConverter.ToInt32(x, at + 16); int start = BitConverter.ToInt32(x, at + 20);
                bool utf8 = (flags & 0x100) != 0;
                for (int i = 0; i < count; i++) {
                    int p = at + start + BitConverter.ToInt32(x, at + 28 + i * 4);
                    if (utf8) {
                        int n = x[p]; p += (n & 0x80) != 0 ? 2 : 1; int b = x[p]; if ((b & 0x80) != 0) { b = ((b & 0x7f) << 8) | x[p + 1]; p += 2; } else p += 1;
                        strings.Add(Encoding.UTF8.GetString(x, p, b));
                    } else {
                        int n = BitConverter.ToUInt16(x, p); p += 2; if ((n & 0x8000) != 0) { n = ((n & 0x7fff) << 16) | BitConverter.ToUInt16(x, p); p += 2; }
                        strings.Add(Encoding.Unicode.GetString(x, p, n * 2));
                    }
                }
            } else if (type == 0x0102 && package == null) {
                int name = BitConverter.ToInt32(x, at + 20);
                int attrStart = BitConverter.ToUInt16(x, at + 24), attrSize = BitConverter.ToUInt16(x, at + 26), attrCount = BitConverter.ToUInt16(x, at + 28);
                if (name >= 0 && name < strings.Count && strings[name] == "manifest") {
                    for (int i = 0; i < attrCount; i++) {
                        int a = at + 16 + attrStart + i * attrSize;
                        int an = BitConverter.ToInt32(x, a + 4), raw = BitConverter.ToInt32(x, a + 8); int dataType = x[a + 15]; int data = BitConverter.ToInt32(x, a + 16);
                        string attr = an >= 0 && an < strings.Count ? strings[an] : "";
                        if (attr == "package" && raw >= 0 && raw < strings.Count) package = strings[raw];
                        if (attr == "versionCode") versionCode = dataType == 0x03 && raw >= 0 ? long.Parse(strings[raw]) : (uint)data;
                    }
                }
            }
            at += size;
        }
        List<string> result = new List<string>();
        result.Add(package == null ? "" : package); result.Add(versionCode.ToString());
        result.AddRange(strings);
        return result.ToArray();
    }
    // lib/<abi>/ directories with a .so in them.
    public static string[] Abis(string apk) {
        SortedSet<string> abis = new SortedSet<string>();
        using (ZipArchive zip = ZipFile.OpenRead(apk)) {
            foreach (ZipArchiveEntry e in zip.Entries) {
                string[] parts = e.FullName.Split('/');
                if (parts.Length == 3 && parts[0] == "lib" && parts[2].EndsWith(".so")) abis.Add(parts[1]);
            }
        }
        return new List<string>(abis).ToArray();
    }
    // How often each marker occurs in the APK's dex files (byte strings).
    public static int[] DexMarkers(string apk, string[] markers) {
        int[] counts = new int[markers.Length];
        using (ZipArchive zip = ZipFile.OpenRead(apk)) {
            foreach (ZipArchiveEntry e in zip.Entries) {
                string n = e.FullName;
                if (n.IndexOf('/') >= 0 || !n.StartsWith("classes") || !n.EndsWith(".dex")) continue;
                byte[] d; using (Stream s = e.Open()) using (MemoryStream m = new MemoryStream()) { s.CopyTo(m); d = m.ToArray(); }
                for (int k = 0; k < markers.Length; k++) {
                    byte[] p = Encoding.ASCII.GetBytes(markers[k]);
                    for (int i = 0; i + p.Length <= d.Length; i++) {
                        if (d[i] != p[0]) continue;
                        int j = 1; while (j < p.Length && d[i + j] == p[j]) j++;
                        if (j == p.Length) counts[k]++;
                    }
                }
            }
        }
        return counts;
    }
}
'@
}
if (-not ('AndroDosOwnerWindow4' -as [type])) {
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text;
public static class AndroDosOwnerWindow4 {
    private delegate bool EnumWindowsProc(IntPtr window, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsProc callback, IntPtr parameter);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassNameW(IntPtr window, StringBuilder name, int capacity);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr window, out RECT rect);
    public static long[] Find(string className) {
        List<long> found = new List<long>();
        EnumWindowsProc callback = delegate (IntPtr window, IntPtr parameter) {
            StringBuilder name = new StringBuilder(256);
            if (GetClassNameW(window, name, name.Capacity) > 0 && name.ToString() == className) {
                uint processId = 0; GetWindowThreadProcessId(window, out processId);
                found.Add(window.ToInt64()); found.Add(processId);
            }
            return true;
        };
        EnumWindows(callback, IntPtr.Zero); GC.KeepAlive(callback);
        return found.ToArray();
    }
}
'@
}

function Get-Sha256([string]$Path) {
    $stream = [System.IO.File]::OpenRead($Path)
    try {
        $sha = [System.Security.Cryptography.SHA256]::Create()
        try { return ([System.BitConverter]::ToString($sha.ComputeHash($stream)) -replace '-', '').ToLowerInvariant() } finally { $sha.Dispose() }
    } finally { $stream.Dispose() }
}
function Get-ProcessTree([int]$Root) {
    $all = @(Get-CimInstance -ClassName Win32_Process -Property ProcessId, ParentProcessId)
    $tree = @($Root); $added = $true
    while ($added) {
        $added = $false
        foreach ($process in $all) {
            if (($tree -contains [int]$process.ParentProcessId) -and -not ($tree -contains [int]$process.ProcessId)) { $tree += [int]$process.ProcessId; $added = $true }
        }
    }
    return $tree
}
function Find-AppWindow($EngineProcess) {
    $found = [AndroDosOwnerWindow4]::Find('AndroDosWindow')
    if ($found.Count -eq 0) { return [IntPtr]::Zero }
    $tree = Get-ProcessTree $EngineProcess.Id
    for ($i = 0; $i -lt $found.Count; $i += 2) {
        $handle = [IntPtr][long]$found[$i]
        if (($tree -contains [int]$found[$i + 1]) -and [AndroDosOwnerWindow4]::IsWindowVisible($handle)) { return $handle }
    }
    return [IntPtr]::Zero
}

# What the APK says about itself (no execution).
$manifest = [AndroDosOwnerApk1]::Manifest($apkPath)
$package = $manifest[0]; $versionCode = $manifest[1]
$manifestStrings = if ($manifest.Count -gt 2) { @($manifest[2..($manifest.Count - 1)]) } else { @() }
if (-not ($package -match '^[A-Za-z][A-Za-z0-9_]*(\.[A-Za-z0-9_]+)+$') -or $package.Length -gt 50) { throw "The APK's package name is not usable as an app id: $package" }
$abis = @([AndroDosOwnerApk1]::Abis($apkPath))
$splitAbis = @(); $splitNames = @()
foreach ($split in $splits) { $splitNames += $split.Name; $splitAbis += @([AndroDosOwnerApk1]::Abis($split.FullName)) }
$allAbis = @($abis + $splitAbis | Sort-Object -Unique)
$abiClass = if ($allAbis.Count -eq 0) { 'java' } elseif ($allAbis -contains 'x86_64') { 'x86_64' } elseif (@($allAbis | Where-Object { $_ -like 'x86*' }).Count -eq 0) { 'arm-only' } else { 'no-x86_64' }
$googleInManifest = @($manifestStrings | Where-Object { $_ -match '^com\.google\.(android\.gms|firebase|android\.c2dm|android\.play|android\.geo|android\.providers\.gsf|android\.finsky)' } | Sort-Object -Unique | Select-Object -First 60)
$markerNames = @('firebase_messaging', 'gms_location', 'gms_maps', 'gms_auth_signin', 'gms_safetynet', 'play_integrity', 'key_attestation', 'root_check_su', 'root_check_magisk', 'emulator_check_goldfish', 'build_tags_test_keys')
$markers = @('com/google/firebase/messaging', 'com/google/android/gms/location', 'com/google/android/gms/maps', 'com/google/android/gms/auth/api/signin', 'com/google/android/gms/safetynet', 'com/google/android/play/core/integrity', 'setAttestationChallenge', '/system/xbin/su', 'com.topjohnwu.magisk', 'goldfish', 'test-keys')
$counts = [AndroDosOwnerApk1]::DexMarkers($apkPath, $markers)
$dexMarkers = [ordered]@{}
for ($i = 0; $i -lt $markers.Count; $i++) { $dexMarkers[$markerNames[$i]] = $counts[$i] }

# The run.
# -DataRoot: where the apps' data lives (the installed product passes its own
# data folder, docs/INSTALLER.md); the owner bundle keeps its folder.
if (-not $DataRoot) { $DataRoot = Join-Path $env:LOCALAPPDATA 'AndroDos owner apps' }
New-Item -ItemType Directory -Force -Path $dataRoot | Out-Null
if ($Fresh) { $old = Join-Path $dataRoot $package; if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force } }
$stdout = Join-Path $here "owner-apk-$package.stdout.log"
$stderr = Join-Path $here "owner-apk-$package.stderr.log"
$frameworkSha = Get-Sha256 $framework.FullName
$installFrom = if ($apkItem.PSIsContainer) { $apkItem.FullName } else { $apkPath }
$arguments = @('run-app', "`"$runtime`"", "`"$installFrom`"", "`"$($framework.FullName)`"", $frameworkSha, "`"$dataRoot`"", $package)
if ($Internet) { $arguments += '--internet' }
if (-not $apkItem.PSIsContainer) { foreach ($split in $splits) { $arguments += @('--split', "`"$($split.FullName)`"") } }
if ($AutoClose -le 0) {
    Write-Host "The app opens now. Use it, then close its window. ($package)" -ForegroundColor Cyan
    Write-Host "האפליקציה נפתחת עכשיו. השתמש בה ואז סגור את החלון." -ForegroundColor Cyan
}
$started = Get-Date
$p = Start-Process -FilePath $engine -ArgumentList $arguments -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru -NoNewWindow
$null = $p.Handle
$windowSeconds = $null; $closeSent = $false; $inputSent = $false
while (-not $p.HasExited) {
    if ($null -eq $windowSeconds) {
        $window = Find-AppWindow $p
        if ($window -ne [IntPtr]::Zero) { $windowSeconds = [math]::Round(((Get-Date) - $started).TotalSeconds, 1); $shownAt = Get-Date }
        elseif ($AutoClose -gt 0 -and ((Get-Date) - $started).TotalSeconds -gt 300) { $p.Kill(); break }
    } elseif ($AutoClose -gt 0 -and -not $closeSent -and ((Get-Date) - $shownAt).TotalSeconds -ge $AutoClose) {
        $window = Find-AppWindow $p
        if ($window -ne [IntPtr]::Zero) {
            $rect = New-Object AndroDosOwnerWindow4+RECT
            $null = [AndroDosOwnerWindow4]::GetClientRect($window, [ref]$rect)
            $at = [IntPtr]((([int](($rect.Bottom - $rect.Top) / 2)) -shl 16) -bor [int](($rect.Right - $rect.Left) / 2))
            $null = [AndroDosOwnerWindow4]::PostMessageW($window, 0x201, [IntPtr]1, $at)
            $null = [AndroDosOwnerWindow4]::PostMessageW($window, 0x202, [IntPtr]0, $at)
            Start-Sleep -Seconds 3
            $null = [AndroDosOwnerWindow4]::PostMessageW($window, 0x100, [IntPtr]0x28, [IntPtr]1)
            $null = [AndroDosOwnerWindow4]::PostMessageW($window, 0x101, [IntPtr]0x28, [IntPtr][long]3221225473)
            $inputSent = $true
            Start-Sleep -Seconds 3
            $window = Find-AppWindow $p
            if ($window -ne [IntPtr]::Zero) { $closeSent = [AndroDosOwnerWindow4]::PostMessageW($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
        }
    }
    Start-Sleep -Milliseconds 500
}
$p.WaitForExit()

# The report: only what the engine itself states, and code (class and frame
# names), never message text.
$proof = $null
try { $proof = Get-Content -LiteralPath $stdout -Raw | ConvertFrom-Json } catch { }
$log = @(Get-Content -LiteralPath $stderr -ErrorAction SilentlyContinue)
function First-Number($Pattern) { $m = $log | Select-String -Pattern $Pattern | Select-Object -First 1; if ($m) { return [int64]$m.Matches[0].Groups[1].Value } else { return $null } }
$clock = First-Number 'ANDRODOS_CLOCKS uptime_ms=(\d+)'
$frame = First-Number 'ANDRODOS_FIRST_FRAME uptime_ms=(\d+)'
$firstFrameMs = if ($null -ne $clock -and $null -ne $frame) { $frame - $clock } else { $null }
$exceptions = @(); $frames = @()
for ($i = 0; $i -lt $log.Count -and $exceptions.Count -lt 3; $i++) {
    $line = $log[$i] -replace '^\d\d-\d\d [\d:.]+\s+\d+\s+\d+\s+[VDIWEF]\s+[^:]*:\s*', ''
    if ($line -match '^(Caused by: )?((?:[a-zA-Z_$][\w$]*\.)+[A-Z][\w$]*(?:Exception|Error))\b' -and ($i + 1) -lt $log.Count -and $log[$i + 1] -match '^\s+at ') {
        $exceptions += ($Matches[1] + $Matches[2])
        for ($j = $i + 1; $j -lt $log.Count -and $j -le $i + 8 -and $log[$j] -match '^\s+at ([\w$.<>]+)\('; $j++) { $frames += $Matches[1] }
    }
}
$services = @($log | Select-String -Pattern 'No service published for: ([\w.]+)' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique)
$syscalls = @($log | Select-String -Pattern 'ANDRODOS_BIONIC_SYSCALL_UNIMPLEMENTED nr=\d+ name=(\w+)' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique)
$nativeMissing = @($log | Select-String -Pattern 'ANDRODOS_APP_NATIVE unimplemented function called: (\w+)' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique)
$nativeLoaded = @($log | Select-String -Pattern 'ANDRODOS_APP_NATIVE loaded (\S+\.so)' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Sort-Object -Unique)
# A split set the engine refused: PackageManager's status and message, with
# guest paths reduced to file names.
$refused = @($log | Where-Object { $_ -like 'ANDRODOS_PACKAGE_INSTALL_REFUSED *' } | Select-Object -First 1)
$installRefused = $null
if ($refused.Count -gt 0 -and $refused[0] -match '^ANDRODOS_PACKAGE_INSTALL_REFUSED error=(\S+) message=(.*)$') {
    $installRefused = [ordered]@{ error = $Matches[1]; message = (($Matches[2] -replace '/data/app/[^ ;]*/', '') -replace '[A-Za-z]:\\[^ ]*', '<path>') }
}
$installed = @($log | Where-Object { $_ -like 'ANDRODOS_PACKAGE_INSTALLED *' } | ForEach-Object { if ($_ -match ' splits=(\S*)') { $Matches[1] } } | Select-Object -First 1)
$crash = @($log | Where-Object { $_ -match '^ANDRODOS_(ENGINE_FAULT|ART_CRASH|ENGINE_CRASH)' } | ForEach-Object { $t = $_ -replace '[A-Za-z]:\\[^ ]*', '<path>'; $t.Substring(0, [math]::Min(160, $t.Length)) } | Select-Object -First 3)
$selection = @($log | Where-Object { $_ -like 'ANDRODOS_GPU_SELECT=*' } | ForEach-Object { ($_ -split ' ')[0..1] -join ' ' } | Select-Object -First 1)
$activity = @($log | Where-Object { $_ -like 'ANDRODOS_ACTIVITY_RESULT=*' } | ForEach-Object { ($_ -split ' ')[0] } | Select-Object -First 1)
$passed = ($p.ExitCode -eq 0) -and ($null -ne $proof) -and ($proof.passed -eq $true) -and ($proof.app_ran_and_closed -eq $true) -and ($null -ne $windowSeconds)
$report = [ordered]@{
    schema = 1
    passed = $passed
    package = $package; version_code = $versionCode; apk_sha256 = (Get-Sha256 $apkPath); apk_bytes = (Get-Item -LiteralPath $apkPath).Length
    splits = $splitNames; split_install = ($splits.Count -gt 0); installed_splits = @(if ($installed.Count -gt 0) { $installed[0] -split ',' | Where-Object { $_ } })
    install_refused = $installRefused; abis = $abis; split_abis = $splitAbis; abi_class = $abiClass
    google_in_manifest = $googleInManifest; dex_markers = $dexMarkers
    internet = [bool]$Internet; auto_close = $AutoClose
    exit = $p.ExitCode; window_found = ($null -ne $windowSeconds); window_seconds = $windowSeconds; first_frame_ms = $firstFrameMs
    input_sent = $inputSent; close_sent = $closeSent
    activity_result = $activity; gpu_selection = $selection
    proof = if ($proof) { [ordered]@{ passed = $proof.passed; app_ran_and_closed = $proof.app_ran_and_closed; appcontainer = $proof.appcontainer; host_read = $proof.host_read
        profile_created = $proof.profile_created; data_existing = $proof.data_existing; internet_capability = $proof.internet_capability; boot_image = $proof.boot_image
        cpu_user_ms = $proof.cpu_user_ms; cpu_kernel_ms = $proof.cpu_kernel_ms; wall_ms = $proof.wall_ms; peak_working_set_bytes = $proof.peak_working_set_bytes; peak_memory_bytes = $proof.peak_memory_bytes } } else { $null }
    first_exceptions = $exceptions; first_frames = $frames
    services_not_published = $services; unimplemented_syscalls = $syscalls; unimplemented_native_functions = $nativeMissing; native_libraries_loaded = $nativeLoaded
    native_fault = $crash
    windows = (Get-CimInstance Win32_OperatingSystem).Caption + ' ' + [Environment]::OSVersion.Version.ToString()
    uploaded = $false
}
$reportFile = Join-Path $here 'owner-apk-report.json'
$report | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $reportFile -Encoding UTF8
if ($passed) {
    Write-Host "The app ran and closed cleanly. Send owner-apk-report.json (it holds no message text, name or path)." -ForegroundColor Green
    Write-Host "האפליקציה רצה ונסגרה כראוי. שלח את owner-apk-report.json." -ForegroundColor Green
} else {
    Write-Host "The app did not run to a clean close. Send owner-apk-report.json; read owner-apk-*.log before sending them (they can hold your data)." -ForegroundColor Yellow
    Write-Host "האפליקציה לא נסגרה כראוי. שלח את owner-apk-report.json; את קובצי owner-apk-*.log רק אחרי שקראת אותם." -ForegroundColor Yellow
}
