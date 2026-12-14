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
    print('Staged BAT passed: empty ROM rejected with bounded audit report, no game session.')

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
