# SPDX-License-Identifier: GPL-2.0-or-later
# Called by 00-CAPTURE-DAYTONA.bat; never evaluate the supplied folder as code.
$ErrorActionPreference='Stop'
$gameReturned=$false
try {
    # Only a blank prompt selects the default. Do not turn "" into Enter.
    $rom=([string]$env:DAYTONA_CAPTURE_ROMS).Trim()
    if (!$rom) { $rom=Join-Path $PSScriptRoot 'roms' }
    elseif ($rom -cmatch '\A"([^"]+)"\z') { $rom=$Matches[1] }
    # The BAT's relative input is package-relative, even if PowerShell's
    # provider location differs. Prefix text only: resolve after package
    # verification, and leave rooted, drive-qualified and UNC paths alone.
    if ($rom -cnotmatch '\A[\\/]|[:"]' -and ![string]::IsNullOrWhiteSpace($rom)) {
        $rom=$PSScriptRoot+[IO.Path]::DirectorySeparatorChar+$rom
    }
    $cap=Join-Path $PSScriptRoot ('capture-'+(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8))
    Write-Host "ROM folder: $rom"
    $target=120
    # A fixed local name and a literal Y only. Never auto-pick a
    # joystick, derive an axis, or expand a profile path in cmd.exe.
    $inputArgs=@{}
    if ($env:DAYTONA_CAPTURE_USE_WHEEL -ieq 'Y') {
        $profile=Get-Item -LiteralPath (Join-Path $PSScriptRoot 'selected-wheel.txt') -ErrorAction Stop
        if ($profile.PSIsContainer -or ($profile.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            $profile.Length -lt 1 -or $profile.Length -gt 4096) { throw 'Invalid local selected-wheel.txt.' }
        $inputArgs.WheelProfile=$profile.FullName
        Write-Host 'Selected wheel input capture requested; axis and button telemetry will be saved locally. No force output.'
    }
    & (Join-Path $PSScriptRoot 'Launch-DaytonaVR.ps1') -RomPath $rom -RequirePackage -Mode Capture -CaptureDirectory $cap -DriveStartSeconds 30 -CameraStartSeconds 30 -CameraSampleParses 60 -CaptureSeconds $target @inputArgs
    $gameReturned=$true
    $terminal,$flushed=@(Get-Content -LiteralPath (Join-Path $cap 'drive-terminal.txt') -TotalCount 2)
    $linkReport=@(Get-Content -LiteralPath (Join-Path $cap 'camera-drive-links.txt') -TotalCount 4)
    $links=$linkReport[0]
    $driveEvidence=@(Get-Content -LiteralPath (Join-Path $cap 'drive-agreement.txt') -TotalCount 4)
    $agreement=$driveEvidence[0]
    Write-Host "Drive: $terminal / $agreement. Camera links: $links"
    if ($terminal -ceq 'status=EXIT_BEFORE_START' -and $flushed -ceq 'native_flushed_rows=0') {
        throw "Game exited before recording began at 30 s. Keep this folder and retry; let the game exit at $target s."
    }
    $timeline=Join-Path $cap 'drive-timeline.tsv'
    if ($terminal -cne 'status=EXIT_RECORDED' -or $agreement -cne 'status=AGREES_TERMINAL_METADATA' -or
        !(Test-Path -LiteralPath $timeline -PathType Leaf)) {
        throw 'Drive exit unconfirmed. Keep this folder and check drive-terminal.txt and drive-agreement.txt.'
    }
    # Only the native final EXIT row measures the end, not the requested
    # duration in capture-exit.txt or the last (sampled) camera timestamp.
    $tail=[string](Get-Content -LiteralPath $timeline -Tail 1)
    $end=[regex]::Match($tail,'\A([1-9][0-9]{0,5})\t(0|[1-9][0-9]{0,18})\t(?:0|[1-9][0-9]{0,17})\tL\t4\t0\t0\z')
    [long]$exitSecond=0
    if (!$end.Success -or $flushed -cne "native_flushed_rows=$($end.Groups[1].Value)" -or
        ![long]::TryParse($end.Groups[2].Value,[ref]$exitSecond)) {
        throw 'Final drive exit row unconfirmed. Keep the capture folder for diagnosis.'
    }
    if ($exitSecond -lt $target) {
        throw "Partial capture: drive exited at game second $exitSecond. Keep this folder and retry; let the game exit at $target s."
    }
    if ($links -cne 'status=MATCHED_MARKERS') {
        throw 'Camera and drive links unconfirmed. Keep the capture folder for diagnosis.'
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
    # For this 30..120 s preset require one observation in the final
    # third, not a frame rate or a claim of uninterrupted visibility.
    if ($linkReport.Count -ne 3) { throw 'Camera exit segment report unavailable. Keep the capture folder.' }
    if ($linkReport[2] -ceq 'exit_segment_camera=NONE') {
        throw 'No camera observation after the last reset or load. Keep this capture and retry without resetting or loading.'
    }
    $last=[regex]::Match($linkReport[2],'\Aexit_segment_camera=([1-9][0-9]{0,9})\t(0|[1-9][0-9]{0,18})\t(0|[1-9][0-9]{0,17})\z')
    if (!$last.Success -or [long]$last.Groups[2].Value -gt $exitSecond) {
        throw 'Camera exit segment could not be verified. Keep the capture folder for diagnosis.'
    }
    $lastSec=[long]$last.Groups[2].Value
    if ($lastSec -lt 90) {
        throw "No late camera observation (last camera second $lastSec; need 90 or later). Keep this capture and stay in cockpit to 120 s."
    }
    if ($driveEvidence.Count -ne 3 -or
        $driveEvidence[2] -cnotmatch '\Aexit_segment_io=(0|[1-9][0-9]{0,5})\t(0|[1-9][0-9]{0,5})\z') {
        throw 'Drive-board I/O report unavailable. Keep this capture for diagnosis.'
    }
    $reads=[int]$Matches[1]; $writes=[int]$Matches[2]
    if (!$reads -or !$writes) {
        throw "Incomplete drive-board I/O (reads=$reads writes=$writes). Camera links are saved. Keep this capture for diagnosis."
    }
    Write-Host "Drive-board I/O in final clock segment: reads=$reads writes=$writes (not force or physical input)."
    if ($inputArgs.Count) {
        $adc=@(Get-Content -LiteralPath (Join-Path $cap 'wheel-board-adc.txt') -TotalCount 4)
        if ($adc.Count -ne 3 -or $adc[0] -cne 'status=SERIAL_OBSERVED_ONLY' -or
            $adc[1] -cne 'scope=selected_serial_input_only_not_physical_direction_force_or_HMD' -or $adc[2] -cne 'output=OFF') {
            throw 'Selected wheel serial input unconfirmed. Keep wheel-board-adc.txt and drive-check.txt. Output OFF.'
        }
        Write-Host 'Observed selected serial steering only. Physical direction, force and HMD untested.'
    }
    Write-Host "Linked capture saved (last drive second $exitSecond, last camera second $lastSec). Keep: $cap"
    exit 0
} catch {
    if ($gameReturned -and $_.CategoryInfo.Activity -in @('Get-Content','Test-Path')) {
        Write-Host 'Daytona exited with code 0, but a capture file is missing or inaccessible. Keep the capture folder for diagnosis.' -ForegroundColor Red
    } else {
        Write-Host $_.Exception.Message -ForegroundColor Red
    }
    exit 1
}
