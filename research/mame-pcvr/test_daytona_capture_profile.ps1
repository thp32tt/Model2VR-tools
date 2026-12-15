# SPDX-License-Identifier: GPL-2.0-or-later
# Test the exact helper functions in the packaged launcher, without a ROM or HMD.
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$tokens=$null
$errors=$null
$ast=[System.Management.Automation.Language.Parser]::ParseFile(
    (Join-Path $PSScriptRoot 'Launch-DaytonaVR.ps1'),[ref]$tokens,[ref]$errors)
if ($errors.Count -ne 0) { throw ($errors | Out-String) }
$launchText=$ast.Extent.Text
foreach ($anchor in @('Push-Location -LiteralPath $PSScriptRoot','& $exe -verifyroms daytona','function Get-DaytonaFfbObservation(')) {
    if ([regex]::Matches($launchText,[regex]::Escape($anchor)).Count -ne 1) { throw "Duplicate or missing production launch boundary: $anchor" }
}
foreach ($name in @('Copy-CaptureProfile','Test-CaptureProfile','Get-SelectedCaptureId','Convert-DaytonaSelectedBinding','Get-DaytonaFfbObservation','Get-DaytonaObservedGeometry','Get-DaytonaGameProjection','Get-DaytonaBoardAudit','Get-DaytonaWheelAdmission','Convert-DaytonaResponseDescriptor','Compare-DaytonaInputResponse','Write-CaptureRunMarker','Convert-DaytonaWheelIdHex','New-BoundedCaptureLog','Write-BoundedCaptureLine','Close-BoundedCaptureLog','Get-DaytonaCaptureArguments','Get-DaytonaNativeExit','Test-DaytonaPostflightFile','Get-DaytonaWheelTerminal','Get-DaytonaDriveTerminal','Select-DaytonaDriveEvidence','Compare-DaytonaDriveEvidence','Compare-DaytonaWheelEvidence','Get-DaytonaCameraTerminal','Compare-DaytonaCameraEvidence','Compare-DaytonaCameraDriveLinks','Get-DaytonaLinkedDriveState','Get-DaytonaExitCamera','Get-DaytonaExitBoardIo','Add-DaytonaRomFinding','Write-DaytonaAuditFailure')) {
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
    # Use the DLL's actual telemetry, with software-only values. The HMD
    # need not be connected; no synthetic row may count as physical QA.
    $view="900`tMATCH`t119`t12`t3"
    $depth="900`tMATCH`t-0.02`t1.2e+02`tINTERSECTS_CLIP`t3"
    $key="900`t119`t12"
    $validGeometry='LAST_VIEW_AND_CLIP_ONLY'
    if ((Get-DaytonaObservedGeometry $key @($view) @($depth)) -cne $validGeometry) { throw 'Exact nominal geometry not recognized' }
    foreach ($badDepth in @($depth.Replace('INTERSECTS_CLIP','BEFORE_NEAR'),$depth.Replace('INTERSECTS_CLIP','BEYOND_FAR'),
            $depth.Replace('MATCH','ABSENT'),$depth.Replace('-0.02','NaN'),$depth.Replace('-0.02','122'),
            $depth.Replace('1.2e+02','1.2e+999'),$depth.Replace('1.2e+02','-0.01'),$depth.Replace("900`t","901`t"),$depth.Replace("`t3","`t2"))) {
        if ((Get-DaytonaObservedGeometry $key @($view) @($badDepth)) -ceq $validGeometry) { throw "Unproven geometry promoted: $badDepth" }
    }
    foreach ($badView in @($view.Replace('119','118'),$view.Replace('MATCH','MIXED_OR_FOCUS_MISMATCH'),$view.Replace("`t12`t","`t13`t"))) {
        if ((Get-DaytonaObservedGeometry $key @($badView) @($depth)) -ceq $validGeometry) { throw "Wrong camera view promoted: $badView" }
    }
    if ((Get-DaytonaObservedGeometry $key @($view,$view) @($depth)) -ceq $validGeometry -or
        (Get-DaytonaObservedGeometry $key @($view) @($depth,$depth)) -ceq $validGeometry -or
        (Get-DaytonaObservedGeometry 'NONE' @($view) @($depth)) -ceq $validGeometry) { throw 'Ambiguous view evidence promoted' }
    Write-Host 'Final linked camera profile, epoch and clip envelope: 1 synthetic + 14 refusals PASS'
    $xrLog=Join-Path $CaptureDirectory 'xr-test.log'
    $xrLines=@('DaytonaVR: XR startup requested; waiting for renderer',
        'DaytonaVR: OpenXR system=fixture; max layers=16; max swapchain=4096x4096',
        'DaytonaVR: D3D11 eye targets=128x128 / 128x128; DXGI format=28; session created, projection not yet verified',
        'DaytonaVR: XR session state IDLE -> READY; software evidence only',
        'DaytonaVR: renderer ready; live scene producer subscribed (physical XR unverified)',
        'DaytonaVR: SCENE: BOTH EYES READY; software evidence only',
        'DaytonaVR: XR first stereo projection submitted; projection_frames=1 menu_only_frames=0 empty_frames=8; physical display UNTESTED by software counters',
        'DaytonaVR: XR stopped; projection_frames=72 menu_only_frames=2 empty_frames=9; physical display UNTESTED by software counters')
    function Check-Projection([string[]]$lines,[string]$state='complete') {
        [IO.File]::WriteAllLines($xrLog,$lines,[Text.UTF8Encoding]::new($false))
        Get-DaytonaGameProjection $xrLog $state
    }
    $observed='STEREO_SUBMISSION_ONLY'
    if ((Check-Projection $xrLines) -cne $observed) { throw 'Valid XR stage sequence lost' }
    for ($i=0;$i -lt $xrLines.Count;++$i) {
        $badXr=$xrLines.Clone();$badXr[$i]='DaytonaVR: menu-only XR startup requested; F11, no game projection'
        if ((Check-Projection $badXr) -ceq $observed) { throw "Menu-only path admitted at $i" }
        $badXr[$i]='arbitrary other log'
        if ((Check-Projection $badXr) -ceq $observed) { throw "Missing XR stage admitted at $i" }
    }
    foreach ($last in @($xrLines[7].Replace('=72','=0'),$xrLines[7].Replace('=9;','=7;'),$xrLines[7].Replace('stopped','frame error'))) {
        if ((Check-Projection ($xrLines[0..6]+$last)) -ceq $observed) { throw 'Bad XR summary promoted' }
    }
    if ((Check-Projection ($xrLines+$xrLines[6])) -ceq $observed -or
        (Check-Projection $xrLines 'truncated') -ceq $observed -or
        (Check-Projection $xrLines[0,1,2,3,4,6,5,7]) -ceq $observed) { throw 'Duplicate, partial or out-of-order XR evidence' }
    Write-Host 'Game projection stage chain: 1 valid synthetic transcript + 22 refusals PASS'
    $adcLog=Join-Path $CaptureDirectory 'adc-test.log'
    $good='DaytonaVR board ADC: status=BOTH_SIDES axis=2 generation=5 confirmed=193 min=32 max=224 center=5 min_norm=60000 max_norm=-60000; serial input only; output=OFF'
    $adcRow="board_selected_adc`t5`t3`t32`t224`t1`tBOTH_SIDES"
    $confirmed='SERIAL_OBSERVED_ONLY'
    function Check-Board([string]$line,[object[]]$drive=@($adcRow),[string]$logState='complete') {
        [IO.File]::WriteAllText($adcLog,$line+"`n",[Text.UTF8Encoding]::new($false))
        $drive=@("version`t6","rows`t100","capture_exit_board_io`t30`t15")+$drive
        Get-DaytonaBoardAudit $adcLog $logState 2 $drive 'AGREES_TERMINAL_METADATA' 'EXIT_RECORDED' 'AGREES_SEALED_METADATA' 'AGREES_LOADED_EXPONENTS' 0
    }
    if ((Check-Board $good) -cne $confirmed) { throw 'Complete selected board evidence lost' }
    foreach ($line in @($good.Replace('axis=2','axis=0'),$good.Replace('generation=5','generation=4'),
            $good.Replace('center=5','center=192'),$good.Replace('min=32','min=31'),
            $good.Replace('max_norm=-60000','max_norm=60000'),$good.Replace('60000','66000'),
            $good.Replace('BOTH_SIDES','STALE'),$good.Replace('BOTH_SIDES','STALE_SWEEP'),
            $good.Replace('BOTH_SIDES','FIXED'),$good.Replace('BOTH_SIDES','BINDING_REJECTED'),
            ($good+"`n"+$good),($good+'x'),('two '+$good),'')) {
        if ((Check-Board $line) -ceq $confirmed) { throw "Bad native ADC report: $line" }
    }
    foreach ($bad in @($adcRow.Replace("`t5`t","`t6`t"),$adcRow.Replace('BOTH_SIDES','ALL_FF'),
            $adcRow.Replace("`t3`t","`t4`t"),$adcRow.Replace("`t32`t","`t128`t"),'bad')) {
        if ((Check-Board $good @($bad)) -ceq $confirmed) { throw "Bad structural ADC report: $bad" }
    }
    if ((Check-Board $good @($adcRow,$adcRow)) -ceq $confirmed -or
        (Check-Board $good @($adcRow) 'truncated') -ceq $confirmed) { throw 'Partial ADC evidence promoted' }
    $filter=@($adcLog,'complete',2,@("version`t6","rows`t100","capture_exit_board_io`t30`t15",$adcRow),
        'AGREES_TERMINAL_METADATA','EXIT_RECORDED','AGREES_SEALED_METADATA','AGREES_LOADED_EXPONENTS',0)
    foreach ($index in 4..8) {
        $argsCopy=$filter.Clone();$argsCopy[$index]=1
        if ((Get-DaytonaBoardAudit @argsCopy) -ceq $confirmed) { throw 'Mismatched terminal evidence promoted' }
    }
    [IO.File]::WriteAllText($adcLog,$good,[Text.UTF8Encoding]::new($false))
    if ((Get-DaytonaBoardAudit @filter) -ceq $confirmed) { throw 'Partial final log line admitted' }
    [IO.File]::WriteAllBytes($adcLog,[byte[]]@(255,10))
    if ((Get-DaytonaBoardAudit @filter) -ceq $confirmed) { throw 'Invalid UTF8 admitted' }
    Write-Host 'Selected ADC contract: exact profile slot, generation, serial and 28 refusals PASS'
    if ((Convert-DaytonaWheelIdHex '4578616374204944') -cne 'Exact ID' -or
        (Convert-DaytonaWheelIdHex '2020EAB0802020') -cne ('  '+[char]0xAC00+'  ') -or
        (Convert-DaytonaWheelIdHex '65cc81') -cne ('e'+[char]0x0301)) { throw 'Candidate hex identity changed' }
    foreach ($badHex in @('','1','gg','00','7f','ff','c080','eda080',('61'*1025))) {
        $rejected=$false
        try { $null=Convert-DaytonaWheelIdHex $badHex } catch { $rejected=$true }
        if (!$rejected) { throw 'Invalid candidate hex admitted' }
    }
    if ((Convert-DaytonaWheelIdHex ('61'*1024)).Length -ne 1024) { throw 'Valid candidate identity limit rejected' }
    # Only bounded, recognized audit facts survive an early launch failure.
    $auditPath=Join-Path $root 'audit [test] & !.txt'
    $known=([string]'d')*40
    $rows=[Collections.Generic.List[string]]::new()
    foreach ($raw in @('daytona : epr-14869.25 (65536 bytes) - NOT FOUND (model1io)',
            'daytona : c:\PRIVATE\stuff (1 bytes) - NOT FOUND (user)',
            'daytona : x.rom (1 bytes) - NOT FOUND (user) PRIVATE',
            'daytona : cart.rom (45 bytes) - INCORRECT CHECKSUM',
            'daytona     : epr-14869b.25 (65536 bytes) - INCORRECT CHECKSUM:',
            'EXPECTED: PRIVATE','   FOUND: PRIVATE',
            'daytona     : epr-14869c.25 (65536 bytes) - INCORRECT LENGTH: 65535 bytes',
            'daytona : bad.rom (1 bytes) - INCORRECT LENGTH: 2 bytes PRIVATE',
            'daytona : bad.rom (1 bytes) - INCORRECT LENGTH: -1 bytes',
            'daytona : bad.rom (1 bytes) - INCORRECT CHECKSUM: PRIVATE',
            'daytona : bad.rom (1 bytes) - INCORRECT CHECKSUM: (user)',
            'daytona : a/PRIVATE (1 bytes) - INCORRECT CHECKSUM:',
            'daytona : .. (111 bytes) - NOT FOUND',
            ('daytona : '+('PRIVATE'*200)+' (9 bytes) - NOT FOUND'))) {
        Add-DaytonaRomFinding $rows $raw
    }
    # Repeated diagnostics must not crowd the other entries out of the report.
    1..40 | ForEach-Object { Add-DaytonaRomFinding $rows 'daytona : cart.rom (45 bytes) - INCORRECT CHECKSUM:' }
    foreach ($name in @('epr-14869.25','epr-14869b.25','epr-14869c.25')) {
        Add-DaytonaRomFinding $rows "daytona     : $name (65536 bytes) - NOT FOUND (model1io)"
    }
    Write-DaytonaAuditFailure $auditPath $known 2 $rows
    $first=[IO.File]::ReadAllText($auditPath)
    $expectedFindings="finding=epr-14869.25`tNOT FOUND`tmodel1io`nfinding=cart.rom`tINCORRECT CHECKSUM`n"+
        "finding=epr-14869b.25`tINCORRECT CHECKSUM`nfinding=epr-14869c.25`tINCORRECT LENGTH`n"+
        "finding=epr-14869b.25`tNOT FOUND`tmodel1io`nfinding=epr-14869c.25`tNOT FOUND`tmodel1io`n"
    if ($rows.Count -ne 6 -or !$first.EndsWith("truncated=0`n"+$expectedFindings) -or
        $first.Contains('PRIVATE') -or !$first.Contains('native_exit=2')) { throw 'Audit findings lost or over-collected' }
    $rejected=$false
    try { Write-DaytonaAuditFailure $auditPath $known 7 $rows } catch { $rejected=$true }
    if (!$rejected -or [IO.File]::ReadAllText($auditPath) -cne $first) { throw 'Existing ROM failure report modified' }
    1..100 | ForEach-Object { Add-DaytonaRomFinding $rows "daytona : epr-$_.25 (65536 bytes) - NOT FOUND (model1io)" }
    $large=Join-Path $root 'bounded-audit.txt'
    Write-DaytonaAuditFailure $large $known 2 $rows
    $contents=[IO.File]::ReadAllText($large)
    if ($rows.Count -ne 33 -or !$contents.Contains('truncated=1') -or $contents.Length -ge 8192 -or
        [regex]::Matches($contents,'finding=').Count -ne 32) { throw 'ROM failure report limit failed' }
    # Only the pinned I/O-board omissions merit a split/combined-set hint.
    $sample='daytona     : epr-14869.25 (65536 bytes) - NOT FOUND (model1io)'
    foreach ($name in @('epr-14869.25','epr-14869b.25','epr-14869c.25')) {
        $hint=$false
        $items=[Collections.Generic.List[string]]::new()
        Add-DaytonaRomFinding $items ($sample.Replace('epr-14869.25',$name)) ([ref]$hint)
        if (!$hint -or $items.Count -ne 1) { throw 'Missing model1io diagnostic omitted' }
    }
    foreach ($wrong in @($sample.Replace('model1io','model1io2'),$sample.Replace('.25','.26'),
            $sample.Replace('65536','65535'),$sample.Replace('NOT FOUND','INCORRECT LENGTH'),
            $sample.Replace('NOT FOUND','INCORRECT CHECKSUM'),$sample.Replace('daytona','daytona93'),
            $sample.Replace(' (model1io)',''),($sample+' extra'))) {
        $hint=$false
        $items=[Collections.Generic.List[string]]::new()
        Add-DaytonaRomFinding $items $wrong ([ref]$hint)
        if ($hint) { throw 'Unrelated ROM audit prompted for a device archive' }
    }
    # Actual Windows native exit propagation plus missing-result fail closed.
    $global:LASTEXITCODE=$null
    $rejected=$false
    try { $null=Get-DaytonaNativeExit 'fixture' } catch { $rejected=$true }
    if (!$rejected) { throw 'Missing native exit was admitted' }
    if ($env:OS -eq 'Windows_NT') {
        & $env:ComSpec /d /c 'exit 7'
        if ((Get-DaytonaNativeExit 'fixture') -ne 7) { throw 'Native failure exit lost' }
        $global:LASTEXITCODE=$null
        & $env:ComSpec /d /c 'exit 0'
        if ((Get-DaytonaNativeExit 'fixture') -ne 0) { throw 'Native success exit lost' }
        $global:LASTEXITCODE=$null
        $rejected=$false
        try { $null=Get-DaytonaNativeExit 'fixture' } catch { $rejected=$true }
        if (!$rejected) { throw 'Earlier native success leaked' }
    }
    $timed=@(Get-DaytonaCaptureArguments 90 $CaptureDirectory)
    if ($timed.Count -ne 4 -or $timed[0] -cne '-seconds_to_run' -or $timed[1] -cne '90' -or
        $timed[2] -cne '-snapshot_directory' -or $timed[3] -cne (Join-Path $CaptureDirectory 'snap') -or
        @(Get-DaytonaCaptureArguments 0 $CaptureDirectory).Count -ne 0) { throw 'Wrong native capture arguments' }
    $boundedPath=Join-Path $root 'bounded.log'
    $bounded=New-BoundedCaptureLog $boundedPath 7
    try {
        Write-BoundedCaptureLine $bounded ('A'+[char]0xAC00)
        Write-BoundedCaptureLine $bounded 'B'
        if ($bounded.Status -cne 'complete' -or $bounded.Bytes -ne 7) { throw 'UTF-8 exact byte cap failed' }
        Write-BoundedCaptureLine $bounded 'C'
        Write-BoundedCaptureLine $bounded 'D'
        if ($bounded.Status -cne 'truncated' -or $bounded.Bytes -ne 7) { throw 'Cap did not latch' }
    } finally { Close-BoundedCaptureLog $bounded }
    if ([IO.File]::ReadAllText($boundedPath) -cne ('A'+[char]0xAC00+"`nB`n") -or
        (Get-Item -LiteralPath $boundedPath).Length -ne 7) { throw 'Bounded log changed byte prefix' }
    $rejected=$false
    try { $null=New-BoundedCaptureLog $boundedPath 7 } catch { $rejected=$true }
    if (!$rejected) { throw 'Existing bounded log overwritten' }
    $partial=New-BoundedCaptureLog (Join-Path $root 'partial.log') 4
    try {
        Write-BoundedCaptureLine $partial ('A'+[char]0xAC00)
        Write-BoundedCaptureLine $partial 'B'
        if ($partial.Status -cne 'truncated' -or $partial.Bytes -ne 0) { throw 'Partial UTF-8 row admitted' }
    } finally { Close-BoundedCaptureLog $partial }
    $failed=New-BoundedCaptureLog (Join-Path $root 'failed.log') 16
    $failed.Stream.Dispose()
    Write-BoundedCaptureLine $failed 'A'
    if ($failed.Status -cne 'write_error' -or $failed.Bytes -ne 0) { throw 'Log write failure not latched' }
    Close-BoundedCaptureLog $failed
    $startMarker=Join-Path $CaptureDirectory 'capture-start.txt'
    $exitMarker=Join-Path $CaptureDirectory 'capture-exit.txt'
    Write-CaptureRunMarker $startMarker 'start' 'Capture' $null
    $startText=[IO.File]::ReadAllText($startMarker)
    if ($startText -notmatch '(?m)^phase=start$' -or $startText -notmatch '(?m)^game_exit_code=UNKNOWN$' -or
        (Test-Path -LiteralPath $exitMarker)) { throw 'Start marker falsely asserts completion' }
    Write-CaptureRunMarker $exitMarker 'returned' 'Capture' 7 90 'truncated'
    $exitText=[IO.File]::ReadAllText($exitMarker)
    if ($exitText -notmatch '(?m)^phase=returned$' -or $exitText -notmatch '(?m)^game_exit_code=7$' -or
        $exitText -notmatch '(?m)^requested_emulated_seconds=90$' -or $exitText -notmatch '(?m)^verbose_log_status=truncated$' -or
        $exitText -notmatch '(?m)^scope=process_invocation_only_not_rom_or_hardware_pass$') { throw 'Exit marker lost native exit evidence' }
    $rejected=$false
    try { Write-CaptureRunMarker $exitMarker 'returned' 'Capture' 0 } catch { $rejected=$true }
    if (!$rejected -or [IO.File]::ReadAllText($exitMarker) -cne $exitText) { throw 'Exit marker overwritten' }
    $rejected=$false
    try { Write-CaptureRunMarker (Join-Path $CaptureDirectory 'invalid.txt') 'returned' 'Capture' $null } catch { $rejected=$true }
    if (!$rejected -or (Test-Path -LiteralPath (Join-Path $CaptureDirectory 'invalid.txt'))) { throw 'Unknown native exit reported as returned' }
    # Exercise a failing lookup without changing permissions or requiring a game.
    if (!(Test-DaytonaPostflightFile $exitMarker 7 'missing')) { throw 'Readable file rejected' }
    foreach ($code in 0,7) {
        $result=@(& {
            function Test-Path {
                [CmdletBinding()]param($LiteralPath,$PathType)
                throw [UnauthorizedAccessException]::new('PRIVATE')
            }
            Test-DaytonaPostflightFile $exitMarker $code 'missing'
        } 3>&1)
        if ($result.Count -ne 2 -or $result[1] -ne $false -or
            "$($result[0])" -cnotlike "Game exit $code; capture evidence inaccessible*" -or
            "$($result[0])".Contains('PRIVATE') -or "$($result[0])".Contains($root)) {
            throw 'Postflight lookup error lost the process result or exposed a private path.'
        }
    }
    $admissionLog=Join-Path $root 'admission.log'
    $admissionLines=@(
        'unrelated line',
        'DaytonaVR wheel admission: seq=1 generation=0 status=REARM_REQUIRED rearm_mask=15',
        'DaytonaVR wheel admission: seq=2 generation=0 status=REARM_REQUIRED rearm_mask=8',
        'DaytonaVR wheel admission: seq=3 generation=0 status=LIVE rearm_mask=0',
        'DaytonaVR wheel admission: seq=4 generation=1 status=DEVICE_LOST rearm_mask=0')
    [IO.File]::WriteAllLines($admissionLog,$admissionLines)
    $report=@(Get-DaytonaWheelAdmission $admissionLog 'complete')
    if ($report.Count -ne 8 -or $report[0] -cne 'status=OBSERVED' -or
        $report[4] -cne "1`t0`tREARM_REQUIRED`t15" -or $report[7] -cne "4`t1`tDEVICE_LOST`t0") { throw 'Actual admission report changed' }
    if (@(Get-DaytonaWheelAdmission $admissionLog 'truncated')[0] -cne 'status=LOG_INCOMPLETE') { throw 'Truncated log admitted' }
    foreach ($bad in @(
        'DaytonaVR wheel admission: seq=6 generation=1 status=LIVE rearm_mask=0',
        'DaytonaVR wheel admission: seq=5 generation=0 status=LIVE rearm_mask=0',
        'DaytonaVR wheel admission: seq=5 generation=1 status=LIVE rearm_mask=1',
        'DaytonaVR wheel admission: seq=5 generation=1 status=REARM_REQUIRED rearm_mask=0',
        'DaytonaVR wheel admission: seq=5 generation=1 status=REARM_REQUIRED rearm_mask=32',
        'DaytonaVR wheel admission: seq=5 generation=1 status=DEVICE_LOST rearm_mask=0',
        'DaytonaVR wheel admission limit: 256')) {
        [IO.File]::WriteAllLines($admissionLog,[string[]]($admissionLines+@($bad)))
        $rejected=$false
        try { $null=Get-DaytonaWheelAdmission $admissionLog 'complete' } catch { $rejected=$true }
        if (!$rejected) { throw "Invalid admission row accepted: $bad" }
    }
    $full=@(1..256 | ForEach-Object { "DaytonaVR wheel admission: seq=$_ generation=$_ status=LIVE rearm_mask=0" })
    [IO.File]::WriteAllLines($admissionLog,[string[]]($full+@('DaytonaVR wheel admission limit: 256')))
    if (@(Get-DaytonaWheelAdmission $admissionLog 'complete')[0] -cne 'status=ROW_LIMIT') { throw 'Admission limit lost' }
    [IO.File]::WriteAllLines($admissionLog,[string[]]$full)
    $rejected=$false
    try { $null=Get-DaytonaWheelAdmission $admissionLog 'complete' } catch { $rejected=$true }
    if (!$rejected) { throw 'Missing admission limit accepted' }
    [IO.File]::WriteAllText($admissionLog,'unrelated')
    if (@(Get-DaytonaWheelAdmission $admissionLog 'complete')[0] -cne 'status=UNOBSERVED') { throw 'Absent admission invented' }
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
    $idPath=Join-Path $root 'exact-profile.txt'
    $utf8=[Text.UTF8Encoding]::new($false,$true)
    $identity='  Exact '+[char]0xAC00+' ID  '
    [IO.File]::WriteAllText($idPath,($identity+"`r`nremaining profile"),$utf8)
    if (![string]::Equals((Get-SelectedCaptureId $idPath),$identity,[StringComparison]::Ordinal)) { throw 'Selected profile identity changed' }
    $bomIdentity=([string][char]0xFEFF)+$identity
    [IO.File]::WriteAllText($idPath,($bomIdentity+"`nremaining profile"),$utf8)
    if (![string]::Equals((Get-SelectedCaptureId $idPath),$bomIdentity,[StringComparison]::Ordinal)) { throw 'Native profile identity BOM silently stripped' }
    foreach ($badId in @("bad`tID`n", 'no newline', (('x'*1025)+"`n"), "`n")) {
        [IO.File]::WriteAllText($idPath,$badId,$utf8)
        $rejected=$false
        try { $null=Get-SelectedCaptureId $idPath } catch { $rejected=$true }
        if (!$rejected) { throw 'Invalid selected profile identity admitted' }
    }
    [IO.File]::WriteAllBytes($idPath,[byte[]]@(255,10))
    $rejected=$false
    try { $null=Get-SelectedCaptureId $idPath } catch { $rejected=$true }
    if (!$rejected) { throw 'Invalid UTF-8 profile identity admitted' }
    $log=Join-Path $root 'game-verbose.log'
    $expectedResponse='DaytonaVR loaded input response: selected 2 1 0.5'
    if ((Convert-DaytonaResponseDescriptor @($expectedResponse) 'selected') -cne $expectedResponse) { throw 'Valid response description changed' }
    foreach ($badResponse in @('DaytonaVR loaded input response: native 2 1 0.5',
        'DaytonaVR loaded input response: selected 2.5 1 0.5',
        'DaytonaVR loaded input response: selected 2 1 0.49',
        'DaytonaVR loaded input response: selected NaN 1 0.5',($expectedResponse+' extra'))) {
        $rejected=$false
        try { $null=Convert-DaytonaResponseDescriptor @($badResponse) 'selected' } catch { $rejected=$true }
        if (!$rejected) { throw 'Invalid response description admitted' }
    }
    $rejected=$false
    try { $null=Convert-DaytonaResponseDescriptor @($expectedResponse,$expectedResponse) 'selected' } catch { $rejected=$true }
    if (!$rejected) { throw 'Duplicate preflight response description admitted' }
    foreach ($case in @(
        @{Lines=@('other',$expectedResponse);Status='AGREES_LOADED_EXPONENTS'},
        @{Lines=@('other');Status='UNOBSERVED'},
        @{Lines=@($expectedResponse,$expectedResponse);Status='AMBIGUOUS'},
        @{Lines=@($expectedResponse.Replace('2 1 0.5','1 1 1'));Status='MISMATCH'},
        @{Lines=@($expectedResponse.Replace('selected','native'));Status='MISMATCH'},
        @{Lines=@($expectedResponse+' extra');Status='MISMATCH'}
    )) {
        [IO.File]::WriteAllText($log,(($case.Lines -join "`n")+"`n"),$utf8)
        if ((Compare-DaytonaInputResponse $log 'complete' $expectedResponse 'selected') -cne $case.Status) { throw "Wrong response agreement: $($case.Status)" }
        $exclusive=[IO.File]::Open($log,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
        $exclusive.Dispose()
    }
    [IO.File]::WriteAllText($log,($expectedResponse+"`n"),$utf8)
    if ((Compare-DaytonaInputResponse $log 'truncated' $expectedResponse 'selected') -cne 'LOG_INCOMPLETE') { throw 'Truncated response log admitted' }
    [IO.File]::WriteAllBytes($log,[byte[]]@(255,10))
    if ((Compare-DaytonaInputResponse $log 'complete' $expectedResponse 'selected') -cne 'LOG_INCOMPLETE') { throw 'Malformed UTF-8 response log admitted' }
    $nativeResponse=$expectedResponse.Replace('selected','native')
    [IO.File]::WriteAllText($log,($nativeResponse+"`n"),$utf8)
    if ((Compare-DaytonaInputResponse $log 'complete' $nativeResponse 'native') -cne 'AGREES_LOADED_EXPONENTS') { throw 'Valid native response log rejected' }
    $header='DaytonaVR FFB capability: id_utf8_hex=4578616374204944 advertised=1 caps=0x00000100 sample_us=1000 resolution_us=1000 driver=1'
    $axis='DaytonaVR FFB axis: index=0 format_offset=0 actuator=1 object_type=0x00000001 flags=0x00000001 force_resolution_raw=100'
    $effect='DaytonaVR FFB effect: kind=constant advertised=1 type=0x00000001 static=0x00000000 dynamic=0x00000000'
    $effects=@($effect)+@(foreach ($kind in @('spring','damper','friction','sine')) { "DaytonaVR FFB effect: kind=$kind query_failed=0x80004005" })
    $end='DaytonaVR FFB capability end: read-only; motor output disabled; physical FFB UNTESTED'
    (@($header.Replace('4578616374204944','4f74686572204944'),$axis)+$effects+@($end,$header,$axis)+$effects+@($end,$header,$axis)) |
        Set-Content -LiteralPath $log -Encoding Unicode
    $report=@(Get-DaytonaFfbObservation $log 'Exact ID')
    if ($report.Count -ne 10 -or $report[1] -ne 'complete_observations=1' -or
        $report[2] -cne $header -or $report[3] -cne $axis -or $report[4] -cne $effect -or $report[9] -cne $end) {
        throw 'Wrong identity, incomplete block or raw FFB rows admitted'
    }
    if (@(Get-DaytonaFfbObservation $log 'exact id').Count -ne 0) { throw 'Case-mismatched wheel identity admitted' }
    # The actual immutable selected steering index is optional for old
    # logs/probe-only devices. When present it must agree with THIS block.
    $selected='DaytonaVR FFB selected steering: index=0 actuator_status=declared'
    $binding=Convert-DaytonaSelectedBinding @("DAYTONA_SELECTED1`t4578616374204944`t0")
    if ($binding.Id -cne 'Exact ID' -or $binding.SteeringAxis -ne 0) { throw 'Native selected binding changed' }
    $unicodeBinding=Convert-DaytonaSelectedBinding @("DAYTONA_SELECTED1`t2020eab0802020`t7")
    if ($unicodeBinding.Id -cne ('  '+[char]0xAC00+'  ') -or $unicodeBinding.SteeringAxis -ne 7) { throw 'Unicode native binding changed' }
    foreach ($badBinding in @(
        @("DAYTONA_SELECTED1`t4578616374204944`t8"),
        @("DAYTONA_SELECTED1`tff`t0"),
        @("DAYTONA_SELECTED1`t4578616374204944`t00"),
        @("DAYTONA_SELECTED1`t4578616374204944`t0 extra"),
        @("DAYTONA_SELECTED1`t4578616374204944`t0",'unexpected row')
    )) {
        $rejected=$false
        try { $null=Convert-DaytonaSelectedBinding @($badBinding) } catch { $rejected=$true }
        if (!$rejected) { throw 'Invalid native binding admitted' }
    }
    @($header,$axis,$selected)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
    $mapped=@(Get-DaytonaFfbObservation $log $binding.Id $binding.SteeringAxis)
    if ($mapped.Count -ne 11 -or $mapped[4] -cne $selected) { throw 'Selected steering declaration lost' }
    if (@(Get-DaytonaFfbObservation $log 'Exact ID' 1).Count -ne 0) { throw 'Wrong profile steering slot admitted' }
    @($header,$axis)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID' 0).Count -ne 0 -or
        @(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 10) { throw 'Missing selected slot admitted or probe-only compatibility lost' }
    foreach ($pair in @(
        @{Axis=$axis.Replace('actuator=1','actuator=0').Replace('flags=0x00000001','flags=0x00000000'); Selected=$selected.Replace('status=declared','status=not_declared')},
        @{Axis='DaytonaVR FFB axis: index=0 query_failed=0x80004005'; Selected=$selected.Replace('status=declared','status=query_failed')},
        @{Axis=$axis; Selected=$selected.Replace('index=0 actuator_status=declared','index=7 actuator_status=missing')}
    )) {
        @($header,$pair.Axis,$pair.Selected)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
        if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 11) { throw 'Selected steering evidence state rejected' }
    }
    foreach ($badSelected in @(
        $selected.Replace('status=declared','status=not_declared'),
        $selected.Replace('index=0','index=7'),
        $selected.Replace('index=0','index=8'),
        $selected.Replace('status=declared','status=missing')
    )) {
        @($header,$axis,$badSelected)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
        if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Contradictory selected steering evidence admitted' }
    }
    @($header,$axis,$selected,$selected)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Duplicate selected steering row admitted' }
    # Reject contradictions even if the selected steering row agrees.
    foreach ($badAxis in @(
        $axis.Replace('format_offset=0','format_offset=4'),
        $axis.Replace('flags=0x00000001','flags=0x00000000'),
        $axis.Replace('force_resolution_raw=100','force_resolution_raw=4294967296')
    )) {
        @($header,$badAxis,$selected)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
        if (@(Get-DaytonaFfbObservation $log 'Exact ID' 0).Count -ne 0) { throw 'Contradictory raw axis admitted' }
    }
    foreach ($badCaps in @(
        $header.Replace('caps=0x00000100','caps=0x00000000'),
        $header.Replace('sample_us=1000','sample_us=4294967296'),
        $header.Replace('resolution_us=1000','resolution_us=4294967296'),
        $header.Replace('driver=1','driver=4294967296')
    )) {
        @($badCaps,$axis,$selected)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
        if (@(Get-DaytonaFfbObservation $log 'Exact ID' 0).Count -ne 0) { throw 'Contradictory native capability admitted' }
    }
    $axis7=$axis.Replace('index=0 format_offset=0','index=7 format_offset=28').Replace('force_resolution_raw=100','force_resolution_raw=4294967295')
    @($header,$axis7,$selected.Replace('index=0','index=7'))+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID' 7).Count -ne 11) { throw 'Valid last axis or DWORD boundary rejected' }
    # Canonically equivalent or ignorable Unicode characters are not
    # interchangeable with a native byte-exact device identity.
    $composed='wheel '+[char]0x00E9
    $decomposed='wheel e'+[char]0x0301
    $withSoftHyphen='Exact'+[char]0x00AD+' ID'
    @($header.Replace('4578616374204944','776865656c20c3a9'),$axis)+$effects+@($end) |
        Set-Content -LiteralPath $log -Encoding Unicode
    if (@(Get-DaytonaFfbObservation $log $composed).Count -ne 10 -or
        @(Get-DaytonaFfbObservation $log $decomposed).Count -ne 0) { throw 'Unicode-normalized wheel identity admitted' }
    @($header,$axis)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding Unicode
    if (@(Get-DaytonaFfbObservation $log $withSoftHyphen).Count -ne 0) { throw 'Ignorable Unicode wheel identity admitted' }
    # The ASCII wire identity is exact even when the console cannot
    # represent the original device name. Old raw-ID lines cannot prove it.
    $korean='  '+[char]0xAC00+'  '
    @($header.Replace('4578616374204944','2020eab0802020'),$axis)+$effects+@($end) |
        Set-Content -LiteralPath $log -Encoding Unicode
    if (@(Get-DaytonaFfbObservation $log $korean).Count -ne 10 -or
        @(Get-DaytonaFfbObservation $log $korean.Trim()).Count -ne 0) { throw 'Hex identity whitespace or UTF-8 lost' }
    foreach ($badHeader in @(
        $header.Replace('id_utf8_hex=4578616374204944','id=Exact ID'),
        $header.Replace('4578616374204944','457861637420494'),
        $header.Replace('4578616374204944','457861637420494G'),
        $header.Replace('4578616374204944',('61'*1025))
    )) {
        @($header,$axis,$badHeader)+$effects+@($end) | Set-Content -LiteralPath $log -Encoding UTF8
        if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Invalid or legacy header joined across observation boundary' }
    }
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
    @($header.Replace('advertised=1','advertised=0').Replace('caps=0x00000100','caps=0x00000000'),$axis,$end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 5) { throw 'Non-FFB device observation rejected' }
    @($header,$axis) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Truncated observation admitted' }
    # Terminal marker is a native exit observation, never a hardware PASS.
    $wheelTerminal='DaytonaVR wheel probe terminal: status=SEALED rows=3 live_rows=2; raw input only; physical FFB UNTESTED'
    [IO.File]::WriteAllText($log,("other native log`n"+$wheelTerminal+"`n"),$utf8)
    $terminal=Get-DaytonaWheelTerminal $log 'complete'
    if ($null -eq $terminal -or $terminal.Status -cne 'SEALED' -or $terminal.Rows -ne 3 -or $terminal.LiveRows -ne 2) { throw 'Valid wheel terminal marker rejected' }
    if ($null -ne (Get-DaytonaWheelTerminal $log 'truncated')) { throw 'Truncated log admitted' }
    if ($null -ne (Get-DaytonaWheelTerminal (Join-Path $root 'missing.log') 'complete')) { throw 'Missing log admitted' }
    foreach ($badTerminal in @(
        'unrelated log',
        ($wheelTerminal+"`n"+$wheelTerminal),
        $wheelTerminal.Replace('rows=3','rows=8193'),
        $wheelTerminal.Replace('live_rows=2','live_rows=4'),
        $wheelTerminal.Replace('live_rows=2','live_rows=0'),
        $wheelTerminal.Replace('SEALED','ROW_LIMIT'),
        $wheelTerminal.Replace('SEALED','NO_LIVE_SAMPLES'),
        $wheelTerminal.Replace('SEALED','OPEN_FAILED'),
        $wheelTerminal.Replace('rows=3','rows=03'),
        $wheelTerminal.Replace('SEALED','sealed'),
        ($wheelTerminal+' extra')
    )) {
        [IO.File]::WriteAllText($log,$badTerminal,$utf8)
        if ($null -ne (Get-DaytonaWheelTerminal $log 'complete')) { throw "Malformed wheel terminal admitted: $badTerminal" }
        # Exclusive access immediately after a rejected parse detects a leaked
        # ReadLines enumerator; do not rely on garbage collection or cleanup retries.
        $exclusive=[IO.File]::Open($log,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
        $exclusive.Dispose()
    }
    [IO.File]::WriteAllBytes($log,[byte[]]@(255,10))
    if ($null -ne (Get-DaytonaWheelTerminal $log 'complete')) { throw 'Malformed UTF-8 log admitted' }
    $exclusive=[IO.File]::Open($log,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
    $exclusive.Dispose()
    # FFB parser throws after 16 complete observations; exception must also
    # release the underlying reader and leave the raw evidence intact.
    $tooMany=@(foreach ($n in 1..17) { @($header,$axis)+$effects+@($end) })
    [IO.File]::WriteAllLines($log,[string[]]$tooMany,$utf8)
    $rejected=$false
    try { $null=Get-DaytonaFfbObservation $log 'Exact ID' } catch { $rejected=$true }
    if (!$rejected) { throw 'FFB observation limit not enforced' }
    $exclusive=[IO.File]::Open($log,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
    $exclusive.Dispose()
    foreach ($validTerminal in @(
        $wheelTerminal.Replace('SEALED rows=3 live_rows=2','NO_LIVE_SAMPLES rows=1 live_rows=0'),
        $wheelTerminal.Replace('SEALED rows=3 live_rows=2','ROW_LIMIT rows=8192 live_rows=8192'),
        $wheelTerminal.Replace('SEALED rows=3 live_rows=2','OPEN_FAILED rows=0 live_rows=0'),
        $wheelTerminal.Replace('SEALED','CLOCK_REWIND'),
        $wheelTerminal.Replace('SEALED','WRITE_FAILED')
    )) {
        [IO.File]::WriteAllText($log,$validTerminal,$utf8)
        if ($null -eq (Get-DaytonaWheelTerminal $log 'complete')) { throw "Valid terminal reason rejected: $validTerminal" }
    }
    # The successful inspect output must agree with the same native counts
    # and exact requested Unicode identity, not just a plausible row count.
    $wheelNative=[pscustomobject]@{Status='SEALED';Rows=3;LiveRows=2}
    $wheelSummary=@("capture_rows`t3","capture_live_rows`t2","capture_id_hex`t2020eab0802020")
    if ((Compare-DaytonaWheelEvidence $wheelNative $wheelSummary $korean) -cne 'AGREES_SEALED_METADATA') { throw 'Matching wheel metadata rejected' }
    if ((Compare-DaytonaWheelEvidence $wheelNative $wheelSummary ($korean.Trim())) -cne 'MISMATCH') { throw 'Wheel identity mismatch concealed' }
    if ((Compare-DaytonaWheelEvidence $wheelNative ($wheelSummary+@("capture_rows`t3")) $korean) -cne 'UNKNOWN') { throw 'Duplicate structural wheel row count admitted' }
    if ((Compare-DaytonaWheelEvidence $null $wheelSummary $korean) -cne 'UNKNOWN') { throw 'Missing wheel terminal admitted' }
    if ((Compare-DaytonaWheelEvidence $wheelNative $wheelSummary '') -cne 'UNKNOWN') { throw 'Missing requested identity admitted' }
    if ((Compare-DaytonaWheelEvidence $wheelNative @("capture_rows`t3","capture_live_rows`t4","capture_id_hex`t2020eab0802020") $korean) -cne 'UNKNOWN') { throw 'Impossible live count admitted' }
    if ((Compare-DaytonaWheelEvidence $wheelNative @("capture_rows`t3","capture_live_rows`t1","capture_id_hex`t2020eab0802020") $korean) -cne 'MISMATCH') { throw 'Live count mismatch concealed' }
    if ((Compare-DaytonaWheelEvidence $wheelNative @("capture_rows`t3","capture_live_rows`t2","capture_id_hex`tff") $korean) -cne 'UNKNOWN') { throw 'Malformed identity admitted' }
    $wheelNative.Status='WRITE_FAILED'
    if ((Compare-DaytonaWheelEvidence $wheelNative $wheelSummary $korean) -cne 'AGREES_PARTIAL_PREFIX_ONLY') { throw 'Partial wheel trace mislabeled' }
    $cameraLine='DaytonaVR camera probe terminal: status=SEALED_PREFIX records=3 last_parse=121; metadata only; HMD UNTESTED'
    [IO.File]::WriteAllText($log,$cameraLine,$utf8)
    $cameraNative=Get-DaytonaCameraTerminal $log 'complete'
    if ($null -eq $cameraNative -or $cameraNative.Status -cne 'SEALED_PREFIX' -or $cameraNative.Records -ne 3 -or $cameraNative.LastParse -ne 121) { throw 'Valid camera terminal rejected' }
    if ($null -ne (Get-DaytonaCameraTerminal $log 'truncated')) { throw 'Truncated camera log admitted' }
    foreach ($badCamera in @(
        ($cameraLine+"`n"+$cameraLine),
        $cameraLine.Replace('records=3','records=601'),
        $cameraLine.Replace('last_parse=121','last_parse=2'),
        $cameraLine.Replace('last_parse=121','last_parse=9223372036854775808'),
        $cameraLine.Replace('SEALED_PREFIX','NO_RECORDS'),
        $cameraLine.Replace('SEALED_PREFIX','RECORD_LIMIT'),
        ($cameraLine+' extra')
    )) {
        [IO.File]::WriteAllText($log,$badCamera,$utf8)
        if ($null -ne (Get-DaytonaCameraTerminal $log 'complete')) { throw 'Malformed camera terminal admitted' }
        $exclusive=[IO.File]::Open($log,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
        $exclusive.Dispose()
    }
    $cameraSummary=@("capture_records`t3","capture_last_parse`t121","capture_native_epochs`t1")
    if ((Compare-DaytonaCameraEvidence $cameraNative $cameraSummary) -cne 'AGREES_SEALED_METADATA') { throw 'Matching camera metadata rejected' }
    if ((Compare-DaytonaCameraEvidence $cameraNative ($cameraSummary+@("capture_records`t3"))) -cne 'UNKNOWN') { throw 'Duplicate camera count admitted' }
    if ((Compare-DaytonaCameraEvidence $cameraNative @("capture_records`t3","capture_last_parse`t121","capture_native_epochs`t0")) -cne 'UNKNOWN') { throw 'Legacy camera evidence admitted' }
    if ((Compare-DaytonaCameraEvidence $cameraNative @("capture_records`t3","capture_last_parse`t122","capture_native_epochs`t1")) -cne 'MISMATCH') { throw 'Camera parse mismatch concealed' }
    if ((Compare-DaytonaCameraEvidence $null $cameraSummary) -cne 'UNKNOWN') { throw 'Missing camera terminal admitted' }
    $cameraNative.Status='WRITE_FAILED'
    if ((Compare-DaytonaCameraEvidence $cameraNative $cameraSummary) -cne 'AGREES_PARTIAL_PREFIX_ONLY') { throw 'Partial camera capture mislabeled' }
    [IO.File]::WriteAllBytes($log,[byte[]]@(255,10))
    if ($null -ne (Get-DaytonaCameraTerminal $log 'complete')) { throw 'Malformed camera log admitted' }
    $linkCamera=@("capture_records`t2","capture_native_epochs`t1","capture_parse`t1`t3`t4","capture_parse`t61`t0`t5")
    # Current RecordDaytonaTimeline emits v6 even without a selected
    # wheel. Versions 4 through 6 carry the same parse/time marker fields.
    foreach ($version in @("version`t4","version`t5","version`t6")) {
        $linkDrive=@($version,"capture_camera_markers`t2","capture_camera_marker`t1`t3`t4","capture_camera_marker`t61`t0`t5")
        if ($version -ceq "version`t6") {
            $parseSteps=@("capture_parse_step`t1`t0","capture_parse_step`t61`t2")
            $markSteps=@("capture_marker_step`t1`t0","capture_marker_step`t61`t2")
            if ((Compare-DaytonaCameraDriveLinks $linkCamera $linkDrive) -cne 'UNKNOWN') { throw 'Missing v6 lifecycle evidence admitted' }
            foreach ($change in @('0','1','3','PAUSED')) {
                $bad=$linkDrive+@($markSteps[0],"capture_marker_step`t61`t$change")
                if ((Compare-DaytonaCameraDriveLinks ($linkCamera+$parseSteps) $bad) -cne 'EPOCH_MISMATCH') { throw 'Impossible camera lifecycle admitted' }
            }
            $linkDrive+=$markSteps
            foreach ($badStep in @("capture_parse_step`t1`t2","capture_parse_step`t60`t2","capture_parse_step`t61`t02")) {
                if ((Compare-DaytonaCameraDriveLinks ($linkCamera+@($parseSteps[0],$badStep)) $linkDrive) -cne 'UNKNOWN') { throw 'Malformed camera step admitted' }
            }
            $linkCamera+=$parseSteps
            if ((Compare-DaytonaCameraDriveLinks $linkCamera ($linkDrive+$markSteps[1])) -cne 'UNKNOWN') { throw 'Duplicate step admitted' }
        }
        if ((Compare-DaytonaCameraDriveLinks $linkCamera $linkDrive) -cne 'MATCHED_MARKERS') { throw 'Exact camera links rejected' }
        if ((Compare-DaytonaCameraDriveLinks $linkCamera @($version,"capture_camera_markers`t1","capture_camera_marker`t61`t0`t5")) -cne 'PARTIAL_MARKERS') { throw 'Partial camera links mislabeled' }
        if ((Compare-DaytonaCameraDriveLinks $linkCamera @($version,"capture_camera_markers`t0")) -cne 'NO_MARKERS') { throw 'Missing marker evidence mislabeled' }
        if ((Compare-DaytonaCameraDriveLinks $linkCamera @($version,"capture_camera_markers`t1","capture_camera_marker`t61`t0`t6")) -cne 'MISMATCH') { throw 'Timestamp mismatch hidden' }
        if ((Compare-DaytonaCameraDriveLinks $linkCamera @($version,"capture_camera_markers`t1","capture_camera_marker`t2`t3`t4")) -cne 'MISMATCH') { throw 'Unknown parse hidden' }
        if ((Compare-DaytonaCameraDriveLinks $linkCamera ($linkDrive+@("capture_camera_marker`t61`t0`t5"))) -cne 'UNKNOWN') { throw 'Duplicate marker admitted' }
    }
    foreach ($badVersion in @("version`t3","version`t7","version`t05","VERSION`t5","version`t5 ")) {
        if ((Compare-DaytonaCameraDriveLinks $linkCamera @($badVersion,"capture_camera_markers`t0")) -cne 'UNKNOWN') { throw 'Unsupported drive version admitted' }
    }
    if ((Compare-DaytonaCameraDriveLinks $linkCamera ($linkDrive+@("version`t4"))) -cne 'UNKNOWN') { throw 'Duplicate drive version admitted' }
    if ((Compare-DaytonaCameraDriveLinks $linkCamera @()) -cne 'UNKNOWN') { throw 'Missing structural drive report admitted' }
    $stateReport=$linkDrive+@("capture_camera_state`t1`t10`t1","capture_camera_value`t1`tC`t0`t4`t1`t3`t4`t42`t0","capture_camera_state`t61`t20`t0")
    foreach ($linked in @('MATCHED_MARKERS','PARTIAL_MARKERS')) {
        $derived=@(Get-DaytonaLinkedDriveState $linked $stateReport)
        if ($derived.Count -ne 3 -or $derived[1] -cne $stateReport[$stateReport.Count-2]) { throw 'Linked callback evidence changed' }
    }
    foreach ($unlinked in @('MISMATCH','EPOCH_MISMATCH','NO_MARKERS','UNKNOWN')) {
        if (@(Get-DaytonaLinkedDriveState $unlinked $stateReport).Count -ne 0) { throw 'Unlinked callback evidence exported' }
    }
    # Drive terminal report distinguishes a real early exit from a trace
    # with recorded rows. The native log alone never establishes integrity.
    $driveTerminal='Daytona drive timeline: EXIT_BEFORE_START, rows=0 (raw evidence; no torque)'
    [IO.File]::WriteAllText($log,("other native log`n"+$driveTerminal+"`n"),$utf8)
    $drive=Get-DaytonaDriveTerminal $log 'complete'
    if ($null -eq $drive -or $drive.Status -cne 'EXIT_BEFORE_START' -or $drive.Rows -ne 0) { throw 'Early drive exit not distinguished' }
    if ($null -ne (Get-DaytonaDriveTerminal $log 'truncated')) { throw 'Truncated drive terminal admitted' }
    foreach ($badDrive in @(
        ($driveTerminal+"`n"+$driveTerminal),
        $driveTerminal.Replace('rows=0','rows=1'),
        $driveTerminal.Replace('EXIT_BEFORE_START','EXIT_RECORDED'),
        $driveTerminal.Replace('EXIT_BEFORE_START','LIMIT_REACHED'),
        $driveTerminal.Replace('rows=0','rows=00'),
        $driveTerminal.Replace('EXIT_BEFORE_START, rows=0','EXIT_RECORDED, rows=524289'),
        ($driveTerminal+' extra')
    )) {
        [IO.File]::WriteAllText($log,$badDrive,$utf8)
        if ($null -ne (Get-DaytonaDriveTerminal $log 'complete')) { throw "Malformed drive report admitted: $badDrive" }
        $exclusive=[IO.File]::Open($log,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None)
        $exclusive.Dispose()
    }
    foreach ($goodDrive in @(
        $driveTerminal.Replace('EXIT_BEFORE_START, rows=0','EXIT_RECORDED, rows=3'),
        $driveTerminal.Replace('EXIT_BEFORE_START, rows=0','EXIT_RECORDED, rows=524288'),
        $driveTerminal.Replace('EXIT_BEFORE_START, rows=0','LIMIT_REACHED, rows=524288'),
        $driveTerminal.Replace('EXIT_BEFORE_START','WAITING_FOR_START'),
        $driveTerminal.Replace('EXIT_BEFORE_START','OPEN_FAILED')
    )) {
        [IO.File]::WriteAllText($log,$goodDrive,$utf8)
        if ($null -eq (Get-DaytonaDriveTerminal $log 'complete')) { throw "Valid drive report rejected: $goodDrive" }
    }
    # Agreement requires a unique, strict checker summary and native report.
    $native=[pscustomobject]@{Status='EXIT_RECORDED';Rows=3}
    $summary=@("version`t4","rows`t3","segments`t1","termination`tEXIT_RECORDED")
    # Skip command details in the summary only. Never repair malformed
    # metadata, drop a duplicate, or change marker or callback ordering.
    $detail="command_occurrence_callback`t1`t42"
    $meta=@("rows`t3","segments`t1","termination`tEXIT_RECORDED")
    $extra=@("capture_exit_board_io`t1`t0","capture_exit_camera`t61`t0`t5","COMMAND_other","other`tcommand_detail")
    $keep=$meta+$stateReport+$extra
    $full=(@($detail)*128)+$meta+@($detail)+$stateReport+@($detail)+$extra+@($detail)
    $brief=@(Select-DaytonaDriveEvidence $full)
    if (![string]::Equals(($brief -join "`n"),($keep -join "`n"),[StringComparison]::Ordinal) -or
        (Compare-DaytonaCameraDriveLinks $linkCamera $brief) -cne 'MATCHED_MARKERS') { throw 'Drive summary changed retained evidence' }
    foreach ($duplicate in @("rows`t3","rows`t03","termination`t","termination`tEXIT_RECORDED")) {
        if ((Compare-DaytonaDriveEvidence $native @(Select-DaytonaDriveEvidence ($full+@($duplicate)))) -cne 'UNKNOWN') { throw 'Duplicate terminal field hidden' }
    }
    foreach ($duplicate in @("version`t6","capture_camera_marker`t61`t0`t5","capture_marker_step`t61`tX")) {
        if ((Compare-DaytonaCameraDriveLinks $linkCamera @(Select-DaytonaDriveEvidence ($full+@($duplicate)))) -cne 'UNKNOWN') { throw 'Duplicate link field hidden' }
    }
    if ((Compare-DaytonaDriveEvidence $native $summary) -cne 'AGREES_TERMINAL_METADATA') { throw 'Matching terminal metadata rejected' }
    if ((Compare-DaytonaDriveEvidence $native ($summary+@("rows`t3"))) -cne 'UNKNOWN') { throw 'Duplicate structural row count admitted' }
    if ((Compare-DaytonaDriveEvidence $null $summary) -cne 'UNKNOWN') { throw 'Missing native report admitted' }
    if ((Compare-DaytonaDriveEvidence $native @("rows`t03","termination`tEXIT_RECORDED")) -cne 'UNKNOWN') { throw 'Malformed structural row count admitted' }
    if ((Compare-DaytonaDriveEvidence $native @("rows`t2","termination`tEXIT_RECORDED")) -cne 'MISMATCH') { throw 'Row count mismatch concealed' }
    if ((Compare-DaytonaDriveEvidence $native @("rows`t3","termination`tUNKNOWN")) -cne 'MISMATCH') { throw 'Missing structural exit concealed' }
    $native.Status='IO_ERROR'
    if ((Compare-DaytonaDriveEvidence $native @("rows`t3","termination`tUNKNOWN")) -cne 'AGREES_PARTIAL_PREFIX_ONLY') { throw 'Partial prefix mislabeled' }
    if ((Compare-DaytonaDriveEvidence $native $summary) -cne 'MISMATCH') { throw 'Inconsistent terminal state admitted' }
    $native.Status='EXIT_RECORDED';$native.Rows=216091
    if ((Compare-DaytonaDriveEvidence $native @("version`t6","rows`t216091","termination`tEXIT_RECORDED")) -cne 'AGREES_TERMINAL_METADATA') { throw 'Long v6 recording rejected' }
    $native.Status='LIMIT_REACHED';$native.Rows=524288
    if ((Compare-DaytonaDriveEvidence $native @("rows`t524288","termination`tLIMIT_REACHED")) -cne 'AGREES_TERMINAL_METADATA') { throw 'Matching row limit rejected' }
    if ((Compare-DaytonaDriveEvidence $native @("rows`t524287","termination`tLIMIT_REACHED")) -cne 'UNKNOWN') { throw 'Inconsistent structural limit admitted' }
    [IO.File]::WriteAllBytes($log,[byte[]]@(255,10))
    if ($null -ne (Get-DaytonaDriveTerminal $log 'complete')) { throw 'Malformed UTF-8 drive log admitted' }
    $markers=@("capture_camera_marker`t3`t110`t6","capture_camera_marker`t4`t119`t3")
    $observed="capture_exit_camera`t4`t119`t3"
    if ((Get-DaytonaExitCamera 'MATCHED_MARKERS' ($markers+$observed)) -cne "4`t119`t3") { throw 'Late linked camera lost' }
    if ((Get-DaytonaExitCamera 'MATCHED_MARKERS' ($markers+"capture_exit_camera`tNONE")) -cne 'NONE') { throw 'Stale camera reused' }
    if ((Get-DaytonaExitCamera 'PARTIAL_MARKERS' ($markers+$observed)) -cne 'UNKNOWN') { throw 'Partial link promoted' }
    foreach ($bad in @('',"capture_exit_camera`t3`t110`t6","capture_exit_camera`t4`t119`t4","capture_exit_camera`tUNKNOWN")) {
        if ((Get-DaytonaExitCamera 'MATCHED_MARKERS' ($markers+$bad)) -cne 'UNKNOWN') { throw 'Unconfirmed camera timestamp promoted' }
    }
    if ((Get-DaytonaExitCamera 'MATCHED_MARKERS' ($markers+$observed+$observed)) -cne 'UNKNOWN') { throw 'Duplicate exit segment marker promoted' }
    $ioKey="capture_exit_board_io`t"
    $full='AGREES_TERMINAL_METADATA'
    $partial='AGREES_PARTIAL_PREFIX_ONLY'
    $ioReport=@("version`t6","rows`t5",($ioKey+"2`t1"))
    if ((Get-DaytonaExitBoardIo $full $ioReport) -cne "2`t1") { throw 'Board I/O counts missing' }
    if ((Get-DaytonaExitBoardIo $partial $ioReport) -cne 'UNKNOWN') { throw 'Partial board I/O promoted' }
    if ((Get-DaytonaExitBoardIo $full ($ioReport+($ioKey+"1`t1"))) -cne 'UNKNOWN') { throw 'Duplicate board I/O accepted' }
    if ((Get-DaytonaExitBoardIo $full @("version`t5","rows`t5",($ioKey+"2`t1"))) -cne 'UNKNOWN') { throw 'Legacy board I/O promoted' }
    foreach ($badIo in @('UNKNOWN','',"3`t3","2`t3","-1`t1","1`t+1","01`t0","1`t2`t3")) {
        if ((Get-DaytonaExitBoardIo $full @("version`t6","rows`t5",($ioKey+$badIo))) -cne 'UNKNOWN') { throw "Invalid board I/O accepted: $badIo" }
    }
    # Exercise the actual BAT target against synthetic postflight evidence.
    # Stub only the game launch: use the launcher's own identity/time comparison.
    $wrapper=Join-Path $root 'Start-DaytonaCapture.ps1'
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Start-DaytonaCapture.ps1') -Destination $wrapper
    @'
param($RomPath,$Mode,$WheelProfile,$CaptureDirectory,$DriveStartSeconds,$CameraStartSeconds,$CameraSampleParses,$CaptureSeconds,[switch]$RequirePackage)
if (!$RequirePackage) { throw 'Desktop wrapper omitted the packaged-launch guard.' }
$null=New-Item -ItemType Directory -Path $CaptureDirectory
if ($WheelProfile) {
    if ($WheelProfile -cne (Join-Path $PSScriptRoot 'selected-wheel.txt')) { throw 'Unexpected wheel path' }
    "status=$($case[1])",'scope=selected_serial_input_only_not_physical_direction_force_or_HMD','output=OFF' |
        Set-Content -LiteralPath (Join-Path $CaptureDirectory 'wheel-board-adc.txt')
}
$status,$n,$last,$end=$wrapperCase[0..3]
if ($CaptureSeconds -ne 120 -or $DriveStartSeconds -ne 30 -or $CameraStartSeconds -ne 30) { throw 'Wrong desktop recording window.' }
if ($end -eq -2) { return } # process returned without readable postflight reports
if ($end -lt 30) {
    if ($end -ge 0) {
        [IO.File]::WriteAllBytes((Join-Path $CaptureDirectory 'drive-timeline.tsv'),[byte[]]@())
        'status=EXIT_BEFORE_START','native_flushed_rows=0' | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-terminal.txt')
    } else {
        'status=UNKNOWN' | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-terminal.txt')
    }
    foreach ($file in @('drive-agreement.txt','camera-drive-links.txt')) {
        'status=UNKNOWN' | Set-Content -LiteralPath (Join-Path $CaptureDirectory $file)
    }
    return
}
$final=if ($wrapperCase.Count -gt 5) { $wrapperCase[5] } else { 29+$n }
$camera=@("capture_records`t$n","capture_native_epochs`t1","capture_last_parse`t$n")
$bus=if ($wrapperCase.Count -gt 6) { $wrapperCase[6] } else { "6`t3" }
$drive=@("version`t6","capture_camera_markers`t$n","rows`t$($n+10)","capture_exit_board_io`t$bus")
for ($i=1;$i -le $n;$i++) {
    $sec=if ($i -eq $n -and $final -ge 0) { $final } else { 29+$i }
    $camera+="capture_parse`t$i`t$sec`t0"
    $drive+="capture_camera_marker`t$i`t$sec`t0"
    $camera+="capture_parse_step`t$i`t0"
    $step=if ($wrapperCase.Count -gt 7 -and $i -eq $n) { $wrapperCase[7] } else { 0 }
    $drive+="capture_marker_step`t$i`t$step"
}
if ($final -eq -1) { $drive+="capture_exit_camera`tNONE" }
elseif ($final -ge 0) { $drive+="capture_exit_camera`t$n`t$final`t0" }
$native=[pscustomobject]@{Status=$status;Records=$n;LastParse=$last}
$agreement=Compare-DaytonaCameraEvidence $native $camera
$links=Compare-DaytonaCameraDriveLinks $camera $drive
$rows=$n+10
'status=EXIT_RECORDED',"native_flushed_rows=$rows" | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-terminal.txt')
$io=Get-DaytonaExitBoardIo 'AGREES_TERMINAL_METADATA' $drive
'status=AGREES_TERMINAL_METADATA','scope=test',"exit_segment_io=$io" | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-agreement.txt')
$exitCamera=Get-DaytonaExitCamera $links $drive
"status=$links",'scope=test',"exit_segment_camera=$exitCamera" | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'camera-drive-links.txt')
"status=$status","native_flushed_records=$n","native_last_parse=$last" | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'camera-terminal.txt')
"status=$agreement" | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'camera-agreement.txt')
$event=if ($wrapperCase.Count -gt 8) { $wrapperCase[8] } else { "L`t4`t0`t0" }
if ($wrapperCase.Count -gt 9) { $rows=$wrapperCase[9] }
"$rows`t$end`t0`t$event" | Set-Content -LiteralPath (Join-Path $CaptureDirectory 'drive-timeline.tsv')
'@ | Set-Content -LiteralPath (Join-Path $root 'Launch-DaytonaVR.ps1') -Encoding ASCII
    foreach ($wrapperCase in @(
        @('SEALED_PREFIX',2,2,120,1),
        @('SEALED_PREFIX',2,2,120,1,89),
        @('SEALED_PREFIX',2,2,120,0,90),
        @('SEALED_PREFIX',2,2,120,0,119),
        @('SEALED_PREFIX',2,2,120,1,121),
        @('SEALED_PREFIX',2,2,120,1,-1),
        @('SEALED_PREFIX',2,2,120,1,-2),
        @('WRITE_FAILED',2,2,120,1),
        @('SEALED_PREFIX',2,3,120,1),
        @('UNKNOWN',2,2,120,1),
        @('SEALED_PREFIX',1,1,120,1),
        # Matching reports and a late sample do not prove the requested
        # 120 s drive exit. Conversely the last camera may be at 119 s.
        @('SEALED_PREFIX',90,90,119,1),
        @('SEALED_PREFIX',90,90,121,0,119),
        @('SEALED_PREFIX',90,90,120,1,119,"1`t1",0,"V`t4`t0`t0"),
        @('SEALED_PREFIX',90,90,120,1,119,"1`t1",0,"L`t3`t0`t0"),
        @('SEALED_PREFIX',90,90,120,1,119,"1`t1",0,"L`t4`t0`t0",99),
        @('NO_RECORDS',0,0,29,1),
        @('NO_RECORDS',0,0,30,1),
        @('UNKNOWN',0,0,-1,1),
        @('UNKNOWN',0,0,-2,1),
        @('SEALED_PREFIX',2,2,118,1),
        @('SEALED_PREFIX',90,90,120,1,119,"0`t0"),
        @('SEALED_PREFIX',90,90,120,1,119,"0`t6"),
        @('SEALED_PREFIX',90,90,120,1,119,"6`t0"),
        @('SEALED_PREFIX',90,90,120,1,119,'UNKNOWN'),
        @('SEALED_PREFIX',90,90,120,0,119,"1`t1"),
        @('SEALED_PREFIX',90,90,120,1,119,"1`t1",1),
        @('SEALED_PREFIX',90,90,120,0)
    )) {
        $global:LASTEXITCODE=$null
        $output=(& $wrapper 6>&1 | Out-String -Width 4096)
        if ($LASTEXITCODE -ne $wrapperCase[4] -or $output.Contains('Linked capture saved') -ne ($wrapperCase[4] -eq 0)) {
            throw "Unexpected wrapper exit $LASTEXITCODE for $wrapperCase : $output"
        }
        $end=$wrapperCase[3]
        if ($end -eq -2 -and (!$output.Contains('Daytona exited with code 0') -or
            !$output.Contains('capture file is missing or inaccessible') -or ($output.TrimEnd() -split [char]10)[-1].Contains($root))) {
            throw 'Unavailable evidence lost the process result or exposed the path in the failure summary.'
        }
        if ($end -eq -1 -and (!$output.Contains('drive-terminal.txt') -or ($output.TrimEnd() -split "`n")[-1].Contains($root))) {
            throw "Missing drive evidence exposed a file error: $output"
        }
        if ($end -eq 29 -and $output -notmatch 'before.*30 s') { throw "Missing pre-start diagnosis: $output" }
        if ($end -ge 30 -and $end -lt 120 -and $output -notmatch "second $end.*120 s") {
            throw "Missing observed versus requested time: $output"
        }
    }
    # No ambient selection and no fallback to a different device.
    $oldChoice=$env:DAYTONA_CAPTURE_USE_WHEEL
    try {
        [IO.File]::WriteAllText((Join-Path $root 'selected-wheel.txt'),'dummy-profile')
        foreach ($case in @(@('Y','SERIAL_OBSERVED_ONLY',0),@('Y','HOLD_SERIAL',1),
                @('Y','HOLD_GENERATION',1),@('','HOLD_SERIAL',0))) {
            $env:DAYTONA_CAPTURE_USE_WHEEL=$case[0]
            $wrapperCase=@('SEALED_PREFIX',90,90,120,$case[2])
            $global:LASTEXITCODE=$null
            $output=(& $wrapper 6>&1 | Out-String -Width 4096)
            if ($LASTEXITCODE -ne $case[2] -or
                $output.Contains('Observed selected serial steering only.') -ne ($case[0] -eq 'Y' -and !$case[2])) {
                throw "Wrong wheel input opt-in outcome: $output"
            }
        }
        Write-Host 'BAT-target wrapper: selected profile accepted, two unconfirmed paths held, opt-out preserved'
    } finally { $env:DAYTONA_CAPTURE_USE_WHEEL=$oldChoice }
    Write-Host 'Capture profile snapshot/hash, drive/wheel terminal and FFB capability extraction regression PASS (software only)'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
