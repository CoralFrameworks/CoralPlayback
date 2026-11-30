# End-to-end test for a live HLS playlist that stays empty (no new part) longer than its target
# duration and then publishes a new EXT-X-PART.
#
# The probe starts with two LL-HLS parts, waits for `EmptySeconds` while repeatedly reloading the same
# playlist, then appends a third part. The test passes only if the delayed reload loop eventually
# picks up the new part and the decoder produces the requested number of frames.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File ./scripts/test_hls_live_empty_playlist.ps1

param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Ffmpeg = "ffmpeg",
  [string]$WorkDir = "$env:TEMP\coral-hls-empty-playlist",
  [int]$Frames = 50,
  [int]$EmptySeconds = 7,
  [int]$TimeoutSeconds = 30
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$video = Join-Path $repo "assets\video\video720p_5s.mp4"
if (-not (Test-Path $Probe)) { throw "probe not found: $Probe" }
if (-not (Test-Path $video)) { throw "video fixture not found: $video" }

Remove-Item $WorkDir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
Push-Location $WorkDir
try {
  & $Ffmpeg -y -loglevel error -i $video -c:v libx264 -preset ultrafast `
    -g 25 -keyint_min 25 -sc_threshold 0 -c:a aac `
    -f hls -hls_time 1 -hls_playlist_type vod -hls_segment_type fmp4 `
    -hls_fmp4_init_filename init.mp4 `
    -hls_segment_filename "seg%03d.m4s" "vod.m3u8"
  if ($LASTEXITCODE -ne 0) { throw "ffmpeg could not create the fixture" }
}
finally {
  Pop-Location
}

$playlist = Join-Path $WorkDir "live.m3u8"
$parts = @(
  "#EXTM3U",
  "#EXT-X-VERSION:7",
  "#EXT-X-TARGETDURATION:2",
  "#EXT-X-MEDIA-SEQUENCE:0",
  "#EXT-X-MAP:URI=`"init.mp4`"",
  "#EXT-X-PART-INF:PART-TARGET=1.0",
  "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=NO,PART-HOLD-BACK=2.0",
  "#EXT-X-PART:DURATION=1.0,URI=`"seg000.m4s`"",
  "#EXT-X-PART:DURATION=1.0,URI=`"seg001.m4s`""
)
$parts | Set-Content -Encoding ascii $playlist
$log = Join-Path $WorkDir "probe.log"
$err = Join-Path $WorkDir "probe.err.log"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList @($playlist, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
  -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow

Start-Sleep -Seconds $EmptySeconds
Add-Content -Encoding ascii $playlist "#EXT-X-PART:DURATION=1.0,URI=`"seg002.m4s`""
Wait-Process -Id $process.Id -Timeout ($EmptySeconds + $TimeoutSeconds + 10) -ErrorAction SilentlyContinue
$process.Refresh()
if (-not $process.HasExited) {
  # The probe can outlive its frame report while releasing the player; the frame assertion below is
  # the actual contract of this test.
  Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
}
$output = Get-Content $log -Raw
$ready = $output -match "state after prepare: READY"
$frameMatch = [regex]::Match($output, "frames:\s+(\d+)")
$decodedFrames = if ($frameMatch.Success) { [int]$frameMatch.Groups[1].Value } else { 0 }
if (-not $ready -or $decodedFrames -lt $Frames) {
  Write-Host "FAIL: ready=$ready frames=$decodedFrames"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 20
  exit 1
}
Write-Host "PASS: empty playlist reloaded for ${EmptySeconds}s, then delivered $decodedFrames frames"
