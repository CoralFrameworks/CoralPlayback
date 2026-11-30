# Parser-only DASH gate: parse ten public MPDs and require at least one representation.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/dash_manifest_probe.exe",
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
$urls = @(
  "https://media.axprod.net/TestVectors/v7-Clear/Manifest.mpd",
  "https://media.axprod.net/TestVectors/v7-Clear/Manifest_MultiPeriod.mpd",
  "https://media.axprod.net/TestVectors/v7-MultiDRM-SingleKey/Manifest_1080p.mpd",
  "https://dash.akamaized.net/akamai/bbb_30fps/bbb_30fps.mpd",
  "https://dash.akamaized.net/dash264/TestCases/1a/sony/SNE_DASH_SD_CASE1A_REVISED.mpd",
  "https://dash.akamaized.net/dash264/TestCases/2c/qualcomm/1/MultiResMPEG2.mpd",
  "https://livesim2.dashif.org/vod/testpic_2s/Manifest.mpd",
  "https://livesim2.dashif.org/livesim2/testpic_2s/Manifest.mpd",
  "https://storage.googleapis.com/wvmedia/clear/h264/tears/tears.mpd",
  "https://dash.akamaized.net/dash264/TestCases/1a/netflix/exMPD_BIP_TC1.mpd"
)
$passed = 0
foreach ($url in $urls) {
  $log = Join-Path $env:TEMP ("coral-dash-parser-" + [guid]::NewGuid().ToString("N") + ".log")
  $err = $log + ".err"
  $process = Start-Process -FilePath (Resolve-Path $Probe) -ArgumentList @($url) `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout $TimeoutSeconds -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
  $output = Get-Content $log -Raw
  if ($null -eq $output) { $output = "" }
  $match = [regex]::Match($output, "representations=(\d+) segments=(\d+)")
  if ($match.Success -and [int]$match.Groups[1].Value -gt 0) {
    Write-Host ("PASS {0} reps={1} segs={2}" -f $url, $match.Groups[1].Value,
        $match.Groups[2].Value)
    ++$passed
  } else {
    Write-Host ("FAIL {0}" -f $url)
    Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 3
  }
  Remove-Item $log, $err -ErrorAction SilentlyContinue
}
Write-Host ("DASH parser gate: {0}/{1}" -f $passed, $urls.Count)
if ($passed -lt $urls.Count) { exit 1 }
