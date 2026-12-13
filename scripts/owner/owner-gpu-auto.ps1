# SPDX-License-Identifier: Apache-2.0
# AndroDos owner test (A5 milestone 3): which renderer the engine selects on
# this PC by itself, and how fast frames are drawn.
# Saved as UTF-8 with a byte-order mark (Windows PowerShell 5.1).
#
#   powershell -ExecutionPolicy Bypass -File .\owner-gpu-auto.ps1
#   powershell -ExecutionPolicy Bypass -File .\owner-gpu-auto.ps1 -Diagnose
#
# Runs the test app and one real app (Markor) three times each: with automatic
# GPU selection (ANDRODOS_GPU unset) on a fresh app profile, again with
# automatic selection keeping that profile (A6: the second launch, with the
# app's shader cache from the first), and with CPU drawing (ANDRODOS_GPU=0),
# about 30 seconds per run; each window closes by itself. Writes
# owner-gpu-report.json next to this script: the selection line, the adapter,
# frame counts and frame times, the time of each stage of a frame (A6: the
# same stages for GPU and CPU drawing), the self-check's and each GPU
# context's shader compile time, CPU time and memory per run, the GPU
# diagnosis (below), and the PC's Windows version, processor, memory size and
# display adapters. It records no user name, computer name, file path or app
# data.
#
# -Diagnose runs only the GPU diagnosis (a few seconds, no app) and writes
# owner-gpu-diagnose.json: the display adapters as Direct3D 11 sees them,
# Direct3D 11 device creation on each outside and inside an AppContainer, and
# each ANGLE display request (by LUID, ANGLE's default hardware adapter, WARP)
# with its EGL error and ANGLE's own messages.
#
# The app window is found among the top-level windows of class AndroDosWindow
# that belong to the engine started for the run or to its child process (the
# app's AppContainer process), so a window left by another run is never used.
# (FindWindow(class, $null) from PowerShell searched for an empty title:
# PowerShell passes $null to a .NET string parameter as "".)
param([int]$Seconds = 20, [switch]$Diagnose)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$engine = Join-Path $here 'engine\AndroDos.Engine.exe'
$runtime = Join-Path $here 'runtime'
foreach ($path in @($engine, (Join-Path $runtime 'libEGL.dll'), (Join-Path $runtime 'libGLESv2.dll'))) {
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing bundle file: $(Split-Path -Leaf $path)" }
}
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
function Read-Line($log, $prefix) {
    $line = $log | Where-Object { $_.StartsWith($prefix) } | Select-Object -Last 1
    if ($line) { return [string]$line } else { return $null }
}
function Read-Lines($log, $prefix) {
    return @($log | Where-Object { $_.StartsWith($prefix) } | ForEach-Object { [string]$_ })
}
# A6: ANDRODOS_FRAME_STAGES renderer=.. presenter=.. ui=avg=..,p50=..,p95=..,max=..,n=.. sync=none ...
# as { renderer, presenter, stages = { ui = { avg, p50, p95, max, n } or $null, ... } }.
function ConvertFrom-Stages([string]$line) {
    if (-not $line) { return $null }
    $result = [ordered]@{ renderer = $null; presenter = $null; stages = [ordered]@{} }
    foreach ($part in ($line -split ' ' | Select-Object -Skip 1)) {
        $at = $part.IndexOf('=')
        if ($at -lt 1) { continue }
        $name = $part.Substring(0, $at); $value = $part.Substring($at + 1)
        if ($name -eq 'renderer' -or $name -eq 'presenter') { $result[$name] = $value; continue }
        if ($value -eq 'none') { $result.stages[$name] = $null; continue }
        $stage = [ordered]@{}
        foreach ($field in ($value -split ',')) {
            $pair = $field -split '=', 2
            if ($pair.Count -eq 2) { $stage[$pair[0]] = [double]::Parse($pair[1], [System.Globalization.CultureInfo]::InvariantCulture) }
        }
        $result.stages[$name] = $stage
    }
    return $result
}
function Get-PcInfo {
    $os = Get-CimInstance Win32_OperatingSystem
    return [ordered]@{
        windows = $os.Caption + ' ' + [Environment]::OSVersion.Version.ToString()
        powershell = $PSVersionTable.PSVersion.ToString()
        cpu = (Get-CimInstance Win32_Processor | Select-Object -First 1).Name
        memory_gb = [math]::Round((Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB, 1)
        display_adapters = @(Get-CimInstance Win32_VideoController | ForEach-Object { [ordered]@{ name = $_.Name; driver_version = $_.DriverVersion; pnp_vendor_device = ($_.PNPDeviceID -replace '^PCI\\(VEN_[0-9A-F]+&DEV_[0-9A-F]+).*$', '$1') } })
    }
}
# The engine's GPU diagnosis (gpu-diagnose): one JSON object with no user
# name, computer name or path. $null (and the reason on screen) if it failed.
function Invoke-GpuDiagnose {
    $stdout = Join-Path $here 'gpu-diagnose.stdout.log'
    $stderr = Join-Path $here 'gpu-diagnose.stderr.log'
    $p = Start-Process -FilePath $engine -ArgumentList @('gpu-diagnose', "`"$runtime`"") -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru -NoNewWindow
    $null = $p.Handle
    if (-not $p.WaitForExit(180000)) { $p.Kill(); Write-Host 'The GPU diagnosis did not finish.' -ForegroundColor Red; return $null }
    $result = $null
    try { $result = Get-Content -LiteralPath $stdout -Raw -Encoding UTF8 | ConvertFrom-Json } catch { }
    if (-not $result) { Write-Host "The GPU diagnosis failed (exit $($p.ExitCode)); see gpu-diagnose.stderr.log." -ForegroundColor Red }
    return $result
}

if ($Diagnose) {
    Write-Host 'GPU diagnosis (a few seconds, no app window).' -ForegroundColor Cyan
    $report = Get-PcInfo
    $report.purpose = 'AndroDos GPU diagnosis on the owner PC'
    $report.gpu_diagnose = Invoke-GpuDiagnose
    $out = Join-Path $here 'owner-gpu-diagnose.json'
    $report | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $out -Encoding UTF8
    if ($report.gpu_diagnose) {
        foreach ($side in @('outside', 'inside')) {
            foreach ($a in @($report.gpu_diagnose.$side.attempts)) { Write-Host "$side $($a.attempt): $($a.result) $($a.adapter)" }
        }
    }
    Write-Host 'Done. Send owner-gpu-diagnose.json to Claude.' -ForegroundColor Green
    Write-Host 'הסתיים. שלח את owner-gpu-diagnose.json.' -ForegroundColor Green
    if ($report.gpu_diagnose) { exit 0 } else { exit 1 }
}

$framework = Get-ChildItem -LiteralPath (Join-Path $here 'framework') -File | Select-Object -First 1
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
# The test app's native code runs over the original bionic libc.so, as CI
# qualifies it (its C library suite needs functions the engine's own subset
# does not have); Markor runs as CI runs real apps.
$apps = @(
    @{ id = 'com.androdos.resourcefixture'; apk = 'resource-fixture.apk'; click = $true; libc = 'original' },
    @{ id = 'net.gsantner.markor'; apk = 'net.gsantner.markor_164.apk'; click = $false; libc = $null })
$dataRoot = Join-Path $env:LOCALAPPDATA 'AndroDos gpu test'

function Run-App($app, $mode) {
    $stdout = Join-Path $here "gpu-test-$($app.id)-$mode.stdout.log"
    $stderr = Join-Path $here "gpu-test-$($app.id)-$mode.stderr.log"
    if ($mode -eq 'cpu') { $env:ANDRODOS_GPU = '0' } else { Remove-Item Env:ANDRODOS_GPU -ErrorAction SilentlyContinue }
    Remove-Item Env:ANDRODOS_GPU_TEST -ErrorAction SilentlyContinue
    if ($app.libc) { $env:ANDRODOS_BIONIC_LIBC = $app.libc } else { Remove-Item Env:ANDRODOS_BIONIC_LIBC -ErrorAction SilentlyContinue }
    # auto-warm keeps the profile of the auto run before it (its shader cache).
    if ($mode -ne 'auto-warm') { Remove-Item -LiteralPath (Join-Path $dataRoot $app.id) -Recurse -Force -ErrorAction SilentlyContinue }
    New-Item -ItemType Directory -Force -Path $dataRoot | Out-Null
    $apk = Join-Path $here "apps\$($app.apk)"
    $started = Get-Date
    $p = Start-Process -FilePath $engine -ArgumentList @('run-app', "`"$runtime`"", "`"$apk`"", "`"$($framework.FullName)`"", $frameworkSha, "`"$dataRoot`"", $app.id) `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru -NoNewWindow
    $null = $p.Handle
    $window = [IntPtr]::Zero; $windowSeconds = $null; $clicksSent = 0; $closeSent = $false
    while (((Get-Date) - $started).TotalSeconds -lt 180 -and -not $p.HasExited) {
        $window = Find-AppWindow $p
        if ($window -ne [IntPtr]::Zero) { $windowSeconds = [math]::Round(((Get-Date) - $started).TotalSeconds, 1); break }
        Start-Sleep -Milliseconds 500
    }
    if ($null -ne $windowSeconds) {
        Start-Sleep -Seconds 3
        if ($app.click) {
            foreach ($i in 1..3) {
                $at = [IntPtr]((43 -shl 16) -bor 640)
                if ([AndroDosOwnerWindow3]::PostMessageW($window, 0x201, [IntPtr]1, $at) -and [AndroDosOwnerWindow3]::PostMessageW($window, 0x202, [IntPtr]0, $at)) { $clicksSent++ }
                Start-Sleep -Seconds 1
            }
        }
        Start-Sleep -Seconds $Seconds
        if (-not [AndroDosOwnerWindow3]::IsWindow($window)) { $window = Find-AppWindow $p }
        if ($window -ne [IntPtr]::Zero) { $closeSent = [AndroDosOwnerWindow3]::PostMessageW($window, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) }
    }
    $ended = $p.WaitForExit(120000)
    # Killing the engine ends the app too (its job object).
    if (-not $ended) { $p.Kill(); $null = $p.WaitForExit(30000) }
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
        app = $app.id; mode = $mode; libc = $(if ($app.libc) { $app.libc } else { 'subset' }); exit = $p.ExitCode; ended_by_itself = $ended
        window_found = ($null -ne $windowSeconds); window_seconds = $windowSeconds; clicks_sent = $clicksSent; close_sent = $closeSent
        first_frame_ms_after_app_start = $firstFrameMs
        selection = $parsed; selection_line = $select
        display = Read-Line $log 'ANDRODOS_GPU_DISPLAY='
        display_errors = @($log | Where-Object { $_.StartsWith('ANDRODOS_GPU_DISPLAY_ERROR=') } | Select-Object -First 4)
        angle_debug = @($log | Where-Object { $_.StartsWith('ANDRODOS_GPU_ANGLE_DEBUG=') } | Select-Object -First 8)
        load_errors = @($log | Where-Object { $_.StartsWith('ANDRODOS_GPU_LOAD_ERROR=') } | Select-Object -First 4)
        hwui_egl = Read-Line $log 'ANDRODOS_GPU_HWUI_EGL='; presenter = Read-Line $log 'ANDRODOS_GPU_PRESENTER='
        self_check = Read-Line $log 'ANDRODOS_GPU_COMPARE='; device_lost = Read-Line $log 'ANDRODOS_GPU_LOST '
        frame_stats = Read-Line $log 'ANDRODOS_FRAME_STATS '
        frame_stages_line = Read-Line $log 'ANDRODOS_FRAME_STAGES '
        frame_stages = ConvertFrom-Stages (Read-Line $log 'ANDRODOS_FRAME_STAGES ')
        shaders = Read-Lines $log 'ANDRODOS_GPU_SHADERS='
        shader_cache = Read-Lines $log 'ANDRODOS_GPU_SHADER_CACHE='
        frame_path = Read-Lines $log 'ANDRODOS_GPU_FRAME_PATH='
        gpu_frames = Read-Line $log 'ANDRODOS_GPU_FRAMES='
        boot_image = Read-Line $log 'ANDRODOS_BOOT_IMAGE loaded='
    }
    if ($proof) {
        # Only these fields of the engine's proof: no SID, profile or path.
        foreach ($k in @('passed', 'app_ran_and_closed', 'appcontainer', 'cpu_user_ms', 'cpu_kernel_ms', 'wall_ms', 'peak_working_set_bytes', 'peak_memory_bytes', 'threads_left', 'renderer_threads', 'boot_image')) {
            $result[$k] = $proof.$k
        }
    }
    Remove-Item Env:ANDRODOS_GPU -ErrorAction SilentlyContinue
    Remove-Item Env:ANDRODOS_BIONIC_LIBC -ErrorAction SilentlyContinue
    return $result
}

Write-Host 'Two apps open and close by themselves, three times each (about 4 minutes). Please do not close them.' -ForegroundColor Cyan
Write-Host 'שתי אפליקציות נפתחות ונסגרות לבד, שלוש פעמים כל אחת (כ-4 דקות). נא לא לסגור אותן.' -ForegroundColor Cyan
$diagnosis = Invoke-GpuDiagnose
$runs = @()
foreach ($app in $apps) { foreach ($mode in @('auto', 'auto-warm', 'cpu')) { $runs += Run-App $app $mode } }
# A6: per run, the stages of a frame (median and 95th percentile, ms).
foreach ($run in $runs) {
    $text = "$($run.app) $($run.mode): window $($run.window_seconds) s"
    if ($run.frame_stages) {
        foreach ($name in @('ui', 'sync', 'draw', 'flush', 'swap', 'readback', 'post', 'compose', 'present', 'total', 'to_screen')) {
            $s = $run.frame_stages.stages[$name]
            if ($s) { $text += " $name=$($s.p50)/$($s.p95)" }
        }
    }
    Write-Host $text
}
Remove-Item -LiteralPath $dataRoot -Recurse -Force -ErrorAction SilentlyContinue
$report = Get-PcInfo
$report.purpose = 'AndroDos automatic GPU selection on the owner PC (A5 milestone 3)'
$report.gpu_diagnose = $diagnosis
$report.runs = $runs
$out = Join-Path $here 'owner-gpu-report.json'
$report | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $out -Encoding UTF8
$auto = $runs | Where-Object { $_.mode -eq 'auto' } | Select-Object -First 1
Write-Host "Selected: $($auto.selection_line)" -ForegroundColor Green
$failed = @($runs | Where-Object { -not $_.window_found -or -not $_.ended_by_itself -or $_.exit -ne 0 -or -not $_.frame_stats })
foreach ($run in $failed) { Write-Host "Run $($run.app) $($run.mode): window_found=$($run.window_found) ended_by_itself=$($run.ended_by_itself) exit=$($run.exit)" -ForegroundColor Red }
Write-Host 'Done. Send owner-gpu-report.json to Claude (and the gpu-test-*.log files if a run failed).' -ForegroundColor Green
Write-Host 'הסתיים. שלח את owner-gpu-report.json (ואם ריצה נכשלה, גם את קובצי gpu-test-*.log).' -ForegroundColor Green
if ($failed.Count -gt 0) { exit 1 }
