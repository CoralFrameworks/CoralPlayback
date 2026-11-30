# Builds a real HLS SAMPLE-AES MPEG-TS fixture with Bento4's mp4hls.
#
# Bento4 is not vendored: set BENTO4_BIN to its bin directory (the directory that contains
# mp4hls.bat), or add it to PATH. The generated media playlist contains
# METHOD=SAMPLE-AES and references sample-aes.key next to the segments.
param(
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Output = "$env:TEMP\coral-hls-sample-aes",
  [string]$Bento4Bin = $env:BENTO4_BIN,
  [string]$KeyHex = "166634c675823c235a4a9446fad52e4d",
  [string]$KeyUri = "sample-aes.key"
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Source)) { throw "source not found: $Source" }
if (-not $Bento4Bin) {
  $command = Get-Command mp4hls.bat -ErrorAction SilentlyContinue
  if ($command -eq $null) {
    throw "Bento4 mp4hls.bat not found; set BENTO4_BIN to the Bento4 bin directory"
  }
  $Bento4Bin = Split-Path -Parent $command.Source
}
$mp4hls = Join-Path $Bento4Bin "mp4hls.bat"
if (-not (Test-Path $mp4hls)) { throw "mp4hls.bat not found in $Bento4Bin" }

Remove-Item $Output -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $Output | Out-Null
& $mp4hls --output-dir $Output --force --segment-duration 2 --encryption-mode SAMPLE-AES `
  --encryption-key $KeyHex --encryption-key-uri $KeyUri (Resolve-Path $Source).Path
if ($LASTEXITCODE -ne 0) { throw "mp4hls failed with exit code $LASTEXITCODE" }

$mediaDir = Join-Path $Output "media-1"
$playlist = Join-Path $mediaDir "stream.m3u8"
if (-not (Test-Path $playlist)) { throw "mp4hls did not create $playlist" }
if (-not (Select-String -Path $playlist -Pattern "METHOD=SAMPLE-AES" -Quiet)) {
  throw "the generated playlist does not declare METHOD=SAMPLE-AES"
}
$keyBytes = [byte[]]::new($KeyHex.Length / 2)
for ($i = 0; $i -lt $keyBytes.Length; ++$i) {
  $keyBytes[$i] = [Convert]::ToByte($KeyHex.Substring($i * 2, 2), 16)
}
[IO.File]::WriteAllBytes((Join-Path $mediaDir $KeyUri), $keyBytes)
Write-Host "fixture: $playlist"
Write-Host "key:     $(Join-Path $mediaDir $KeyUri)"
Write-Host "segments:"
Get-ChildItem $mediaDir -Filter *.ts | Select-Object -ExpandProperty Name
