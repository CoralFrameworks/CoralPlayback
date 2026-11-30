# ClearKey DASH end-to-end smoke test using the Axinom v7 test vector.
# The KID/key pair is test-vector data, not dash.js code.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Url = "https://media.axprod.net/TestVectors/v7-MultiDRM-SingleKey/Manifest_1080p_ClearKey.mpd",
  [string]$Kid = "9eb4050de44b4802932e27d75083e266",
  [string]$Key = "166634c675823c235a4a9446fad52e4d",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 45
)
$ErrorActionPreference = "Stop"
$log = Join-Path $env:TEMP "coral-dash-clearkey.log"
$err = $log + ".err"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList @($Url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds",
      "--clearkey", "${Kid}:${Key}") `
  -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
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
Write-Host "PASS: ClearKey DASH delivered $decoded frames"
