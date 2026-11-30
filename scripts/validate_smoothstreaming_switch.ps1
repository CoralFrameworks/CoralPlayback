# Exercises a quality switch between two SsMediaPeriod video groups.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Url = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/Manifest",
  [int]$Frames = 300,
  [int]$TimeoutSeconds = 90
)
$ErrorActionPreference = "Stop"
$log = Join-Path $env:TEMP "coral-smoothstreaming-switch.log"
$err = $log + ".err"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList @($Url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds", "--audio",
      "--switch-quality") `
  -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 30) -ErrorAction SilentlyContinue
$process.Refresh()
if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
$output = Get-Content $log -Raw
$switched = $output -match "switched to video group"
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if (-not $switched -or $decoded -lt $Frames) {
  Write-Host "FAIL: switched=$switched frames=$decoded"
  exit 1
}
Write-Host "PASS: Smooth quality switch delivered $decoded frames"
