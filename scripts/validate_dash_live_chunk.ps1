# DASH live gate: update a dynamic MPD while the chunk-core player is running.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$MinFrames = 80,
  [int]$TimeoutSeconds = 35
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-dash-live-chunk"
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
Copy-Item $segments[0].FullName (Join-Path $dir "1.m4s") -Force
Copy-Item $segments[1].FullName (Join-Path $dir "2.m4s") -Force
$mpd = Join-Path $dir "manifest.mpd"
function Write-Mpd([int]$count) {
  $urls = ""
  for ($i = 1; $i -le $count; $i++) {
    $urls += "          <SegmentURL media=`"$i.m4s`" />`n"
  }
  @"
<?xml version="1.0" encoding="utf-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="dynamic" minimumUpdatePeriod="PT2S"
     availabilityStartTime="2026-01-01T00:00:00Z" timeShiftBufferDepth="PT20S"
     minBufferTime="PT2S" profiles="urn:mpeg:dash:profile:isoff-live:2011">
  <Period id="p0" start="PT0S">
    <AdaptationSet mimeType="video/mp4" segmentAlignment="true">
      <Representation id="v1" bandwidth="2000000" width="1280" height="720" codecs="avc1.64001f">
        <SegmentList timescale="1" duration="5">
          <Initialization sourceURL="init.mp4" />
$urls        </SegmentList>
      </Representation>
    </AdaptationSet>
  </Period>
</MPD>
"@ | Set-Content $mpd -Encoding ascii
}
Write-Mpd 1
$port = Get-Random -Minimum 19000 -Maximum 20000
$serverScript = Join-Path $PSScriptRoot "hls_range_server.py"
$requestLog = Join-Path $dir "requests.log"
$server = Start-Process -FilePath "python" `
  -ArgumentList @($serverScript, "$port", $dir, $requestLog) `
  -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
$env:CORAL_USE_DASH_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-dash-live-chunk.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = "http://127.0.0.1:$port/manifest.mpd"
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "200", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Start-Sleep -Seconds 4
  Write-Mpd 2
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  Remove-Item Env:\CORAL_USE_DASH_CHUNK_CORE -ErrorAction SilentlyContinue
  if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue }
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $MinFrames) {
  Write-Host "FAIL: DASH live ready=$($output -match 'READY') frames=$decoded (wanted >= $MinFrames)"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: DASH live chunk core delivered $decoded frames"
