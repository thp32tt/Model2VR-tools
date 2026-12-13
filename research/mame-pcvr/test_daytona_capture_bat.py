# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the staged Windows BAT with an empty ROM folder. No game should start."""
import os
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
