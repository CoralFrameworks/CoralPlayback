# Long SmoothStreaming clear playback gate: exercises the merged SsMediaPeriod audio path.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Url = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/Manifest",
  [int]$Frames = 500,
  [int]$TimeoutSeconds = 90
)
$ErrorActionPreference = "Stop"
$log = Join-Path $env:TEMP "coral-smoothstreaming-long.log"
$err = $log + ".err"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList @($Url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds", "--audio") `
  -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 30) -ErrorAction SilentlyContinue
$process.Refresh()
if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
$output = Get-Content $log -Raw
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
$ready = $output -match "state after prepare: READY"
if (-not $ready -or $decoded -lt $Frames) {
  Write-Host "FAIL: ready=$ready frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: SmoothStreaming long playback delivered $decoded frames"
