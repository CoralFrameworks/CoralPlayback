# Live HLS regression. HLS live playlists use the chunk core.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Url = "https://demo.unified-streaming.com/k8s/live/stable/scte35.isml/.m3u8",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 45
)
$ErrorActionPreference = "Stop"
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-live.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($Url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  Remove-Item Env:\CORAL_USE_CHUNK_CORE -ErrorAction SilentlyContinue
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
  Write-Host "FAIL: live HLS ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: live HLS regression delivered $decoded frames"
