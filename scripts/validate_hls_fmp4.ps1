# HLS fMP4 gate: real init.mp4 + .m4s segments, clear and AES-128 (no explicit IV).
param(
  [string]$Probe = "./build-win-ffmpeg/examples/streaming_probe.exe",
  [string]$Source = "./assets/video/video720p_5s.mp4",
  [string]$Ffmpeg = "C:/Program Files/ffmpeg/bin/ffmpeg.exe",
  [int]$Frames = 3,
  [int]$TimeoutSeconds = 30
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Ffmpeg)) { Write-Host "SKIP: ffmpeg not found"; exit 0 }
$dir = Join-Path $env:TEMP "coral-hls-fmp4"
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$plain = Join-Path $dir "plain"
New-Item -ItemType Directory -Force $plain | Out-Null
$sourcePath = (Resolve-Path $Source).Path
$args = @("-y", "-i", $sourcePath, "-c", "copy", "-f", "hls",
  "-hls_time", "2", "-hls_playlist_type", "vod", "-hls_segment_type", "fmp4",
  "-hls_fmp4_init_filename", "init.mp4", "-hls_segment_filename", "seg%03d.m4s",
  "playlist.m3u8")
$previousErrorAction = $ErrorActionPreference
$ErrorActionPreference = "Continue"
Push-Location $plain
& $Ffmpeg @args *> $null
$ffmpegExit = $LASTEXITCODE
Pop-Location
$ErrorActionPreference = $previousErrorAction
if ($ffmpegExit -ne 0 -or -not (Test-Path (Join-Path $plain "init.mp4"))) {
  Write-Host "SKIP: ffmpeg could not produce fMP4 HLS"
  exit 0
}
$env:CORAL_USE_CHUNK_CORE = "1"
try {
  $log = Join-Path $env:TEMP "coral-hls-fmp4.log"
  $url = (Join-Path $plain "playlist.m3u8").Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($url, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError ($log + ".err") -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
  $output = Get-Content $log -Raw
  $match = [regex]::Match($output, "frames:\s+(\d+)")
  $decoded = if ($match.Success) { [int]$match.Groups[1].Value } else { 0 }
  if ($output -notmatch "state after prepare: READY" -or $decoded -lt $Frames) {
    Write-Host "FAIL: clear fMP4 ready=$($output -match 'READY') frames=$decoded"
    exit 1
  }
  Write-Host "PASS: clear HLS fMP4 chunk core delivered $decoded frames"

  # A one-variant master playlist must take the same chunk path.
  $master = Join-Path $plain "master.m3u8"
  @"
#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360
playlist.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2560000,RESOLUTION=720x1280
playlist.m3u8
"@ | Set-Content $master -Encoding ascii
  $masterUrl = $master.Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($masterUrl, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError ($log + ".err") -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
  $masterOutput = Get-Content $log -Raw
  $masterMatch = [regex]::Match($masterOutput, "frames:\s+(\d+)")
  $masterDecoded = if ($masterMatch.Success) { [int]$masterMatch.Groups[1].Value } else { 0 }
  if ($masterOutput -notmatch "state after prepare: READY" -or $masterDecoded -lt $Frames) {
    Write-Host "FAIL: master fMP4 ready=$($masterOutput -match 'READY') frames=$masterDecoded"
    exit 1
  }
  Write-Host "PASS: HLS master chunk core delivered $masterDecoded frames"

  # ffmpeg does not encrypt fMP4 yet. Encrypt the generated media segments ourselves; the init
  # segment stays clear, exactly as HLS AES-128 fMP4 packaging does.
  $encrypted = Join-Path $dir "encrypted"
  New-Item -ItemType Directory -Force $encrypted | Out-Null
  $key = [byte[]](0..15)
  [IO.File]::WriteAllBytes((Join-Path $encrypted "key.bin"), $key)
  Copy-Item (Join-Path $plain "init.mp4") (Join-Path $encrypted "init.mp4") -Force
  $segmentFiles = Get-ChildItem $plain -Filter "seg*.m4s" | Sort-Object Name
  $playlistLines = @("#EXTM3U", "#EXT-X-VERSION:7", "#EXT-X-TARGETDURATION:5",
    "#EXT-X-MEDIA-SEQUENCE:0", '#EXT-X-MAP:URI="init.mp4"',
    '#EXT-X-KEY:METHOD=AES-128,URI="key.bin"')
  for ($i = 0; $i -lt $segmentFiles.Count; $i++) {
    $plainBytes = [IO.File]::ReadAllBytes($segmentFiles[$i].FullName)
    $aes = [System.Security.Cryptography.Aes]::Create()
    $aes.Mode = [System.Security.Cryptography.CipherMode]::CBC
    $aes.Padding = [System.Security.Cryptography.PaddingMode]::PKCS7
    $aes.Key = $key
    $iv = New-Object byte[] 16
    $iv[15] = [byte]$i
    $aes.IV = $iv
    $encryptor = $aes.CreateEncryptor()
    $cipher = $encryptor.TransformFinalBlock($plainBytes, 0, $plainBytes.Length)
    $encryptor.Dispose()
    $aes.Dispose()
    [IO.File]::WriteAllBytes((Join-Path $encrypted $segmentFiles[$i].Name), $cipher)
    $playlistLines += "#EXTINF:5.0,"
    $playlistLines += $segmentFiles[$i].Name
  }
  $playlistLines += "#EXT-X-ENDLIST"
  $playlistLines | Set-Content (Join-Path $encrypted "playlist.m3u8") -Encoding ascii
  $encUrl = (Join-Path $encrypted "playlist.m3u8").Replace('\', '/')
  $process = Start-Process -FilePath (Resolve-Path $Probe) `
    -ArgumentList @($encUrl, "--frames", "$Frames", "--timeout", "$TimeoutSeconds") `
    -RedirectStandardOutput $log -RedirectStandardError ($log + ".err") -PassThru -NoNewWindow
  Wait-Process -Id $process.Id -Timeout ($TimeoutSeconds + 15) -ErrorAction SilentlyContinue
  $process.Refresh()
  if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
  $encOutput = Get-Content $log -Raw
  $encMatch = [regex]::Match($encOutput, "frames:\s+(\d+)")
  $encDecoded = if ($encMatch.Success) { [int]$encMatch.Groups[1].Value } else { 0 }
  if ($encOutput -notmatch "state after prepare: READY" -or $encDecoded -lt $Frames) {
    Write-Host "FAIL: AES fMP4 ready=$($encOutput -match 'READY') frames=$encDecoded"
    exit 1
  }
  Write-Host "PASS: AES HLS fMP4 chunk core delivered $encDecoded frames"
} finally {
  Remove-Item Env:\CORAL_USE_CHUNK_CORE -ErrorAction SilentlyContinue
}
