# HLS master with separate video, audio and subtitle renditions through the chunk core.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-master-audio"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $dir "video") | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dir "audio") | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dir "sub") | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previousErrorAction = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location (Join-Path $dir "video")
& $Ffmpeg -y -i $sourcePath -map 0:v -c copy -f hls -hls_time 2 -hls_playlist_type vod `
  -hls_segment_type fmp4 -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" `
  "playlist.m3u8" *> $null
$videoExit = $LASTEXITCODE
Pop-Location
Push-Location (Join-Path $dir "audio")
& $Ffmpeg -y -i $sourcePath -map 0:a -c copy -f hls -hls_time 2 -hls_playlist_type vod `
  -hls_segment_type fmp4 -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" `
  "playlist.m3u8" *> $null
$audioExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previousErrorAction
if ($videoExit -ne 0 -or $audioExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
@"
WEBVTT

00:00:00.000 --> 00:00:05.000
Subtitle line.
"@ | Set-Content (Join-Path $dir "sub\\seg0.vtt") -Encoding ascii
@"
#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:5
#EXTINF:5.0,
seg0.vtt
#EXT-X-ENDLIST
"@ | Set-Content (Join-Path $dir "sub\\playlist.m3u8") -Encoding ascii
$master = Join-Path $dir "master.m3u8"
@"
#EXTM3U
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="aud",NAME="en",DEFAULT=YES,URI="audio/playlist.m3u8"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="en",DEFAULT=YES,URI="sub/playlist.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=2560000,RESOLUTION=720x1280,AUDIO="aud",SUBTITLES="subs"
video/playlist.m3u8
"@ | Set-Content $master -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-master-audio.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = $master.Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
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
  Write-Host "FAIL: master audio ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS master video+audio+subtitle chunk core delivered $decoded frames"
