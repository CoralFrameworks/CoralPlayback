# Phase 3 online gate: the chunk-core DASH path must reach READY and decode frames.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 90
)
$ErrorActionPreference = "Stop"
$urls = @(
  "https://media.axprod.net/TestVectors/v7-Clear/Manifest_1080p.mpd",
  "https://media.axprod.net/TestVectors/v7-Clear/Manifest.mpd",
  "https://media.axprod.net/TestVectors/v7-Clear/Manifest_MultiPeriod_1080p.mpd"
)
$old = $env:CORAL_USE_DASH_CHUNK_CORE
$env:CORAL_USE_DASH_CHUNK_CORE = "1"
$passed = 0
try {
  foreach ($url in $urls) {
    $ok = $false
    for ($attempt = 1; $attempt -le 2 -and -not $ok; $attempt++) {
      $log = Join-Path $env:TEMP ("coral-dash-chunk-" + [guid]::NewGuid().ToString("N") + ".log")
      $err = $log + ".err"
      $process = Start-Process -FilePath (Resolve-Path $Probe) `
        -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
        -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
      Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 20) -ErrorAction SilentlyContinue
      $process.Refresh()
      if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
      $output = Get-Content $log -Raw
      if ($null -eq $output) { $output = "" }
      $ready = $output -match "state after prepare: READY"
      $match = [regex]::Match($output, "frames:\s+(\d+)")
      $decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
      if ($ready -and $decoded -ge $Frames) {
        Write-Host ("PASS {0} frames={1}" -f $url, $decoded)
        $ok = $true
      } else {
        Write-Host ("FAIL attempt {0} {1} ready={2} frames={3}" -f $attempt, $url, $ready, $decoded)
        Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 3
      }
      Remove-Item $log, $err -ErrorAction SilentlyContinue
    }
    if ($ok) { ++$passed }
  }
} finally {
  if ($null -eq $old) { Remove-Item Env:\CORAL_USE_DASH_CHUNK_CORE -ErrorAction SilentlyContinue }
  else { $env:CORAL_USE_DASH_CHUNK_CORE = $old }
}
Write-Host ("DASH chunk-core gate: {0}/{1}" -f $passed, $urls.Count)
if ($passed -lt $urls.Count) { exit 1 }
