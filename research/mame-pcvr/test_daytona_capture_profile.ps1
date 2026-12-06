# SPDX-License-Identifier: GPL-2.0-or-later
# Test the exact helper functions in the packaged launcher, without a ROM or HMD.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$tokens=$null
$errors=$null
$ast=[System.Management.Automation.Language.Parser]::ParseFile(
    (Join-Path $PSScriptRoot 'Launch-DaytonaVR.ps1'),[ref]$tokens,[ref]$errors)
if ($errors.Count -ne 0) { throw ($errors | Out-String) }
foreach ($name in @('Copy-CaptureProfile','Test-CaptureProfile','Get-DaytonaFfbObservation')) {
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
    $log=Join-Path $root 'game-verbose.log'
    $header='DaytonaVR FFB capability: id=Exact ID advertised=1 caps=0x00000100 sample_us=1000 resolution_us=1000 driver=1'
    $axis='DaytonaVR FFB axis: index=0 format_offset=0 actuator=1 object_type=0x00000001 flags=0x00000001 force_resolution_raw=100'
    $effect='DaytonaVR FFB effect: kind=constant advertised=1 type=0x00000001 static=0x00000000 dynamic=0x00000000'
    $effects=@($effect)+@(foreach ($kind in @('spring','damper','friction','sine')) { "DaytonaVR FFB effect: kind=$kind query_failed=0x80004005" })
    $end='DaytonaVR FFB capability end: read-only; motor output disabled; physical FFB UNTESTED'
    (@($header.Replace('Exact ID','Other ID'),$axis)+$effects+@($end,$header,$axis)+$effects+@($end,$header,$axis)) |
        Set-Content -LiteralPath $log -Encoding Unicode
    $report=@(Get-DaytonaFfbObservation $log 'Exact ID')
    if ($report.Count -ne 10 -or $report[1] -ne 'complete_observations=1' -or
        $report[2] -cne $header -or $report[3] -cne $axis -or $report[4] -cne $effect -or $report[9] -cne $end) {
        throw 'Wrong identity, incomplete block or raw FFB rows admitted'
    }
    if (@(Get-DaytonaFfbObservation $log 'exact id').Count -ne 0) { throw 'Case-mismatched wheel identity admitted' }
    foreach ($bad in @(
        (@($header,$axis,$effect,$end) -join "`n"),
        (@($header,$axis,$axis)+$effects+@($end) -join "`n"),
        (@($header,$axis)+$effects+@($effect,$end) -join "`n"),
        (@($header,'DaytonaVR FFB axis: index=9 nonsense')+$effects+@($end) -join "`n"),
        (@($header.Replace('advertised=1','advertised=0'))+$effects+@($end) -join "`n")
    )) {
        [IO.File]::WriteAllText($log,$bad)
        if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Incomplete or malformed declarations admitted' }
    }
    @($header.Replace('advertised=1','advertised=0'),$axis,$end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 5) { throw 'Non-FFB device observation rejected' }
    @($header,$axis) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Truncated observation admitted' }
    Write-Host 'Capture profile snapshot/hash and FFB capability extraction regression PASS (software only)'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
