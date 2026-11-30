# HLS EXT-X-MAP change gate: the second segment uses a different initialization map.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 40,
  [int]$TimeoutSeconds = 40
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-map-change"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $dir "a") | Out-Null
New-Item -ItemType Directory -Force (Join-Path $dir "b") | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previous = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location (Join-Path $dir "a")
& $Ffmpeg -y -i $sourcePath -t 5 -c:v libx264 -preset ultrafast -s 640x360 `
  -f hls -hls_time 5 -hls_playlist_type vod -hls_segment_type fmp4 `
  -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" "a.m3u8" *> $null
$aExit = $LASTEXITCODE
Pop-Location
Push-Location (Join-Path $dir "b")
& $Ffmpeg -y -i $sourcePath -t 5 -c:v libx264 -preset ultrafast -s 1280x720 `
  -f hls -hls_time 5 -hls_playlist_type vod -hls_segment_type fmp4 `
  -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" "b.m3u8" *> $null
$bExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previous
if ($aExit -ne 0 -or $bExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
$segA = @(Get-ChildItem (Join-Path $dir "a") -Filter "seg*.m4s" | Sort-Object Name)[0]
$segB = @(Get-ChildItem (Join-Path $dir "b") -Filter "seg*.m4s" | Sort-Object Name)[0]
Copy-Item (Join-Path $dir "a/init.mp4") (Join-Path $dir "init-a.mp4")
Copy-Item (Join-Path $dir "b/init.mp4") (Join-Path $dir "init-b.mp4")
Copy-Item $segA.FullName (Join-Path $dir "seg-a.m4s")
Copy-Item $segB.FullName (Join-Path $dir "seg-b.m4s")
$playlist = Join-Path $dir "map-change.m3u8"
@"
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:0
#EXT-X-MAP:URI="init-a.mp4"
#EXTINF:5.0,
seg-a.m4s
#EXT-X-DISCONTINUITY
#EXT-X-MAP:URI="init-b.mp4"
#EXTINF:5.0,
seg-b.m4s
#EXT-X-ENDLIST
"@ | Set-Content $playlist -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-map-change.log"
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
  Write-Host "FAIL: HLS map change ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS map change delivered $decoded frames"
