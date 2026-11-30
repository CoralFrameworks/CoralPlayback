# HLS live master with separate video and audio renditions, both appended during playback.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$MinFrames = 80,
  [int]$TimeoutSeconds = 35
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-live-master-audio"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $dir "video") | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dir "audio") | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previousErrorAction = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location (Join-Path $dir "video")
& $Ffmpeg -y -stream_loop 1 -i $sourcePath -t 10 -map 0:v -c:v libx264 -preset ultrafast `
  -force_key_frames "expr:gte(t,n_forced*5)" -f hls -hls_time 5 -hls_playlist_type vod `
  -hls_segment_type fmp4 -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" `
  "vod.m3u8" *> $null
$videoExit = $LASTEXITCODE
Pop-Location
Push-Location (Join-Path $dir "audio")
& $Ffmpeg -y -stream_loop 1 -i $sourcePath -t 10 -map 0:a -c:a aac `
  -f hls -hls_time 5 -hls_playlist_type vod -hls_segment_type fmp4 `
  -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" "vod.m3u8" *> $null
$audioExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previousErrorAction
if ($videoExit -ne 0 -or $audioExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
$videoSegments = @(Get-ChildItem (Join-Path $dir "video") -Filter "seg*.m4s" | Sort-Object Name)
$audioSegments = @(Get-ChildItem (Join-Path $dir "audio") -Filter "seg*.m4s" | Sort-Object Name)
if ($videoSegments.Count -lt 2 -or $audioSegments.Count -lt 2) {
  Write-Host "SKIP: fewer than two segments"
  exit 0
}
function Write-LivePlaylist([string]$path, [string]$segment) {
  @"
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:0
#EXT-X-MAP:URI="init.mp4"
#EXTINF:5.0,
$segment
"@ | Set-Content $path -Encoding ascii
}
Write-LivePlaylist (Join-Path $dir "video/live.m3u8") $videoSegments[0].Name
Write-LivePlaylist (Join-Path $dir "audio/live.m3u8") $audioSegments[0].Name
New-Item -ItemType Directory -Force (Join-Path $dir "sub") | Out-Null
@"
WEBVTT

00:00:00.000 --> 00:00:05.000
Live subtitle one.
"@ | Set-Content (Join-Path $dir "sub\\seg0.vtt") -Encoding ascii
@"
WEBVTT

00:00:05.000 --> 00:00:10.000
Live subtitle two.
"@ | Set-Content (Join-Path $dir "sub\\seg1.vtt") -Encoding ascii
@"
#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:5.0,
seg0.vtt
"@ | Set-Content (Join-Path $dir "sub\\live.m3u8") -Encoding ascii
$master = Join-Path $dir "master.m3u8"
@"
#EXTM3U
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aud",NAME="en",DEFAULT=YES,URI="audio/live.m3u8"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="en",DEFAULT=YES,URI="sub/live.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=2560000,RESOLUTION=720x1280,AUDIO="aud",SUBTITLES="subs"
video/live.m3u8
"@ | Set-Content $master -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-live-master-audio.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = $master.Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "200", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Start-Sleep -Seconds 4
  Add-Content (Join-Path $dir "video/live.m3u8") "#EXTINF:5.0," -Encoding ascii
  Add-Content (Join-Path $dir "video/live.m3u8") $videoSegments[1].Name -Encoding ascii
  Add-Content (Join-Path $dir "audio/live.m3u8") "#EXTINF:5.0," -Encoding ascii
  Add-Content (Join-Path $dir "audio/live.m3u8") $audioSegments[1].Name -Encoding ascii
  Add-Content (Join-Path $dir "sub/live.m3u8") "#EXTINF:5.0," -Encoding ascii
  Add-Content (Join-Path $dir "sub/live.m3u8") "seg1.vtt" -Encoding ascii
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
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $MinFrames) {
  Write-Host "FAIL: live master audio ready=$($output -match 'READY') frames=$decoded (wanted >= $MinFrames)"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS live master video+audio+subtitle append delivered $decoded frames"
