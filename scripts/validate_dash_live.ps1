# DASH live smoke test. LiveSim2 uses availabilityStartTime=1970, a rolling segment window, and
# occasionally expires a queued segment (HTTP 410). Retry the whole probe once on a network stall;
# the player itself skips expired chunks.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Url = "https://livesim2.dashif.org/livesim2/testpic_2s/Manifest.mpd",
  [int]$Frames = 300,
  [int]$TimeoutSeconds = 60,
  [int]$Attempts = 3
)
$ErrorActionPreference = "Stop"
for ($attempt = 1; $attempt -le $Attempts; $attempt++) {
  $log = Join-Path $env:TEMP "coral-dash-live-$attempt.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($Url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
  $output = Get-Content $log -Raw
  if ($null -eq $output) { $output = "" }
  $match = [regex]::Match($output, "frames:\s+(\d+)")
  $decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
  $ready = $output -match "state after prepare: READY"
  if ($ready -and $decoded -ge $Frames) {
    Write-Host "PASS: DASH live delivered $decoded frames (attempt $attempt)"
    exit 0
  }
  Write-Host "retry ${attempt}: ready=$ready frames=$decoded"
}
Write-Host "FAIL: DASH live did not reach $Frames frames in $Attempts attempts"
Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
exit 1
