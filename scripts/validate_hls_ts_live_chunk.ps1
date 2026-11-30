# HLS live MPEG-TS chunk-core gate using a local live playlist.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Segment = "./assets/video/hls_ts_segment.ts",
  [int]$Frames = 10,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Segment)) { throw "TS segment not found: $Segment" }
$dir = Join-Path $env:TEMP "coral-hls-ts-live-chunk"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
Copy-Item $Segment (Join-Path $dir "segment.ts")
@(
  "#EXTM3U",
  "#EXT-X-VERSION:3",
  "#EXT-X-TARGETDURATION:2",
  "#EXTINF:1.0,",
  "segment.ts"
) | Set-Content (Join-Path $dir "index.m3u8") -Encoding utf8
$port = Get-Random -Minimum 29001 -Maximum 30000
$server = Start-Process -FilePath "python" `
  -ArgumentList @((Join-Path $PSScriptRoot "hls_range_server.py"), "$port", $dir) `
  -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
try {
  $log = Join-Path $env:TEMP "coral-hls-ts-live-chunk.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = "http://127.0.0.1:$port/index.m3u8"
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue }
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
  Write-Host "FAIL: HLS live TS chunk ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS live TS chunk core delivered $decoded frames"
