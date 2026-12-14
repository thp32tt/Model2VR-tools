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
