# SmoothStreaming text StreamIndex gate: real video/audio manifest plus a local TTML fragment.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$ManifestUrl = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/Manifest",
  [int]$Frames = 4,
  [int]$TimeoutSeconds = 40
)
$ErrorActionPreference = "Stop"
$base = "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/SuperSpeedway_720.ism/"
$dir = Join-Path $env:TEMP "coral-smooth-text"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $dir "test.ism") | Out-Null
$raw = curl.exe -s --max-time 30 $ManifestUrl
if ([string]::IsNullOrWhiteSpace($raw)) { Write-Host "SKIP: manifest unavailable"; exit 0 }
$manifestText = $raw.Replace('Url="QualityLevels', 'Url="' + $base + 'QualityLevels')
$textIndex = @'
<StreamIndex Type="text" Name="text" Language="en" Url="QualityLevels({bitrate})/Fragments(text={start_time})" Timescale="10000000" Chunks="1">
<QualityLevel Index="0" Bitrate="1000" FourCC="TTML" />
<c t="0" d="20000000" />
</StreamIndex>
'@
$manifestText = $manifestText.Replace('</SmoothStreamingMedia>', $textIndex + '</SmoothStreamingMedia>')
$manifest = Join-Path $dir "test.ism/Manifest"
Set-Content $manifest $manifestText -Encoding utf8
$qualityDir = Join-Path $dir "test.ism"
$ttml = '<?xml version="1.0" encoding="utf-8"?><tt xmlns="http://www.w3.org/ns/ttml"><body><div><p begin="0s" end="2s">hello</p></div></body></tt>'
# The request path is /test.ism/QualityLevels(1000)/Fragments(text=0); keep it as a real file.
New-Item -ItemType Directory -Force (Join-Path $qualityDir "QualityLevels(1000)") | Out-Null
Set-Content (Join-Path $qualityDir "QualityLevels(1000)/Fragments(text=0)") $ttml -Encoding ascii
$port = Get-Random -Minimum 27000 -Maximum 28000
$serverScript = Join-Path $PSScriptRoot "hls_range_server.py"
$server = Start-Process -FilePath "python" `
  -ArgumentList @($serverScript, "$port", $dir) -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
$env:CORAL_USE_SS_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-smooth-text.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = "http://127.0.0.1:$port/test.ism/Manifest"
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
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
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
  Write-Host "FAIL: Smooth text ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: SmoothStreaming text source prepared with $decoded frames"
