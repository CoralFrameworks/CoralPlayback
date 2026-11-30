# ClearKey DASH through the DASH chunk core, using the Axinom test vector.
param(
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 45
)
$ErrorActionPreference = "Stop"
$old = $env:CORAL_USE_DASH_CHUNK_CORE
$env:CORAL_USE_DASH_CHUNK_CORE = "1"
try {
  powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "validate_dash_clearkey.ps1") `
    -Frames $Frames -TimeoutSeconds $TimeoutSeconds
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
  if ($null -eq $old) { Remove-Item Env:\CORAL_USE_DASH_CHUNK_CORE -ErrorAction SilentlyContinue }
  else { $env:CORAL_USE_DASH_CHUNK_CORE = $old }
}
