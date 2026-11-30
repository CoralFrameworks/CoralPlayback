# HLS master live with two variants, both refreshed and appended during playback.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$MinFrames = 80,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-live-master"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previousErrorAction = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location $dir
& $Ffmpeg -y -stream_loop 1 -i $sourcePath -t 10 -c:v libx264 -preset ultrafast -c:a aac `
  -force_key_frames "expr:gte(t,n_forced*5)" `
  -f hls -hls_time 5 -hls_playlist_type vod -hls_segment_type fmp4 `
  -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" "vod.m3u8" *> $null
$ffmpegExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previousErrorAction
if ($ffmpegExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
$segments = @(Get-ChildItem $dir -Filter "seg*.m4s" | Sort-Object Name)
if ($segments.Count -lt 2) { Write-Host "SKIP: fewer than two segments"; exit 0 }
foreach ($name in @("v0", "v1")) {
  @"
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:0
#EXT-X-MAP:URI="init.mp4"
#EXTINF:5.0,
$($segments[0].Name)
"@ | Set-Content (Join-Path $dir "$name.m3u8") -Encoding ascii
}
$master = Join-Path $dir "master.m3u8"
@"
#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360
v0.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2560000,RESOLUTION=720x1280
v1.m3u8
"@ | Set-Content $master -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-live-master.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = $master.Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "200", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Start-Sleep -Seconds 4
  foreach ($name in @("v0", "v1")) {
    Add-Content (Join-Path $dir "$name.m3u8") "#EXTINF:5.0," -Encoding ascii
    Add-Content (Join-Path $dir "$name.m3u8") $segments[1].Name -Encoding ascii
  }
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
  Write-Host "FAIL: master live ready=$($output -match 'READY') frames=$decoded (wanted >= $MinFrames)"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS master live append delivered $decoded frames"
