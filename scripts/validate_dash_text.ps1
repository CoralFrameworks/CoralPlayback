# DASH text/WebVTT gate: real Axinom video/audio plus a local text adaptation.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$MpdUrl = "https://media.axprod.net/TestVectors/v7-Clear/Manifest_1080p.mpd",
  [int]$Frames = 4,
  [int]$TimeoutSeconds = 70
)
$ErrorActionPreference = "Stop"
$dir = Join-Path $env:TEMP "coral-dash-text"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$raw = curl.exe -s --max-time 30 $MpdUrl
if ([string]::IsNullOrWhiteSpace($raw)) { Write-Host "SKIP: MPD unavailable"; exit 0 }
$port = Get-Random -Minimum 28000 -Maximum 29000
$remoteBase = "https://media.axprod.net/TestVectors/v7-Clear/"
$localBase = "http://127.0.0.1:$port/"
$mpdText = [regex]::Replace($raw, '(<Period[^>]*>)', '$1' + "`n<BaseURL>$remoteBase</BaseURL>")
# Add a text AdaptationSet whose BaseURL overrides the period base.
$textAdaptation = @"
<AdaptationSet mimeType="text/vtt" lang="en">
<BaseURL>$localBase</BaseURL>
<SegmentTemplate timescale="1000" duration="2000" media="sub.vtt" />
<Representation id="text" bandwidth="1000"></Representation>
</AdaptationSet>
"@
$mpdText = $mpdText.Replace('</Period>', $textAdaptation + '</Period>')
$mpdPath = Join-Path $dir "Manifest.mpd"
Set-Content $mpdPath $mpdText -Encoding utf8
$vtt = "WEBVTT`n`n00:00:00.000 --> 00:00:02.000`nhello`n"
Set-Content (Join-Path $dir "sub.vtt") $vtt -Encoding ascii
$serverScript = Join-Path $PSScriptRoot "hls_range_server.py"
$server = Start-Process -FilePath "python" `
  -ArgumentList @($serverScript, "$port", $dir) -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1
$env:CORAL_USE_DASH_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-dash-text.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = "http://127.0.0.1:$port/Manifest.mpd"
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
  Write-Host "FAIL: DASH text ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: DASH text source prepared with $decoded frames"
