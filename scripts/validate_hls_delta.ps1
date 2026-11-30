# HLS delta-update gate: reload returns EXT-X-SKIP instead of the full playlist.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$MinFrames = 80,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-delta"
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
if ($segments.Count -lt 2) { Write-Host "SKIP: ffmpeg produced fewer than two segments"; exit 0 }
$playlist = Join-Path $dir "live.m3u8"
@"
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:0
#EXT-X-MAP:URI="init.mp4"
#EXTINF:5.0,
$($segments[0].Name)
"@ | Set-Content $playlist -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-delta.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = $playlist.Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "200", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Start-Sleep -Seconds 4
  @"
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:1
#EXT-X-SKIP:SKIPPED-SEGMENTS=1
#EXT-X-MAP:URI="init.mp4"
#EXTINF:5.0,
$($segments[1].Name)
"@ | Set-Content $playlist -Encoding ascii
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
  Write-Host "FAIL: HLS delta ready=$($output -match 'READY') frames=$decoded (wanted >= $MinFrames)"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS delta update delivered $decoded frames"
