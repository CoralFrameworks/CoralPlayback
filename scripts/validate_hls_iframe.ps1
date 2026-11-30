# HLS I-frame (trick-play) playlist gate.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-iframe"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$previous = $ErrorActionPreference
$sourcePath = (Resolve-Path $Source).Path
$ErrorActionPreference = "Continue"
Push-Location $dir
& $Ffmpeg -y -i $sourcePath -c copy -f hls -hls_time 2 `
  -hls_segment_type fmp4 -hls_flags iframes_only `
  -hls_fmp4_init_filename init.mp4 -hls_segment_filename "iframe%03d.m4s" `
  "iframe.m3u8" *> $null
$ffmpegExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previous
if ($ffmpegExit -ne 0 -or -not (Test-Path (Join-Path $dir "iframe.m3u8"))) {
  Write-Host "SKIP: ffmpeg cannot generate iframes_only"
  exit 0
}
$playlist = Get-Content (Join-Path $dir "iframe.m3u8") -Raw
if ($playlist -notmatch '\.m4s') { Write-Host "SKIP: no I-frame segments"; exit 0 }
@"
#EXTM3U
#EXT-X-I-FRAME-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=1280x720,CODECS="avc1.64001f",URI="iframe.m3u8"
"@ | Set-Content (Join-Path $dir "master.m3u8") -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
$env:CORAL_HLS_IFRAME = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-iframe.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = (Join-Path $dir "master.m3u8").Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  Remove-Item Env:\CORAL_USE_CHUNK_CORE -ErrorAction SilentlyContinue
  Remove-Item Env:\CORAL_HLS_IFRAME -ErrorAction SilentlyContinue
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
  Write-Host "FAIL: HLS I-frame ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS I-frame playlist delivered $decoded frames"
