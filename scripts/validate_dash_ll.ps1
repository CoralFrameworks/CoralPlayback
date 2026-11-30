# Low-latency DASH smoke: the segment is served slowly, after availabilityTimeOffset.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 4,
  [int]$TimeoutSeconds = 40
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-dash-ll"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previous = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location $dir
& $Ffmpeg -y -t 5 -i $sourcePath -c:v libx264 -preset ultrafast -an `
  -f dash -seg_duration 5 -use_template 1 -use_timeline 0 `
  -init_seg_name "init.mp4" -media_seg_name 'seg-$Number$.m4s' `
  "manifest.mpd" *> $null
$ffmpegExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previous
if ($ffmpegExit -ne 0) { Write-Host "SKIP: ffmpeg dash failed"; exit 0 }
$segments = @(Get-ChildItem $dir -Filter "seg-*.m4s" | Sort-Object Name)
if ($segments.Count -lt 1) { Write-Host "SKIP: no DASH segment"; exit 0 }
$port = Get-Random -Minimum 29000 -Maximum 30000
$mpd = Join-Path $dir "ll.mpd"
@"
<?xml version="1.0" encoding="utf-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="static" mediaPresentationDuration="PT5S"
     profiles="urn:mpeg:dash:profile:isoff-live:2011">
  <Period duration="PT5S">
    <AdaptationSet mimeType="video/mp4" segmentAlignment="true">
      <SegmentTemplate timescale="1000" duration="5000" startNumber="1"
          availabilityTimeOffset="1" availabilityTimeComplete="false"
          initialization="init.mp4" media="seg-`$Number`$.m4s"/>
      <Representation id="v" bandwidth="1000000" width="1280" height="720"/>
    </AdaptationSet>
  </Period>
</MPD>
"@ | Set-Content $mpd -Encoding ascii
$serverScript = Join-Path $PSScriptRoot "dash_slow_server.py"
$server = Start-Process -FilePath "python" `
  -ArgumentList @($serverScript, "$port", $dir) -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
$env:CORAL_USE_DASH_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-dash-ll.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = "http://127.0.0.1:$port/ll.mpd"
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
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
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
  Write-Host "FAIL: LL-DASH ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: LL-DASH slow segment delivered $decoded frames"
