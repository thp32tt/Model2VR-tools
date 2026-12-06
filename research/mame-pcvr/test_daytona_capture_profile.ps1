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
foreach ($anchor in @('Push-Location $PSScriptRoot','& $exe -verifyroms daytona','function Get-DaytonaFfbObservation(')) {
    if ([regex]::Matches($launchText,[regex]::Escape($anchor)).Count -ne 1) { throw "Duplicate or missing production launch boundary: $anchor" }
}
foreach ($name in @('Copy-CaptureProfile','Test-CaptureProfile','Get-SelectedCaptureId','Get-DaytonaFfbObservation','Write-CaptureRunMarker','Convert-DaytonaWheelIdHex','New-BoundedCaptureLog','Write-BoundedCaptureLine','Close-BoundedCaptureLog','Get-DaytonaCaptureArguments')) {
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
    if ((Convert-DaytonaWheelIdHex '4578616374204944') -cne 'Exact ID' -or
        (Convert-DaytonaWheelIdHex '2020EAB0802020') -cne ('  '+[char]0xAC00+'  ') -or
        (Convert-DaytonaWheelIdHex '65cc81') -cne ('e'+[char]0x0301)) { throw 'Candidate hex identity changed' }
    foreach ($badHex in @('','1','gg','00','7f','ff','c080','eda080',('61'*1025))) {
        $rejected=$false
        try { $null=Convert-DaytonaWheelIdHex $badHex } catch { $rejected=$true }
        if (!$rejected) { throw 'Invalid candidate hex admitted' }
    }
    if ((Convert-DaytonaWheelIdHex ('61'*1024)).Length -ne 1024) { throw 'Valid candidate identity limit rejected' }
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
        $exitText -notmatch '(?m)^requested_emulated_seconds=90) { throw 'Exit marker lost native exit evidence' }
    $rejected=$false
    try { Write-CaptureRunMarker $exitMarker 'returned' 'Capture' 0 } catch { $rejected=$true }
    if (!$rejected -or [IO.File]::ReadAllText($exitMarker) -cne $exitText) { throw 'Exit marker overwritten' }
    $rejected=$false
    try { Write-CaptureRunMarker (Join-Path $CaptureDirectory 'invalid.txt') 'returned' 'Capture' $null } catch { $rejected=$true }
    if (!$rejected -or (Test-Path -LiteralPath (Join-Path $CaptureDirectory 'invalid.txt'))) { throw 'Unknown native exit reported as returned' }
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
    @($header.Replace('advertised=1','advertised=0'),$axis,$end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 5) { throw 'Non-FFB device observation rejected' }
    @($header,$axis) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Truncated observation admitted' }
    Write-Host 'Capture profile snapshot/hash and FFB capability extraction regression PASS (software only)'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
 -or $exitText -notmatch '(?m)^verbose_log_status=truncated) { throw 'Exit marker lost native exit evidence' }
    $rejected=$false
    try { Write-CaptureRunMarker $exitMarker 'returned' 'Capture' 0 } catch { $rejected=$true }
    if (!$rejected -or [IO.File]::ReadAllText($exitMarker) -cne $exitText) { throw 'Exit marker overwritten' }
    $rejected=$false
    try { Write-CaptureRunMarker (Join-Path $CaptureDirectory 'invalid.txt') 'returned' 'Capture' $null } catch { $rejected=$true }
    if (!$rejected -or (Test-Path -LiteralPath (Join-Path $CaptureDirectory 'invalid.txt'))) { throw 'Unknown native exit reported as returned' }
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
    @($header.Replace('advertised=1','advertised=0'),$axis,$end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 5) { throw 'Non-FFB device observation rejected' }
    @($header,$axis) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Truncated observation admitted' }
    Write-Host 'Capture profile snapshot/hash and FFB capability extraction regression PASS (software only)'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
 -or
        $exitText -notmatch '(?m)^scope=process_invocation_only_not_rom_or_hardware_pass) { throw 'Exit marker lost native exit evidence' }
    $rejected=$false
    try { Write-CaptureRunMarker $exitMarker 'returned' 'Capture' 0 } catch { $rejected=$true }
    if (!$rejected -or [IO.File]::ReadAllText($exitMarker) -cne $exitText) { throw 'Exit marker overwritten' }
    $rejected=$false
    try { Write-CaptureRunMarker (Join-Path $CaptureDirectory 'invalid.txt') 'returned' 'Capture' $null } catch { $rejected=$true }
    if (!$rejected -or (Test-Path -LiteralPath (Join-Path $CaptureDirectory 'invalid.txt'))) { throw 'Unknown native exit reported as returned' }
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
    @($header.Replace('advertised=1','advertised=0'),$axis,$end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 5) { throw 'Non-FFB device observation rejected' }
    @($header,$axis) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Truncated observation admitted' }
    Write-Host 'Capture profile snapshot/hash and FFB capability extraction regression PASS (software only)'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
) { throw 'Exit marker lost native exit evidence' }
    $rejected=$false
    try { Write-CaptureRunMarker $exitMarker 'returned' 'Capture' 0 } catch { $rejected=$true }
    if (!$rejected -or [IO.File]::ReadAllText($exitMarker) -cne $exitText) { throw 'Exit marker overwritten' }
    $rejected=$false
    try { Write-CaptureRunMarker (Join-Path $CaptureDirectory 'invalid.txt') 'returned' 'Capture' $null } catch { $rejected=$true }
    if (!$rejected -or (Test-Path -LiteralPath (Join-Path $CaptureDirectory 'invalid.txt'))) { throw 'Unknown native exit reported as returned' }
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
    @($header.Replace('advertised=1','advertised=0'),$axis,$end) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 5) { throw 'Non-FFB device observation rejected' }
    @($header,$axis) | Set-Content -LiteralPath $log -Encoding UTF8
    if (@(Get-DaytonaFfbObservation $log 'Exact ID').Count -ne 0) { throw 'Truncated observation admitted' }
    Write-Host 'Capture profile snapshot/hash and FFB capability extraction regression PASS (software only)'
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
