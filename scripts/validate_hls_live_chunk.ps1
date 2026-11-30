# HLS live media playlist snapshot through the chunk core. A full refresh loop is still open;
# this gate proves the live timeline and chunk path can play the current window.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-live-chunk"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previousErrorAction = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location $dir
& $Ffmpeg -y -i $sourcePath -c copy -f hls -hls_time 2 -hls_playlist_type vod `
  -hls_segment_type fmp4 -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" `
  "vod.m3u8" *> $null
$ffmpegExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previousErrorAction
if ($ffmpegExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
# Rebuild the playlist as an un-ended live window.
$segments = Get-ChildItem $dir -Filter "seg*.m4s" | Sort-Object Name
$lines = @("#EXTM3U", "#EXT-X-VERSION:7", "#EXT-X-TARGETDURATION:5",
  "#EXT-X-MEDIA-SEQUENCE:0", '#EXT-X-MAP:URI="init.mp4"')
foreach ($segment in $segments) {
  $lines += "#EXTINF:5.0,"
  $lines += $segment.Name
}
$playlist = Join-Path $dir "live.m3u8"
$lines | Set-Content $playlist -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-live-chunk.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = $playlist.Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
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
  Write-Host "FAIL: live chunk snapshot ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS live chunk snapshot delivered $decoded frames"
