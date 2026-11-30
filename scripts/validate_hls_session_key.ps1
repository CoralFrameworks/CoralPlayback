# HLS master session key: the media playlist has no EXT-X-KEY; the master supplies it.
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-session-key"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $dir "variant") | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$previousErrorAction = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location (Join-Path $dir "variant")
& $Ffmpeg -y -i $sourcePath -c copy -f hls -hls_time 5 -hls_playlist_type vod `
  -hls_segment_type fmp4 -hls_fmp4_init_filename init.mp4 -hls_segment_filename "seg%03d.m4s" `
  "media.m3u8" *> $null
$ffmpegExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previousErrorAction
if ($ffmpegExit -ne 0) { Write-Host "SKIP: ffmpeg failed"; exit 0 }
$key = [byte[]](0..15)
[IO.File]::WriteAllBytes((Join-Path $dir "key.bin"), $key)
$segments = @(Get-ChildItem (Join-Path $dir "variant") -Filter "seg*.m4s" | Sort-Object Name)
$plainBytes = [IO.File]::ReadAllBytes($segments[0].FullName)
$aes = [System.Security.Cryptography.Aes]::Create()
$aes.Mode = [System.Security.Cryptography.CipherMode]::CBC
$aes.Padding = [System.Security.Cryptography.PaddingMode]::PKCS7
$aes.Key = $key
$iv = New-Object byte[] 16
$aes.IV = $iv
$encryptor = $aes.CreateEncryptor()
$cipher = $encryptor.TransformFinalBlock($plainBytes, 0, $plainBytes.Length)
$encryptor.Dispose()
$aes.Dispose()
[IO.File]::WriteAllBytes($segments[0].FullName, $cipher)
$variant = Join-Path $dir "variant/media.m3u8"
@"
#EXTM3U
#EXT-X-VERSION:7
#EXT-X-TARGETDURATION:5
#EXT-X-MEDIA-SEQUENCE:0
#EXT-X-MAP:URI="init.mp4"
#EXTINF:5.0,
$($segments[0].Name)
#EXT-X-ENDLIST
"@ | Set-Content $variant -Encoding ascii
$master = Join-Path $dir "master.m3u8"
@"
#EXTM3U
#EXT-X-SESSION-KEY:METHOD=AES-128,URI="key.bin"
#EXT-X-STREAM-INF:BANDWIDTH=2560000,RESOLUTION=720x1280
variant/media.m3u8
"@ | Set-Content $master -Encoding ascii
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-session-key.log"
  $err = $log + ".err"
  Remove-Item $log, $err -ErrorAction SilentlyContinue
  $url = $master.Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
} finally {
  Remove-Item Env:\CORAL_USE_CHUNK_CORE -ErrorAction SilentlyContinue
}
$output = Get-Content $log -Raw
if ($null -eq $output) { $output = "" }
$match = [regex]::Match($output, "frames:\s+(\d+)")
$decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
  Write-Host "FAIL: session key ready=$($output -match 'READY') frames=$decoded"
  Get-Content $err -ErrorAction SilentlyContinue | Select-Object -Last 10
  exit 1
}
Write-Host "PASS: HLS master session key delivered $decoded frames"
