# SPDX-License-Identifier: GPL-2.0-or-later
# Exercise the actual packaged-launch preflight function without a ROM or HMD.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$tokens=$null; $errors=$null
$ast=[System.Management.Automation.Language.Parser]::ParseFile(
    (Join-Path $PSScriptRoot 'Launch-DaytonaVR.ps1'),[ref]$tokens,[ref]$errors)
if ($errors.Count -ne 0) { throw ($errors | Out-String) }
$func=$ast.Find({param($node)
    $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Test-DaytonaPackage'
},$true)
if (!$func) { throw 'Missing production package preflight' }
. ([scriptblock]::Create($func.Extent.Text))
$root=Join-Path ([IO.Path]::GetTempPath()) ('daytona-package-'+[guid]::NewGuid().ToString('N'))
function Expect-Rejection([string]$Expected) {
    $rejected=$false
    try { $null=Test-DaytonaPackage $root $Expected $true } catch { $rejected=$true }
    if (!$rejected) { throw 'Invalid package unexpectedly admitted' }
}
try {
    $null=New-Item -ItemType Directory -Path $root
    if (Test-DaytonaPackage $root '' $false) { throw 'Unpackaged folder reported as verified' }
    Expect-Rejection ''
    $revision='0123456789abcdef0123456789abcdef01234567'
    $names=@('DaytonaVR.exe','DaytonaVRRenderer.dll','openxr_loader.dll',
        'DaytonaWheelCalibrate.exe','DaytonaCameraCheck.exe','DaytonaDriveCheck.exe',
        'Launch-DaytonaVR.ps1','Start-DaytonaCapture.ps1','00-CAPTURE-DAYTONA.bat',
        'DaytonaPlay.exe','00-PLAY-DAYTONA.bat','integration-revision.txt','mame-revision.txt',
        'daytonavr.flt','driver-list.xml','libstdc++-6.dll','libgcc_s_seh-1.dll','libwinpthread-1.dll')
    foreach ($name in $names) {
        $data=if ($name -eq 'integration-revision.txt') {$revision} else {"fixture $name"}
        [IO.File]::WriteAllText((Join-Path $root $name),$data)
    }
    $rejected=$false
    try { $null=Test-DaytonaPackage $root '' $false } catch {$rejected=$true}
    if (!$rejected) {throw 'Packaged marker without manifest admitted'}
    $lines=@(foreach ($name in $names) {
        "$((Get-FileHash -LiteralPath (Join-Path $root $name) -Algorithm SHA256).Hash) *$name"
    })
    $manifest=Join-Path $root 'SHA256.txt'
    $lines | Set-Content -LiteralPath $manifest -Encoding ASCII
    $good=Test-DaytonaPackage $root $revision $true
    if ($good.Revision -ne $revision -or $good.Files -ne $names.Count -or
        $good.ManifestSha256 -ine (Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash) {
        throw 'Valid manifest did not return exact preflight identity'
    }
    Expect-Rejection ('f'*40)
    # The wrapper may be the last line of a truncated manifest. Order is not
    # part of the contract: keep both files present and remove one row by name.
    foreach ($entry in @('Start-DaytonaCapture.ps1','00-CAPTURE-DAYTONA.bat')) {
        $remaining=@($lines | Where-Object { !$_.EndsWith(' *'+$entry,[StringComparison]::Ordinal) })
        if ($remaining.Count -ne ($lines.Count-1)) { throw "Missing fixture entry: $entry" }
        $remaining | Set-Content -LiteralPath $manifest -Encoding ASCII
        Expect-Rejection $revision
    }
    $lines | Set-Content -LiteralPath $manifest -Encoding ASCII
    $dll=Join-Path $root 'DaytonaVRRenderer.dll'
    [IO.File]::WriteAllText($dll,'different build')
    Expect-Rejection $revision
    [IO.File]::WriteAllText($dll,'fixture DaytonaVRRenderer.dll')
    ($lines | Where-Object {$_ -notlike '* *DaytonaVRRenderer.dll'}) | Set-Content -LiteralPath $manifest -Encoding ASCII
    Expect-Rejection $revision
    ($lines+@($lines[0])) | Set-Content -LiteralPath $manifest -Encoding ASCII
    Expect-Rejection $revision
    ($lines+@(('a'*64)+' *../outside.dll')) | Set-Content -LiteralPath $manifest -Encoding ASCII
    Expect-Rejection $revision
    ($lines+@(('a'*64)+' *bad:name.dll')) | Set-Content -LiteralPath $manifest -Encoding ASCII
    Expect-Rejection $revision
    $lines | Set-Content -LiteralPath $manifest -Encoding ASCII
    $extra=Join-Path $root 'unexpected++.dll'
    [IO.File]::WriteAllText($extra,'unlisted runtime')
    Expect-Rejection $revision
    Remove-Item -LiteralPath $extra -Force
    if (!(Test-DaytonaPackage $root $revision $true)) { throw 'Restored package not admitted' }
} finally {
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host 'Daytona package integrity regression PASS'
