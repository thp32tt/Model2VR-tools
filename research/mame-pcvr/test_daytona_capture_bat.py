# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the staged Windows BAT with an empty ROM folder. No game should start."""
import os
import shutil
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

staged=Path(sys.argv[1]).resolve()
with TemporaryDirectory() as tmp:
    # A rejected audit now leaves a small diagnostic. Do not contaminate
    # the artifact directory which is packaged after this test.
    package=Path(tmp)/'Daytona [VR] & !'
    package.mkdir()
    # Stage only root runtime files; never copy a ROM, capture or user folder.
    for item in staged.iterdir():
        if item.suffix.lower() in ('.exe','.dll','.bat','.ps1','.flt','.xml','.txt') and item.is_file() and not item.is_symlink():
            if not item.name.lower().startswith('daytona-rom-audit-'):
                shutil.copyfile(item,package/item.name)
    empty=Path(tmp)/'ROM folder & ! (empty)'
    empty.mkdir()
    p=subprocess.run([os.environ['COMSPEC'],'/d','/c','00-CAPTURE-DAYTONA.bat'],
                     cwd=package,input=f'"{empty}"\r\n\r\n'.encode(),timeout=90,
                     stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    assert p.returncode!=0 and b'Daytona ROM audit:' in p.stdout, (p.returncode,p.stdout)
    assert b'Capture not confirmed.' in p.stdout and not list(package.glob('capture-*'))
    reports=list(package.glob('daytona-rom-audit-*.txt'))
    assert len(reports)==1,p.stdout
    data=reports[0].read_text(encoding='ascii')
    assert 'native_exit=2' in data and 'integration_sha='+(package/'integration-revision.txt').read_text().strip() in data
    assert 'ROM folder' not in data and str(package) not in data and len(data)<8192
    assert reports[0].name.encode('ascii') in p.stdout
    assert b'Capture folder:' not in p.stdout and b'Local capture:' not in p.stdout,p.stdout
    print('Staged BAT passed: empty ROM rejected with bounded audit report, no game session.')

    # A fresh package has no roms directory. Nothing should look like a
    # new session or audit until the relevant step has actually run.
    prior={f.name:f.read_bytes() for f in reports}
    caller=package/'other'
    (caller/'roms').mkdir(parents=True)
    (package/'not-a-rom.zip').touch()  # path type only, never opened
    def from_elsewhere(entry):
        result=subprocess.run([os.environ['COMSPEC'],'/d','/c',r'..\00-CAPTURE-DAYTONA.bat'],
                              cwd=caller,input=entry+b'\r\n\r\n',timeout=90,
                              stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        assert result.returncode==1 and b'Capture not confirmed.' in result.stdout,result.stdout
        assert b'Capture folder:' not in result.stdout and b'Local capture:' not in result.stdout,result.stdout
        assert not list(package.glob('capture-*')) and not list(caller.glob('capture-*'))
        return result.stdout
    for entry in (b'',b'"not-a-rom.zip"',b'""'):
        if entry==b'""':
            (package/'roms').mkdir()  # only Enter should use this default
        out=from_elsewhere(entry)
        assert b'ROM folder unavailable.' in out and b'Daytona ROM audit:' not in out,out
        assert {f.name:f.read_bytes() for f in package.glob('daytona-rom-audit-*.txt')}==prior
    out=from_elsewhere(b'')
    reports=list(package.glob('daytona-rom-audit-*.txt'))
    new=[f for f in reports if f.name not in prior]
    assert len(new)==1 and new[0].name.encode('ascii') in out and b'Daytona ROM audit:' in out,out
    assert 'native_exit=2' in new[0].read_text(encoding='ascii')
    assert all((package/n).read_bytes()==data for n,data in prior.items())
    assert not list(caller.glob('daytona-rom-audit-*.txt'))
    print('Staged BAT: folder errors identified before audit; Enter kept prior reports and used package roms.')

    # Exercise a different PowerShell working location deterministically.
    # Only the package has the literal folder; both the caller's same name
    # and the wildcard lookalike under the package are ordinary files.
    ps=Path(os.environ['SystemRoot'])/'System32'/'WindowsPowerShell'/'v1.0'/'powershell.exe'
    def separate_location(relative):
        return subprocess.run([str(ps),'-NoLogo','-NoProfile','-ExecutionPolicy','Bypass',
                               '-File',str(package/'Start-DaytonaCapture.ps1')],
                              env=dict(os.environ,DAYTONA_CAPTURE_ROMS='"'+relative+'"'),
                              cwd=caller,timeout=90,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    literal='ROM [x] & !'
    (package/literal).mkdir()
    (caller/literal).touch()
    (package/'ROM x & !').touch()
    p=separate_location(literal)
    assert p.returncode==1 and b'Daytona ROM audit:' in p.stdout,p.stdout
    assert len(list(package.glob('daytona-rom-audit-*.txt')))==len(reports)+1
    assert not list(package.glob('capture-*')) and not list(caller.glob('capture-*'))
    reports=list(package.glob('daytona-rom-audit-*.txt'))

    # Start from another folder. Put Hangul in the Unicode working path,
    # not piped input (the active cmd.exe code page is machine-specific).
    prior={f.name:f.read_bytes() for f in reports}
    for name,rom,reason in [
        ('\ud55c\uae00 [VR] & !','ROM; folder & !',b'ROM folder contains a semicolon'),
        ('\ud55c\uae00; [VR] & !','../ROM folder & !',b'Timed capture folder contains a semicolon'),
    ]:
        package=package.rename(Path(tmp)/name)
        (package/rom).mkdir()
        caller=package/'other'
        caller.mkdir(exist_ok=True)
        p=subprocess.run([os.environ['COMSPEC'],'/d','/c',r'..\00-CAPTURE-DAYTONA.bat'],
                         cwd=caller,input=f'"{rom}"\r\n\r\n'.encode('ascii'),timeout=45,
                         stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        assert p.returncode==1 and reason in p.stdout and b'Capture not confirmed.' in p.stdout,p.stdout
        direct=separate_location(rom)
        assert direct.returncode==1 and reason in direct.stdout,direct.stdout
        assert b'Daytona ROM audit:' not in direct.stdout and b'Local capture:' not in direct.stdout,direct.stdout
        assert b'Daytona ROM audit:' not in p.stdout and not list(package.glob('capture-*'))
        assert {f.name:f.read_bytes() for f in package.glob('daytona-rom-audit-*.txt')}==prior
    print('Staged BAT: ambiguous ROM and timed snapshot paths rejected before audit.')

    # Missing both metadata files must not silently select developer mode.
    # Only the three shipped launch scripts are copied, never a game or ROM.
    partial=Path(tmp)/'partial [VR] & !'
    partial.mkdir()
    for name in ('00-CAPTURE-DAYTONA.bat','Start-DaytonaCapture.ps1','Launch-DaytonaVR.ps1'):
        shutil.copyfile(package/name,partial/name)
    p=subprocess.run([os.environ['COMSPEC'],'/d','/c','00-CAPTURE-DAYTONA.bat'],
                     env=dict(os.environ,ERRORLEVEL='0'),  # must not mask the script's failure
                     cwd=partial,input=b'\r\n\r\n',timeout=45,
                     stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    assert p.returncode!=0 and b'Package SHA256.txt missing' in p.stdout, (p.returncode,p.stdout)
    assert b'Unpackaged developer files' not in p.stdout and not list(partial.glob('capture-*'))
    assert not list(partial.glob('daytona-rom-audit-*.txt'))
    print('Staged BAT passed: missing both metadata files rejected without developer fallback.')

    # Real cmd/powershell entry, synthetic postflight only. No native launch:
    # a final camera at 119 s is valid, but a drive exit at 119 s is short.
    (partial/'Launch-DaytonaVR.ps1').write_text(r"""
param($RomPath,$Mode,$CaptureDirectory,$DriveStartSeconds,$CameraStartSeconds,$CameraSampleParses,$CaptureSeconds,[switch]$RequirePackage)
if (!$RequirePackage -or $Mode -ne 'Capture' -or $CaptureSeconds -ne 120) { throw 'Wrong preset' }
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'reports') -Destination $CaptureDirectory -Recurse
""",encoding='ascii')
    reports=partial/'reports'
    reports.mkdir()
    for name,data in {
        'drive-terminal':'status=EXIT_RECORDED\nnative_flushed_rows=5',
        'drive-agreement':'status=AGREES_TERMINAL_METADATA\nscope=test\nexit_segment_io=1\t1',
        'camera-drive-links':'status=MATCHED_MARKERS\nscope=test\nexit_segment_camera=61\t119\t1',
        'camera-terminal':'status=SEALED_PREFIX\nnative_flushed_records=2\nnative_last_parse=61',
        'camera-agreement':'status=AGREES_SEALED_METADATA',
    }.items():
        (reports/(name+'.txt')).write_text(data+'\n',encoding='ascii')
    for sec,code in [(119,1),(120,0)]:
        (reports/'drive-timeline.tsv').write_text(
            'M2DRIVETIMELINE6\tdaytona\n1\t30\t0\tV\t1\t0\t0\n2\t31\t0\tR\t128\t0\t0\n'
            '3\t31\t0\tW\t128\t0\t0\n4\t119\t1\tV\t61\t0\t0\n'
            f'5\t{sec}\t2\tL\t4\t0\t0\n',encoding='ascii')
        p=subprocess.run([os.environ['COMSPEC'],'/d','/c','00-CAPTURE-DAYTONA.bat'],
                         env=dict(os.environ,ERRORLEVEL=str(1-code)),cwd=partial,input=b'\r\n\r\n',
                         timeout=45,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        assert p.returncode==code and (b'Linked capture saved' in p.stdout)==(code==0),p.stdout
        assert (b'Capture not confirmed.' in p.stdout)==(code!=0),p.stdout
        if code: assert b'game second 119' in p.stdout and b'120 s' in p.stdout,p.stdout
    kept=list(partial.glob('capture-*/drive-timeline.tsv'))
    assert len(kept)==2 and {f.read_text().splitlines()[-1].split()[1] for f in kept}=={'119','120'}
    print('Staged BAT: synthetic 119 s drive exit rejected and 120 s exit with preceding sample accepted.')
