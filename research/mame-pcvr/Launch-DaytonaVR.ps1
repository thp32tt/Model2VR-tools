# SPDX-License-Identifier: GPL-2.0-or-later
# Local developer test launcher. No ROM download, inferred camera or motor output.
[CmdletBinding(DefaultParameterSetName='Game')]
param(
    [Parameter(Mandatory=$true,ParameterSetName='Game')][string]$RomPath,
    [Parameter(Mandatory=$true,ParameterSetName='Package')][switch]$VerifyPackageOnly,
    [ValidatePattern('^[0-9a-fA-F]{40}$')][string]$ExpectedIntegrationSha,
    [ValidateSet('Desktop','Capture','VR','VRMenu')][string]$Mode='Desktop',
    [string]$CameraProfile,
    [string]$VrSettings,
    [string]$WheelProfile,
    [string]$NativeInputProfile,
    [string]$CaptureDirectory,
    [string]$WheelProbeId,
    [ValidateRange(0,86400)][int]$DriveStartSeconds=0,
    [ValidateRange(0,86400)][int]$CameraStartSeconds=0,
    [ValidateRange(1,60)][int]$CameraSampleParses=60,
    [switch]$Preclip,
    [switch]$VerifyOnly
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'

function Get-LocalPath([string]$Path,[bool]$Directory) {
    $item=Get-Item -LiteralPath $Path -ErrorAction Stop
    if ($item.PSProvider.Name -ne 'FileSystem' -or $item.PSIsContainer -ne $Directory) {
        throw "Not the required local file/directory: $Path"
    }
    return $item.FullName
}
# A developer build without packaging metadata remains usable, but never
# claims package integrity. Packaged launches validate the exact manifest
# before any native executable is invoked. The manifest is not a signature.
function Test-DaytonaPackage([string]$Root,[string]$Expected,[bool]$RequireManifest) {
    $manifest=Join-Path $Root 'SHA256.txt'
    $revisionPath=Join-Path $Root 'integration-revision.txt'
    if (!(Test-Path -LiteralPath $manifest)) {
        if ($RequireManifest -or $Expected -or (Test-Path -LiteralPath $revisionPath)) {
            throw 'Package SHA256.txt missing; extract a complete matching developer artifact.'
        }
        Write-Warning 'Unpackaged developer files; exact package integrity not verified.'
        return $null
    }
    $manifestItem=Get-Item -LiteralPath $manifest -ErrorAction Stop
    if ($manifestItem.PSIsContainer -or ($manifestItem.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        $manifestItem.Length -le 0 -or $manifestItem.Length -gt 65536) { throw 'Invalid package manifest file.' }
    $bytes=[IO.File]::ReadAllBytes($manifestItem.FullName)
    if ($bytes.Length -le 0 -or $bytes.Length -gt 65536) { throw 'Invalid package manifest size.' }
    $sha=[Security.Cryptography.SHA256]::Create()
    try { $manifestHash=[BitConverter]::ToString($sha.ComputeHash($bytes)).Replace('-','').ToLowerInvariant() }
    finally { $sha.Dispose() }
    $utf8=[Text.UTF8Encoding]::new($false,$true)
    $lines=[regex]::Split($utf8.GetString($bytes).TrimStart([char]0xFEFF),'\r?\n')
    $seen=@{}
    for ($i=0; $i -lt $lines.Length; ++$i) {
        $line=$lines[$i]
        if ($i -eq $lines.Length-1 -and $line.Length -eq 0) { continue }
        $entry=[regex]::Match($line,'^([0-9a-fA-F]{64}) \*([A-Za-z0-9][A-Za-z0-9._+-]{0,126}[A-Za-z0-9])$')
        if (!$entry.Success) { throw "Invalid package manifest entry at line $($i+1)." }
        $expectedHash=$entry.Groups[1].Value
        $name=$entry.Groups[2].Value
        if ($seen.ContainsKey($name) -or $name -ieq 'SHA256.txt') { throw "Duplicate or circular package entry: $name" }
        if ($seen.Count -ge 64) { throw 'Package manifest entry limit exceeded.' }
        $item=Get-Item -LiteralPath (Join-Path $Root $name) -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Not a regular package file: $name"
        }
        if ((Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256 -ErrorAction Stop).Hash -ine $expectedHash) {
            throw "Package hash mismatch: $name"
        }
        $seen[$name]=$true
    }
    foreach ($name in @('DaytonaVR.exe','DaytonaVRRenderer.dll','openxr_loader.dll',
        'DaytonaWheelCalibrate.exe','DaytonaCameraCheck.exe','DaytonaDriveCheck.exe',
        'Launch-DaytonaVR.ps1','integration-revision.txt','mame-revision.txt',
        'daytonavr.flt','driver-list.xml')) {
        if (!$seen.ContainsKey($name)) { throw "Required package hash missing: $name" }
    }
    # Prevent unlisted executable or loader files from being mixed into
    # the verified package directory, including hidden DLLs.
    foreach ($binary in (Get-ChildItem -LiteralPath $Root -Force -File -ErrorAction Stop)) {
        if ($binary.Extension -in @('.exe','.dll') -and !$seen.ContainsKey($binary.Name)) {
            throw "Unlisted package binary: $($binary.Name)"
        }
    }
    $revision=(Get-Content -LiteralPath $revisionPath -Raw -ErrorAction Stop).Trim()
    if ($revision -notmatch '^[0-9a-fA-F]{40}$' -or ($Expected -and $revision -ine $Expected)) {
        throw 'Package integration revision does not match the expected Git SHA.'
    }
    return [pscustomobject]@{Revision=$revision.ToLowerInvariant();ManifestSha256=$manifestHash;Files=$seen.Count}
}
$package=Test-DaytonaPackage $PSScriptRoot $ExpectedIntegrationSha ([bool]$VerifyPackageOnly)
if ($package) {
    Write-Host "Package integrity checked: $($package.Revision), $($package.Files) files (local hashes, not a signature)."
}
if ($VerifyPackageOnly) { return }
$exe=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaVR.exe') $false
$roms=Get-LocalPath $RomPath $true
if ($WheelProfile -and $NativeInputProfile) { throw 'Choose one input profile, not both.' }
if ($Mode -eq 'VR' -or $Mode -eq 'VRMenu') {
    if ($Mode -eq 'VR') {
        if (!$CameraProfile) { throw 'VR requires an explicitly calibrated Daytona camera profile.' }
        $CameraProfile=Get-LocalPath $CameraProfile $false
        $cameraCheck=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaCameraCheck.exe') $false
        & $cameraCheck $CameraProfile
        if ($LASTEXITCODE -ne 0) { throw 'Invalid camera profile. No game or VR session started.' }
    } elseif ($CameraProfile -or $Preclip) {
        throw 'VRMenu accepts no camera profile or preclip; game projection remains disabled.'
    }
    $null=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaVRRenderer.dll') $false
    $null=Get-LocalPath (Join-Path $PSScriptRoot 'openxr_loader.dll') $false
    if ($VrSettings) {
        $VrSettings=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($VrSettings)
        $null=Get-LocalPath (Split-Path -Parent $VrSettings) $true
        if (Test-Path -LiteralPath $VrSettings -PathType Container) { throw 'VR settings must be a local file path.' }
    }
} elseif ($CameraProfile -or $Preclip -or $VrSettings) {
    throw 'Camera profile, preclip and VR settings are VR options. Capture mode observes the original desktop game.'
}
if ($WheelProfile) {
    $WheelProfile=Get-LocalPath $WheelProfile $false
    $calibrator=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaWheelCalibrate.exe') $false
    & $calibrator --validate $WheelProfile
    if ($LASTEXITCODE -ne 0) { throw 'Invalid selected wheel profile. No game or VR session started.' }
}
if ($NativeInputProfile) {
    $NativeInputProfile=Get-LocalPath $NativeInputProfile $false
    $calibrator=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaWheelCalibrate.exe') $false
    & $calibrator --validate-native $NativeInputProfile
    if ($LASTEXITCODE -ne 0) { throw 'Invalid native MAME input profile. No game or VR session started.' }
}
if ($Mode -eq 'Capture' -and !$CaptureDirectory) { throw 'Capture mode requires a new output directory.' }
if (($WheelProbeId -or $DriveStartSeconds -or $CameraStartSeconds -or $CameraSampleParses -ne 60) -and !$CaptureDirectory) {
    throw 'Wheel probe, delayed capture and camera sampling options require a new output directory.'
}
if ($WheelProbeId -and ($WheelProbeId.Length -gt 1024 -or $WheelProbeId -match '[\x00-\x1f\x7f]')) {
    throw 'Use the exact single-line DirectInput device ID from the verbose log.'
}
if ($CaptureDirectory) {
    $driveCheck=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaDriveCheck.exe') $false
    $cameraCheck=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaCameraCheck.exe') $false
    if ($WheelProbeId) { $calibrator=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaWheelCalibrate.exe') $false }
    $CaptureDirectory=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($CaptureDirectory)
    if (Test-Path -LiteralPath $CaptureDirectory) { throw 'Capture directory already exists; choose a new path.' }
}

# Isolate all owned environment variables from an earlier test. Restore them
# even if ROM verification, launch, or the game itself fails.
$managed=@(
    'DAYTONAVR_PROFILE','DAYTONAVR_MENU_ONLY','DAYTONAVR_SETTINGS','DAYTONAVR_WHEEL_PROFILE','DAYTONAVR_INPUT_PROFILE','DAYTONAVR_PRECLIP',
    'DAYTONAVR_WHEEL_PROBE','DAYTONAVR_WHEEL_PROBE_ID',
    'MODEL2VR_DAYTONA_CAMERA_TRACE','MODEL2VR_DAYTONA_CAMERA_START_SECONDS','MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES',
    'MODEL2VR_DAYTONA_DRIVE_TIMELINE',
    'MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS','MODEL2VR_DAYTONA_DRIVE_IO_TRACE',
    'MODEL2VR_DAYTONA_DRIVE_BUS_TRACE','MODEL2VR_DAYTONA_CABINET_TRACE',
    'MODEL2VR_MAME_DRIVE_TRACE','MODEL2VR_MAME_SCENE_TRACE'
)
$saved=@{}
$captureProfileHashes=@{}
# Static profiles used for a capture are copied before starting the game.
# Never silently report against a later edit of the operator's original.
function Copy-CaptureProfile([string]$Source,[string]$Name) {
    $dest=Join-Path $CaptureDirectory $Name
    [IO.File]::Copy($Source,$dest,$false)
    $captureProfileHashes[$dest]=(Get-FileHash -LiteralPath $dest -Algorithm SHA256).Hash
    return $dest
}
function Test-CaptureProfile([string]$Path) {
    try {
        if ($captureProfileHashes.ContainsKey($Path) -and
            (Get-FileHash -LiteralPath $Path -Algorithm SHA256 -ErrorAction Stop).Hash -eq $captureProfileHashes[$Path]) {
            return $true
        }
    } catch {}
    Write-Warning "Capture profile missing or changed since preflight: $Path; profile-dependent report skipped."
    return $false
}
# Extract only complete read-only observations of the exact requested
# wheel from this launch's verbose log. No driver/motor inference.
function Get-DaytonaFfbObservation([string]$Log,[string]$ExpectedId) {
    $item=Get-Item -LiteralPath $Log -ErrorAction Stop
    if ($item.PSIsContainer -or $item.Length -gt 67108864) { throw 'FFB observation log exceeds report scope.' }
    $rows=[Collections.Generic.List[string]]::new()
    $block=[Collections.Generic.List[string]]::new()
    $active=$false
    $complete=0
    $axes=@{}
    $effects=@{}
    $advertised=$false
    foreach ($line in [IO.File]::ReadLines($item.FullName)) {
        $header=[regex]::Match($line,'^DaytonaVR FFB capability: id=(.+) advertised=([01]) caps=0x[0-9A-Fa-f]{8} sample_us=[0-9]+ resolution_us=[0-9]+ driver=[0-9]+$')
        if ($header.Success) {
            $block.Clear()
            $axes.Clear()
            $effects.Clear()
            $advertised=$header.Groups[2].Value -eq '1'
            $active=$header.Groups[1].Value -ceq $ExpectedId
            if ($active) { $block.Add($line) }
            continue
        }
        if (!$active) { continue }
        if ($line -ceq 'DaytonaVR FFB capability end: read-only; motor output disabled; physical FFB UNTESTED') {
            $active=$false
            if (($advertised -and $effects.Count -ne 5) -or (!$advertised -and $effects.Count -ne 0)) { continue }
            $block.Add($line)
            $complete+=1
            if ($complete -gt 16) { throw 'Too many FFB capability observations.' }
            foreach ($row in $block) { $rows.Add($row) }
            $active=$false
            continue
        }
        # Accept only exact producer row shapes, including failed read-only
        # queries. Duplicates or missing advertised effect queries invalidate
        # this block; neither success nor failure declarations imply torque.
        $axis=[regex]::Match($line,'^DaytonaVR FFB axis: index=([0-7]) (?:format_offset=[0-9]+ actuator=[01] object_type=0x[0-9A-Fa-f]{8} flags=0x[0-9A-Fa-f]{8} force_resolution_raw=[0-9]+|query_failed=0x[0-9A-Fa-f]{8})
    }
    if ($complete) {
        'scope=read_only_device_declarations_not_motor_semantics_or_hardware_pass'
        "complete_observations=$complete"
        $rows
    }
}
foreach ($name in $managed) { $saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process') }
function Set-TestEnv([string]$Name,[AllowNull()][string]$Value) {
    if ([string]::IsNullOrEmpty($Value)) { [Environment]::SetEnvironmentVariable($Name,$null,'Process') }
    else { [Environment]::SetEnvironmentVariable($Name,$Value,'Process') }
}
Push-Location $PSScriptRoot
try {
    foreach ($name in $managed) { Set-TestEnv $name $null }
    & $exe -verifyroms daytona -rompath $roms
    if ($LASTEXITCODE -ne 0) { throw "Original Daytona ROM audit failed ($LASTEXITCODE). No game or VR session started." }
    if ($VerifyOnly) { return }

    if ($CaptureDirectory) {
        $null=New-Item -ItemType Directory -Path $CaptureDirectory -ErrorAction Stop
        if ($package) {
            @("integration_sha=$($package.Revision)","manifest_sha256=$($package.ManifestSha256)",
                "files_checked=$($package.Files)","scope=preflight_local_hashes_not_signature_or_runtime_proof") |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'package-integrity.txt') -Encoding ASCII
        }
        if ($CameraProfile) {
            $CameraProfile=Copy-CaptureProfile $CameraProfile 'camera-profile-used.txt'
            & $cameraCheck $CameraProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied camera profile failed validation. No game or VR session started.' }
        }
        if ($WheelProfile) {
            $WheelProfile=Copy-CaptureProfile $WheelProfile 'wheel-profile-used.txt'
            & $calibrator --validate $WheelProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied selected wheel profile failed validation. No game or VR session started.' }
        }
        if ($NativeInputProfile) {
            $NativeInputProfile=Copy-CaptureProfile $NativeInputProfile 'native-input-profile-used.txt'
            & $calibrator --validate-native $NativeInputProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied native input profile failed validation. No game or VR session started.' }
        }
        if ($captureProfileHashes.Count -gt 0) {
            $captureProfileHashes.GetEnumerator() | Sort-Object Name |
                ForEach-Object { "$($_.Value)  $([IO.Path]::GetFileName($_.Key))" } |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'profile-sha256.txt') -Encoding ASCII
        }
    }

    if ($Mode -eq 'VR') {
        Set-TestEnv 'DAYTONAVR_PROFILE' $CameraProfile
        if ($VrSettings) { Set-TestEnv 'DAYTONAVR_SETTINGS' $VrSettings }
        if ($Preclip) { Set-TestEnv 'DAYTONAVR_PRECLIP' '1' }
    } elseif ($Mode -eq 'VRMenu') {
        Set-TestEnv 'DAYTONAVR_MENU_ONLY' '1'
        if ($VrSettings) { Set-TestEnv 'DAYTONAVR_SETTINGS' $VrSettings }
    }
    if ($WheelProfile) { Set-TestEnv 'DAYTONAVR_WHEEL_PROFILE' $WheelProfile }
    if ($NativeInputProfile) { Set-TestEnv 'DAYTONAVR_INPUT_PROFILE' $NativeInputProfile }

    if ($CaptureDirectory) {
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_TRACE' (Join-Path $CaptureDirectory 'camera.tsv')
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_START_SECONDS' ([string]$CameraStartSeconds)
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES' ([string]$CameraSampleParses)
        Set-TestEnv 'MODEL2VR_DAYTONA_DRIVE_TIMELINE' (Join-Path $CaptureDirectory 'drive-timeline.tsv')
        Set-TestEnv 'MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS' ([string]$DriveStartSeconds)
        if ($WheelProbeId) {
            Set-TestEnv 'DAYTONAVR_WHEEL_PROBE_ID' $WheelProbeId
            Set-TestEnv 'DAYTONAVR_WHEEL_PROBE' (Join-Path $CaptureDirectory 'wheel.tsv')
        }
        Write-Host "Local capture: $CaptureDirectory (optional bounded evidence, not a torque trace)."
    }
    if ($Mode -eq 'VR') {
        Write-Host 'Requested native OpenXR; the desktop can continue if XR fails. Verify the headset physically.'
    } elseif ($Mode -eq 'VRMenu') {
        Write-Host 'Requested settings-only OpenXR. The settings quad opens on first XR focus with the game foreground. After focus loss, release/press F11 to reopen. No camera, game projection, recenter or force.'
    }
    Write-Host 'DirectInput candidate IDs appear in verbose output. No verified motor torque is enabled.'
    if ($CaptureDirectory) {
        # PowerShell 5.1 can represent native stderr as ErrorRecord objects.
        # Do not abort the actual game merely because it prints diagnostics.
        # Tee failures, unlike native stderr, must still stop the launcher.
        $previousPreference=$ErrorActionPreference
        try {
            $ErrorActionPreference='Continue'
            & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose 2>&1 |
                ForEach-Object { $_.ToString() } |
                Tee-Object -FilePath (Join-Path $CaptureDirectory 'game-verbose.log') -ErrorAction Stop
            $gameExit=$LASTEXITCODE
        } finally { $ErrorActionPreference=$previousPreference }
    } else {
        & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose
        $gameExit=$LASTEXITCODE
    }
    if ($CaptureDirectory) {
        # Evidence checks never replace the actual game exit code. A missing
        # or invalid optional capture is not evidence of a successful trace.
        $timeline=Join-Path $CaptureDirectory 'drive-timeline.tsv'
        if (Test-Path -LiteralPath $timeline -PathType Leaf) {
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $driveReport=@(& $driveCheck $timeline 2>&1)
                $driveExit=$LASTEXITCODE
                if ($driveExit -eq 0) {
                    $driveReport | ForEach-Object { $_.ToString() } |
                        Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-check.txt') -Encoding UTF8 -ErrorAction Stop
                    Write-Host 'Drive trace structural report saved; inspect termination and raw observations. No torque inferred.'
                    Write-Host 'For timeline v4, camera_parse rows link completed camera.tsv parses to the drive row and epoch from this launch only. Missing markers are not proof of missing geometry.'
                } else {
                    Write-Warning "Drive trace rejected by checker ($driveExit). Preserve original capture for investigation."
                    $driveReport | ForEach-Object { Write-Warning ($_.ToString()) }
                }
            } catch {
                Write-Warning "Drive trace postflight failed: $_"
            } finally { $ErrorActionPreference=$previousPreference }
        } else {
            Write-Warning 'No drive timeline file; check capture start time and game log.'
        }
    }
    if ($CaptureDirectory) {
        # Read-only independent evidence checks; neither a missing trace nor a
        # metadata match changes the real game exit or proves hardware success.
        function Write-CaptureReport([string]$Tool,[string[]]$Arguments,[string]$Trace,[string]$Report) {
            if (!(Test-Path -LiteralPath $Trace -PathType Leaf)) {
                Write-Warning "No capture file: $Trace"; return
            }
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $lines=@(& $Tool @Arguments 2>&1)
                $code=$LASTEXITCODE
                if ($code -ne 0) { Write-Warning "Capture report rejected ($code): $Trace"; return }
                $lines | ForEach-Object { $_.ToString() } |
                    Set-Content -LiteralPath $Report -Encoding UTF8 -ErrorAction Stop
            } catch { Write-Warning "Capture report failed: $_" }
            finally { $ErrorActionPreference=$previousPreference }
        }
        $cameraTrace=Join-Path $CaptureDirectory 'camera.tsv'
        Write-CaptureReport $cameraCheck @('--inspect',$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-check.txt')
        Write-CaptureReport $cameraCheck @('--candidates',$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-candidates.txt')
        if ($Mode -eq 'VR' -and (Test-CaptureProfile $CameraProfile)) {
            Write-CaptureReport $cameraCheck @('--match',$CameraProfile,$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-match.txt')
        }
        if ($WheelProbeId) {
            try {
                $ffbRows=@(Get-DaytonaFfbObservation (Join-Path $CaptureDirectory 'game-verbose.log') $WheelProbeId)
                if ($ffbRows.Count -gt 0) {
                    $ffbRows | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'ffb-capabilities.txt') -Encoding UTF8 -ErrorAction Stop
                } else { Write-Warning 'No complete read-only FFB capability observation for the exact probe ID.' }
            } catch { Write-Warning "FFB capability report failed: $_" }
            $wheelTrace=Join-Path $CaptureDirectory 'wheel.tsv'
            Write-CaptureReport $calibrator @('--inspect',$wheelTrace) $wheelTrace (Join-Path $CaptureDirectory 'wheel-check.txt')
            if ($WheelProfile -and (Test-CaptureProfile $WheelProfile)) {
                Write-CaptureReport $calibrator @('--preview',$wheelTrace,$WheelProfile) $wheelTrace (Join-Path $CaptureDirectory 'wheel-mapped.txt')
            }
        }
    }
    if ($gameExit -ne 0) { throw "Daytona exited with code $gameExit." }
} finally {
    foreach ($name in $managed) { Set-TestEnv $name $saved[$name] }
    Pop-Location
}
)
        $effect=[regex]::Match($line,'^DaytonaVR FFB effect: kind=(constant|spring|damper|friction|sine) (?:advertised=1 type=0x[0-9A-Fa-f]{8} static=0x[0-9A-Fa-f]{8} dynamic=0x[0-9A-Fa-f]{8}|query_failed=0x[0-9A-Fa-f]{8})
    }
    if ($complete) {
        'scope=read_only_device_declarations_not_motor_semantics_or_hardware_pass'
        "complete_observations=$complete"
        $rows
    }
}
foreach ($name in $managed) { $saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process') }
function Set-TestEnv([string]$Name,[AllowNull()][string]$Value) {
    if ([string]::IsNullOrEmpty($Value)) { [Environment]::SetEnvironmentVariable($Name,$null,'Process') }
    else { [Environment]::SetEnvironmentVariable($Name,$Value,'Process') }
}
Push-Location $PSScriptRoot
try {
    foreach ($name in $managed) { Set-TestEnv $name $null }
    & $exe -verifyroms daytona -rompath $roms
    if ($LASTEXITCODE -ne 0) { throw "Original Daytona ROM audit failed ($LASTEXITCODE). No game or VR session started." }
    if ($VerifyOnly) { return }

    if ($CaptureDirectory) {
        $null=New-Item -ItemType Directory -Path $CaptureDirectory -ErrorAction Stop
        if ($package) {
            @("integration_sha=$($package.Revision)","manifest_sha256=$($package.ManifestSha256)",
                "files_checked=$($package.Files)","scope=preflight_local_hashes_not_signature_or_runtime_proof") |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'package-integrity.txt') -Encoding ASCII
        }
        if ($CameraProfile) {
            $CameraProfile=Copy-CaptureProfile $CameraProfile 'camera-profile-used.txt'
            & $cameraCheck $CameraProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied camera profile failed validation. No game or VR session started.' }
        }
        if ($WheelProfile) {
            $WheelProfile=Copy-CaptureProfile $WheelProfile 'wheel-profile-used.txt'
            & $calibrator --validate $WheelProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied selected wheel profile failed validation. No game or VR session started.' }
        }
        if ($NativeInputProfile) {
            $NativeInputProfile=Copy-CaptureProfile $NativeInputProfile 'native-input-profile-used.txt'
            & $calibrator --validate-native $NativeInputProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied native input profile failed validation. No game or VR session started.' }
        }
        if ($captureProfileHashes.Count -gt 0) {
            $captureProfileHashes.GetEnumerator() | Sort-Object Name |
                ForEach-Object { "$($_.Value)  $([IO.Path]::GetFileName($_.Key))" } |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'profile-sha256.txt') -Encoding ASCII
        }
    }

    if ($Mode -eq 'VR') {
        Set-TestEnv 'DAYTONAVR_PROFILE' $CameraProfile
        if ($VrSettings) { Set-TestEnv 'DAYTONAVR_SETTINGS' $VrSettings }
        if ($Preclip) { Set-TestEnv 'DAYTONAVR_PRECLIP' '1' }
    } elseif ($Mode -eq 'VRMenu') {
        Set-TestEnv 'DAYTONAVR_MENU_ONLY' '1'
        if ($VrSettings) { Set-TestEnv 'DAYTONAVR_SETTINGS' $VrSettings }
    }
    if ($WheelProfile) { Set-TestEnv 'DAYTONAVR_WHEEL_PROFILE' $WheelProfile }
    if ($NativeInputProfile) { Set-TestEnv 'DAYTONAVR_INPUT_PROFILE' $NativeInputProfile }

    if ($CaptureDirectory) {
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_TRACE' (Join-Path $CaptureDirectory 'camera.tsv')
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_START_SECONDS' ([string]$CameraStartSeconds)
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES' ([string]$CameraSampleParses)
        Set-TestEnv 'MODEL2VR_DAYTONA_DRIVE_TIMELINE' (Join-Path $CaptureDirectory 'drive-timeline.tsv')
        Set-TestEnv 'MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS' ([string]$DriveStartSeconds)
        if ($WheelProbeId) {
            Set-TestEnv 'DAYTONAVR_WHEEL_PROBE_ID' $WheelProbeId
            Set-TestEnv 'DAYTONAVR_WHEEL_PROBE' (Join-Path $CaptureDirectory 'wheel.tsv')
        }
        Write-Host "Local capture: $CaptureDirectory (optional bounded evidence, not a torque trace)."
    }
    if ($Mode -eq 'VR') {
        Write-Host 'Requested native OpenXR; the desktop can continue if XR fails. Verify the headset physically.'
    } elseif ($Mode -eq 'VRMenu') {
        Write-Host 'Requested settings-only OpenXR. The settings quad opens on first XR focus with the game foreground. After focus loss, release/press F11 to reopen. No camera, game projection, recenter or force.'
    }
    Write-Host 'DirectInput candidate IDs appear in verbose output. No verified motor torque is enabled.'
    if ($CaptureDirectory) {
        # PowerShell 5.1 can represent native stderr as ErrorRecord objects.
        # Do not abort the actual game merely because it prints diagnostics.
        # Tee failures, unlike native stderr, must still stop the launcher.
        $previousPreference=$ErrorActionPreference
        try {
            $ErrorActionPreference='Continue'
            & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose 2>&1 |
                ForEach-Object { $_.ToString() } |
                Tee-Object -FilePath (Join-Path $CaptureDirectory 'game-verbose.log') -ErrorAction Stop
            $gameExit=$LASTEXITCODE
        } finally { $ErrorActionPreference=$previousPreference }
    } else {
        & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose
        $gameExit=$LASTEXITCODE
    }
    if ($CaptureDirectory) {
        # Evidence checks never replace the actual game exit code. A missing
        # or invalid optional capture is not evidence of a successful trace.
        $timeline=Join-Path $CaptureDirectory 'drive-timeline.tsv'
        if (Test-Path -LiteralPath $timeline -PathType Leaf) {
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $driveReport=@(& $driveCheck $timeline 2>&1)
                $driveExit=$LASTEXITCODE
                if ($driveExit -eq 0) {
                    $driveReport | ForEach-Object { $_.ToString() } |
                        Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-check.txt') -Encoding UTF8 -ErrorAction Stop
                    Write-Host 'Drive trace structural report saved; inspect termination and raw observations. No torque inferred.'
                    Write-Host 'For timeline v4, camera_parse rows link completed camera.tsv parses to the drive row and epoch from this launch only. Missing markers are not proof of missing geometry.'
                } else {
                    Write-Warning "Drive trace rejected by checker ($driveExit). Preserve original capture for investigation."
                    $driveReport | ForEach-Object { Write-Warning ($_.ToString()) }
                }
            } catch {
                Write-Warning "Drive trace postflight failed: $_"
            } finally { $ErrorActionPreference=$previousPreference }
        } else {
            Write-Warning 'No drive timeline file; check capture start time and game log.'
        }
    }
    if ($CaptureDirectory) {
        # Read-only independent evidence checks; neither a missing trace nor a
        # metadata match changes the real game exit or proves hardware success.
        function Write-CaptureReport([string]$Tool,[string[]]$Arguments,[string]$Trace,[string]$Report) {
            if (!(Test-Path -LiteralPath $Trace -PathType Leaf)) {
                Write-Warning "No capture file: $Trace"; return
            }
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $lines=@(& $Tool @Arguments 2>&1)
                $code=$LASTEXITCODE
                if ($code -ne 0) { Write-Warning "Capture report rejected ($code): $Trace"; return }
                $lines | ForEach-Object { $_.ToString() } |
                    Set-Content -LiteralPath $Report -Encoding UTF8 -ErrorAction Stop
            } catch { Write-Warning "Capture report failed: $_" }
            finally { $ErrorActionPreference=$previousPreference }
        }
        $cameraTrace=Join-Path $CaptureDirectory 'camera.tsv'
        Write-CaptureReport $cameraCheck @('--inspect',$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-check.txt')
        Write-CaptureReport $cameraCheck @('--candidates',$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-candidates.txt')
        if ($Mode -eq 'VR' -and (Test-CaptureProfile $CameraProfile)) {
            Write-CaptureReport $cameraCheck @('--match',$CameraProfile,$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-match.txt')
        }
        if ($WheelProbeId) {
            try {
                $ffbRows=@(Get-DaytonaFfbObservation (Join-Path $CaptureDirectory 'game-verbose.log') $WheelProbeId)
                if ($ffbRows.Count -gt 0) {
                    $ffbRows | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'ffb-capabilities.txt') -Encoding UTF8 -ErrorAction Stop
                } else { Write-Warning 'No complete read-only FFB capability observation for the exact probe ID.' }
            } catch { Write-Warning "FFB capability report failed: $_" }
            $wheelTrace=Join-Path $CaptureDirectory 'wheel.tsv'
            Write-CaptureReport $calibrator @('--inspect',$wheelTrace) $wheelTrace (Join-Path $CaptureDirectory 'wheel-check.txt')
            if ($WheelProfile -and (Test-CaptureProfile $WheelProfile)) {
                Write-CaptureReport $calibrator @('--preview',$wheelTrace,$WheelProfile) $wheelTrace (Join-Path $CaptureDirectory 'wheel-mapped.txt')
            }
        }
    }
    if ($gameExit -ne 0) { throw "Daytona exited with code $gameExit." }
} finally {
    foreach ($name in $managed) { Set-TestEnv $name $saved[$name] }
    Pop-Location
}
)
        if ($axis.Success -or $effect.Success) {
            if ($block.Count -ge 14 -or $line.Length -gt 512) { throw 'Invalid FFB capability observation size.' }
            if ($axis.Success) {
                $key=$axis.Groups[1].Value
                if ($axes.ContainsKey($key) -or $effects.Count) { $active=$false; continue }
                $axes[$key]=$true
            } else {
                $key=$effect.Groups[1].Value
                if (!$advertised -or $effects.ContainsKey($key)) { $active=$false; continue }
                $effects[$key]=$true
            }
            $block.Add($line)
        } elseif ($line.StartsWith('DaytonaVR FFB ')) {
            # Do not splice a malformed or truncated block into a later one.
            $active=$false
        }
    }
    if ($complete) {
        'scope=read_only_device_declarations_not_motor_semantics_or_hardware_pass'
        "complete_observations=$complete"
        $rows
    }
}
foreach ($name in $managed) { $saved[$name]=[Environment]::GetEnvironmentVariable($name,'Process') }
function Set-TestEnv([string]$Name,[AllowNull()][string]$Value) {
    if ([string]::IsNullOrEmpty($Value)) { [Environment]::SetEnvironmentVariable($Name,$null,'Process') }
    else { [Environment]::SetEnvironmentVariable($Name,$Value,'Process') }
}
Push-Location $PSScriptRoot
try {
    foreach ($name in $managed) { Set-TestEnv $name $null }
    & $exe -verifyroms daytona -rompath $roms
    if ($LASTEXITCODE -ne 0) { throw "Original Daytona ROM audit failed ($LASTEXITCODE). No game or VR session started." }
    if ($VerifyOnly) { return }

    if ($CaptureDirectory) {
        $null=New-Item -ItemType Directory -Path $CaptureDirectory -ErrorAction Stop
        if ($package) {
            @("integration_sha=$($package.Revision)","manifest_sha256=$($package.ManifestSha256)",
                "files_checked=$($package.Files)","scope=preflight_local_hashes_not_signature_or_runtime_proof") |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'package-integrity.txt') -Encoding ASCII
        }
        if ($CameraProfile) {
            $CameraProfile=Copy-CaptureProfile $CameraProfile 'camera-profile-used.txt'
            & $cameraCheck $CameraProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied camera profile failed validation. No game or VR session started.' }
        }
        if ($WheelProfile) {
            $WheelProfile=Copy-CaptureProfile $WheelProfile 'wheel-profile-used.txt'
            & $calibrator --validate $WheelProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied selected wheel profile failed validation. No game or VR session started.' }
        }
        if ($NativeInputProfile) {
            $NativeInputProfile=Copy-CaptureProfile $NativeInputProfile 'native-input-profile-used.txt'
            & $calibrator --validate-native $NativeInputProfile
            if ($LASTEXITCODE -ne 0) { throw 'Copied native input profile failed validation. No game or VR session started.' }
        }
        if ($captureProfileHashes.Count -gt 0) {
            $captureProfileHashes.GetEnumerator() | Sort-Object Name |
                ForEach-Object { "$($_.Value)  $([IO.Path]::GetFileName($_.Key))" } |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'profile-sha256.txt') -Encoding ASCII
        }
    }

    if ($Mode -eq 'VR') {
        Set-TestEnv 'DAYTONAVR_PROFILE' $CameraProfile
        if ($VrSettings) { Set-TestEnv 'DAYTONAVR_SETTINGS' $VrSettings }
        if ($Preclip) { Set-TestEnv 'DAYTONAVR_PRECLIP' '1' }
    } elseif ($Mode -eq 'VRMenu') {
        Set-TestEnv 'DAYTONAVR_MENU_ONLY' '1'
        if ($VrSettings) { Set-TestEnv 'DAYTONAVR_SETTINGS' $VrSettings }
    }
    if ($WheelProfile) { Set-TestEnv 'DAYTONAVR_WHEEL_PROFILE' $WheelProfile }
    if ($NativeInputProfile) { Set-TestEnv 'DAYTONAVR_INPUT_PROFILE' $NativeInputProfile }

    if ($CaptureDirectory) {
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_TRACE' (Join-Path $CaptureDirectory 'camera.tsv')
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_START_SECONDS' ([string]$CameraStartSeconds)
        Set-TestEnv 'MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES' ([string]$CameraSampleParses)
        Set-TestEnv 'MODEL2VR_DAYTONA_DRIVE_TIMELINE' (Join-Path $CaptureDirectory 'drive-timeline.tsv')
        Set-TestEnv 'MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS' ([string]$DriveStartSeconds)
        if ($WheelProbeId) {
            Set-TestEnv 'DAYTONAVR_WHEEL_PROBE_ID' $WheelProbeId
            Set-TestEnv 'DAYTONAVR_WHEEL_PROBE' (Join-Path $CaptureDirectory 'wheel.tsv')
        }
        Write-Host "Local capture: $CaptureDirectory (optional bounded evidence, not a torque trace)."
    }
    if ($Mode -eq 'VR') {
        Write-Host 'Requested native OpenXR; the desktop can continue if XR fails. Verify the headset physically.'
    } elseif ($Mode -eq 'VRMenu') {
        Write-Host 'Requested settings-only OpenXR. The settings quad opens on first XR focus with the game foreground. After focus loss, release/press F11 to reopen. No camera, game projection, recenter or force.'
    }
    Write-Host 'DirectInput candidate IDs appear in verbose output. No verified motor torque is enabled.'
    if ($CaptureDirectory) {
        # PowerShell 5.1 can represent native stderr as ErrorRecord objects.
        # Do not abort the actual game merely because it prints diagnostics.
        # Tee failures, unlike native stderr, must still stop the launcher.
        $previousPreference=$ErrorActionPreference
        try {
            $ErrorActionPreference='Continue'
            & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose 2>&1 |
                ForEach-Object { $_.ToString() } |
                Tee-Object -FilePath (Join-Path $CaptureDirectory 'game-verbose.log') -ErrorAction Stop
            $gameExit=$LASTEXITCODE
        } finally { $ErrorActionPreference=$previousPreference }
    } else {
        & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose
        $gameExit=$LASTEXITCODE
    }
    if ($CaptureDirectory) {
        # Evidence checks never replace the actual game exit code. A missing
        # or invalid optional capture is not evidence of a successful trace.
        $timeline=Join-Path $CaptureDirectory 'drive-timeline.tsv'
        if (Test-Path -LiteralPath $timeline -PathType Leaf) {
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $driveReport=@(& $driveCheck $timeline 2>&1)
                $driveExit=$LASTEXITCODE
                if ($driveExit -eq 0) {
                    $driveReport | ForEach-Object { $_.ToString() } |
                        Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-check.txt') -Encoding UTF8 -ErrorAction Stop
                    Write-Host 'Drive trace structural report saved; inspect termination and raw observations. No torque inferred.'
                    Write-Host 'For timeline v4, camera_parse rows link completed camera.tsv parses to the drive row and epoch from this launch only. Missing markers are not proof of missing geometry.'
                } else {
                    Write-Warning "Drive trace rejected by checker ($driveExit). Preserve original capture for investigation."
                    $driveReport | ForEach-Object { Write-Warning ($_.ToString()) }
                }
            } catch {
                Write-Warning "Drive trace postflight failed: $_"
            } finally { $ErrorActionPreference=$previousPreference }
        } else {
            Write-Warning 'No drive timeline file; check capture start time and game log.'
        }
    }
    if ($CaptureDirectory) {
        # Read-only independent evidence checks; neither a missing trace nor a
        # metadata match changes the real game exit or proves hardware success.
        function Write-CaptureReport([string]$Tool,[string[]]$Arguments,[string]$Trace,[string]$Report) {
            if (!(Test-Path -LiteralPath $Trace -PathType Leaf)) {
                Write-Warning "No capture file: $Trace"; return
            }
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $lines=@(& $Tool @Arguments 2>&1)
                $code=$LASTEXITCODE
                if ($code -ne 0) { Write-Warning "Capture report rejected ($code): $Trace"; return }
                $lines | ForEach-Object { $_.ToString() } |
                    Set-Content -LiteralPath $Report -Encoding UTF8 -ErrorAction Stop
            } catch { Write-Warning "Capture report failed: $_" }
            finally { $ErrorActionPreference=$previousPreference }
        }
        $cameraTrace=Join-Path $CaptureDirectory 'camera.tsv'
        Write-CaptureReport $cameraCheck @('--inspect',$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-check.txt')
        Write-CaptureReport $cameraCheck @('--candidates',$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-candidates.txt')
        if ($Mode -eq 'VR' -and (Test-CaptureProfile $CameraProfile)) {
            Write-CaptureReport $cameraCheck @('--match',$CameraProfile,$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-match.txt')
        }
        function Write-FfbCaptureReport([string]$Id,[string]$Name) {
            try {
                $ffbRows=@(Get-DaytonaFfbObservation (Join-Path $CaptureDirectory 'game-verbose.log') $Id)
                if ($ffbRows.Count -gt 0) {
                    $ffbRows | Set-Content -LiteralPath (Join-Path $CaptureDirectory $Name) -Encoding UTF8 -ErrorAction Stop
                } else { Write-Warning "No complete read-only FFB capability observation for $Name." }
            } catch { Write-Warning "FFB capability report failed: $_" }
        }
        if ($WheelProfile -and (Test-CaptureProfile $WheelProfile)) {
            # The first line is the exact validated selected-device ID.
            # Report it independently even if no calibration probe was requested.
            try {
                $selectedId=Get-Content -LiteralPath $WheelProfile -Encoding UTF8 -TotalCount 1 -ErrorAction Stop
                if (!$selectedId -or $selectedId.Length -gt 1024 -or $selectedId -match '[\x00-\x1f\x7f]') {
                    throw 'Invalid selected-device identity in capture snapshot.'
                }
                if (!$WheelProbeId -or $selectedId -cne $WheelProbeId) {
                    Write-FfbCaptureReport $selectedId 'ffb-selected-capabilities.txt'
                }
            } catch { Write-Warning "Selected-device FFB observation unavailable: $_" }
        }
        if ($WheelProbeId) {
            Write-FfbCaptureReport $WheelProbeId 'ffb-capabilities.txt'
            $wheelTrace=Join-Path $CaptureDirectory 'wheel.tsv'
            Write-CaptureReport $calibrator @('--inspect',$wheelTrace) $wheelTrace (Join-Path $CaptureDirectory 'wheel-check.txt')
            if ($WheelProfile -and (Test-CaptureProfile $WheelProfile)) {
                Write-CaptureReport $calibrator @('--preview',$wheelTrace,$WheelProfile) $wheelTrace (Join-Path $CaptureDirectory 'wheel-mapped.txt')
            }
        }
    }
    if ($gameExit -ne 0) { throw "Daytona exited with code $gameExit." }
} finally {
    foreach ($name in $managed) { Set-TestEnv $name $saved[$name] }
    Pop-Location
}
