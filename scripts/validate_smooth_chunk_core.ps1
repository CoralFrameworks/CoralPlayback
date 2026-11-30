# Phase 5 gate: a real SmoothStreaming manifest through the chunk core.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Url = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/Manifest",
  [int]$Frames = 200,
  [int]$TimeoutSeconds = 40
)
$ErrorActionPreference = "Stop"
$old = $env:CORAL_USE_SS_CHUNK_CORE
$env:CORAL_USE_SS_CHUNK_CORE = "1"
$passed = $false
try {
  for ($attempt = 1; $attempt -le 2 -and -not $passed; $attempt++) {
    $log = Join-Path $env:TEMP "coral-smooth-chunk.log"
    $err = $log + ".err"
    Remove-Item $log, $err -ErrorAction SilentlyContinue
    $process = Start-Process -FilePath (Resolve-Path $Probe) `
      -ArgumentList @($Url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
      -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
    Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
    $process.Refresh()
    if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
    $output = Get-Content $log -Raw
    if ($null -eq $output) { $output = "" }
    $ready = $output -match "state after prepare: READY"
    $match = [regex]::Match($output, "frames:\s+(\d+)")
    $decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
    if ($ready -and $decoded -ge $Frames) {
      $passed = $true
      Write-Host "PASS: SmoothStreaming chunk core delivered $decoded frames"
    } else {
      Write-Host "FAIL attempt $attempt ready=$ready frames=$decoded"
      Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 5
    }
  }
} finally {
  if ($null -eq $old) { Remove-Item Env:\CORAL_USE_SS_CHUNK_CORE -ErrorAction SilentlyContinue }
  else { $env:CORAL_USE_SS_CHUNK_CORE = $old }
}
if (-not $passed) { exit 1 }
