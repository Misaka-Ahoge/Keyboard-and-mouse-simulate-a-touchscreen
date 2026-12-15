param([string]$Sdk = (Join-Path $PSScriptRoot 'sdk'))
$ErrorActionPreference = 'Stop'
$android = Join-Path $Sdk 'platforms/android-36/android.jar'
$tools = Join-Path $Sdk 'build-tools/36.0.0'
if (-not (Test-Path -LiteralPath $android)) { throw 'Android SDK Platform 36 and Build Tools 36.0.0 are required.' }

function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Failed: $Program ($LASTEXITCODE)" }
}

$work = Join-Path $PSScriptRoot '.build/apk'
$classes = Join-Path $work 'classes'
$out = Join-Path $PSScriptRoot 'out'
New-Item -ItemType Directory -Force -Path $classes, $out | Out-Null
$sources = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'src') -Recurse -File -Filter '*.java' | ForEach-Object FullName)
$receivers = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot '../..') -Directory -Filter '03_*')
if ($receivers.Count -ne 1) { throw 'Expected exactly one 03 receiver folder.' }
$pin = & python -B (Join-Path $PSScriptRoot '../receiver_pin.py') $receivers[0].FullName
if ($LASTEXITCODE -ne 0 -or $pin -cnotmatch '^[0-9a-f]{64}$') { throw 'Could not prepare the receiver identity.' }
$identity = Join-Path $work 'ReceiverIdentity.java'
@"
package local.phonemirror.viewer;
final class ReceiverIdentity {
    static final String PUBLIC_KEY_SHA256 = "$pin";
}
"@ | Set-Content -LiteralPath $identity -Encoding ASCII
$sources += $identity
$manifest = Join-Path $PSScriptRoot 'AndroidManifest.xml'
$unsigned = Join-Path $work 'unsigned.apk'
$aligned = Join-Path $work 'aligned.apk'
$output = Join-Path $out 'computer-view-lite.apk'
$keystore = Join-Path $PSScriptRoot '.keys/release.p12'
if (!(Test-Path -LiteralPath $keystore -PathType Leaf)) { throw 'Restore the original viewer signing key.' }
Invoke-Checked 'javac' (@('--release', '17', '-encoding', 'UTF-8', '-classpath', $android, '-d', $classes) + $sources)
Invoke-Checked 'jar' @('--create', '--file', (Join-Path $work 'classes.jar'), '-C', $classes, '.')
Invoke-Checked 'java' @('-cp', (Join-Path $tools 'lib/d8.jar'), 'com.android.tools.r8.D8', '--min-api', '34', '--lib', $android, '--output', $work, (Join-Path $work 'classes.jar'))
$aapt = Join-Path $tools 'aapt2.exe'
$compiledResources = Join-Path $work 'compiled-resources.zip'
Invoke-Checked $aapt @('compile', '--dir', (Join-Path $PSScriptRoot 'res'), '-o', $compiledResources)
Invoke-Checked $aapt @('link', '-I', $android, '--manifest', $manifest, '-o', $unsigned, $compiledResources)
Invoke-Checked 'jar' @('--update', '--file', $unsigned, '-C', $work, 'classes.dex')
Invoke-Checked (Join-Path $tools 'zipalign.exe') @('-f', '4', $unsigned, $aligned)
$signer = Join-Path $tools 'lib/apksigner.jar'
Invoke-Checked 'java' @('-jar', $signer, 'sign', '--ks', $keystore, '--ks-pass', 'pass:android', '--out', $output, $aligned)
Invoke-Checked 'java' @('-jar', $signer, 'verify', '--verbose', $output)
Write-Output $output
