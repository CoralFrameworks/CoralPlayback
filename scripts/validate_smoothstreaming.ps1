# Validates the clear SmoothStreaming SuperSpeedway VOD from ExoPlayer's catalog.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [int]$Frames = 5,
  [int]$TimeoutSeconds = 60,
  [switch]$Audio
)
$ErrorActionPreference = "Stop"
$url = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/Manifest"
if (-not (Test-Path $Probe)) { throw "probe not found: $Probe" }
$log = Join-Path $env:TEMP "coral-smoothstreaming-probe.log"
$err = Join-Path $env:TEMP "coral-smoothstreaming-probe.err.log"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$arguments = @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds")
if ($Audio) { $arguments += "--audio" }
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList $arguments `
  -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
$process.Refresh()
if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
$output = Get-Content $log -Raw
$ready = $output -match "state after prepare: READY"
$frameMatch = [regex]::Match($output, "frames:\s+(\d+)")
$decodedFrames = if ($frameMatch.Success) { [int]$frameMatch.Groups[1].Value } else { 0 }
if (-not $ready -or $decodedFrames -lt $Frames) {
  Write-Host "FAIL: ready=$ready frames=$decodedFrames"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 20
  exit 1
}
Write-Host "PASS: SmoothStreaming clear VOD reached READY and delivered $decodedFrames frames"
