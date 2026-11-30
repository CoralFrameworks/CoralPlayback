# HLS AES-128 fixture with no explicit EXT-X-KEY IV. The IV must be the media sequence
# number, which is the regression this gate covers.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [int]$Sequence = 7,
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
$dir = Join-Path $env:TEMP "coral-hls-aes128-sequence"
New-Item -ItemType Directory -Force $dir | Out-Null
$plain = [IO.File]::ReadAllBytes((Resolve-Path $Source))
$key = [byte[]](0..15)
$iv = New-Object byte[] 16
$value = [uint64]$Sequence
for ($i = 15; $i -ge 0 -and $value -ne 0; $i--) {
  $iv[$i] = [byte]($value -band 0xFF)
  $value = $value -shr 8
}
$aes = [System.Security.Cryptography.Aes]::Create()
$aes.Mode = [System.Security.Cryptography.CipherMode]::CBC
$aes.Padding = [System.Security.Cryptography.PaddingMode]::PKCS7
$aes.Key = $key
$aes.IV = $iv
$encryptor = $aes.CreateEncryptor()
$cipher = $encryptor.TransformFinalBlock($plain, 0, $plain.Length)
$encryptor.Dispose()
$aes.Dispose()
[IO.File]::WriteAllBytes((Join-Path $dir "key.bin"), $key)
[IO.File]::WriteAllBytes((Join-Path $dir "segment.enc.mp4"), $cipher)
$playlist = Join-Path $dir "playlist.m3u8"
@"
#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:$Sequence
#EXT-X-KEY:METHOD=AES-128,URI="key.bin"
#EXTINF:5.0,
segment.enc.mp4
#EXT-X-ENDLIST
"@ | Set-Content $playlist -Encoding ascii
$url = $playlist.Replace('\', '/')
$log = Join-Path $env:TEMP "coral-hls-aes128-sequence.log"
$err = $log + ".err"
Remove-Item $log, $err -ErrorAction SilentlyContinue
$process = Start-Process -FilePath (Resolve-Path $Probe) `
  -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
  -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
$process.Refresh()
if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
$ready = $output -match "state after prepare: READY"
if (-not $ready -or $decoded -lt $Frames) {
  Write-Host "FAIL: ready=$ready frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS AES-128 sequence-IV delivered $decoded frames"
