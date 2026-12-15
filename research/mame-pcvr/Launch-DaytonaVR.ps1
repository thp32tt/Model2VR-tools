# SPDX-License-Identifier: GPL-2.0-or-later
# Local developer test launcher. No ROM download, inferred camera or motor output.
[CmdletBinding(DefaultParameterSetName='Game')]
param(
    [Parameter(Mandatory=$true,ParameterSetName='Game')][string]$RomPath,
    [Parameter(Mandatory=$true,ParameterSetName='Package')][switch]$VerifyPackageOnly,
    [Parameter(ParameterSetName='Game')][switch]$RequirePackage,
    [ValidatePattern('^[0-9a-fA-F]{40}$')][string]$ExpectedIntegrationSha,
    [ValidateSet('Desktop','Capture','VR','VRMenu')][string]$Mode='Desktop',
    [string]$CameraProfile,
    [string]$VrSettings,
    [string]$WheelProfile,
    [string]$NativeInputProfile,
    [string]$CaptureDirectory,
    [string]$WheelProbeId,
    [string]$WheelProbeIdHex,
    [ValidateRange(0,86400)][int]$DriveStartSeconds=0,
    [ValidateRange(0,86400)][int]$CameraStartSeconds=0,
    [ValidateRange(1,60)][int]$CameraSampleParses=60,
    [ValidateRange(0,86400)][int]$CaptureSeconds=0,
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
# Every native audit/check/game result must be fresh. A missing result
# must never inherit a previous successful executable's status.
function Get-DaytonaNativeExit([string]$Operation) {
    if ($null -eq $global:LASTEXITCODE) { throw "Native $Operation did not supply an exit code." }
    return [int]$global:LASTEXITCODE
}
# A lost capture directory must not mask the native process result.
function Test-DaytonaPostflightFile([string]$Trace,[int]$GameExit,[string]$Missing) {
    try {
        if (Test-Path -LiteralPath $Trace -PathType Leaf -ErrorAction Stop) { return $true }
    } catch {
        Write-Warning "Game exit $GameExit; capture evidence inaccessible ($([IO.Path]::GetFileName($Trace)))."
        return $false
    }
    Write-Warning $Missing
    return $false
}
# ROM verification happens before any session folder exists. Keep at most
# 32 recognized diagnostics plus one overflow indicator, never full native
# output, absolute paths, checksums, command lines or environment values.
function Add-DaytonaRomFinding($Rows,[string]$Line,[ref]$BoardHint) {
    if ($Rows.Count -ge 33 -or $Line.Length -gt 512) { return }
    # MAME 0.289 includes these suffixes. Keep only the normalized status;
    # the anchored allow-list below still rejects extra text and detail lines.
    $Line=$Line -creplace 'INCORRECT CHECKSUM:\z','INCORRECT CHECKSUM'
    $Line=$Line -creplace 'INCORRECT LENGTH: [1-9][0-9]{0,19} bytes\z','INCORRECT LENGTH'
    $m=[regex]::Match($Line,'\Adaytona[ \t]*:[ \t]*([A-Za-z0-9][A-Za-z0-9._+-]{0,95})[ \t]+\([0-9]{1,10} bytes\)[ \t]+-[ \t]+(NOT FOUND|INCORRECT CHECKSUM|INCORRECT LENGTH|WRONG LENGTH)(?: \(([A-Za-z0-9_]{1,32})\))?\z')
    if (!$m.Success) { return }
    $finding=$m.Groups[1].Value+"`t"+$m.Groups[2].Value
    if ($m.Groups[3].Success) { $finding+="`t"+$m.Groups[3].Value }
    # Console only: a pinned device BIOS was not found, not a bad dump.
    if ($null -ne $BoardHint -and $Rows.Count -lt 32 -and $Line.Contains('(65536 bytes)') -and
        $finding -cmatch '\Aepr-14869[bc]?\.25\tNOT FOUND\tmodel1io\z') { $BoardHint.Value=$true }
    if (!$Rows.Contains($finding)) { $Rows.Add($finding) }
}
function Write-DaytonaAuditFailure([string]$Path,[string]$Revision,[int]$Code,$Rows) {
    if (!$Code -or $Revision -cnotmatch '\A[0-9a-f]{40}\z') { throw 'Invalid audit failure metadata.' }
    $count=[Math]::Min(32,$Rows.Count)
    $body="schema=DAYTONA_ROM_AUDIT1`nintegration_sha=$Revision`nnative_exit=$Code`n"
    $body+="scope=rom_audit_only_no_game_started`ntruncated=$([int]($Rows.Count -gt 32))`n"
    for ($i=0; $i -lt $count; ++$i) { $body+='finding='+$Rows[$i]+"`n" }
    $bytes=[Text.Encoding]::ASCII.GetBytes($body)
    if ($bytes.Length -ge 8192) { throw 'Audit summary too large.' }
    $stream=[IO.File]::Open($Path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try { $stream.Write($bytes,0,$bytes.Length); $stream.Flush() }
    finally { $stream.Dispose() }
}
# ASCII candidate IDs avoid console code-page corruption at discovery.
function Convert-DaytonaWheelIdHex([string]$Hex) {
    if ($Hex -cnotmatch '\A(?:[0-9a-fA-F]{2}){1,1024}\z') { throw 'Invalid wheel candidate hex; expected 1-1024 complete bytes.' }
    $bytes=[byte[]]::new($Hex.Length/2)
    for ($i=0; $i -lt $bytes.Length; ++$i) {
        $bytes[$i]=[Convert]::ToByte($Hex.Substring($i*2,2),16)
    }
    $id=[Text.UTF8Encoding]::new($false,$true).GetString($bytes)
    if ($id -match '[\x00-\x1f\x7f]') { throw 'Wheel candidate identity contains a control byte.' }
    return $id
}
# Compare the actual immutable input profile load to the packaged parser's
# preflight description. A matching line is metadata, never a hardware pass.
function Convert-DaytonaResponseDescriptor([string[]]$Lines,[string]$Mode) {
    if ($Mode -cnotin @('selected','native') -or $Lines.Count -ne 1) { throw 'Missing or ambiguous input response description.' }
    $line=$Lines[0]
    $m=[regex]::Match($line,'\ADaytonaVR loaded input response: (selected|native) ([012](?:\.[0-9]{1,17})?) ([012](?:\.[0-9]{1,17})?) ([012](?:\.[0-9]{1,17})?)\z')
    if (!$m.Success -or $m.Groups[1].Value -cne $Mode) { throw 'Invalid input response description.' }
    foreach ($i in 2..4) {
        $v=[double]::Parse($m.Groups[$i].Value,[Globalization.CultureInfo]::InvariantCulture)
        if ($v -lt 0.5 -or $v -gt 2) { throw 'Input response exponent out of range.' }
    }
    return $line
}
function Compare-DaytonaInputResponse([string]$Log,[string]$LogStatus,[string]$Expected,[string]$Mode) {
    if ($LogStatus -cne 'complete') { return 'LOG_INCOMPLETE' }
    $reader=$null
    try {
        $null=Convert-DaytonaResponseDescriptor @($Expected) $Mode
        $item=Get-Item -LiteralPath $Log -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.Length -gt 67108864) { return 'LOG_INCOMPLETE' }
        $reader=[IO.StreamReader]::new($item.FullName,[Text.UTF8Encoding]::new($false,$true),$false)
        if ($reader.BaseStream.Length -gt 67108864) { return 'LOG_INCOMPLETE' }
        $seen=$null
        while ($null -ne ($line=$reader.ReadLine())) {
            if (!$line.StartsWith('DaytonaVR loaded input response:',[StringComparison]::Ordinal)) { continue }
            if ($null -ne $seen) { return 'AMBIGUOUS' }
            $seen=$line
        }
        if ($null -eq $seen) { return 'UNOBSERVED' }
        try { $null=Convert-DaytonaResponseDescriptor @($seen) $Mode } catch { return 'MISMATCH' }
        if ($seen -cne $Expected) { return 'MISMATCH' }
        return 'AGREES_LOADED_EXPONENTS'
    } catch { return 'LOG_INCOMPLETE' }
    finally { if ($null -ne $reader) { $reader.Dispose() } }
}
# The actual MAME exit notifier seals the single probe. Missing, duplicate,
# malformed or truncated log evidence remains UNKNOWN, not a successful capture.
function Get-DaytonaWheelTerminal([string]$Log,[string]$LogStatus) {
    if ($LogStatus -cne 'complete') { return $null }
    $reader=$null
    try {
        $item=Get-Item -LiteralPath $Log -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.Length -gt 67108864) { return $null }
        # PowerShell foreach may not dispose the ReadLines enumerator on early return.
        # Own the reader explicitly so rejected evidence never locks the capture log.
        $reader=[IO.StreamReader]::new($item.FullName,[Text.UTF8Encoding]::new($false,$true),$false)
        if ($reader.BaseStream.Length -gt 67108864) { return $null }
        $result=$null
        while ($null -ne ($line=$reader.ReadLine())) {
            if (!$line.StartsWith('DaytonaVR wheel probe terminal:',[StringComparison]::Ordinal)) { continue }
            if ($null -ne $result) { return $null }
            $m=[regex]::Match($line,'\ADaytonaVR wheel probe terminal: status=(INVALID_IDENTITY|OPEN_FAILED|NO_LIVE_SAMPLES|SEALED|ROW_LIMIT|CLOCK_REWIND|WRITE_FAILED) rows=(0|[1-9][0-9]{0,3}) live_rows=(0|[1-9][0-9]{0,3}); raw input only; physical FFB UNTESTED\z')
            if (!$m.Success) { return $null }
            $status=$m.Groups[1].Value
            $rows=[int]$m.Groups[2].Value
            $live=[int]$m.Groups[3].Value
            if ($rows -gt 8192 -or $live -gt $rows -or
                ($status -ceq 'ROW_LIMIT' -and $rows -ne 8192) -or
                ($status -cne 'ROW_LIMIT' -and $rows -eq 8192) -or
                ($status -ceq 'SEALED' -and $live -eq 0) -or
                ($status -ceq 'NO_LIVE_SAMPLES' -and $live -ne 0) -or
                ($status -cin @('INVALID_IDENTITY','OPEN_FAILED') -and $rows -ne 0)) { return $null }
            $result=[pscustomobject]@{Status=$status;Rows=$rows;LiveRows=$live}
        }
        return $result
    } catch {
        # Missing/unreadable files and strict UTF-8 decoder errors are UNKNOWN
        # to the actual postflight caller, never successful native evidence.
        return $null
    } finally { if ($null -ne $reader) { $reader.Dispose() } }
}
# Compare validated structural metadata with the native exit counts and the
# requested exact device identity. This is never physical input/FFB proof.
function Compare-DaytonaWheelEvidence($Native,[object[]]$Report,[string]$ExpectedId) {
    if ($null -eq $Native -or $Native.Status -ceq 'UNKNOWN' -or [string]::IsNullOrEmpty($ExpectedId)) { return 'UNKNOWN' }
    $rows=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("capture_rows`t",[StringComparison]::Ordinal) })
    $live=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("capture_live_rows`t",[StringComparison]::Ordinal) })
    $id=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("capture_id_hex`t",[StringComparison]::Ordinal) })
    if ($rows.Count -ne 1 -or $live.Count -ne 1 -or $id.Count -ne 1) { return 'UNKNOWN' }
    $r=[regex]::Match($rows[0],'\Acapture_rows\t([1-9][0-9]{0,3})\z')
    $l=[regex]::Match($live[0],'\Acapture_live_rows\t(0|[1-9][0-9]{0,3})\z')
    $h=[regex]::Match($id[0],'\Acapture_id_hex\t((?:[0-9a-f]{2}){1,1024})\z')
    if (!$r.Success -or !$l.Success -or !$h.Success) { return 'UNKNOWN' }
    $count=[int]$r.Groups[1].Value
    $liveCount=[int]$l.Groups[1].Value
    if ($count -gt 8192 -or $liveCount -gt $count) { return 'UNKNOWN' }
    try { $observed=Convert-DaytonaWheelIdHex $h.Groups[1].Value } catch { return 'UNKNOWN' }
    if (![string]::Equals($observed,$ExpectedId,[StringComparison]::Ordinal) -or
        $count -ne $Native.Rows -or $liveCount -ne $Native.LiveRows) { return 'MISMATCH' }
    if ($Native.Status -ceq 'SEALED') { return 'AGREES_SEALED_METADATA' }
    return 'AGREES_PARTIAL_PREFIX_ONLY'
}
# Camera producer status and structural report are independent observations.
function Get-DaytonaCameraTerminal([string]$Log,[string]$LogStatus) {
    if ($LogStatus -cne 'complete') { return $null }
    $reader=$null
    try {
        $item=Get-Item -LiteralPath $Log -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.Length -gt 67108864) { return $null }
        $reader=[IO.StreamReader]::new($item.FullName,[Text.UTF8Encoding]::new($false,$true),$false)
        if ($reader.BaseStream.Length -gt 67108864) { return $null }
        $result=$null
        while ($null -ne ($line=$reader.ReadLine())) {
            if (!$line.StartsWith('DaytonaVR camera probe terminal:',[StringComparison]::Ordinal)) { continue }
            if ($null -ne $result) { return $null }
            $m=[regex]::Match($line,'\ADaytonaVR camera probe terminal: status=(INVALID_OPTIONS|OPEN_FAILED|NO_RECORDS|SEALED_PREFIX|RECORD_LIMIT|COUNTER_LIMIT|WRITE_FAILED) records=(0|[1-9][0-9]{0,2}) last_parse=(0|[1-9][0-9]{0,18}); metadata only; HMD UNTESTED\z')
            if (!$m.Success) { return $null }
            $status=$m.Groups[1].Value
            $count=[int]$m.Groups[2].Value
            $last=[long]$m.Groups[3].Value
            if ($count -gt 600 -or ($count -eq 0 -and $last -ne 0) -or $last -lt $count -or
                ($status -ceq 'RECORD_LIMIT' -and $count -ne 600) -or
                ($status -cne 'RECORD_LIMIT' -and $count -eq 600) -or
                ($status -ceq 'SEALED_PREFIX' -and $count -eq 0) -or
                ($status -cin @('INVALID_OPTIONS','OPEN_FAILED','NO_RECORDS') -and $count -ne 0)) { return $null }
            $result=[pscustomobject]@{Status=$status;Records=$count;LastParse=$last}
        }
        return $result
    } catch { return $null }
    finally { if ($null -ne $reader) { $reader.Dispose() } }
}
function Compare-DaytonaCameraEvidence($Native,[object[]]$Report) {
    if ($null -eq $Native -or $Native.Status -ceq 'UNKNOWN') { return 'UNKNOWN' }
    $count=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("capture_records`t",[StringComparison]::Ordinal) })
    $last=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("capture_last_parse`t",[StringComparison]::Ordinal) })
    $epochs=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("capture_native_epochs`t",[StringComparison]::Ordinal) })
    if ($count.Count -ne 1 -or $last.Count -ne 1 -or $epochs.Count -ne 1 -or $epochs[0] -cne "capture_native_epochs`t1") { return 'UNKNOWN' }
    $c=[regex]::Match($count[0],'\Acapture_records\t([1-9][0-9]{0,2})\z')
    $l=[regex]::Match($last[0],'\Acapture_last_parse\t([1-9][0-9]{0,18})\z')
    if (!$c.Success -or !$l.Success) { return 'UNKNOWN' }
    $n=[int]$c.Groups[1].Value
    try { $id=[long]$l.Groups[1].Value } catch { return 'UNKNOWN' }
    if ($n -gt 600 -or $id -lt $n) { return 'UNKNOWN' }
    if ($n -ne $Native.Records -or $id -ne $Native.LastParse) { return 'MISMATCH' }
    if ($Native.Status -ceq 'SEALED_PREFIX') { return 'AGREES_SEALED_METADATA' }
    return 'AGREES_PARTIAL_PREFIX_ONLY'
}
# Compare separately validated structural records from this launch.
# Camera and drive epochs are distinct; compare exact parse ID and timestamps.
function Compare-DaytonaCameraDriveLinks([object[]]$Camera,[object[]]$Drive) {
    $counts=@($Camera | Where-Object { $_.ToString().StartsWith("capture_records`t",[StringComparison]::Ordinal) })
    $epochs=@($Camera | Where-Object { $_.ToString().StartsWith("capture_native_epochs`t",[StringComparison]::Ordinal) })
    $versions=@($Drive | Where-Object { $_.ToString().StartsWith("version`t",[StringComparison]::Ordinal) })
    $markers=@($Drive | Where-Object { $_.ToString().StartsWith("capture_camera_markers`t",[StringComparison]::Ordinal) })
    if ($counts.Count -ne 1 -or $epochs.Count -ne 1 -or $epochs[0] -cne "capture_native_epochs`t1" -or
        $versions.Count -ne 1 -or $versions[0] -cnotin @("version`t4","version`t5","version`t6") -or $markers.Count -ne 1) { return 'UNKNOWN' }
    $c=[regex]::Match($counts[0],'\Acapture_records\t([1-9][0-9]{0,2})\z')
    $d=[regex]::Match($markers[0],'\Acapture_camera_markers\t(0|[1-9][0-9]{0,2})\z')
    if (!$c.Success -or !$d.Success) { return 'UNKNOWN' }
    $n=[int]$c.Groups[1].Value; $m=[int]$d.Groups[1].Value
    if ($n -gt 600 -or $m -gt 600) { return 'UNKNOWN' }
    $index=@{}; $seen=@{}
    foreach ($pair in @(@{Lines=$Camera;Prefix='capture_parse';Expected=$n;Map=$index},
                        @{Lines=$Drive;Prefix='capture_camera_marker';Expected=$m;Map=$seen})) {
        $prefix=$pair.Prefix
        $rows=@($pair.Lines | Where-Object { $_.ToString().StartsWith(($prefix+"`t"),[StringComparison]::Ordinal) })
        if ($rows.Count -ne $pair.Expected) { return 'UNKNOWN' }
        $prior=[long]0
        foreach ($row in $rows) {
            $match=[regex]::Match($row,('\A'+$prefix+'\t([1-9][0-9]{0,18})\t(0|[1-9][0-9]{0,18})\t(0|[1-9][0-9]{0,17})\z'))
            if (!$match.Success) { return 'UNKNOWN' }
            try { $id=[long]$match.Groups[1].Value; $sec=[long]$match.Groups[2].Value } catch { return 'UNKNOWN' }
            if ($id -le $prior) { return 'UNKNOWN' }
            $prior=$id
            $pair.Map.Add($id,($match.Groups[2].Value+"`t"+$match.Groups[3].Value))
        }
    }
    foreach ($id in $seen.Keys) {
        if (!$index.ContainsKey($id) -or $index[$id] -cne $seen[$id]) { return 'MISMATCH' }
    }
    if ($m -eq 0) { return 'NO_MARKERS' }
    if ($m -ne $n) { return 'PARTIAL_MARKERS' }
    if ($versions[0] -ceq "version`t6") {
        # Only a complete one-to-one join has identical adjacent sample
        # pairs. A matching timestamp can straddle a reset or a pause.
        $steps=@($Camera | Where-Object { $_.ToString().StartsWith("capture_parse_step`t",[StringComparison]::Ordinal) })
        $events=@($Drive | Where-Object { $_.ToString().StartsWith("capture_marker_step`t",[StringComparison]::Ordinal) })
        if ($steps.Count -ne $n -or $events.Count -ne $n) { return 'UNKNOWN' }
        $prior=[long]0
        for ($i=0;$i -lt $n;$i++) {
            $a=[regex]::Match($steps[$i],'\Acapture_parse_step\t([1-9][0-9]{0,9})\t(0|[1-9][0-9]{0,18})\z')
            $b=[regex]::Match($events[$i],'\Acapture_marker_step\t([1-9][0-9]{0,9})\t(0|[1-9][0-9]{0,5}|PAUSED)\z')
            if (!$a.Success -or !$b.Success -or $a.Groups[1].Value -cne $b.Groups[1].Value) { return 'UNKNOWN' }
            $id=[long]$a.Groups[1].Value
            if ($id -le $prior -or !$index.ContainsKey($id) -or
                ($i -eq 0 -and $a.Groups[2].Value -cne '0')) { return 'UNKNOWN' }
            $prior=$id
            if ($a.Groups[2].Value -cne $b.Groups[2].Value) { return 'EPOCH_MISMATCH' }
        }
    }
    return 'MATCHED_MARKERS'
}
# An exact camera join alone cannot tell whether the drive board ran.
# Keep this separate from camera status and never infer force or wheel input.
function Get-DaytonaExitBoardIo([string]$Evidence,[object[]]$Drive) {
    if ($Evidence -cne 'AGREES_TERMINAL_METADATA') { return 'UNKNOWN' }
    $version=$null; $rows=$null; $io=$null
    foreach ($row in $Drive) {
        $line=$row.ToString()
        if ($line.StartsWith("capture_exit_board_io`t",[StringComparison]::Ordinal)) {
            if ($null -ne $io) { return 'UNKNOWN' }
            $io=$line
        } elseif ($line.StartsWith("version`t",[StringComparison]::Ordinal)) {
            if ($null -ne $version) { return 'UNKNOWN' }
            $version=$line
        } elseif ($line.StartsWith("rows`t",[StringComparison]::Ordinal)) {
            if ($null -ne $rows) { return 'UNKNOWN' }
            $rows=$line
        }
    }
    if ($version -cne "version`t6" -or !$rows -or !$io) { return 'UNKNOWN' }
    $n=[regex]::Match($rows,'\Arows\t([1-9][0-9]{0,5})\z')
    $m=[regex]::Match($io,'\Acapture_exit_board_io\t(0|[1-9][0-9]{0,5})\t(0|[1-9][0-9]{0,5})\z')
    if (!$n.Success -or !$m.Success -or [int]$n.Groups[1].Value -gt 524288 -or
        ([int]$m.Groups[1].Value+[int]$m.Groups[2].Value) -ge [int]$n.Groups[1].Value) { return 'UNKNOWN' }
    return $m.Groups[1].Value+"`t"+$m.Groups[2].Value
}
# Only export a final-segment observation when it is also the last exact
# joined V marker. A reset or load after the last marker leaves NONE.
function Get-DaytonaExitCamera([string]$LinkStatus,[object[]]$Drive) {
    if ($LinkStatus -cne 'MATCHED_MARKERS') { return 'UNKNOWN' }
    $prefix="capture_exit_camera`t"
    $marker="capture_camera_marker`t"
    $final=$null; $latest=$null
    foreach ($row in $Drive) {
        $line=$row.ToString()
        if ($line.StartsWith($prefix,[StringComparison]::Ordinal)) {
            if ($null -ne $final) { return 'UNKNOWN' }
            $final=$line.Substring($prefix.Length)
        } elseif ($line.StartsWith($marker,[StringComparison]::Ordinal)) {
            $latest=$line.Substring($marker.Length)
        }
    }
    if ($final -ceq 'NONE') { return 'NONE' }
    if (!$latest -or ![string]::Equals($final,$latest,[StringComparison]::Ordinal)) { return 'UNKNOWN' }
    return $final
}
# Derived evidence is exported only when both structural checker reports
# linked every included V marker by exact parse ID and emulated timestamp.
# Never label last callbacks as motor state or physical wheel evidence.
function Get-DaytonaLinkedDriveState([string]$LinkStatus,[object[]]$Drive) {
    if ($LinkStatus -cnotin @('MATCHED_MARKERS','PARTIAL_MARKERS')) { return }
    foreach ($row in $Drive) {
        $line=$row.ToString()
        if ($line.StartsWith("capture_camera_state`t",[StringComparison]::Ordinal) -or
            $line.StartsWith("capture_camera_value`t",[StringComparison]::Ordinal)) { $line }
    }
}
# Native drive status is distinct from structural trace validation. A missing
# or malformed report is UNKNOWN; an early exit is not a successful capture.
function Get-DaytonaDriveTerminal([string]$Log,[string]$LogStatus) {
    if ($LogStatus -cne 'complete') { return $null }
    $reader=$null
    try {
        $item=Get-Item -LiteralPath $Log -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.Length -gt 67108864) { return $null }
        $reader=[IO.StreamReader]::new($item.FullName,[Text.UTF8Encoding]::new($false,$true),$false)
        if ($reader.BaseStream.Length -gt 67108864) { return $null }
        $result=$null
        while ($null -ne ($line=$reader.ReadLine())) {
            if (!$line.StartsWith('Daytona drive timeline:',[StringComparison]::Ordinal)) { continue }
            if ($null -ne $result) { return $null }
            $m=[regex]::Match($line,'\ADaytona drive timeline: (INVALID_START|OPEN_FAILED|WAITING_FOR_START|RECORDING|INVALID_EVENT|CLOCK_REWIND|IO_ERROR|LIMIT_REACHED|EXIT_RECORDED|EXIT_BEFORE_START), rows=(0|[1-9][0-9]{0,5}) \(raw evidence; no torque\)\z')
            if (!$m.Success) { return $null }
            $status=$m.Groups[1].Value
            $rows=[int]$m.Groups[2].Value
            if ($rows -gt 524288 -or
                ($status -ceq 'LIMIT_REACHED' -and $rows -ne 524288) -or
                ($status -cnotin @('LIMIT_REACHED','EXIT_RECORDED') -and $rows -eq 524288) -or
                ($status -cin @('INVALID_START','OPEN_FAILED','WAITING_FOR_START','EXIT_BEFORE_START') -and $rows -ne 0) -or
                ($status -cin @('RECORDING','EXIT_RECORDED','CLOCK_REWIND') -and $rows -eq 0)) { return $null }
            $result=[pscustomobject]@{Status=$status;Rows=$rows}
        }
        return $result
    } catch { return $null }
    finally { if ($null -ne $reader) { $reader.Dispose() } }
}
# After saving the full report, skip the high-volume command tables in
# repeated summary checks. Keep all other rows, even malformed duplicates,
# in their original order for validation by the existing consumers.
function Select-DaytonaDriveEvidence([object[]]$Report) {
    $Report -cnotmatch '\Acommand_'
}
# Cross-check only the metadata emitted by a successful structural checker.
# An error/partial prefix is not a completed capture even if row counts agree.
function Compare-DaytonaDriveEvidence($Native,[object[]]$Report) {
    if ($null -eq $Native -or $Native.Status -ceq 'UNKNOWN') { return 'UNKNOWN' }
    $rows=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("rows`t",[StringComparison]::Ordinal) })
    $terminal=@($Report | ForEach-Object { $_.ToString() } | Where-Object { $_.StartsWith("termination`t",[StringComparison]::Ordinal) })
    if ($rows.Count -ne 1 -or $terminal.Count -ne 1) { return 'UNKNOWN' }
    $m=[regex]::Match($rows[0],'\Arows\t([1-9][0-9]{0,5})\z')
    $t=[regex]::Match($terminal[0],'\Atermination\t(EXIT_RECORDED|LIMIT_REACHED|UNKNOWN)\z')
    if (!$m.Success -or !$t.Success) { return 'UNKNOWN' }
    $count=[int]$m.Groups[1].Value
    if ($count -gt 524288) { return 'UNKNOWN' }
    $end=$t.Groups[1].Value
    if (($end -ceq 'LIMIT_REACHED' -and $count -ne 524288) -or
        ($end -ceq 'UNKNOWN' -and $count -eq 524288)) { return 'UNKNOWN' }
    if ($count -ne $Native.Rows) { return 'MISMATCH' }
    if ($Native.Status -cin @('EXIT_RECORDED','LIMIT_REACHED')) {
        if ($end -ceq $Native.Status) { return 'AGREES_TERMINAL_METADATA' }
        return 'MISMATCH'
    }
    if ($end -cne 'UNKNOWN') { return 'MISMATCH' }
    return 'AGREES_PARTIAL_PREFIX_ONLY'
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
        'Launch-DaytonaVR.ps1','Start-DaytonaCapture.ps1','00-CAPTURE-DAYTONA.bat',
        'DaytonaPlay.exe','00-PLAY-DAYTONA.bat','integration-revision.txt','mame-revision.txt',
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
$package=Test-DaytonaPackage $PSScriptRoot $ExpectedIntegrationSha ([bool]($VerifyPackageOnly -or $RequirePackage))
if ($package) {
    Write-Host "Package integrity checked: $($package.Revision), $($package.Files) files (local hashes, not a signature)."
}
if ($VerifyPackageOnly) { return }
if ($PSBoundParameters.ContainsKey('WheelProbeIdHex')) {
    if ($PSBoundParameters.ContainsKey('WheelProbeId')) { throw 'Choose one wheel probe identity representation, not both.' }
    $WheelProbeId=Convert-DaytonaWheelIdHex $WheelProbeIdHex
}
if ($PSBoundParameters.ContainsKey('WheelProbeId') -and [string]::IsNullOrEmpty($WheelProbeId)) { throw 'Explicit wheel probe identity cannot be empty.' }
$exe=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaVR.exe') $false
# Keep package verification first. An unavailable folder is not a failed ROM audit.
if ($RequirePackage -and !$VerifyOnly -and $Mode -eq 'Capture' -and
    ($RomPath.Contains('"') -or [string]::IsNullOrWhiteSpace($RomPath) -or
     !(Test-Path -LiteralPath $RomPath -PathType Container -ErrorAction SilentlyContinue))) {
    throw 'ROM folder unavailable. Try again and paste the existing folder containing your ROM ZIPs, not a ZIP file. No audit or game started.'
}
$roms=Get-LocalPath $RomPath $true
# MAME's path_iterator splits even a quoted folder at each ASCII ';'.
if ($roms.Contains(';')) {
    throw "ROM folder contains a semicolon (;). Choose a path without ';' in any folder name. No audit or game started."
}
if ($WheelProfile -and $NativeInputProfile) { throw 'Choose one input profile, not both.' }
if ($Mode -eq 'VR' -or $Mode -eq 'VRMenu') {
    if ($Mode -eq 'VR') {
        if (!$CameraProfile) { throw 'VR requires an explicitly calibrated Daytona camera profile.' }
        $CameraProfile=Get-LocalPath $CameraProfile $false
        $cameraCheck=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaCameraCheck.exe') $false
        $global:LASTEXITCODE=$null
        & $cameraCheck $CameraProfile
        if ((Get-DaytonaNativeExit 'camera validation') -ne 0) { throw 'Invalid camera profile. No game or VR session started.' }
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
    $global:LASTEXITCODE=$null
    & $calibrator --validate $WheelProfile
    if ((Get-DaytonaNativeExit 'wheel validation') -ne 0) { throw 'Invalid selected wheel profile. No game or VR session started.' }
}
if ($NativeInputProfile) {
    $NativeInputProfile=Get-LocalPath $NativeInputProfile $false
    $calibrator=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaWheelCalibrate.exe') $false
    $global:LASTEXITCODE=$null
    & $calibrator --validate-native $NativeInputProfile
    if ((Get-DaytonaNativeExit 'native input validation') -ne 0) { throw 'Invalid native MAME input profile. No game or VR session started.' }
}
if ($Mode -eq 'Capture' -and !$CaptureDirectory) { throw 'Capture mode requires a new output directory.' }
if (($WheelProbeId -or $DriveStartSeconds -or $CameraStartSeconds -or $CameraSampleParses -ne 60 -or $CaptureSeconds) -and !$CaptureDirectory) {
    throw 'Wheel probe, delayed capture, duration and camera sampling options require a new output directory.'
}
if ($CaptureSeconds -and ($DriveStartSeconds -ge $CaptureSeconds -or $CameraStartSeconds -ge $CaptureSeconds)) {
    throw 'Capture duration must exceed both emulated trace start times.'
}
if ($WheelProbeId) {
    # Native identity is UTF-8 bytes, not UTF-16 character count.
    $probeBytes=[Text.UTF8Encoding]::new($false,$true).GetByteCount($WheelProbeId)
    if ($probeBytes -gt 1024 -or $WheelProbeId -match '[\x00-\x1f\x7f]') {
        throw 'Use the exact single-line DirectInput device ID from the verbose log (at most 1024 UTF-8 bytes).'
    }
}
if ($CaptureDirectory) {
    $driveCheck=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaDriveCheck.exe') $false
    $cameraCheck=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaCameraCheck.exe') $false
    if ($WheelProbeId) { $calibrator=Get-LocalPath (Join-Path $PSScriptRoot 'DaytonaWheelCalibrate.exe') $false }
    $CaptureDirectory=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($CaptureDirectory)
    # Timed snapshots use the same iterator and could go outside the capture.
    if ($CaptureSeconds -and !$VerifyOnly -and $CaptureDirectory.Contains(';')) {
        throw "Timed capture folder contains a semicolon (;). Use a path without ';' (for the BAT, extract the package there). No audit or game started."
    }
    if (Test-Path -LiteralPath $CaptureDirectory) { throw 'Capture directory already exists; choose a new path.' }
}

# Isolate all owned environment variables from an earlier test. Restore them
# even if ROM verification, launch, or the game itself fails.
$managed=@(
    'DAYTONAVR_PROFILE','DAYTONAVR_MENU_ONLY','DAYTONAVR_SETTINGS','DAYTONAVR_WHEEL_PROFILE','DAYTONAVR_INPUT_PROFILE','DAYTONAVR_PRECLIP',
    'DAYTONAVR_WHEEL_PROBE','DAYTONAVR_WHEEL_PROBE_ID',
    'MODEL2VR_DAYTONA_CAMERA_TRACE','MODEL2VR_DAYTONA_CAMERA_START_SECONDS','MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES','MODEL2VR_DAYTONA_RIG_STILL',
    'MODEL2VR_DAYTONA_DRIVE_TIMELINE',
    'MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS','MODEL2VR_DAYTONA_DRIVE_IO_TRACE',
    'MODEL2VR_DAYTONA_DRIVE_BUS_TRACE','MODEL2VR_DAYTONA_CABINET_TRACE',
    'MODEL2VR_MAME_DRIVE_TRACE','MODEL2VR_MAME_SCENE_TRACE'
)
$saved=@{}
$captureProfileHashes=@{}
$selectedBinding=$null
$responseStatus='UNOBSERVED'
$responseExpected=$null
$responseMode=$null
$responseProfile=$null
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
# Bounded UTF-8 log prefix: continue draining native diagnostics after
# the limit or a write error. A partial log must not be used for FFB reports.
function New-BoundedCaptureLog([string]$Path,[long]$Limit) {
    if ($Limit -le 0 -or $Limit -gt 67108864) { throw 'Invalid verbose log byte limit.' }
    $stream=[IO.File]::Open($Path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::Read)
    return [pscustomobject]@{Stream=$stream;Encoding=[Text.UTF8Encoding]::new($false,$true);Limit=$Limit;Bytes=[long]0;Status='complete'}
}
function Write-BoundedCaptureLine($Log,[string]$Line) {
    if ($Log.Status -cne 'complete') { return }
    try {
        $remaining=$Log.Limit-$Log.Bytes
        if ($Line.Length -ge $remaining) { $Log.Status='truncated'; return }
        $count=$Log.Encoding.GetByteCount($Line)+1
        if ($count -gt $remaining) { $Log.Status='truncated'; return }
        $bytes=$Log.Encoding.GetBytes($Line+"`n")
        $Log.Stream.Write($bytes,0,$bytes.Length)
        $Log.Bytes+=$bytes.Length
    } catch { $Log.Status='write_error' }
}
function Close-BoundedCaptureLog($Log) {
    try { $Log.Stream.Flush() } catch { $Log.Status='write_error' }
    finally {
        try { $Log.Stream.Dispose() } catch { $Log.Status='write_error' }
    }
}
# Only the explicit timed option changes MAME's normal game arguments.
# Public MAME 0.289 video_manager schedules its own normal exit and snapshot.
function Get-DaytonaCaptureArguments([int]$Seconds,[string]$Directory) {
    if ($Seconds -lt 0 -or $Seconds -gt 86400) { throw 'Invalid emulated capture duration.' }
    if (!$Seconds) { return }
    if ([string]::IsNullOrEmpty($Directory)) { throw 'Timed capture requires an output directory.' }
    '-seconds_to_run'
    $Seconds.ToString([Globalization.CultureInfo]::InvariantCulture)
    '-snapshot_directory'
    (Join-Path $Directory 'snap')
}
# A start marker means launch was attempted, not that MAME booted.
# A separate exclusive exit marker means the native invocation returned;
# missing exit is unknown (including killed launcher or failed log pipe).
function Write-CaptureRunMarker([string]$Path,[string]$Phase,[string]$LaunchMode,[Nullable[int]]$ExitCode,[int]$Duration=0,[string]$LogStatus='UNKNOWN') {
    if ($Duration -lt 0 -or $Duration -gt 86400 -or $LogStatus -cnotin @('UNKNOWN','complete','truncated','write_error')) { throw 'Invalid capture marker metadata.' }
    if ($LaunchMode -cnotin @('Desktop','Capture','VR','VRMenu')) { throw 'Invalid capture launch mode.' }
    if ($Phase -ceq 'start') {
        if ($null -ne $ExitCode -or $LogStatus -cne 'UNKNOWN') { throw 'Start marker cannot contain completion evidence.' }
        $detail='game_exit_code=UNKNOWN'
    } elseif ($Phase -ceq 'returned') {
        if ($null -eq $ExitCode) { throw 'Returned marker requires the native exit code.' }
        $detail='game_exit_code='+([int]$ExitCode).ToString([Globalization.CultureInfo]::InvariantCulture)
    } else { throw 'Invalid capture marker phase.' }
    $stamp=[DateTime]::UtcNow.ToString('o',[Globalization.CultureInfo]::InvariantCulture)
    $body="schema=DAYTONA_CAPTURE_RUN1`nphase=$Phase`nmode=$LaunchMode`nutc=$stamp`n$detail`nrequested_emulated_seconds=$Duration`nverbose_log_status=$LogStatus`nscope=process_invocation_only_not_rom_or_hardware_pass`n"
    $bytes=[Text.UTF8Encoding]::new($false,$true).GetBytes($body)
    $stream=[IO.File]::Open($Path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try { $stream.Write($bytes,0,$bytes.Length); $stream.Flush() }
    finally { $stream.Dispose() }
}
# Decode the same bounded byte identity as the native selected profile.
# Do not trim whitespace or strip a BOM; both would change the native ID.
function Get-SelectedCaptureId([string]$Path) {
    $item=Get-Item -LiteralPath $Path -ErrorAction Stop
    if ($item.PSIsContainer -or $item.Length -le 0 -or $item.Length -gt 4096) { throw 'Invalid selected profile size.' }
    $bytes=[IO.File]::ReadAllBytes($item.FullName)
    if ($bytes.Length -le 0 -or $bytes.Length -gt 4096) { throw 'Invalid selected profile size.' }
    $end=[Array]::IndexOf($bytes,[byte]10)
    if ($end -lt 0) { throw 'Missing selected profile identity line.' }
    if ($end -gt 0 -and $bytes[$end-1] -eq 13) { $end-=1 }
    if ($end -le 0 -or $end -gt 1024) { throw 'Invalid selected profile identity length.' }
    $id=[Text.UTF8Encoding]::new($false,$true).GetString($bytes,0,$end)
    if ($id -match '[\x00-\x1f\x7f]') { throw 'Invalid selected profile identity.' }
    return $id
}
# Decode a single native descriptor emitted by the production profile parser.
# All fields are ASCII, including the exact UTF-8 identity bytes.
function Convert-DaytonaSelectedBinding([object[]]$Report) {
    if ($Report.Count -ne 1) { throw 'Missing or ambiguous native selected profile description.' }
    $match=[regex]::Match($Report[0].ToString(),'\ADAYTONA_SELECTED1\t((?:[0-9a-f]{2}){1,1024})\t([0-7])\z')
    if (!$match.Success) { throw 'Invalid native selected profile description.' }
    $id=Convert-DaytonaWheelIdHex $match.Groups[1].Value
    return [pscustomobject]@{Id=$id; SteeringAxis=[int]$match.Groups[2].Value}
}
# Keep metadata from the same launch and final lifecycle. The last
# camera sample need not be the exact frame sent to xrEndFrame.
function Get-DaytonaObservedGeometry([string]$Key,[object[]]$MatchReport,[object[]]$DepthReport) {
    $id=[regex]::Match($Key,'\A([1-9][0-9]{0,9})\t(0|[1-9][0-9]{0,18})\t(0|[1-9][0-9]{0,17})\z')
    if (!$id.Success) { return 'HOLD_LAST_MARKER' }
    $prefix=$id.Groups[1].Value+"`t"
    $match=@($MatchReport | Where-Object { $_.ToString().StartsWith($prefix,[StringComparison]::Ordinal) })
    $depth=@($DepthReport | Where-Object { $_.ToString().StartsWith($prefix,[StringComparison]::Ordinal) })
    if ($match.Count -ne 1 -or $depth.Count -ne 1) { return 'HOLD_LAST_VIEW' }
    $view=$match[0].ToString().Split([char]9); $clip=$depth[0].ToString().Split([char]9)
    if ($view.Count -ne 5 -or $view[1] -cne 'MATCH' -or $view[2] -cne $id.Groups[2].Value -or
        $view[3] -cne $id.Groups[3].Value -or $view[4] -cnotmatch '\A[1-9][0-9]{0,18}\z') { return 'HOLD_LAST_VIEW' }
    if ($clip.Count -ne 6 -or $clip[1] -cne 'MATCH' -or $clip[5] -cne $view[4] -or
        $clip[4] -cnotin @('WITHIN','INTERSECTS_CLIP')) { return 'HOLD_CLIP' }
    try {
        $lo=[double]::Parse($clip[2],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
        $hi=[double]::Parse($clip[3],[Globalization.NumberStyles]::Float,[Globalization.CultureInfo]::InvariantCulture)
        if ([double]::IsNaN($lo) -or [double]::IsNaN($hi) -or [double]::IsInfinity($lo) -or
            [double]::IsInfinity($hi) -or $lo -gt $hi -or $hi -le 0) { return 'HOLD_CLIP' }
        return 'LAST_VIEW_AND_CLIP_ONLY'
    } catch { return 'HOLD_CLIP' }
}
# Startup request, a menu frame, a live session and a game projection are
# four different observations. Require the real game path and a clean stop.
function Get-DaytonaGameProjection([string]$Log,[string]$LogStatus) {
    if ($LogStatus -cne 'complete') { return 'HOLD_LOG' }
    $reader=$null
    try {
        $item=Get-Item -LiteralPath $Log -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            $item.Length -lt 1 -or $item.Length -gt 67108864) { return 'HOLD_LOG' }
        $reader=[IO.StreamReader]::new($item.FullName,[Text.UTF8Encoding]::new($false,$true),$false)
        if ($reader.BaseStream.Length -ne $item.Length) { return 'HOLD_LOG' }
        $reader.BaseStream.Position=$item.Length-1
        if ($reader.BaseStream.ReadByte() -ne 10) { return 'HOLD_LOG' }
        $reader.BaseStream.Position=0
        $asked=$false; $system=$false; $eyes=$false; $ready=$false; $producer=$false
        $scene=$false; $first=$null; $stop=$false
        $counters='; projection_frames=(0|[1-9][0-9]{0,17}) menu_only_frames=(0|[1-9][0-9]{0,17}) empty_frames=(0|[1-9][0-9]{0,17}); physical display UNTESTED by software counters\z'
        while ($null -ne ($line=$reader.ReadLine())) {
            if (!$line.StartsWith('DaytonaVR: ',[StringComparison]::Ordinal)) { continue }
            if ($line -cmatch 'menu-only XR startup|menu-only OpenXR session|desktop only|renderer stopped or failed|XR (frame error|exit deadline exceeded|exit request failed)|OpenXR (instance loss|event loss|session loss)') { return 'HOLD_RUNTIME' }
            if ($line -ceq 'DaytonaVR: XR startup requested; waiting for renderer') {
                if ($asked -or $stop) { return 'HOLD_STARTUP' }
                $asked=$true
            } elseif ($line -cmatch '\ADaytonaVR: OpenXR system=.{1,256}; max layers=[1-9][0-9]{0,9}; max swapchain=[1-9][0-9]{0,9}x[1-9][0-9]{0,9}\z') {
                if ($system) { return 'HOLD_SYSTEM' }
                $system=$true
            } elseif ($line -cmatch '\ADaytonaVR: D3D11 eye targets=[1-9][0-9]{0,4}x[1-9][0-9]{0,4} / [1-9][0-9]{0,4}x[1-9][0-9]{0,4}; DXGI format=[1-9][0-9]{0,2}; session created, projection not yet verified\z') {
                if (!$system -or $eyes) { return 'HOLD_TARGETS' }
                $eyes=$true
            } elseif ($line -cmatch '\ADaytonaVR: XR session state [A-Z_]+ -> READY; software evidence only\z') {
                if (!$eyes -or $stop) { return 'HOLD_SESSION' }
                $ready=$true; $producer=$false; $scene=$false
            } elseif ($line -ceq 'DaytonaVR: renderer ready; live scene producer subscribed (physical XR unverified)') {
                if (!$asked -or !$ready -or $stop) { return 'HOLD_PRODUCER' }
                $producer=$true
            } elseif ($line -ceq 'DaytonaVR: XR session not ready; live capture suspended, desktop continues') {
                $producer=$false; $scene=$false
            } elseif ($line -ceq 'DaytonaVR: SCENE: BOTH EYES READY; software evidence only') {
                if (!$producer -or $stop) { return 'HOLD_SCENE' }
                $scene=$true
            } elseif ($line.StartsWith('DaytonaVR: XR first stereo projection submitted',[StringComparison]::Ordinal)) {
                if (!$scene -or $first -or $stop) { return 'HOLD_FIRST_PROJECTION' }
                $first=[regex]::Match($line,('\ADaytonaVR: XR first stereo projection submitted'+$counters))
                if (!$first.Success -or $first.Groups[1].Value -cne '1') { return 'HOLD_FIRST_PROJECTION' }
            } elseif ($line.StartsWith('DaytonaVR: XR stopped',[StringComparison]::Ordinal)) {
                if (!$first -or $stop) { return 'HOLD_STEREO' }
                $end=[regex]::Match($line,('\ADaytonaVR: XR stopped'+$counters))
                if (!$end.Success) { return 'HOLD_STOP' }
                foreach ($i in 1..3) {
                    if ([long]$end.Groups[$i].Value -lt [long]$first.Groups[$i].Value) { return 'HOLD_COUNTERS' }
                }
                $stop=$true
            }
        }
        if (!$asked) { return 'HOLD_STARTUP' }
        if (!$system -or !$eyes) { return 'HOLD_TARGETS' }
        if (!$ready) { return 'HOLD_SESSION' }
        if (!$first) { return 'HOLD_STEREO' }
        if (!$stop) { return 'HOLD_STOP' }
        return 'STEREO_SUBMISSION_ONLY'
    } catch { return 'HOLD_LOG' }
    finally { if ($null -ne $reader) { $reader.Dispose() } }
}
# Join the actual hardware-owner observation to an independent final
# selected-generation timeline. Never upgrade this to motor/HMD proof.
function Get-DaytonaBoardAudit([string]$Log,[string]$LogStatus,[int]$Axis,[object[]]$Drive,
    [string]$DriveAgreement,[string]$DriveEnd,[string]$WheelAgreement,[string]$Response,[int]$ExitCode) {
    if ($LogStatus -cne 'complete' -or $ExitCode -ne 0) { return 'HOLD_LOG_OR_EXIT' }
    if ($WheelAgreement -cne 'AGREES_SEALED_METADATA' -or $Response -cne 'AGREES_LOADED_EXPONENTS' -or
        $Axis -lt 0 -or $Axis -gt 7) { return 'HOLD_SELECTED_PROFILE' }
    if ($DriveEnd -cne 'EXIT_RECORDED') { return 'HOLD_DRIVE_EXIT' }
    $io=Get-DaytonaExitBoardIo $DriveAgreement $Drive
    if ($io -cnotmatch '\A([1-9][0-9]*)\t([1-9][0-9]*)\z') { return 'HOLD_BOARD_IO' }
    $reads=[int]$Matches[1]; $writes=[int]$Matches[2]
    $serial=@($Drive | Where-Object { $_.ToString().StartsWith('board_selected_adc',[StringComparison]::Ordinal) })
    if ($serial.Count -ne 1) { return 'HOLD_BOARD_ROWS' }
    $reader=$null
    try {
        $item=Get-Item -LiteralPath $Log -ErrorAction Stop
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            $item.Length -lt 1 -or $item.Length -gt 67108864) { return 'HOLD_LOG' }
        $reader=[IO.StreamReader]::new($item.FullName,[Text.UTF8Encoding]::new($false,$true),$false)
        if ($reader.BaseStream.Length -ne $item.Length) { return 'HOLD_LOG' }
        $reader.BaseStream.Position=$item.Length-1
        if ($reader.BaseStream.ReadByte() -ne 10) { return 'HOLD_LOG' }
        $reader.BaseStream.Position=0
        $native=$null
        while ($null -ne ($line=$reader.ReadLine())) {
            if (!$line.Contains('DaytonaVR board ADC:')) { continue }
            if ($null -ne $native) { return 'HOLD_DUPLICATE' }
            $native=[regex]::Match($line,'\ADaytonaVR board ADC: status=(BOTH_SIDES|PARTIAL|FIXED|STALE_SWEEP|STALE|NO_MATCH|UNBOUND|BINDING_REJECTED) axis=([0-7]) generation=(0|[1-9][0-9]{0,9}) confirmed=(0|[1-9][0-9]{0,9}) min=([0-9]{1,3}) max=([0-9]{1,3}) center=(0|[1-9][0-9]{0,9}) min_norm=(-?[0-9]{1,5}) max_norm=(-?[0-9]{1,5}); serial input only; output=OFF\z')
            if (!$native.Success) { return 'HOLD_MALFORMED' }
        }
        if ($null -eq $native) { return 'HOLD_UNOBSERVED' }
        $g=$native.Groups
        if ([int]$g[2].Value -ne $Axis) { return 'HOLD_AXIS' }
        if ($g[1].Value -cne 'BOTH_SIDES') { return 'HOLD_'+$g[1].Value }
        $n=[long]$g[4].Value; $lo=[int]$g[5].Value; $hi=[int]$g[6].Value; $center=[long]$g[7].Value
        $left=[int]$g[8].Value; $right=[int]$g[9].Value
        if ([long]$g[3].Value -gt 4294967295 -or $n -lt 3 -or $lo -lt 32 -or $lo -gt 120 -or
            $hi -lt 136 -or $hi -gt 224 -or $center -lt 1 -or $center -gt ($n-2) -or
            $left -eq $right -or [Math]::Abs($left) -gt 65536 -or [Math]::Abs($right) -gt 65536) { return 'HOLD_RANGE' }
        $row=[regex]::Match($serial[0].ToString(),'\Aboard_selected_adc\t(0|[1-9][0-9]{0,9})\t([1-9][0-9]{0,5})\t([1-9][0-9]{0,2})\t([1-9][0-9]{0,2})\t([1-9][0-9]{0,5})\tBOTH_SIDES\z')
        if (!$row.Success) { return 'HOLD_SERIAL' }
        $r=$row.Groups
        if ($g[3].Value -cne $r[1].Value) { return 'HOLD_GENERATION' }
        # Each corroborated scan consumes 8 D0 reads, R26, R27 and
        # W80/W42/W43/W46, irrespective of the optional W23/P pair.
        $count=[int]$r[2].Value
        if ($count -lt 3 -or $reads -lt 10*$count -or $writes -lt 4*$count -or
            [int]$r[3].Value -lt 32 -or [int]$r[3].Value -gt 120 -or
            [int]$r[4].Value -lt 136 -or [int]$r[4].Value -gt 224 -or
            [int]$r[5].Value -gt ($count-2)) { return 'HOLD_SERIAL_RANGE' }
        return 'SERIAL_OBSERVED_ONLY'
    } catch { return 'HOLD_LOG' }
    finally { if ($null -ne $reader) { $reader.Dispose() } }
}
# Extract actual selected-cabinet admission transitions, not raw probe
# replay, motor state, or a terminal record. Only complete log evidence is
# classified; a bounded native journal can explicitly reach its row limit.
function Get-DaytonaWheelAdmission([string]$Log,[string]$LogStatus) {
    $scope='scope=committed_cabinet_reads_only_not_probe_or_physical_ffb'
    if ($LogStatus -cne 'complete') { return @('status=LOG_INCOMPLETE',$scope) }
    $item=Get-Item -LiteralPath $Log -ErrorAction Stop
    if ($item.PSIsContainer -or $item.Length -gt 67108864) { throw 'Wheel admission log exceeds report scope.' }
    $rows=[Collections.Generic.List[string]]::new()
    $limit=$false
    $priorGeneration=[uint64]0
    $priorStatus=''
    $priorMask=-1
    $reader=[IO.StreamReader]::new($item.FullName)
    try {
        while ($null -ne ($line=$reader.ReadLine())) {
            if ($line.StartsWith('DaytonaVR wheel admission:',[StringComparison]::Ordinal)) {
                $m=[regex]::Match($line,'\ADaytonaVR wheel admission: seq=([1-9][0-9]{0,2}) generation=(0|[1-9][0-9]{0,19}) status=(WAITING|LIVE|INVALID_PROFILE|DEVICE_LOST|PAUSED|PROVIDER_CLOSED|RESET|FINISHED|SAMPLE_EXPIRED|GEAR_EXPIRED|POLL_REJECTED|CAPABILITY_CHANGED|MAPPING_REJECTED|REARM_REQUIRED|JOURNAL_OVERFLOW) rearm_mask=(0|[1-9][0-9]?)\z')
                if (!$m.Success -or $limit -or $rows.Count -ge 256) { throw 'Malformed or excessive wheel admission observation.' }
                $seq=[int]$m.Groups[1].Value
                $generation=[uint64]0
                if (![uint64]::TryParse($m.Groups[2].Value,[ref]$generation)) { throw 'Wheel admission generation overflow.' }
                $status=$m.Groups[3].Value
                $mask=[int]$m.Groups[4].Value
                if ($seq -ne $rows.Count+1 -or $generation -lt $priorGeneration -or $mask -gt 31 -or
                    (($status -ceq 'REARM_REQUIRED') -ne ($mask -ne 0)) -or
                    ($rows.Count -gt 0 -and $generation -eq $priorGeneration -and $status -ceq $priorStatus -and $mask -eq $priorMask)) {
                    throw 'Invalid wheel admission chronology or mask.'
                }
                $rows.Add("$seq`t$generation`t$status`t$mask")
                $priorGeneration=$generation;$priorStatus=$status;$priorMask=$mask
            } elseif ($line.StartsWith('DaytonaVR wheel admission limit:',[StringComparison]::Ordinal)) {
                if ($line -cne 'DaytonaVR wheel admission limit: 256' -or $limit -or $rows.Count -ne 256) {
                    throw 'Invalid wheel admission limit.'
                }
                $limit=$true
            }
        }
    } finally { $reader.Dispose() }
    if ($rows.Count -eq 256 -and !$limit) { throw 'Missing wheel admission limit marker.' }
    $result=if ($limit) {'ROW_LIMIT'} elseif ($rows.Count) {'OBSERVED'} else {'UNOBSERVED'}
    @("status=$result",$scope,'mask_bits=paddles:1,steering:2,gas:4,brake:8,shifter:16',"seq`tgeneration`tstatus`trearm_mask")+@($rows.ToArray())
}
# Extract only complete read-only observations of the exact requested
# wheel from this launch's verbose log. No driver/motor inference.
# A selected profile requires its exact native steering slot, including
# explicit missing/failed declarations; probe-only and legacy logs do not.
function Get-DaytonaFfbObservation([string]$Log,[string]$ExpectedId,[int]$ExpectedSteeringAxis=-1) {
    if ($ExpectedSteeringAxis -lt -1 -or $ExpectedSteeringAxis -gt 7) { throw 'Invalid expected steering slot.' }
    $item=Get-Item -LiteralPath $Log -ErrorAction Stop
    if ($item.PSIsContainer -or $item.Length -gt 67108864) { throw 'FFB observation log exceeds report scope.' }
    $idBytes=[Text.UTF8Encoding]::new($false,$true).GetBytes($ExpectedId)
    if ($idBytes.Length -eq 0 -or $idBytes.Length -gt 1024 -or $ExpectedId -match '[\x00-\x1f\x7f]') { throw 'Invalid expected FFB identity.' }
    $expectedHex=[BitConverter]::ToString($idBytes).Replace('-','').ToLowerInvariant()
    $rows=[Collections.Generic.List[string]]::new()
    $block=[Collections.Generic.List[string]]::new()
    $active=$false
    $complete=0
    $axes=@{}
    $effects=@{}
    $advertised=$false
    $selectedAxis=$null
    $selectedActuator=$null
    $reader=[IO.StreamReader]::new($item.FullName)
    try {
      while ($null -ne ($line=$reader.ReadLine())) {
        $header=[regex]::Match($line,'^DaytonaVR FFB capability: id_utf8_hex=((?:[0-9a-f]{2}){1,1024}) advertised=([01]) caps=0x(?<caps>[0-9A-Fa-f]{8}) sample_us=(?<sample>[0-9]{1,10}) resolution_us=(?<resolution>[0-9]{1,10}) driver=(?<driver>[0-9]{1,10})$')
        if ($header.Success) {
            $block.Clear()
            $axes.Clear()
            $effects.Clear()
            $selectedAxis=$null
            $selectedActuator=$null
            $advertised=$header.Groups[2].Value -eq '1'
            $active=[string]::Equals($header.Groups[1].Value,$expectedHex,[StringComparison]::Ordinal)
            if ($active) {
                # Match unsigned DWORD fields emitted by the native provider.
                $caps=[Convert]::ToUInt32($header.Groups['caps'].Value,16)
                if ($advertised -ne (($caps -band 0x100) -ne 0) -or
                    [uint64]$header.Groups['sample'].Value -gt [uint32]::MaxValue -or
                    [uint64]$header.Groups['resolution'].Value -gt [uint32]::MaxValue -or
                    [uint64]$header.Groups['driver'].Value -gt [uint32]::MaxValue) { $active=$false; continue }
                $block.Add($line)
            }
            continue
        }
        if (!$active) { continue }
        if ($line -ceq 'DaytonaVR FFB capability end: read-only; motor output disabled; physical FFB UNTESTED') {
            $active=$false
            if (($advertised -and $effects.Count -ne 5) -or (!$advertised -and $effects.Count -ne 0)) { continue }
            # The native selected steering row is an exact immutable profile
            # slot, and must agree with the raw axis declaration in this block.
            if ($ExpectedSteeringAxis -ge 0 -and
                ($null -eq $selectedAxis -or [int]$selectedAxis -ne $ExpectedSteeringAxis)) { continue }
            if ($null -ne $selectedAxis) {
                $expectedActuator='missing'
                if ($axes.ContainsKey($selectedAxis)) { $expectedActuator=$axes[$selectedAxis] }
                if ($selectedActuator -cne $expectedActuator) { continue }
            }
            $block.Add($line)
            $complete+=1
            if ($complete -gt 16) { throw 'Too many FFB capability observations.' }
            foreach ($row in $block) { $rows.Add($row) }
            continue
        }
        $axis=[regex]::Match($line,'^DaytonaVR FFB axis: index=([0-7]) (?:format_offset=(?<offset>[0-9]{1,2}) actuator=([01]) object_type=0x[0-9A-Fa-f]{8} flags=0x(?<flags>[0-9A-Fa-f]{8}) force_resolution_raw=(?<resolution>[0-9]{1,10})|query_failed=0x[0-9A-Fa-f]{8})$')
        $effect=[regex]::Match($line,'^DaytonaVR FFB effect: kind=(constant|spring|damper|friction|sine) (?:advertised=1 type=0x[0-9A-Fa-f]{8} static=0x[0-9A-Fa-f]{8} dynamic=0x[0-9A-Fa-f]{8}|query_failed=0x[0-9A-Fa-f]{8})$')
        $steering=[regex]::Match($line,'^DaytonaVR FFB selected steering: index=([0-7]) actuator_status=(declared|not_declared|query_failed|missing)$')
        if ($axis.Success -or $effect.Success -or $steering.Success) {
            if ($block.Count -ge 15 -or $line.Length -gt 512) { throw 'Invalid FFB capability observation size.' }
            if ($axis.Success) {
                $key=$axis.Groups[1].Value
                if ($axes.ContainsKey($key)) { $active=$false; continue }
                $axes[$key]='query_failed'
                if ($axis.Groups[2].Success) {
                    $flags=[Convert]::ToUInt32($axis.Groups['flags'].Value,16)
                    $actuator=$axis.Groups[2].Value -ceq '1'
                    # Native DIJOYSTATE2 offsets and DIDOI_FFACTUATOR must agree.
                    if ([int]$axis.Groups['offset'].Value -ne (4*[int]$key) -or
                        $actuator -ne (($flags -band 1) -ne 0) -or
                        [uint64]$axis.Groups['resolution'].Value -gt [uint32]::MaxValue) { $active=$false; continue }
                    $axes[$key]=if ($actuator) { 'declared' } else { 'not_declared' }
                }
            } elseif ($steering.Success) {
                if ($null -ne $selectedAxis) { $active=$false; continue }
                $selectedAxis=$steering.Groups[1].Value
                $selectedActuator=$steering.Groups[2].Value
            } else {
                $key=$effect.Groups[1].Value
                if (!$advertised -or $effects.ContainsKey($key)) { $active=$false; continue }
                $effects[$key]=$true
            }
            $block.Add($line)
        } elseif ($line.StartsWith('DaytonaVR FFB ',[StringComparison]::Ordinal)) {
            $active=$false
        }
      }
    } finally { $reader.Dispose() }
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
Push-Location -LiteralPath $PSScriptRoot
try {
    foreach ($name in $managed) { Set-TestEnv $name $null }
    $saveAudit=$RequirePackage -and !$VerifyOnly -and $Mode -eq 'Capture' -and $CaptureDirectory
    $findings=[Collections.Generic.List[string]]::new()
    $missingBoard=$false
    $previousPreference=$ErrorActionPreference
    try {
        # Drain both streams. Windows PowerShell represents diagnostic
        # stderr as error records; the actual native exit decides the audit.
        $ErrorActionPreference='Continue'
        $global:LASTEXITCODE=$null
        & $exe -verifyroms daytona -rompath $roms 2>&1 | ForEach-Object {
            $line=$_.ToString()
            if ($saveAudit) { Add-DaytonaRomFinding $findings $line ([ref]$missingBoard) }
            $line
        }
        $auditExit=Get-DaytonaNativeExit 'ROM audit'
    } finally { $ErrorActionPreference=$previousPreference }
    if ($saveAudit -and $auditExit -ne 0) {
        try {
            $auditPath=Join-Path $PSScriptRoot ('daytona-rom-audit-'+[guid]::NewGuid().ToString('N')+'.txt')
            Write-DaytonaAuditFailure $auditPath $package.Revision $auditExit $findings
            Write-Host "ROM audit report: $auditPath"
        } catch {
            Write-Warning 'Could not save the ROM audit report. Copy the audit message above before closing.'
        }
    }
    if ($auditExit -eq 2) {
        $next="Pass the folder containing your own original daytona ROM set to -RomPath: $roms."
        if ($missingBoard) {
            $next='Missing model1io data. Split set: select the folder with your daytona.zip and model1io.zip. A complete combined set needs no separate archive.'
        }
        throw "Daytona ROM audit: the daytona set is missing, incomplete or incorrect (MAME exit 2). Check the MAME audit output above. $next No game or VR session started."
    }
    if ($auditExit -ne 0) { throw "Daytona ROM audit could not complete (native exit $auditExit). Check that the matching Windows x64 package is intact. No game or VR session started." }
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
            $global:LASTEXITCODE=$null
            & $cameraCheck $CameraProfile
            if ((Get-DaytonaNativeExit 'copied camera validation') -ne 0) { throw 'Copied camera profile failed validation. No game or VR session started.' }
        }
        if ($WheelProfile) {
            $WheelProfile=Copy-CaptureProfile $WheelProfile 'wheel-profile-used.txt'
            $global:LASTEXITCODE=$null
            $bindingReport=@(& $calibrator --describe-selected $WheelProfile)
            if ((Get-DaytonaNativeExit 'copied wheel description') -ne 0) { throw 'Copied selected wheel profile failed validation. No game or VR session started.' }
            $selectedBinding=Convert-DaytonaSelectedBinding $bindingReport
            if (![string]::Equals($selectedBinding.Id,(Get-SelectedCaptureId $WheelProfile),[StringComparison]::Ordinal) -or
                !(Test-CaptureProfile $WheelProfile)) { throw 'Copied selected wheel binding changed. No game or VR session started.' }
        }
        if ($NativeInputProfile) {
            $NativeInputProfile=Copy-CaptureProfile $NativeInputProfile 'native-input-profile-used.txt'
            $global:LASTEXITCODE=$null
            & $calibrator --validate-native $NativeInputProfile
            if ((Get-DaytonaNativeExit 'copied native input validation') -ne 0) { throw 'Copied native input profile failed validation. No game or VR session started.' }
        }
        # Bind response metadata to the same copied profile used by the
        # game. Do not use the later mutable original path or a second parser.
        if ($WheelProfile -or $NativeInputProfile) {
            $responseMode=if ($WheelProfile) { 'selected' } else { 'native' }
            $responseProfile=if ($WheelProfile) { $WheelProfile } else { $NativeInputProfile }
            $responseArg=if ($WheelProfile) { '--describe-response' } else { '--describe-native-response' }
            $global:LASTEXITCODE=$null
            $responseLines=@(& $calibrator $responseArg $responseProfile)
            if ((Get-DaytonaNativeExit 'copied input response description') -ne 0) { throw 'Copied input response description failed. No game or VR session started.' }
            $responseExpected=Convert-DaytonaResponseDescriptor $responseLines $responseMode
            if (!(Test-CaptureProfile $responseProfile)) { throw 'Copied input response profile changed. No game or VR session started.' }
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
        if ($WheelProbeId -or $WheelProfile) {
            # With a selected profile and no explicit override, the native
            # probe reads the exact profile ID without a narrow env roundtrip.
            if ($WheelProbeId) { Set-TestEnv 'DAYTONAVR_WHEEL_PROBE_ID' $WheelProbeId }
            Set-TestEnv 'DAYTONAVR_WHEEL_PROBE' (Join-Path $CaptureDirectory 'wheel.tsv')
        }
        foreach ($profile in @($CameraProfile,$WheelProfile,$NativeInputProfile)) {
            if ($profile -and !(Test-CaptureProfile $profile)) {
                throw 'Capture profile changed after validation. No game or VR session started.'
            }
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
        $captureArgs=@(Get-DaytonaCaptureArguments $CaptureSeconds $CaptureDirectory)
        $verboseLog=New-BoundedCaptureLog (Join-Path $CaptureDirectory 'game-verbose.log') 67108864
        $previousPreference=$ErrorActionPreference
        try {
            Write-CaptureRunMarker (Join-Path $CaptureDirectory 'capture-start.txt') 'start' $Mode $null $CaptureSeconds
            # Native stderr remains diagnostic, and a capped/failed log does
            # not abort the live game. Always drain the same native pipe.
            $ErrorActionPreference='Continue'
            $global:LASTEXITCODE=$null
            & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose @captureArgs 2>&1 |
                ForEach-Object {
                    $line=$_.ToString()
                    Write-BoundedCaptureLine $verboseLog $line
                    $line
                }
            $gameExit=Get-DaytonaNativeExit 'game invocation'
        } finally {
            $ErrorActionPreference=$previousPreference
            Close-BoundedCaptureLog $verboseLog
        }
        if ($verboseLog.Status -cne 'complete') {
            Write-Warning "Verbose log incomplete ($($verboseLog.Status)); FFB log reports skipped. Native game exit is unchanged."
        }
    } else {
        $global:LASTEXITCODE=$null
        & $exe daytona -rompath $roms -joystick -joystickprovider dinput -verbose
        $gameExit=Get-DaytonaNativeExit 'game invocation'
    }
    if ($CaptureDirectory) {
        try {
            Write-CaptureRunMarker (Join-Path $CaptureDirectory 'capture-exit.txt') 'returned' $Mode $gameExit $CaptureSeconds $verboseLog.Status
        } catch { Write-Warning "Capture exit marker unavailable: $_" }
        # Evidence checks never replace the actual game exit code. A missing
        # or invalid optional capture is not evidence of a successful trace.
        $driveTerminal=$null
        try {
            $driveTerminal=Get-DaytonaDriveTerminal (Join-Path $CaptureDirectory 'game-verbose.log') $verboseLog.Status
            if ($null -eq $driveTerminal) { $driveTerminal=[pscustomobject]@{Status='UNKNOWN';Rows='UNKNOWN'} }
            @("status=$($driveTerminal.Status)","native_flushed_rows=$($driveTerminal.Rows)",
                'scope=native_report_only_not_trace_integrity_or_hardware_pass') |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-terminal.txt') -Encoding UTF8 -ErrorAction Stop
            if ($driveTerminal.Status -cne 'EXIT_RECORDED') {
                Write-Warning "Drive timeline status: $($driveTerminal.Status); preserve original capture, no torque evidence inferred."
            }
        } catch { Write-Warning "Drive terminal report unavailable: $_" }
        $driveAgreement='UNKNOWN'
        $validatedDriveReport=@()
        $timeline=Join-Path $CaptureDirectory 'drive-timeline.tsv'
        if (Test-DaytonaPostflightFile $timeline $gameExit 'No drive timeline file; check capture start time and game log.') {
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $global:LASTEXITCODE=$null
                $driveReport=@(& $driveCheck $timeline 2>&1)
                $driveExit=Get-DaytonaNativeExit 'drive report'
                if ($driveExit -eq 0) {
                    $driveReport | ForEach-Object { $_.ToString() } |
                        Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-check.txt') -Encoding UTF8 -ErrorAction Stop
                    $driveReport=@(Select-DaytonaDriveEvidence $driveReport)
                    $driveAgreement=Compare-DaytonaDriveEvidence $driveTerminal $driveReport
                    $validatedDriveReport=$driveReport
                    Write-Host 'Drive trace structural report saved; inspect termination and raw observations. No torque inferred.'
                    Write-Host 'For timelines v4 through v6, camera_parse rows link completed camera.tsv parses to the drive row and epoch from this launch only. Missing markers are not proof of missing geometry.'
                } else {
                    Write-Warning "Drive trace rejected by checker ($driveExit). Preserve original capture for investigation."
                    $driveReport | ForEach-Object { Write-Warning ($_.ToString()) }
                }
            } catch {
                Write-Warning "Drive trace postflight failed: $_"
            } finally { $ErrorActionPreference=$previousPreference }
        }
        try {
            $boardIo=Get-DaytonaExitBoardIo $driveAgreement $validatedDriveReport
            @("status=$driveAgreement",'scope=native_vs_structural_metadata_only_not_hardware_pass',
                "exit_segment_io=$boardIo") |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-agreement.txt') -Encoding UTF8 -ErrorAction Stop
            if ($driveAgreement -ceq 'MISMATCH') { Write-Warning 'Native drive report disagrees with structural trace. Preserve both; do not interpret as complete capture.' }
        } catch { Write-Warning "Drive agreement report unavailable: $_" }
    }
    if ($CaptureDirectory) {
        # Read-only independent evidence checks; neither a missing trace nor a
        # metadata match changes the real game exit or proves hardware success.
        function Write-CaptureReport([string]$Tool,[string[]]$Arguments,[string]$Trace,[string]$Report,[switch]$ReturnLines) {
            if (!(Test-DaytonaPostflightFile $Trace $gameExit "No capture file: $Trace")) { return }
            $previousPreference=$ErrorActionPreference
            try {
                $ErrorActionPreference='Continue'
                $global:LASTEXITCODE=$null
                $lines=@(& $Tool @Arguments 2>&1)
                $code=Get-DaytonaNativeExit 'capture report'
                if ($code -ne 0) { Write-Warning "Capture report rejected ($code): $Trace"; return }
                $lines | ForEach-Object { $_.ToString() } |
                    Set-Content -LiteralPath $Report -Encoding UTF8 -ErrorAction Stop
                if ($ReturnLines) { return $lines }
            } catch { Write-Warning "Capture report failed: $_" }
            finally { $ErrorActionPreference=$previousPreference }
        }
        $cameraTrace=Join-Path $CaptureDirectory 'camera.tsv'
        $cameraTerminal=$null
        $cameraAgreement='UNKNOWN';$exitCamera='UNKNOWN'
        try {
            $cameraTerminal=Get-DaytonaCameraTerminal (Join-Path $CaptureDirectory 'game-verbose.log') $verboseLog.Status
            if ($null -eq $cameraTerminal) { $cameraTerminal=[pscustomobject]@{Status='UNKNOWN';Records='UNKNOWN';LastParse='UNKNOWN'} }
            @("status=$($cameraTerminal.Status)","native_flushed_records=$($cameraTerminal.Records)","native_last_parse=$($cameraTerminal.LastParse)",
                'scope=native_exit_report_only_not_trace_integrity_or_hmd_pass') |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'camera-terminal.txt') -Encoding UTF8 -ErrorAction Stop
        } catch { Write-Warning "Camera terminal report unavailable: $_" }
        $inspect=if ($validatedDriveReport -ccontains "version`t6") { '--inspect-linked' } else { '--inspect' }
        $cameraReport=@(Write-CaptureReport $cameraCheck @($inspect,$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-check.txt') -ReturnLines)
        try {
            $cameraAgreement=Compare-DaytonaCameraEvidence $cameraTerminal $cameraReport
            @("status=$cameraAgreement",'scope=native_vs_structural_metadata_only_not_hmd_pass') |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'camera-agreement.txt') -Encoding UTF8 -ErrorAction Stop
            if ($cameraAgreement -ceq 'MISMATCH') { Write-Warning 'Native camera report disagrees with structural trace; preserve both.' }
        } catch { Write-Warning "Camera agreement report unavailable: $_" }
        $linkStatus='UNKNOWN'
        try {
            $linkStatus=Compare-DaytonaCameraDriveLinks $cameraReport $validatedDriveReport
            $exitCamera=Get-DaytonaExitCamera $linkStatus $validatedDriveReport
            $scope='same_launch_structural_parse_and_timestamp_only_not_hardware_pass'
            if ($inspect -ceq '--inspect-linked' -and $linkStatus -cin @('MATCHED_MARKERS','EPOCH_MISMATCH')) {
                $scope='same_launch_parse_time_and_v6_lifecycle_only_not_hardware_pass'
            }
            @("status=$linkStatus","scope=$scope",
                "exit_segment_camera=$exitCamera") |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'camera-drive-links.txt') -Encoding UTF8 -ErrorAction Stop
            $stateLines=@(Get-DaytonaLinkedDriveState $linkStatus $validatedDriveReport)
            @("status=$linkStatus",'scope=last_observed_callbacks_before_linked_markers_same_lifecycle_not_motor_state_or_hardware_pass',
                'state_fields=parse,marker_row,observed_key_count',
                'value_fields=parse,kind,channel,row,drive_epoch,sec,atto,value,source') + $stateLines |
                Set-Content -LiteralPath (Join-Path $CaptureDirectory 'camera-drive-state.txt') -Encoding UTF8 -ErrorAction Stop
            if ($linkStatus -ceq 'EPOCH_MISMATCH') { Write-Warning 'Camera epochs disagree with drive lifecycle events. Keep both traces; majority runs withheld.' }
            if ($linkStatus -ceq 'MISMATCH') { Write-Warning 'Camera and drive marker timestamps or parse IDs disagree; preserve both.' }
        } catch { Write-Warning "Camera-drive link report unavailable: $_" }
        Write-CaptureReport $cameraCheck @('--candidates',$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-candidates.txt')
        if ($linkStatus -cne 'EPOCH_MISMATCH' -and $cameraReport -ccontains "capture_native_epochs`t1") {
            Write-CaptureReport $cameraCheck @('--majority-runs',$cameraTrace,[string]$CameraSampleParses) $cameraTrace (Join-Path $CaptureDirectory 'camera-majority-runs.txt')
        }
        if ($Mode -eq 'VR') {
            try {
                $projection='HOLD_PROFILE_OR_EXIT'
                $geometry='HOLD_TRACE_OR_PROFILE'
                if (Test-CaptureProfile $CameraProfile) {
                    $matched=@(Write-CaptureReport $cameraCheck @('--match',$CameraProfile,$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-match.txt') -ReturnLines)
                    $depths=@(Write-CaptureReport $cameraCheck @('--depth-envelope',$CameraProfile,$cameraTrace) $cameraTrace (Join-Path $CaptureDirectory 'camera-depth-envelope.txt') -ReturnLines)
                    if ($gameExit -eq 0 -and (Test-CaptureProfile $CameraProfile)) {
                        $projection=Get-DaytonaGameProjection (Join-Path $CaptureDirectory 'game-verbose.log') $verboseLog.Status
                        if ($inspect -ceq '--inspect-linked' -and $cameraAgreement -ceq 'AGREES_SEALED_METADATA' -and
                            $driveAgreement -ceq 'AGREES_TERMINAL_METADATA' -and $null -ne $driveTerminal -and
                            $driveTerminal.Status -ceq 'EXIT_RECORDED' -and $linkStatus -ceq 'MATCHED_MARKERS') {
                            $geometry=Get-DaytonaObservedGeometry $exitCamera $matched $depths
                        }
                    }
                }
                $result=$projection
                if ($projection -ceq 'STEREO_SUBMISSION_ONLY' -and $geometry -cne 'LAST_VIEW_AND_CLIP_ONLY') { $result=$geometry }
                @("status=$result","runtime=$projection","geometry=$geometry",
                    'scope=independent_software_observations_not_same_frame_metric_scale_cockpit_or_physical_HMD') |
                    Set-Content -LiteralPath (Join-Path $CaptureDirectory 'game-projection.txt') -Encoding ASCII -ErrorAction Stop
            } catch { Write-Warning 'Game projection report unavailable.' }
        }
        function Write-FfbCaptureReport([string]$Id,[string]$Name,[int]$ExpectedSteeringAxis=-1) {
            if ($verboseLog.Status -cne 'complete') { return }
            try {
                $ffbRows=@(Get-DaytonaFfbObservation (Join-Path $CaptureDirectory 'game-verbose.log') $Id $ExpectedSteeringAxis)
                if ($ffbRows.Count -gt 0) {
                    $ffbRows | Set-Content -LiteralPath (Join-Path $CaptureDirectory $Name) -Encoding UTF8 -ErrorAction Stop
                } else { Write-Warning "No complete read-only FFB capability observation for $Name." }
            } catch { Write-Warning "FFB capability report failed: $_" }
        }
        if ($responseExpected) {
            try {
                $responseStatus='PROFILE_CHANGED'
                if (Test-CaptureProfile $responseProfile) {
                    $responseStatus=Compare-DaytonaInputResponse (Join-Path $CaptureDirectory 'game-verbose.log') $verboseLog.Status $responseExpected $responseMode
                }
                @("status=$responseStatus","expected=$responseExpected",'scope=loaded_exponents_only_not_live_admission_or_hardware_pass') |
                    Set-Content -LiteralPath (Join-Path $CaptureDirectory 'input-response.txt') -Encoding UTF8 -ErrorAction Stop
                if ($responseStatus -cne 'AGREES_LOADED_EXPONENTS') { Write-Warning "Input response metadata: $responseStatus; preserve log and profile." }
            } catch { Write-Warning "Input response report unavailable: $_" }
        }
        $selectedId=$null
        $probeIsSelected=$null -ne $selectedBinding -and $WheelProbeId -and
            [string]::Equals($selectedBinding.Id,$WheelProbeId,[StringComparison]::Ordinal)
        if ($WheelProfile -and $null -ne $selectedBinding -and (Test-CaptureProfile $WheelProfile)) {
            $selectedId=$selectedBinding.Id
            try {
                Get-DaytonaWheelAdmission (Join-Path $CaptureDirectory 'game-verbose.log') $verboseLog.Status |
                    Set-Content -LiteralPath (Join-Path $CaptureDirectory 'wheel-admission.txt') -Encoding UTF8 -ErrorAction Stop
            } catch { Write-Warning "Wheel admission report unavailable: $_" }
            if (!$probeIsSelected) {
                Write-FfbCaptureReport $selectedId 'ffb-selected-capabilities.txt' $selectedBinding.SteeringAxis
            }
        } elseif ($WheelProfile) {
            Write-Warning 'Selected profile binding not intact; selected-device FFB report skipped.'
        }
        if ($WheelProbeId) {
            if (!$probeIsSelected) {
                Write-FfbCaptureReport $WheelProbeId 'ffb-capabilities.txt'
            } elseif ($selectedId) {
                Write-FfbCaptureReport $WheelProbeId 'ffb-capabilities.txt' $selectedBinding.SteeringAxis
            }
        }
        if ($WheelProbeId -or $WheelProfile) {
            $wheelTrace=Join-Path $CaptureDirectory 'wheel.tsv'
            $terminal=$null
            try {
                $terminal=Get-DaytonaWheelTerminal (Join-Path $CaptureDirectory 'game-verbose.log') $verboseLog.Status
                if ($null -eq $terminal) {
                    $terminal=[pscustomobject]@{Status='UNKNOWN';Rows='UNKNOWN';LiveRows='UNKNOWN'}
                }
                @("status=$($terminal.Status)","native_flushed_rows=$($terminal.Rows)","native_live_rows=$($terminal.LiveRows)",
                    'scope=native_exit_report_only_not_trace_integrity_or_hardware_pass') |
                    Set-Content -LiteralPath (Join-Path $CaptureDirectory 'wheel-terminal.txt') -Encoding UTF8 -ErrorAction Stop
                if ($terminal.Status -cne 'SEALED') {
                    Write-Warning "Wheel probe termination: $($terminal.Status); preserve raw trace as partial or unavailable evidence."
                }
            } catch { Write-Warning "Wheel probe terminal report unavailable: $_" }
            $wheelReport=@(Write-CaptureReport $calibrator @('--inspect',$wheelTrace) $wheelTrace (Join-Path $CaptureDirectory 'wheel-check.txt') -ReturnLines)
            $expectedId=$selectedId
            if ($WheelProbeId) { $expectedId=$WheelProbeId }
            $wheelAgreement='UNKNOWN'
            try {
                $wheelAgreement=Compare-DaytonaWheelEvidence $terminal $wheelReport $expectedId
                @("status=$wheelAgreement",'scope=native_vs_structural_metadata_and_exact_identity_only_not_hardware_pass') |
                    Set-Content -LiteralPath (Join-Path $CaptureDirectory 'wheel-agreement.txt') -Encoding UTF8 -ErrorAction Stop
                if ($wheelAgreement -ceq 'MISMATCH') { Write-Warning 'Native wheel report or requested device disagrees with structural trace. Preserve both; do not use as complete calibration evidence.' }
            } catch { Write-Warning "Wheel agreement report unavailable: $_" }
            if ($WheelProfile) {
                $adcStatus='HOLD_PROFILE_OR_PROBE'
                if ($selectedId -and (!$WheelProbeId -or $probeIsSelected) -and (Test-CaptureProfile $WheelProfile) -and $null -ne $driveTerminal) {
                    $adcStatus=Get-DaytonaBoardAudit (Join-Path $CaptureDirectory 'game-verbose.log') $verboseLog.Status `
                        $selectedBinding.SteeringAxis $validatedDriveReport $driveAgreement $driveTerminal.Status $wheelAgreement $responseStatus $gameExit
                }
                try {
                    @("status=$adcStatus",'scope=selected_serial_input_only_not_physical_direction_force_or_HMD','output=OFF') |
                        Set-Content -LiteralPath (Join-Path $CaptureDirectory 'wheel-board-adc.txt') -Encoding ASCII -ErrorAction Stop
                } catch { Write-Warning 'Selected board input report unavailable.' }
            }
            if ($selectedId -and (!$WheelProbeId -or [string]::Equals($selectedId,$WheelProbeId,[StringComparison]::Ordinal)) -and (Test-CaptureProfile $WheelProfile)) {
                Write-CaptureReport $calibrator @('--preview',$wheelTrace,$WheelProfile) $wheelTrace (Join-Path $CaptureDirectory 'wheel-mapped.txt')
                # The separate rearm report is only for sealed, identity-bound
                # raw evidence. It evaluates independent first polls, not a
                # reconstructed game timeline or hardware acceptance.
                if ($wheelAgreement -ceq 'AGREES_SEALED_METADATA' -and (Test-CaptureProfile $WheelProfile)) {
                    Write-CaptureReport $calibrator @('--check-rearm',$wheelTrace,$WheelProfile) $wheelTrace (Join-Path $CaptureDirectory 'wheel-rearm.txt')
                }
            } elseif ($WheelProfile) {
                Write-Warning 'Selected profile and probe identity not confirmed equal; mapped preview skipped.'
            }
        }
    }
    if ($gameExit -ne 0) { throw "Daytona exited with code $gameExit." }
} finally {
    foreach ($name in $managed) { Set-TestEnv $name $saved[$name] }
    Pop-Location
}
