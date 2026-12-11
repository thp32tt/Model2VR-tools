# SPDX-License-Identifier: GPL-2.0-or-later
# Exercise the actual staged public entry, with zero ROMs, runtimes or devices.
param([Parameter(Mandatory)][string]$PackageDirectory,
      [Parameter(Mandatory)][string]$ExpectedIntegrationSha)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$launcher=(Get-Item -LiteralPath (Join-Path $PackageDirectory 'Launch-DaytonaVR.ps1')).FullName
$root=Join-Path ([IO.Path]::GetTempPath()) ('daytona-entry-'+[guid]::NewGuid().ToString('N'))
function Assert-Rejected([scriptblock]$Call,[string]$Reason) {
    try { & $Call }
    catch {
        if (!$_.Exception.Message.StartsWith($Reason,[StringComparison]::Ordinal)) { throw }
        return
    }
    throw "Staged launcher did not reject: $Reason"
}
try {
    $empty=Join-Path $root 'empty ROM folder'
    $capture=Join-Path $root 'must not start'
    $null=New-Item -ItemType Directory -Path $empty -Force
    $common=@{RomPath=$empty; ExpectedIntegrationSha=$ExpectedIntegrationSha}
    Assert-Rejected { & $launcher @common -Mode VR } 'VR requires an explicitly calibrated Daytona camera profile.'
    $bad=Join-Path $root 'invalid camera profile.txt'
    [IO.File]::WriteAllText($bad,'not a calibration')
    Assert-Rejected { & $launcher @common -Mode VR -CameraProfile $bad } 'Invalid camera profile.'
    $missing='Daytona ROM audit: the daytona set is missing, incomplete or incorrect (MAME exit 2).'
    Assert-Rejected { & $launcher @common -VerifyOnly } $missing
    Assert-Rejected { & $launcher @common -Mode Capture -CaptureDirectory $capture } $missing
    if (Test-Path -LiteralPath $capture) { throw 'Failed ROM audit created a session capture.' }
    Write-Host 'Real staged launcher rejected absent/invalid camera and absent ROM set without a game session.'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Force -Recurse }
}
exit 0
