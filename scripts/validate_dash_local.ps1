# Runs the DASH SegmentBase path against a local mirror of the clear tears asset.
#
# Only the audio and 240p representations are downloaded, so the test does not depend on the
# availability of the CDN during playback. The MPD is trimmed to those two representations.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Output = "$env:TEMP\coral-dash-local",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
New-Item -ItemType Directory -Force $Output | Out-Null
$base = "https://storage.googleapis.com/wvmedia/clear/h264/tears/"
$mpdPath = Join-Path $Output "tears.mpd"
$assets = @("tears_audio_eng.mp4", "tears_h264_baseline_240p_800.mp4")
if (-not (Test-Path $mpdPath)) {
  curl.exe -L -s ($base + "tears.mpd") -o $mpdPath
}
foreach ($name in $assets) {
  $path = Join-Path $Output $name
  if (-not (Test-Path $path) -or (Get-Item $path).Length -lt 100000) {
    curl.exe -L -s ($base + $name) -o $path
  }
}
$mpd = Get-Content $mpdPath -Raw
foreach ($id in @("2", "3", "4")) {
  $mpd = [regex]::Replace($mpd, '(?s)<Representation id="' + $id + '".*?</Representation>', "")
}
[IO.File]::WriteAllText($mpdPath, $mpd)

$log = Join-Path $Output "probe.log"
Remove-Item $log -ErrorAction SilentlyContinue
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList @($mpdPath, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
  -RedirectStandardOutput $log -RedirectStandardError ($log + ".err") -PassThru -NoNewWindow
Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
$process.Refresh()
if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
$output = Get-Content $log -Raw
if ($output -notmatch "state after prepare: READY") {
  Write-Host "FAIL: DASH local mirror did not reach READY"
  exit 1
}
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($decoded -lt $Frames) {
  Write-Host "FAIL: decoded $decoded frames"
  exit 1
}
Write-Host "PASS: local DASH mirror delivered $decoded frames"
