# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise both production checkers on a synthetic 120 s capture; no ROM."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

fixture,drive,camera=map(lambda p:Path(p).resolve(),sys.argv[1:])
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)/'drive.tsv'
    c=Path(tmp)/'camera.tsv'
    env=dict(os.environ,MODEL2VR_DAYTONA_CAMERA_TRACE=str(c),
             MODEL2VR_DAYTONA_DRIVE_TIMELINE=str(d),
             MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS='30')
    run=subprocess.run([fixture],env=env,check=True,capture_output=True)
    assert b'Daytona drive timeline: EXIT_RECORDED, rows=216091 ' in run.stderr,run.stderr
    assert d.stat().st_size>8*1024*1024
    summary=subprocess.check_output([drive,d,'--window','210000','210001']).decode().splitlines()
    inspect=subprocess.check_output([camera,'--inspect',c]).decode().splitlines()
    assert 'version\t6' in summary and 'clock_basis\tscheduler_slice_base' in summary
    assert 'termination\tEXIT_RECORDED' in summary and 'rows\t216091' in summary
    markers=[r.split('\t')[1:] for r in summary if r.startswith('capture_camera_marker\t')]
    parses=[r.split('\t')[1:] for r in inspect if r.startswith('capture_parse\t')]
    assert markers==parses==[[str(s*60+1),str(s),'1000000000000000'] for s in range(30,120)]
    with d.open() as f:
        assert next(f).strip()=='M2DRIVETIMELINE6\tdaytona'
        for i,row in enumerate(f,1):
            fields=row.split()
            assert int(fields[0])==i and int(fields[1])>=30
        assert fields==['216091','120','0','L','4','0','0']
    print('120 s synthetic capture: 216091 v6 rows, 90/90 exact camera links; strict rewind and reset checks passed.')
