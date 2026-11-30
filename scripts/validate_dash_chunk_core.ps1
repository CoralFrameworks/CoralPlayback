# Phase 3 smoke gate: run the local DASH mirror through the new DashChunkSource path.
param(
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
$old = $env:CORAL_USE_DASH_CHUNK_CORE
$env:CORAL_USE_DASH_CHUNK_CORE = "1"
try {
  powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "validate_dash_local.ps1")
} finally {
  if ($null -eq $old) { Remove-Item Env:\CORAL_USE_DASH_CHUNK_CORE -ErrorAction SilentlyContinue }
  else { $env:CORAL_USE_DASH_CHUNK_CORE = $old }
}
