# DASH CMAF gate: one fragmented MP4, one SegmentURL per moof range.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 100,
  [int]$TimeoutSeconds = 40
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-dash-cmaf"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previous = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $Ffmpeg -y -t 10 -i $sourcePath -c:v libx264 -preset ultrafast -an `
  -movflags frag_keyframe+empty_moov -frag_duration 2000000 "$dir/frag.mp4" *> $null
$ffmpegExit = $LASTEXITCODE
$ErrorActionPreference = $previous
if ($ffmpegExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
python (Join-Path $PSScriptRoot "cmaf_mpd.py") (Join-Path $dir "frag.mp4")
if ($LASTEXITCODE -ne 0) { Write-Host "SKIP: no CMAF fragments"; exit 0 }
$env:CORAL_USE_DASH_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-dash-cmaf.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = (Join-Path $dir "frag.mpd").Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  Remove-Item Env:\CORAL_USE_DASH_CHUNK_CORE -ErrorAction SilentlyContinue
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
  Write-Host "FAIL: DASH CMAF ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: DASH CMAF moof chunks delivered $decoded frames"
