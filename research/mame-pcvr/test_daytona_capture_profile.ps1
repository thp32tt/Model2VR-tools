# SPDX-License-Identifier: GPL-2.0-or-later
# Test the exact helper functions in the packaged launcher, without a ROM or HMD.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$tokens=$null
$errors=$null
$ast=[System.Management.Automation.Language.Parser]::ParseFile(
    (Join-Path $PSScriptRoot 'Launch-DaytonaVR.ps1'),[ref]$tokens,[ref]$errors)
if ($errors.Count -ne 0) { throw ($errors | Out-String) }
foreach ($name in @('Copy-CaptureProfile','Test-CaptureProfile')) {
    $func=$ast.Find({param($node)
        $node -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $name
    },$true)
    if (!$func) { throw "Missing production helper: $name" }
    . ([scriptblock]::Create($func.Extent.Text))
}
$root=Join-Path ([IO.Path]::GetTempPath()) ("daytona-profile-"+[guid]::NewGuid().ToString('N'))
try {
    $null=New-Item -ItemType Directory -Path $root
    $CaptureDirectory=Join-Path $root 'capture'
    $null=New-Item -ItemType Directory -Path $CaptureDirectory
    $captureProfileHashes=@{}
    $source=Join-Path $root ('wheel-'+[char]0xAC00+'.txt')
    [IO.File]::WriteAllText($source,'original')
    $copy=Copy-CaptureProfile $source 'wheel-profile-used.txt'
    if (!(Test-CaptureProfile $copy) -or [IO.File]::ReadAllText($copy) -ne 'original') { throw 'copy/hash mismatch' }
    [IO.File]::WriteAllText($source,'later edit')
    if (!(Test-CaptureProfile $copy) -or [IO.File]::ReadAllText($copy) -ne 'original') { throw 'original edit leaked into capture' }
    $rejected=$false
    try { $null=Copy-CaptureProfile $source 'wheel-profile-used.txt' } catch { $rejected=$true }
    if (!$rejected -or [IO.File]::ReadAllText($copy) -ne 'original') { throw 'existing snapshot overwritten' }
    [IO.File]::WriteAllText($copy,'changed')
    if (Test-CaptureProfile $copy) { throw 'changed snapshot admitted' }
    Remove-Item -LiteralPath $copy
    if (Test-CaptureProfile $copy) { throw 'missing snapshot admitted' }
    Write-Host 'Capture profile snapshot/hash regression PASS (software only)'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
