# LL-HLS blocking reload gate: serve a live playlist over HTTP with CAN-BLOCK-RELOAD, then append
# a segment while the player is running.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$MinFrames = 80,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-blocking"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previousErrorAction = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location $dir
& $Ffmpeg -y -stream_loop 1 -i $sourcePath -t 10 -c:v libx264 -preset ultrafast -c:a aac `
  -force_key_frames "expr:gte(t,n_forced*5)" -f hls -hls_time 5 -hls_playlist_type vod `
  -hls_segment_type fmp4 -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" `
  "vod.m3u8" *> $null
$ffmpegExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previousErrorAction
if ($ffmpegExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
$segments = @(Get-ChildItem $dir -Filter "seg*.m4s" | Sort-Object Name)
if ($segments.Count -lt 2) { Write-Host "SKIP: fewer than two segments"; exit 0 }
$playlist = Join-Path $dir "live.m3u8"
@"
#EXTM3U
#EXT-X-VERSION:9
#EXT-X-TARGETDURATION:5
#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES,CAN-SKIP-UNTIL=12.0,PART-HOLD-BACK=1.0
#EXT-X-MEDIA-SEQUENCE:0
#EXT-X-MAP:URI="init.mp4"
#EXTINF:5.0,
$($segments[0].Name)
"@ | Set-Content $playlist -Encoding ascii
$port = Get-Random -Minimum 18000 -Maximum 19000
$serverScript = Join-Path $PSScriptRoot "hls_range_server.py"
$requestLog = Join-Path $dir "requests.log"
$server = Start-Process -FilePath "python" `
  -ArgumentList @($serverScript, "$port", $dir, $requestLog) `
  -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-blocking.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = "http://127.0.0.1:$port/live.m3u8"
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "200", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Start-Sleep -Seconds 4
  Add-Content $playlist "#EXTINF:5.0," -Encoding ascii
  Add-Content $playlist $segments[1].Name -Encoding ascii
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  Remove-Item Env:\CORAL_USE_CHUNK_CORE -ErrorAction SilentlyContinue
  if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue }
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $MinFrames) {
  Write-Host "FAIL: blocking reload ready=$($output -match 'READY') frames=$decoded (wanted >= $MinFrames)"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
if (-not (Select-String -Path $requestLog -Pattern "_HLS_skip=YES" -Quiet)) {
  Write-Host "FAIL: blocking reload did not request _HLS_skip"
  exit 1
}
Write-Host "PASS: HLS blocking reload delivered $decoded frames"
