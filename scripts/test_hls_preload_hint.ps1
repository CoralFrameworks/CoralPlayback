# End-to-end test for HLS EXT-X-PRELOAD-HINT.
#
# The playlist announces seg002.m4s as a preload hint while only seg000/seg001 are playable. The
# probe prefetches seg002, the test then deletes the file from disk and publishes the matching
# EXT-X-PART. Playback must still reach 50 frames from the preload cache; without the cache the chunk
# loader would fail to open the deleted file.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File ./scripts/test_hls_preload_hint.ps1

param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Ffmpeg = "ffmpeg",
  [string]$WorkDir = "$env:TEMP\coral-hls-preload",
  [int]$Frames = 50,
  [int]$PrefetchWaitSeconds = 3,
  [int]$TimeoutSeconds = 25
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
@(
  "#EXTM3U",
  "#EXT-X-VERSION:7",
  "#EXT-X-TARGETDURATION:2",
  "#EXT-X-MEDIA-SEQUENCE:0",
  "#EXT-X-MAP:URI=`"init.mp4`"",
  "#EXT-X-PART-INF:PART-TARGET=1.0",
  "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=NO,PART-HOLD-BACK=2.0",
  "#EXT-X-PART:DURATION=1.0,URI=`"seg000.m4s`"",
  "#EXT-X-PART:DURATION=1.0,URI=`"seg001.m4s`"",
  "#EXT-X-PRELOAD-HINT:TYPE=PART,URI=`"seg002.m4s`""
) | Set-Content -Encoding ascii $playlist
$log = Join-Path $WorkDir "probe.log"
$err = Join-Path $WorkDir "probe.err.log"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList @($playlist, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
  -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow

Start-Sleep -Seconds $PrefetchWaitSeconds
Remove-Item (Join-Path $WorkDir "seg002.m4s") -Force
Add-Content -Encoding ascii $playlist "#EXT-X-PART:DURATION=1.0,URI=`"seg002.m4s`""
Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 10) -ErrorAction SilentlyContinue
$process.Refresh()
if (-not $process.HasExited) {
  Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
}
$output = Get-Content $log -Raw
$frameMatch = [regex]::Match($output, "frames:\s+(\d+)")
$decodedFrames = if ($frameMatch.Success) { [int]$frameMatch.Groups[1].Value } else { 0 }
if ($decodedFrames -lt $Frames) {
  Write-Host "FAIL: prefetched part was not served from cache (frames=$decodedFrames)"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 20
  exit 1
}
Write-Host "PASS: deleted prefetched part still delivered $decodedFrames frames"
