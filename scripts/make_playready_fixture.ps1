# ==================================================================================================
# CoralPlayback PlayReady fixture
# ==================================================================================================
# Builds a CENC-encrypted MP4 that the Windows PlayReady CDM can open, using the public Microsoft
# PlayReady test license service. The script:
#
#   * encrypts the video track with AES-CTR (CENC) and the test content key/KID,
#   * inserts the matching PlayReady PSSH box before the `moov` box (ffmpeg writes `tenc` but no
#     `pssh`), and
#   * prints the environment variables the protected tests read.
#
# The test key/KID and license endpoint are the public values from Microsoft's PlayReady test
# service. This fixture is for local validation only, not for distribution.
#
# Example:
#   ./scripts/make_playready_fixture.ps1
#   $env:CORAL_PROTECTED_MP4 = ./assets/video/playready_720p_5s.mp4
#   $env:CORAL_PLAYREADY_LICENSE_URL = "https://test.playready.microsoft.com/service/rightsmanager.asmx?PlayRight=1&kid=9eb4050d-e44b-4802-932e-27d75083e266&UseSimpleNonPersistentLicense=1"
#   ./build/tests/test_playback_source.exe --gtest_filter=ProtectedBackendTest.*
#

param(
    [string]$Source = (Join-Path $PSScriptRoot '..\assets\video\video720p_5s.mp4'),
    [string]$Output = (Join-Path $PSScriptRoot '..\assets\video\playready_720p_5s.mp4'),
    [string]$Ffmpeg = 'ffmpeg'
)

$ErrorActionPreference = 'Stop'

# Microsoft PlayReady test service values:
# content key "FmY0xnWCPCNaSpRG+tUuTQ==", KID 9eb4050d-e44b-4802-932e-27d75083e266.
$KeyHex = '166634c675823c235a4a9446fad52e4d'
$KidHex = '0d05b49e4be40248932e27d75083e266'
$PsshBase64 = 'AAAB5HBzc2gAAAAAmgTweZhAQoarkuZb4IhflQAAAcTEAQAAAQABALoBPABXAFIATQBIAEUAQQBEAEUAUgAgAHgAbQBsAG4AcwA9ACIAaAB0AHQAcAA6AC8ALwBzAGMAaABlAG0AYQBzAC4AbQBpAGMAcgBvAHMAbwBmAHQALgBjAG8AbQAvAEQAUgBNAC8AMgAwADAANwAvADAAMwAvAFAAbABhAHkAUgBlAGEAZAB5AEgAZQBhAGQAZQByACIAIAB2AGUAcgBzAGkAbwBuAD0AIgA0AC4AMAAuADAALgAwACIAPgA8AEQAQQBUAEEAPgA8AFAAUgBPAFQARQBDAFQASQBOAEYATwA+ADwASwBFAFkATABFAE4APgAxADYAPAAvAEsARQBZAEwARQBOAD4APABBAEwARwBJAEQAPgBBAEUAUwBDAFQAUgA8AC8AQQBMAEcASQBEAD4APAAvAFAAUgBPAFQARQBDAFQASQBOAEYATwA+ADwASwBJAEQAPgBEAFEAVwAwAG4AawB2AGsAQQBrAGkAVABMAGkAZgBYAFUASQBQAGkAWgBnAD0APQA8AC8ASwBJAEQAPgA8AC8ARABBAFQAQQA+ADwALwBXAFIATQBIAEUAQQBEAEUAUgA+AA=='
$LicenseUrl = 'https://test.playready.microsoft.com/service/rightsmanager.asmx?PlayRight=1&kid=9eb4050d-e44b-4802-932e-27d75083e266&UseSimpleNonPersistentLicense=1'

if (-not (Test-Path -LiteralPath $Source)) {
    throw "source file not found: $Source"
}

$outputFull = [System.IO.Path]::GetFullPath($Output)
$outputDirectory = [System.IO.Path]::GetDirectoryName($outputFull)
New-Item -ItemType Directory -Force -Path $outputDirectory | Out-Null
$encrypted = [System.IO.Path]::Combine($outputDirectory,
    [System.IO.Path]::GetFileNameWithoutExtension($outputFull) + '.enc.mp4')
if (Test-Path -LiteralPath $encrypted) {
    Remove-Item -LiteralPath $encrypted -Force
}

Write-Host "encrypting $Source"
& $Ffmpeg -y -i $Source -an -c:v copy -encryption_scheme cenc-aes-ctr `
    -encryption_key $KeyHex -encryption_kid $KidHex $encrypted
if ($LASTEXITCODE -ne 0) {
    throw "ffmpeg failed with exit code $LASTEXITCODE"
}

$bytes = [System.IO.File]::ReadAllBytes($encrypted)
$text = [System.Text.Encoding]::ASCII.GetString($bytes)
if ($text.IndexOf('pssh', [System.StringComparison]::Ordinal) -ge 0) {
    throw "ffmpeg already wrote a pssh box; this script expects the ffmpeg version that omits it"
}
$moov = $text.IndexOf('moov', [System.StringComparison]::Ordinal)
if ($moov -lt 4) {
    throw 'the encrypted file has no moov box'
}
$moovBox = $moov - 4
$pssh = [System.Convert]::FromBase64String($PsshBase64)

$result = New-Object byte[] ($bytes.Length + $pssh.Length)
[System.Array]::Copy($bytes, 0, $result, 0, $moovBox)
[System.Array]::Copy($pssh, 0, $result, $moovBox, $pssh.Length)
[System.Array]::Copy($bytes, $moovBox, $result, $moovBox + $pssh.Length, $bytes.Length - $moovBox)
[System.IO.File]::WriteAllBytes($outputFull, $result)
Remove-Item -LiteralPath $encrypted -Force

Write-Host "wrote $outputFull"
Write-Host ''
Write-Host 'run the protected tests with:'
Write-Host "  `$env:CORAL_PROTECTED_MP4 = '$outputFull'"
Write-Host "  `$env:CORAL_PLAYREADY_LICENSE_URL = '$LicenseUrl'"
Write-Host '  ./build/tests/test_playback_source.exe --gtest_filter=ProtectedBackendTest.*:WindowsDrmTest.AcquiresAPlayReadyLicense'
