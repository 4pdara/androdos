param([Parameter(Mandatory=$true)][string]$Probe, [Parameter(Mandatory=$true)][string]$Output)
$ErrorActionPreference = 'Stop'
$probePath = (Resolve-Path -LiteralPath $Probe).Path
$backendPath = Join-Path (Split-Path -Parent $probePath) 'AndroDos.ArtPalette.System.dll'
$outPath = [IO.Path]::GetFullPath($Output)
if (Test-Path -LiteralPath $outPath) { throw 'Palette validation output must be fresh' }
[IO.Directory]::CreateDirectory($outPath) | Out-Null
$report = [ordered]@{ passed=$false; original_client=$true; java_executed=$false; cases=@() }
function Save-Report { $report | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath (Join-Path $outPath 'report.json') -Encoding utf8 }
function Run-Case([string]$Name, [string]$File, [string[]]$Arguments, [string]$WorkingDirectory, [int]$ExpectedExit) {
    $start = [Diagnostics.ProcessStartInfo]::new($File)
    $start.UseShellExecute = $false; $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true; $start.RedirectStandardError = $true
    $start.WorkingDirectory = $WorkingDirectory
    foreach ($argument in $Arguments) { $start.ArgumentList.Add($argument) }
    # A decoy DLL in CWD and PATH must not replace the adjacent provider.
    $start.Environment['PATH'] = $WorkingDirectory + ';' + $start.Environment['PATH']
    $process = [Diagnostics.Process]::Start($start)
    $stdout = $process.StandardOutput.ReadToEndAsync(); $stderr = $process.StandardError.ReadToEndAsync()
    if (-not $process.WaitForExit(30000)) { $process.Kill($true); throw "Palette case timed out: $Name" }
    $record = [ordered]@{ case=$Name; exit=$process.ExitCode; stdout=$stdout.Result; stderr=$stderr.Result }
    $report.cases += $record; Save-Report
    if ($record.exit -ne $ExpectedExit) { throw "Palette case failed: $Name ($($record.exit)): $($record.stderr)" }
    return $record
}
Save-Report
$decoy = Join-Path $outPath 'decoy'; [IO.Directory]::CreateDirectory($decoy) | Out-Null
# The decoy is a real compatible provider; loading it by searching CWD would
# make the missing-adjacent test return the probe's unexpected-success code 99.
Copy-Item -LiteralPath $backendPath -Destination (Join-Path $decoy 'AndroDos.ArtPalette.System.dll')
$positive = Run-Case 'original-client-and-real-Windows-services' $probePath @() $decoy 0
$proof = $positive.stdout | ConvertFrom-Json
if (-not $proof.passed -or -not $proof.windows_kernel_priority_verified -or $proof.timed_spans -ne 73) { throw 'Missing actual Windows proof' }
$missing = Join-Path $outPath 'missing'; [IO.Directory]::CreateDirectory($missing) | Out-Null
$missingExe = Join-Path $missing 'probe.exe'; Copy-Item -LiteralPath $probePath -Destination $missingExe
$failure = Run-Case 'missing-adjacent-backend-ignores-CWD-and-PATH' $missingExe @('--require-backend') $decoy 86
if ($failure.stderr -notmatch 'adjacent backend missing') { throw 'Missing backend did not reach the original fatal path' }
# Verify the backend refuses another process's thread even if Windows allows
# the test account to open it. This companion is owned by this test invocation.
$holdInfo = [Diagnostics.ProcessStartInfo]::new($probePath)
$holdInfo.UseShellExecute=$false; $holdInfo.CreateNoWindow=$true; $holdInfo.RedirectStandardOutput=$true
$holdInfo.ArgumentList.Add('--hold')
$held = [Diagnostics.Process]::Start($holdInfo)
try {
    $line = $held.StandardOutput.ReadLineAsync()
    if (-not $line.Wait(5000)) { throw 'Foreign-thread control did not start' }
    $tid = [int]$line.Result
    if ($tid -le 0) { throw 'Foreign-thread identity is invalid' }
    $null = Run-Case 'foreign-process-thread-is-denied' $probePath @('--reject-foreign', [string]$tid) $decoy 0
} finally {
    if (-not $held.HasExited) { $held.Kill($true); $held.WaitForExit() }
    $held.Dispose()
}
$report.probe_sha256 = (Get-FileHash -LiteralPath $probePath -Algorithm SHA256).Hash.ToLowerInvariant()
$report.backend_sha256 = (Get-FileHash -LiteralPath $backendPath -Algorithm SHA256).Hash.ToLowerInvariant()
$report.passed = $true; Save-Report
$report | ConvertTo-Json -Depth 10
