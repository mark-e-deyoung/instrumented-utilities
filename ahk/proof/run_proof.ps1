# run_proof.ps1 — Phase 1 proof orchestration on the GHA Windows runner.
# Starts the shared collector (TCP mode) and the control driver, runs
# drive.ahk under the BUILT instrumented interpreter, then verifies.
# Exit code = verify.py's exit code.
param(
    [Parameter(Mandatory = $true)][string]$ExePath,
    [Parameter(Mandatory = $true)][string]$PatchPath,
    [Parameter(Mandatory = $true)][string]$SourceZipPath,
    [Parameter(Mandatory = $true)][string]$ProofDir,
    [Parameter(Mandatory = $true)][string]$RepoRoot
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path $ProofDir | Out-Null

$sinkPort = 47811
$ctlPort = 47812

# Proof config (consumed by the instrumented build via IU_AHK_CONFIG;
# hash-pinned TOFU by the interpreter on first run).
$configPath = Join-Path $ProofDir 'iu-ahk.json'
@{
    enabled            = $true
    sink_tcp_port      = $sinkPort
    control_tcp_port   = $ctlPort
    rate_limit_per_sec = 60
    rate_burst         = 60
    allow_processes    = @('notepad.exe')
    deadman_ms         = 0
} | ConvertTo-Json | Set-Content -Path $configPath -Encoding ascii
$env:IU_AHK_CONFIG = $configPath

# Provenance (verify.py checks the trace's tool block against this).
[ordered]@{
    source_archive_sha256 = (Get-FileHash $SourceZipPath -Algorithm SHA256).Hash.ToLower()
    source_ref            = 'v1.1.37.02'
    source_commit         = '16ea5db9247812593c53bbb0444422524cf1a1df'
    patchset_sha256       = (Get-FileHash $PatchPath -Algorithm SHA256).Hash.ToLower()
    binary_sha256         = (Get-FileHash $ExePath -Algorithm SHA256).Hash.ToLower()
    build_id              = $(if ($env:IU_STABLE_ID) { $env:IU_STABLE_ID } else { "$env:GITHUB_RUN_ID-$env:GITHUB_RUN_ATTEMPT" })
    qualification_run     = "$env:GITHUB_RUN_ID-$env:GITHUB_RUN_ATTEMPT"
    runner_image          = $env:ImageOS
} | ConvertTo-Json | Set-Content -Path (Join-Path $ProofDir 'provenance.json') -Encoding ascii

Copy-Item (Join-Path $RepoRoot 'ahk\proof\drive.ahk') (Join-Path $ProofDir 'drive.ahk')

# Collector (shared envelope + hash chain), TCP listen mode.
$eventsPath = Join-Path $ProofDir 'events.jsonl'
$collector = Start-Process -FilePath 'python' -PassThru -WindowStyle Hidden `
    -RedirectStandardError (Join-Path $ProofDir 'collector.log') `
    -ArgumentList @((Join-Path $RepoRoot 'common\event_collector.py'), '--tcp', "127.0.0.1:$sinkPort",
        '--out', $eventsPath, '--tool-name', 'autohotkey')
$listening = $false
foreach ($i in 1..60) {
    try {
        $probe = New-Object System.Net.Sockets.TcpClient
        $probe.Connect('127.0.0.1', $sinkPort)
        $probe.Close()
        $listening = $true
        break
    } catch { Start-Sleep -Milliseconds 250 }
}
if (-not $listening) { throw 'collector did not start listening' }

# Control driver (waits for the drive's ready flag, then pause/resume/abort).
$driver = Start-Process -FilePath 'python' -PassThru -WindowStyle Hidden `
    -RedirectStandardError (Join-Path $ProofDir 'control-driver.err.log') `
    -ArgumentList @((Join-Path $RepoRoot 'ahk\proof\control_driver.py'), $ProofDir, $ctlPort)

# Drive: the built interpreter runs drive.ahk against Notepad.
$drive = Start-Process -FilePath $ExePath -PassThru `
    -ArgumentList @((Join-Path $RepoRoot 'ahk\proof\drive.ahk'), $ProofDir)
$doneFlag = Join-Path $ProofDir 'drive-done.flag'
$deadline = (Get-Date).AddSeconds(300)
while (-not (Test-Path $doneFlag) -and (Get-Date) -lt $deadline) {
    if ($drive.HasExited) { break }
    Start-Sleep -Milliseconds 250
}
# The completion flag can precede normal exit. Use the launched object throughout.
function Stop-ProofChild([System.Diagnostics.Process]$Child) {
    try { $Child.Kill() } catch {
        if (-not $Child.HasExited) { throw }
    }
    if (-not $Child.WaitForExit(5000)) { throw 'Fixture cleanup timeout' }
}
if (-not $drive.WaitForExit(5000)) {
    Stop-ProofChild $drive
    throw 'Fixture did not exit normally'
}
if (!(Test-Path $doneFlag) -or $drive.ExitCode -ne 0) { throw 'Incomplete fixture' }
if (-not $driver.WaitForExit(30000)) {
    Stop-ProofChild $driver
    throw 'Control driver timeout'
}
if ($driver.ExitCode -ne 0) { throw 'Control driver failed' }
Start-Sleep -Seconds 1  # let the collector flush the tail
if (-not $collector.HasExited) { Stop-ProofChild $collector }

python (Join-Path $RepoRoot 'ahk\proof\verify.py') $ProofDir
exit $LASTEXITCODE
