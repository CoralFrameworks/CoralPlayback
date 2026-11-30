# Phase 1 gate: one HLS VOD path through the new chunk core.
# The fixture is a single-file MP4 segment with a media playlist, so the chunk source has no
# EXT-X-MAP dependency; the production fMP4 path is covered by the prefixed data source.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Segment = "./assets/video/video720p_5s.mp4",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
$dir = Join-Path $env:TEMP "coral-hls-chunk-core"
New-Item -ItemType Directory -Force $dir | Out-Null
Copy-Item (Resolve-Path $Segment) (Join-Path $dir "segment.mp4") -Force
$playlist = Join-Path $dir "playlist.m3u8"
@"
#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:5.0,
segment.mp4
#EXT-X-ENDLIST
"@ | Set-Content $playlist -Encoding ascii
$url = $playlist.Replace('\', '/')
$log = Join-Path $env:TEMP "coral-hls-chunk-core.log"
$err = $log + ".err"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$old = $env:CORAL_USE_CHUNK_CORE
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  if ($null -eq $old) { Remove-Item Env:\CORAL_USE_CHUNK_CORE -ErrorAction SilentlyContinue }
  else { $env:CORAL_USE_CHUNK_CORE = $old }
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
$ready = $output -match "state after prepare: READY"
if (-not $ready -or $decoded -lt $Frames) {
  Write-Host "FAIL: ready=$ready frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS chunk core delivered $decoded frames"

# The same chunk path must decrypt an AES-128 segment whose IV comes from the media sequence.
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "validate_hls_aes128_sequence_iv.ps1")
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
  if ($null -eq $old) { Remove-Item Env:\CORAL_USE_CHUNK_CORE -ErrorAction SilentlyContinue }
  else { $env:CORAL_USE_CHUNK_CORE = $old }
}
