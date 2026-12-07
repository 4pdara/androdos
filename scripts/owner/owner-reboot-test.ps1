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
# (AppContainer, profile SID, data state) and the saved counts.
param([Parameter(Mandatory=$true)][ValidateSet('before','after')][string]$Phase)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$engine = Join-Path $here 'engine\AndroDos.Engine.exe'
$runtime = Join-Path $here 'runtime'
$apk = Join-Path $here 'apps\resource-fixture.apk'
$framework = Get-ChildItem -LiteralPath (Join-Path $here 'framework') -File | Select-Object -First 1
$appId = 'com.androdos.resourcefixture'
$dataRoot = Join-Path $env:LOCALAPPDATA 'AndroDos owner test'
$files = Join-Path $dataRoot "$appId\first\app\files"
$report = Join-Path $here 'owner-reboot-report.json'
$state = Join-Path $dataRoot 'owner-test-state.json'

foreach ($path in @($engine, $runtime, $apk, $framework.FullName)) {
    if (-not (Test-Path -LiteralPath $path)) { throw "Missing bundle file: $path" }
}
# Files from a downloaded zip carry the Mark of the Web; the engine and its
# DLLs are this bundle's own files.
Get-ChildItem -LiteralPath $here -Recurse -File | Unblock-File

$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime.ToUniversalTime().ToString('o')
$frameworkSha = (Get-FileHash -LiteralPath $framework.FullName -Algorithm SHA256).Hash.ToLowerInvariant()

function Read-Clicks {
    $file = Join-Path $files 'clicks.txt'
    # [string]: Windows PowerShell 5.1 attaches PSPath/PSDrive/PSProvider notes to
    # Get-Content's text, and ConvertTo-Json -Depth 8 spun on them (owner's PC).
    if (Test-Path -LiteralPath $file) { return [string](Get-Content -LiteralPath $file -Raw) } else { return $null }
}

function Run-App {
    Write-Host 'The test app opens now. Click the button at the top once, then close the window.' -ForegroundColor Cyan
    Write-Host 'אפליקציית הבדיקה נפתחת עכשיו. לחץ פעם אחת על הכפתור למעלה, ואז סגור את החלון.' -ForegroundColor Cyan
    $stdout = Join-Path $here "engine-$Phase.stdout.log"
    $stderr = Join-Path $here "engine-$Phase.stderr.log"
    $p = Start-Process -FilePath $engine -ArgumentList @('run-app', "`"$runtime`"", "`"$apk`"", "`"$($framework.FullName)`"", $frameworkSha, "`"$dataRoot`"", $appId) `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr -PassThru -NoNewWindow
    # Wait for the engine process itself (its handle is taken first, so the exit
    # code stays readable).
    $null = $p.Handle; $p.WaitForExit()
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
    return [ordered]@{ exit = $p.ExitCode; proof = $proof; first_frame_ms_after_app_start = $firstFrameMs; clocks = $clocks }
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
