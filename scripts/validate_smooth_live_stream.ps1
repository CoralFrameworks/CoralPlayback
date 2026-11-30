# SmoothStreaming live gate with the real SuperSpeedway fragments.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$ManifestUrl = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/Manifest",
  [int]$MinFrames = 80,
  [int]$TimeoutSeconds = 40
)
$ErrorActionPreference = "Stop"
$base = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/"
$dir = Join-Path $env:TEMP "coral-smooth-live-final"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $dir "test.ism") | Out-Null
$raw = curl.exe -s --max-time 30 $ManifestUrl
if ([string]::IsNullOrWhiteSpace($raw)) { Write-Host "SKIP: manifest unavailable"; exit 0 }
$manifest = Join-Path $dir "test.ism/Manifest"
function Prepare-Manifest([string]$text, [switch]$Truncate) {
  $result = [regex]::Replace($text, '<SmoothStreamingMedia ', '<SmoothStreamingMedia IsLive="TRUE" ')
  $result = $result.Replace('Url="QualityLevels', 'Url="' + $base + 'QualityLevels')
  if ($Truncate) {
    $result = [regex]::Replace($result,
      '(<StreamIndex[^>]*>.*?<c[^>]*/>)(.*?)(</StreamIndex>)',
      '$1$3', [System.Text.RegularExpressions.RegexOptions]::Singleline)
  }
  return $result
}
Prepare-Manifest $raw -Truncate | Set-Content $manifest -Encoding utf8
$port = Get-Random -Minimum 25000 -Maximum 26000
$serverScript = Join-Path $PSScriptRoot "hls_range_server.py"
$server = Start-Process -FilePath "python" `
  -ArgumentList @($serverScript, "$port", $dir) -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
$env:CORAL_USE_SS_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-smooth-live-final.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = "http://127.0.0.1:$port/test.ism/Manifest"
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "200", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Start-Sleep -Seconds 4
  Prepare-Manifest $raw | Set-Content $manifest -Encoding utf8
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  Remove-Item Env:\CORAL_USE_SS_CHUNK_CORE -ErrorAction SilentlyContinue
  if (-not $server.HasExited) { Stop-Process -Id $server.Id -Force -ErrorAction SilentlyContinue }
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $MinFrames) {
  Write-Host "FAIL: Smooth live ready=$($output -match 'READY') frames=$decoded (wanted >= $MinFrames)"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: SmoothStreaming live delivered $decoded frames"
