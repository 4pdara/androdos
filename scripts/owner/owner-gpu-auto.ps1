# SPDX-License-Identifier: Apache-2.0
# AndroDos owner test (A5 milestone 3): which renderer the engine selects on
# this PC by itself, and how fast frames are drawn.
# Saved as UTF-8 with a byte-order mark (Windows PowerShell 5.1).
#
#   powershell -ExecutionPolicy Bypass -File .\owner-gpu-auto.ps1
#
# Runs the test app and one real app (Markor) twice each: with automatic GPU
# selection (ANDRODOS_GPU unset) and with CPU drawing (ANDRODOS_GPU=0), about
# 30 seconds per run; each window closes by itself. Writes
# owner-gpu-report.json next to this script: the selection line, the adapter,
# frame counts and frame times, CPU time and memory per run, and the PC's
# Windows version, processor, memory size and display adapters. It records no
# user name, computer name, file path or app data.
param([int]$Seconds = 20)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$engine = Join-Path $here 'engine\AndroDos.Engine.exe'
$runtime = Join-Path $here 'runtime'
$framework = Get-ChildItem -LiteralPath (Join-Path $here 'framework') -File | Select-Object -First 1
$frameworkSha = (Get-FileHash -LiteralPath $framework.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
$apps = @(
    @{ id = 'com.androdos.resourcefixture'; apk = 'resource-fixture.apk'; click = $true },
    @{ id = 'net.gsantner.markor'; apk = 'net.gsantner.markor_164.apk'; click = $false })
$dataRoot = Join-Path $env:LOCALAPPDATA 'AndroDos gpu test'
foreach ($path in @($engine, (Join-Path $runtime 'libEGL.dll'), (Join-Path $runtime 'libGLESv2.dll'))) {
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing bundle file: $(Split-Path -Leaf $path)" }
}
Get-ChildItem -LiteralPath $here -Recurse -File | Unblock-File
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class AndroDosWindow {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
}
'@

function Read-Line($log, $prefix) {
    $line = $log | Where-Object { $_.StartsWith($prefix) } | Select-Object -Last 1
    if ($line) { return [string]$line } else { return $null }
}

function Run-App($app, $mode) {
    $stdout = Join-Path $here "gpu-test-$($app.id)-$mode.stdout.log"
    $stderr = Join-Path $here "gpu-test-$($app.id)-$mode.stderr.log"
    if ($mode -eq 'auto') { Remove-Item Env:ANDRODOS_GPU -ErrorAction SilentlyContinue } else { $env:ANDRODOS_GPU = '0' }
    Remove-Item Env:ANDRODOS_GPU_TEST -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath (Join-Path $dataRoot $app.id) -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force -Path $dataRoot | Out-Null
    $apk = Join-Path $here "apps\$($app.apk)"
    $started = Get-Date
    $p = Start-Process -FilePath $engine -ArgumentList @('run-app', "`"$runtime`"", "`"$apk`"", "`"$($framework.FullName)`"", $frameworkSha, "`"$dataRoot`"", $app.id) `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru -NoNewWindow
    $null = $p.Handle
    $window = [IntPtr]::Zero; $windowSeconds = $null
    while (((Get-Date) - $started).TotalSeconds -lt 180 -and -not $p.HasExited) {
        $window = [AndroDosWindow]::FindWindow('AndroDosWindow', $null)
        if ($window -ne [IntPtr]::Zero -and [AndroDosWindow]::IsWindowVisible($window)) { $windowSeconds = [math]::Round(((Get-Date) - $started).TotalSeconds, 1); break }
        Start-Sleep -Milliseconds 250
    }
    if ($windowSeconds) {
        Start-Sleep -Seconds 3
        if ($app.click) { foreach ($i in 1..3) { $at = [IntPtr]((43 -shl 16) -bor 640); $null = [AndroDosWindow]::PostMessage($window, 0x201, [IntPtr]1, $at); $null = [AndroDosWindow]::PostMessage($window, 0x202, [IntPtr]0, $at); Start-Sleep -Seconds 1 } }
        Start-Sleep -Seconds $Seconds
        $window = [AndroDosWindow]::FindWindow('AndroDosWindow', $null)
        if ($window -ne [IntPtr]::Zero) { $null = [AndroDosWindow]::PostMessage($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
    }
    $ended = $p.WaitForExit(120000)
    if (-not $ended) { $p.Kill(); $p.WaitForExit() }
    $log = Get-Content -LiteralPath $stderr -Encoding UTF8 -ErrorAction SilentlyContinue
    $proof = $null; try { $proof = Get-Content -LiteralPath $stdout -Raw | ConvertFrom-Json } catch { }
    $select = Read-Line $log 'ANDRODOS_GPU_SELECT='
    $parsed = $null
    if ($select -match '^ANDRODOS_GPU_SELECT=(\S+) reason=(\S+)(?: test=\S+)?(?: skipped=\[(.*)\])? adapter=(.*)$') {
        $parsed = [ordered]@{ select = $Matches[1]; reason = $Matches[2]; skipped = $Matches[3]; adapter = $Matches[4] }
    }
    $start = $log | Select-String -Pattern 'ANDRODOS_CLOCKS uptime_ms=(\d+)' | Select-Object -First 1
    $frame = $log | Select-String -Pattern 'ANDRODOS_FIRST_FRAME uptime_ms=(\d+)' | Select-Object -First 1
    $firstFrameMs = if ($start -and $frame) { [int64]$frame.Matches[0].Groups[1].Value - [int64]$start.Matches[0].Groups[1].Value } else { $null }
    $result = [ordered]@{
        app = $app.id; mode = $mode; exit = $p.ExitCode; ended_by_itself = $ended; window_seconds = $windowSeconds
        first_frame_ms_after_app_start = $firstFrameMs
        selection = $parsed; selection_line = $select
        hwui_egl = Read-Line $log 'ANDRODOS_GPU_HWUI_EGL='; presenter = Read-Line $log 'ANDRODOS_GPU_PRESENTER='
        self_check = Read-Line $log 'ANDRODOS_GPU_COMPARE='; device_lost = Read-Line $log 'ANDRODOS_GPU_LOST '
        frame_stats = Read-Line $log 'ANDRODOS_FRAME_STATS '
        boot_image = Read-Line $log 'ANDRODOS_BOOT_IMAGE loaded='
    }
    if ($proof) {
        # Only these fields of the engine's proof: no SID, profile or path.
        foreach ($k in @('passed', 'app_ran_and_closed', 'appcontainer', 'cpu_user_ms', 'cpu_kernel_ms', 'wall_ms', 'peak_working_set_bytes', 'peak_memory_bytes', 'threads_left', 'renderer_threads', 'boot_image')) {
            $result[$k] = $proof.$k
        }
    }
    Remove-Item Env:ANDRODOS_GPU -ErrorAction SilentlyContinue
    return $result
}

Write-Host 'Two apps open and close by themselves, twice each (about 3 minutes). Please do not close them.' -ForegroundColor Cyan
Write-Host 'שתי אפליקציות נפתחות ונסגרות לבד, פעמיים כל אחת (כ-3 דקות). נא לא לסגור אותן.' -ForegroundColor Cyan
$runs = @()
foreach ($app in $apps) { foreach ($mode in @('auto', 'cpu')) { $runs += Run-App $app $mode } }
Remove-Item -LiteralPath $dataRoot -Recurse -Force -ErrorAction SilentlyContinue
$os = Get-CimInstance Win32_OperatingSystem
$report = [ordered]@{
    purpose = 'AndroDos automatic GPU selection on the owner PC (A5 milestone 3)'
    windows = $os.Caption + ' ' + [Environment]::OSVersion.Version.ToString()
    cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name
    memory_gb = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB, 1)
    display_adapters = @(Get-CimInstance Win32_VideoController | ForEach-Object { [ordered]@{ name = $_.Name; driver_version = $_.DriverVersion; pnp_vendor_device = ($_.PNPDeviceID -replace '^PCI\\(VEN_[0-9A-F]+&DEV_[0-9A-F]+).*$', '$1') } })
    runs = $runs
}
$out = Join-Path $here 'owner-gpu-report.json'
$report | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $out -Encoding UTF8
$auto = $runs | Where-Object { $_.mode -eq 'auto' } | Select-Object -First 1
Write-Host "Selected: $($auto.selection_line)" -ForegroundColor Green
Write-Host 'Done. Send owner-gpu-report.json to Claude (and the gpu-test-*.log files if a run failed).' -ForegroundColor Green
Write-Host 'הסתיים. שלח את owner-gpu-report.json (ואם ריצה נכשלה, גם את קובצי gpu-test-*.log).' -ForegroundColor Green
