# SPDX-License-Identifier: GPL-2.0-or-later
"""Windows CI: exercise the real staged BAT/EXE and empty ROM rejection.
Never supply content or infer a successful VR session from a desktop exit.
"""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

staged=Path(sys.argv[1]).resolve()
with TemporaryDirectory() as tmp:
    root=Path(tmp)/'Daytona [VR] & !'
    root.mkdir()
    for item in staged.iterdir():
        if item.is_file() and not item.is_symlink():
            shutil.copyfile(item,root/item.name)
    (root/'roms').mkdir()
    caller=root/'other'
    caller.mkdir()
    assert b'powershell' not in (root/'00-PLAY-DAYTONA.bat').read_bytes().lower()
    # Deliberately polluted inherited state must not select a mode.
    env={**os.environ,'DAYTONAVR_PROFILE':'none','DAYTONAVR_MENU_ONLY':'1',
          'DAYTONAVR_WHEEL_PROFILE':'none','MODEL2VR_DAYTONA_DRIVE_TIMELINE':'unexpected.tsv',
          'MODEL2VR_DAYTONA_RIG_STILL':'unexpected.bmp'}

    def run(keys, expected=1, mock=False):
        p=subprocess.run([os.environ['COMSPEC'],'/d','/c',r'..\00-PLAY-DAYTONA.bat'],
                         cwd=caller,input=(keys+'\n\n').replace('\n','\r\n').encode('ascii'),
                         stdout=subprocess.PIPE,stderr=subprocess.STDOUT,env=env,timeout=90)
        assert p.returncode==expected,(p.returncode,p.stdout)
        if not mock:
            assert b'Play: ' not in p.stdout and b'Game exit=' not in p.stdout,p.stdout
        assert not list(root.glob('capture-*')) and not (root/'unexpected.tsv').exists() and not (root/'unexpected.bmp').exists()
        return p.stdout

    out=run('D')
    assert b'ROM audit failed.' in out and b'DAYTONA_SET_NOT_FOUND:' in out and b'model1io.zip' not in out,out
    assert not list(root.glob('daytona-play-*/game-verbose.log'))
    out=run('bad&echo BAD>bad.txt\nq',0)
    assert b'Invalid size;' in out and not (root/'bad.txt').exists() and not (caller/'bad.txt').exists()
    out=run('V')
    assert b'VR needs a calibrated camera-profile.txt' in out and b'Checking local ROM set' not in out,out
    (root/'camera-profile.txt').write_text('not a calibration')
    out=run('V')
    assert b'Invalid camera-profile.txt.' in out and b'Checking local ROM set' not in out,out
    (root/'selected-wheel.txt').write_text('not a valid wheel')
    out=run('W\nD')
    assert b'Invalid selected-wheel.txt.' in out and b'Checking local ROM set' not in out,out
    (root/'display-2d.txt').write_text('3440x1440')
    out=run('L\nD')
    assert b'Enter: 3440x1440' in out and b'ROM audit failed.' in out,out
    logs=list(root.glob('daytona-play-*/game-verbose.log'))
    assert len(logs)==1 and b'ROM audit exit=2' in logs[0].read_bytes()

    # Test only in the private temp copy. The workflow's staged EXE/manifest
    # are neither replaced nor resigned. This only proves process wiring.
    mock=Path(sys.argv[2]).resolve()
    assert mock.name.lower()=='daytona_play_test.exe'
    shutil.copyfile(mock,root/'DaytonaVR.exe')
    manifest=root/'SHA256.txt'
    entries=manifest.read_text(encoding='ascii').splitlines()
    digest=hashlib.sha256(mock.read_bytes()).hexdigest()
    manifest.write_text('\n'.join(digest+line[64:] if line[66:].lower()=='daytonavr.exe' else line
                                  for line in entries)+'\n',encoding='ascii')
    (root/'camera-profile.txt').write_text('0 0 0 495 383 248 192 240 250 1 2 -3 1 .01 100\n')
    (root/'selected-wheel.txt').write_text('ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1\n')
    out=run('L\nW\nV',0,True)
    assert b'Synthetic VR+W+L request received' in out and b'Game exit=0' in out,out
    assert b'CAMERA_FRAME_MATCHED_QUEUED parse=42 native_frame=24' in out,out
    assert b'HMD_STEREO_UNVERIFIED; FFB_PHYSICAL_OFF_UNTESTED' in out and b'XR game projection unconfirmed' in out,out
    assert b'XR software submissions=' not in out,out
    for name, required, forbidden in [
        ('missing',[b'MODEL1IO_MISSING:',b'model1io.zip'],[b'MODEL1IO_BAD_CHECKSUM:', b'MODEL1IO_BAD_LENGTH:']),
        ('wrong',[b'MODEL1IO_BAD_CHECKSUM:',b'MODEL1IO_BAD_LENGTH:'],[b'MODEL1IO_MISSING:']),
    ]:
        marker=root/'roms'/('.fixture-model1io-'+name)
        marker.touch()
        try:
            out=run('D')
            assert all(x in out for x in required) and all(x not in out for x in forbidden),out
            assert b'No game started.' in out or b'no game started.' in out,out
        finally:
            marker.unlink()
    out=run('L\nD',7,True)
    assert b'Synthetic desktop witness path only' in out and b'Game exit=7' in out and b'CAMERA_FRAME_UNCONFIRMED' in out,out
    assert not list(root.glob('daytona-play-*/camera-witness.bmp'))
    out=run('D',9,True)
    assert b'Synthetic desktop request received' in out and b'Game exit=9' in out and b'CAMERA_NOT_REQUESTED' in out,out
    assert len(list(root.glob('daytona-play-*/game-verbose.log')))==3
    (root/'00-PLAY-DAYTONA.bat').write_bytes((root/'00-PLAY-DAYTONA.bat').read_bytes()+b'\r\n')
    out=run('D')
    assert b'Package hash mismatch:' in out and b'Checking local ROM set' not in out and b'MODEL1IO_' not in out,out
    print('PASS staged player BAT: empty ROM, malformed input, calibration, logging, package mismatch; no game launched.')
