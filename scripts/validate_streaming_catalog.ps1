# Validates CoralPlayback's HLS/DASH path against the ExoPlayer demo catalog.
#
# The catalog is the one shipped with the media3 checkout:
#   D:\Workspace\Android\media\demos\main\src\main\assets\media.exolist.json
# It contains clear DASH/HLS resources plus Widevine/PlayReady entries. This script runs the
# streaming_probe example, which counts decoded frames without the platform effect converter.
#
# Usage:
#   powershell -NoProfile -ExecutionPolicy Bypass -File ./scripts/validate_streaming_catalog.ps1
#   ... -Filter 'Clear DASH' -Frames 5 -TimeoutSeconds 300
#   ... -IncludeDrm   # only useful when a platform DRM manager is wired into the probe

param(
  [string]$Catalog = "D:\Workspace\Android\media\demos\main\src\main\assets\media.exolist.json",
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Filter = "",
  [int]$Frames = 5,
  [int]$TimeoutSeconds = 300,
  [int]$MaxSamples = 0,
  [switch]$IncludeDrm
)

$ErrorActionPreference = "Continue"

if (-not (Test-Path $Catalog)) {
  throw "catalog not found: $Catalog"
}
if (-not (Test-Path $Probe)) {
  throw "probe not found: $Probe (build the streaming_probe target first)"
}

$catalogJson = Get-Content $Catalog -Raw | ConvertFrom-Json

function Get-Samples($node, $group) {
  if ($null -eq $node) { return }
  if ($node -is [System.Management.Automation.PSCustomObject]) {
    if ($node.PSObject.Properties.Name -contains "uri") {
      [pscustomobject]@{
        Group = $group
        Name = $node.name
        Uri = $node.uri
        Drm = $node.drm_scheme
        License = $node.drm_license_uri
      }
    }
    foreach ($property in $node.PSObject.Properties) {
      $name = if ($property.Name -eq "samples" -and $group -eq "") { $node.name } else { $group }
      Get-Samples $property.Value $name
    }
  } elseif ($node -is [System.Collections.IEnumerable] -and $node -isnot [string]) {
    foreach ($item in $node) { Get-Samples $item $group }
  }
}

$samples = Get-Samples $catalogJson ""
$selected = $samples | Where-Object {
  $path = ($_.Uri -split '[?#]')[0]
  ($path.EndsWith(".mpd") -or $path.EndsWith(".m3u8")) -and
  (-not $_.Drm -or $IncludeDrm) -and
  ($Filter -eq "" -or $_.Group -like "*$Filter*" -or $_.Name -like "*$Filter*")
}

if (-not $selected) {
  Write-Host "no matching HLS/DASH samples"
  exit 1
}

$results = @()
$processed = 0
foreach ($sample in $selected) {
  if ($MaxSamples -gt 0 -and $processed -ge $MaxSamples) { break }
  ++$processed
  Write-Host ""
  Write-Host "== $($sample.Group) / $($sample.Name)"
  Write-Host "   $($sample.Uri)"
  $output = Join-Path $env:TEMP ("coral-stream-" + [guid]::NewGuid().ToString("N") + ".log")
  $arguments = @($sample.Uri, "--frames", "$Frames", "--timeout", "$TimeoutSeconds")
  if ($sample.Drm) {
    $arguments += @("--drm", $sample.Drm)
  }
  & $Probe @arguments *> $output
  $exitCode = $LASTEXITCODE
  $text = Get-Content $output -Raw
  $frameMatch = [regex]::Match($text, "frames:\s+(\d+)")
  $frames = if ($frameMatch.Success) { [int]$frameMatch.Groups[1].Value } else { 0 }
  $ready = $text -match "state after prepare: READY"
  $ok = ($exitCode -eq 0 -and $ready -and $frames -ge $Frames)
  $results += [pscustomobject]@{
    Group = $sample.Group
    Name = $sample.Name
    Type = if (($sample.Uri -split '[?#]')[0].EndsWith(".m3u8")) { "HLS" } else { "DASH" }
    Drm = $sample.Drm
    Ready = $ready
    Frames = $frames
    Exit = $exitCode
    Result = if ($ok) { "PASS" } else { "FAIL" }
    Log = $output
  }
}

Write-Host ""
$results | Format-Table Group, Name, Type, Drm, Ready, Frames, Exit, Result -AutoSize

$failed = $results | Where-Object { $_.Result -ne "PASS" }
if ($failed) {
  Write-Host ""
  Write-Host "failed logs:"
  $failed | ForEach-Object { Write-Host "  $($_.Log)" }
  exit 1
}
