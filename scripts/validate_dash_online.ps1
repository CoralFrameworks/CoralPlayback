# Runs the curated online DASH smoke cases. No dash.js code is used: the catalog only supplies
# public MPD URLs.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 45,
  [switch]$IncludeLive
)
$ErrorActionPreference = "Stop"
$cases = @(
  @{ name = "axinom-clear"; url = "https://media.axprod.net/TestVectors/v7-Clear/Manifest.mpd"; required = $true },
  @{ name = "axinom-multiperiod"; url = "https://media.axprod.net/TestVectors/v7-Clear/Manifest_MultiPeriod.mpd"; required = $true },
  @{ name = "livesim-vod"; url = "https://livesim2.dashif.org/vod/testpic_2s/Manifest.mpd"; required = $true }
)
if ($IncludeLive) {
  $cases += @{ name = "livesim-live"; url = "https://livesim2.dashif.org/livesim2/testpic_2s/Manifest.mpd"; required = $false }
}

$failed = 0
foreach ($case in $cases) {
  $log = Join-Path $env:TEMP ("coral-dash-" + $case.name + ".log")
  Remove-Item $log -ErrorAction SilentlyContinue
  cmd /c "`"$((Resolve-Path $Probe).Path)`" $($case.url) --frames $Frames --timeout $TimeoutSeconds > `"$log`" 2>&1"
  $output = Get-Content $log -Raw -ErrorAction SilentlyContinue
  $match = [regex]::Match($output, "frames:\s+(\d+)")
  $decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
  $ready = $output -match "state after prepare: READY"
  $ok = $ready -and $decoded -ge $Frames
  $status = if ($ok) { "PASS" } else { "FAIL" }
  Write-Host ("{0}: {1} frames={2} ready={3}" -f $case.name, $status, $decoded, $ready)
  if (-not $ok -and $case.required) {
    $failed++
    Get-Content $log -ErrorAction SilentlyContinue | Select-Object -Last 8
  }
}
if ($failed -gt 0) {
  Write-Host "FAIL: $failed required DASH case(s) failed"
  exit 1
}
Write-Host "PASS: required DASH online cases delivered $Frames frames"
