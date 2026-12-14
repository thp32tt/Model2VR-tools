# SPDX-License-Identifier: GPL-2.0-or-later
# Called by 00-CAPTURE-DAYTONA.bat; never evaluate the supplied folder as code.
$ErrorActionPreference='Stop'
try {
    $rom=([string]$env:DAYTONA_CAPTURE_ROMS).Trim().Trim([char]34)
    if (!$rom) { $rom=Join-Path $PSScriptRoot 'roms' }
    $cap=Join-Path $PSScriptRoot ('capture-'+(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8))
    Write-Host "ROM folder: $rom"
    Write-Host "Capture folder: $cap"
    & (Join-Path $PSScriptRoot 'Launch-DaytonaVR.ps1') -RomPath $rom -RequirePackage -Mode Capture -CaptureDirectory $cap -DriveStartSeconds 30 -CameraStartSeconds 30 -CameraSampleParses 60 -CaptureSeconds 120
    $terminal=Get-Content -LiteralPath (Join-Path $cap 'drive-terminal.txt') -TotalCount 1
    $links=Get-Content -LiteralPath (Join-Path $cap 'camera-drive-links.txt') -TotalCount 1
    $agreement=Get-Content -LiteralPath (Join-Path $cap 'drive-agreement.txt') -TotalCount 1
    $tail=(Get-Content -LiteralPath (Join-Path $cap 'drive-timeline.tsv') -Tail 1) -split '\s+'
    Write-Host "Drive: $terminal / $agreement. Camera links: $links"
    if ($tail.Count -ne 7 -or $terminal -cne 'status=EXIT_RECORDED' -or $links -cne 'status=MATCHED_MARKERS' -or $agreement -cne 'status=AGREES_TERMINAL_METADATA' -or [int64]$tail[1] -lt 119) {
        throw 'Incomplete or shortened capture. Keep the new capture folder for diagnosis.'
    }
    # A complete marker join can still describe a truncated camera prefix.
    # Require two linked observations, not a particular parse rate or count.
    $camera=@(Get-Content -LiteralPath (Join-Path $cap 'camera-terminal.txt') -TotalCount 2)
    $cameraAgreement=Get-Content -LiteralPath (Join-Path $cap 'camera-agreement.txt') -TotalCount 1
    Write-Host "Camera: $($camera -join ' ') / $cameraAgreement"
    if ($camera.Count -ne 2 -or $camera[0] -cne 'status=SEALED_PREFIX' -or
        $cameraAgreement -cne 'status=AGREES_SEALED_METADATA' -or
        $camera[1] -cnotmatch '\Anative_flushed_records=([1-9][0-9]{0,2})\z' -or
        [int]$Matches[1] -lt 2 -or [int]$Matches[1] -ge 600) {
        throw 'Camera capture incomplete or inconsistent. Keep the capture folder for diagnosis.'
    }
    Write-Host "Linked capture saved (last drive second $($tail[1])). Keep: $cap"
    exit 0
} catch {
    Write-Host $_.Exception.Message -ForegroundColor Red
    exit 1
}
