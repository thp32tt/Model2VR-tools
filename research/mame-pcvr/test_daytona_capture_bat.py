# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the staged Windows BAT with an empty ROM folder. No game should start."""
import os
import shutil
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

package=Path(sys.argv[1]).resolve()
with TemporaryDirectory() as tmp:
    empty=Path(tmp)/'ROM folder & ! (empty)'
    empty.mkdir()
    p=subprocess.run([os.environ['COMSPEC'],'/d','/c','00-CAPTURE-DAYTONA.bat'],
                     cwd=package,input=f'"{empty}"\r\n\r\n'.encode(),timeout=90,
                     stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    assert p.returncode!=0 and b'Daytona ROM audit:' in p.stdout, (p.returncode,p.stdout)
    assert b'Capture not confirmed.' in p.stdout and not list(package.glob('capture-*'))
    print('Staged BAT passed: spaced/special-character empty ROM folder rejected before launch.')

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
    print('Staged BAT passed: missing both metadata files rejected without developer fallback.')
