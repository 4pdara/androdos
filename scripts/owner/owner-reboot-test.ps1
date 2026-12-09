# SPDX-License-Identifier: Apache-2.0
# AndroDos owner test: an app's data survives a real Windows restart.
# Saved as UTF-8 with a byte-order mark: Windows PowerShell 5.1 reads a
# script without one as the ANSI code page, which breaks the Hebrew text.
#
#   .\owner-reboot-test.ps1 before   # opens the test app: click its button, close the window
#   (restart Windows)
#   .\owner-reboot-test.ps1 after    # opens it again: it must show the saved count; click once, close
#
# The report (owner-reboot-report.json, next to this script) records the
# boot times (proof of the restart), the engine's own proof for each run
# (AppContainer, profile SID, data state), the saved counts and when the app
# window appeared. -AutoClick (used by CI, which cannot restart) clicks the
# button once and closes the window itself, through the same window lookup.
param([Parameter(Mandatory=$true)][ValidateSet('before','after')][string]$Phase, [switch]$AutoClick)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$engine = Join-Path $here 'engine\AndroDos.Engine.exe'
$runtime = Join-Path $here 'runtime'
$apk = Join-Path $here 'apps\resource-fixture.apk'
$framework = Get-ChildItem -LiteralPath (Join-Path $here 'framework') -File | Select-Object -First 1
$appId = 'com.androdos.resourcefixture'
$dataRoot = Join-Path $env:LOCALAPPDATA 'AndroDos owner test'
# The app's files directory: /data/user/0/<app>/files in the app, kept in the
# app's data directory. Engines before 2026-12-08 kept it in first\app; the
# engine moves it on the next run.
$files = Join-Path $dataRoot "$appId\first\user\0\$appId\files"
$oldFiles = Join-Path $dataRoot "$appId\first\app\files"
$report = Join-Path $here 'owner-reboot-report.json'
$state = Join-Path $dataRoot 'owner-test-state.json'

foreach ($path in @($engine, $runtime, $apk, $framework.FullName)) {
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing bundle file: $(Split-Path -Leaf $path)" }
}
# Files from a downloaded zip carry the Mark of the Web; the engine and its
# DLLs are this bundle's own files.
Get-ChildItem -LiteralPath $here -Recurse -File | Unblock-File
if (-not ('AndroDosOwnerWindow3' -as [type])) {
Add-Type -TypeDefinition @'
using System; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text;
public static class AndroDosOwnerWindow3 {
    private delegate bool EnumWindowsProc(IntPtr window, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsProc callback, IntPtr parameter);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassNameW(IntPtr window, StringBuilder name, int capacity);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] public static extern bool IsWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);
    // Every top-level window of a class, in Z order: handle, owning process id, handle, ...
    public static long[] Find(string className) {
        List<long> found = new List<long>();
        EnumWindowsProc callback = delegate (IntPtr window, IntPtr parameter) {
            StringBuilder name = new StringBuilder(256);
            if (GetClassNameW(window, name, name.Capacity) > 0 && name.ToString() == className) {
                uint processId = 0;
                GetWindowThreadProcessId(window, out processId);
                found.Add(window.ToInt64()); found.Add(processId);
            }
            return true;
        };
        EnumWindows(callback, IntPtr.Zero);
        GC.KeepAlive(callback);
        return found.ToArray();
    }
}
'@
}

$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().ToString('o')
# SHA-256 through .NET: Get-FileHash is a script function of Windows
# PowerShell's Utility module, which is not found when PowerShell 7's module
# path is inherited (powershell.exe started from a PowerShell 7 console, as in CI).
function Get-Sha256([string]$Path) {
    $stream = [System.IO.File]::OpenRead($Path)
    try {
        $sha = [System.Security.Cryptography.SHA256]::Create()
        try { return ([System.BitConverter]::ToString($sha.ComputeHash($stream)) -replace '-', '').ToLowerInvariant() } finally { $sha.Dispose() }
    } finally { $stream.Dispose() }
}
$frameworkSha = Get-Sha256 $framework.FullName

function Read-Clicks {
    foreach ($directory in @($files, $oldFiles)) {
        $file = Join-Path $directory 'clicks.txt'
        # [string]: Windows PowerShell 5.1 attaches PSPath/PSDrive/PSProvider notes to
        # Get-Content's text, and ConvertTo-Json -Depth 8 spun on them (owner's PC).
        if (Test-Path -LiteralPath $file) { return [string](Get-Content -LiteralPath $file -Raw) }
    }
    return $null
}
# The engine's process and every process below it (the app runs in a child).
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
# The visible AndroDosWindow of this run's engine, or IntPtr.Zero.
function Find-AppWindow($EngineProcess) {
    $found = [AndroDosOwnerWindow3]::Find('AndroDosWindow')
    if ($found.Count -eq 0) { return [IntPtr]::Zero }
    $tree = Get-ProcessTree $EngineProcess.Id
    for ($i = 0; $i -lt $found.Count; $i += 2) {
        $handle = [IntPtr][long]$found[$i]; $windowProcess = [int]$found[$i + 1]
        if (($tree -contains $windowProcess) -and [AndroDosOwnerWindow3]::IsWindowVisible($handle)) { return $handle }
    }
    return [IntPtr]::Zero
}

function Run-App {
    if ($AutoClick) {
        Write-Host 'The test app opens now and is clicked and closed automatically.' -ForegroundColor Cyan
    } else {
        Write-Host 'The test app opens now. Click the button at the top once, then close the window.' -ForegroundColor Cyan
        Write-Host 'אפליקציית הבדיקה נפתחת עכשיו. לחץ פעם אחת על הכפתור למעלה, ואז סגור את החלון.' -ForegroundColor Cyan
    }
    $stdout = Join-Path $here "engine-$Phase.stdout.log"
    $stderr = Join-Path $here "engine-$Phase.stderr.log"
    $clicksBefore = Read-Clicks
    # The test app's native code runs over the original bionic libc.so, as CI
    # qualifies it (its C library suite needs more than the engine's own subset).
    $env:ANDRODOS_BIONIC_LIBC = 'original'
    $started = Get-Date
    $p = Start-Process -FilePath $engine -ArgumentList @('run-app', "`"$runtime`"", "`"$apk`"", "`"$($framework.FullName)`"", $frameworkSha, "`"$dataRoot`"", $appId) `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru -NoNewWindow
    # Wait for the engine process itself (its handle is taken first, so the exit
    # code stays readable), noting when its window appeared.
    $null = $p.Handle
    $windowSeconds = $null; $closeSent = $false
    while (-not $p.HasExited) {
        if ($null -eq $windowSeconds) {
            $window = Find-AppWindow $p
            if ($window -ne [IntPtr]::Zero) {
                $windowSeconds = [math]::Round(((Get-Date) - $started).TotalSeconds, 1)
                if ($AutoClick) {
                    Start-Sleep -Seconds 3
                    $at = [IntPtr]((43 -shl 16) -bor 640)
                    $null = [AndroDosOwnerWindow3]::PostMessageW($window, 0x201, [IntPtr]1, $at)
                    $null = [AndroDosOwnerWindow3]::PostMessageW($window, 0x202, [IntPtr]0, $at)
                    $deadline = (Get-Date).AddSeconds(60)
                    while ((Get-Date) -lt $deadline -and (Read-Clicks) -eq $clicksBefore) { Start-Sleep -Milliseconds 500 }
                    Start-Sleep -Seconds 1
                    $closeSent = [AndroDosOwnerWindow3]::PostMessageW($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero)
                }
            } elseif ($AutoClick -and ((Get-Date) - $started).TotalSeconds -gt 240) {
                $p.Kill(); break
            }
        }
        Start-Sleep -Milliseconds 500
    }
    $p.WaitForExit()
    Remove-Item Env:ANDRODOS_BIONIC_LIBC -ErrorAction SilentlyContinue
    $proof = $null
    try { $proof = Get-Content -LiteralPath $stdout -Raw | ConvertFrom-Json } catch { }
    # Time to the first frame from the engine log (ANDRODOS_CLOCKS at app start,
    # ANDRODOS_FIRST_FRAME when the window drew), on one clock.
    $firstFrameMs = $null
    $log = Get-Content -LiteralPath $stderr -ErrorAction SilentlyContinue
    $start = $log | Select-String -Pattern 'ANDRODOS_CLOCKS uptime_ms=(\d+)' | Select-Object -First 1
    $frame = $log | Select-String -Pattern 'ANDRODOS_FIRST_FRAME uptime_ms=(\d+)' | Select-Object -First 1
    if ($start -and $frame) { $firstFrameMs = [int64]$frame.Matches[0].Groups[1].Value - [int64]$start.Matches[0].Groups[1].Value }
    $clocks = if ($start) { [string]$start.Line } else { $null }
    return [ordered]@{ exit = $p.ExitCode; proof = $proof; window_found = ($null -ne $windowSeconds); window_seconds = $windowSeconds; close_sent = $closeSent
        first_frame_ms_after_app_start = $firstFrameMs; clocks = $clocks }
}

if ($Phase -eq 'before') {
    New-Item -ItemType Directory -Force -Path $dataRoot | Out-Null
    $clicksBefore = Read-Clicks
    $run = Run-App
    $saved = Read-Clicks
    $record = [ordered]@{ boot_utc = $boot; clicks_at_start = $clicksBefore; run = $run; clicks_saved = $saved; time_utc = (Get-Date).ToUniversalTime().ToString('o') }
    $record | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $state -Encoding UTF8
    if ($run.exit -ne 0 -or -not $saved) { throw "The app did not run or did not save a count (exit $($run.exit)). See engine-before.stderr.log." }
    Write-Host "Saved: $saved. Now restart Windows, then run: .\owner-reboot-test.ps1 after" -ForegroundColor Green
    Write-Host "נשמר: $saved. עכשיו הפעל מחדש את Windows, ואז הרץ: .\owner-reboot-test.ps1 after" -ForegroundColor Green
} else {
    if (-not (Test-Path -LiteralPath $state)) { throw 'Run the before phase first.' }
    $before = Get-Content -LiteralPath $state -Raw | ConvertFrom-Json
    $restarted = ([datetime]$boot) -gt ([datetime]$before.boot_utc)
    $clicksAfterRestart = Read-Clicks
    $run = Run-App
    $saved = Read-Clicks
    $countBefore = [int]($before.clicks_saved -replace '[^0-9]', '')
    $countAfter = [int]($saved -replace '[^0-9]', '')
    $passed = $restarted -and $clicksAfterRestart -eq $before.clicks_saved -and $run.exit -eq 0 -and $countAfter -eq $countBefore + 1 -and
        $run.proof.appcontainer -eq 1 -and $run.proof.data_existing -eq $true -and $run.proof.profile_sid -eq $before.run.proof.profile_sid
    $result = [ordered]@{
        passed = $passed
        windows = (Get-CimInstance Win32_OperatingSystem).Caption + ' ' + [Environment]::OSVersion.Version.ToString()
        cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name
        memory_gb = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB, 1)
        restarted = $restarted; boot_before_utc = $before.boot_utc; boot_after_utc = $boot
        before = $before
        clicks_after_restart = $clicksAfterRestart; after_run = $run; clicks_saved_after = $saved
    }
    $result | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $report -Encoding UTF8
    if ($passed) {
        Write-Host "PASSED. Send owner-reboot-report.json to Claude." -ForegroundColor Green
        Write-Host "עבר. שלח את owner-reboot-report.json." -ForegroundColor Green
    } else {
        Write-Host "NOT PASSED. Send owner-reboot-report.json and the engine-*.log files." -ForegroundColor Red
        Write-Host "לא עבר. שלח את owner-reboot-report.json ואת קובצי engine-*.log." -ForegroundColor Red
    }
}
