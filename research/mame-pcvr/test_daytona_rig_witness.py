# SPDX-License-Identifier: GPL-2.0-or-later
"""Test the actual local witness writer and review CLI. No game/ROM data."""
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
assert __debug__
check=Path(sys.argv[1]).resolve(strict=True)
fixture=Path(sys.argv[2]).resolve(strict=True)
with TemporaryDirectory(prefix="daytona-rig-") as tmp:
    root=Path(tmp)/"a [witness] &"
    root.mkdir()
    subprocess.run([fixture,root],check=True,timeout=10)
    cp=root/"camera.tsv"
    lp=root/"game-verbose.log"
    bp=root/"camera-witness.bmp"
    camera,log,bitmap=(p.read_bytes() for p in (cp,lp,bp))
    def check_case(accept,c=camera,l=log,b=bitmap):
        cp.write_bytes(c);lp.write_bytes(l);bp.write_bytes(b)
        r=subprocess.run([check,'--verify-still',cp,lp,bp],capture_output=True,timeout=10)
        assert r.returncode == (0 if accept else 1),(r.returncode,r.stderr,r.stdout)
        assert (b'matched_current_native_bitmap\t3\t6\t105\t7\t4' in r.stdout)==accept
        if accept:
            assert b'principal_in_still\t232\t92' in r.stdout
            assert b'cockpit_identity\tUNVERIFIED' in r.stdout and b'units_per_m\tUNIDENTIFIABLE' in r.stdout
    # Independent integer oracle validates exact colors and visible bounds,
    # both dimensions of axis translation, row order and zero padding.
    assert len(bitmap)==150 and bitmap[:2]==b'BM'
    assert struct.unpack_from('<iiHH',bitmap,18)==(7,4,1,24)
    rgb=bytearray()
    for row in range(12,8,-1):
        for col in range(14,21):
            rgb+=bytes((col+2*row,col,row))
        rgb+=b'\0'*3
    assert bitmap[54:]==rgb
    fp=0xcbf29ce484222325
    for byte in rgb:
        fp=(fp^byte)*0x100000001b3 & 0xffffffffffffffff
    assert f'bgr_fnv={fp:016x}'.encode() in log
    check_case(True)
    check_case(True,l=log.replace(b'\r\n',b'\n').replace(b'\n',b'\r\n'))
    rig=log.splitlines(keepends=True)[-1]
    bad=[
      log[:-len(rig)], log+rig, log[:-1], log+b'\x00\n',
      log.replace(b'epoch=3 parse=6 frame=105 sec',b'epoch=2 parse=6 frame=105 sec'),
      log.replace(b'epoch=3 parse=6 frame=105 sec',b'epoch=3 parse=5 frame=105 sec'),
      log.replace(b'epoch=3 parse=6 frame=105 sec=5',b'epoch=3 parse=6 frame=105 sec=6'),
      log.replace(b'frame=105 sec=5 atto=200',b'frame=105 sec=5 atto=202'),
      log.replace(b'frame=105 sec=5 atto=201',b'frame=105 sec=5 atto=199'),
      log.replace(b'frame=105 sec=5 atto=201 geometry=2',b'frame=105 sec=5 atto=201 geometry=4'),
      log.replace(b'frame=105 sec=5 atto=201 geometry=2 full=1',b'frame=105 sec=5 atto=201 geometry=2 full=0'),
      log.replace(b'frame=105 status=COMPLETE',b'frame=105 status=BYPASSED'),
      log.replace(b'frame=105 status=COMPLETE groups=1',b'frame=105 status=COMPLETE groups=2'),
      log+b'DaytonaVR camera retire: parse=6 sec=5 atto=210 reason=new_parse\n',
      log.replace(b'frame=105 vr_mask=2',b'frame=105 vr_mask=4'),
      log.replace(b'groups=1 lamps=2',b'groups=1 lamps=-1'),
      log.replace(b'frame=105 group=1 preclip=1',b'frame=105 group=1 preclip=2'),
      log.replace(b'frame=105 group=1 preclip=1 retained=1 projected=1',b'frame=105 group=1 preclip=1 retained=1 projected=0'),
      log.replace(b'frame=105 group=1 preclip=1 retained=1 projected=1 corners=3 positive_z=1',b'frame=105 group=1 preclip=1 retained=1 projected=1 corners=3 positive_z=0'),
      log.replace(b'cockpit=UNVERIFIED metre=UNVERIFIED',b'cockpit=YES metre=UNVERIFIED'),
      log.replace(b'rect=14,9,7,4',b'rect=14,9,0,4'),
      log.replace(b'rect=14,9,7,4',b'rect=14,9,7,4294967296'),
      rig+log[:-len(rig)], log+log.splitlines(keepends=True)[-5],
    ]
    assert all(l != log for l in bad)
    for b in bad:check_case(False,l=b)
    for b in (camera.replace(b'BEGIN\t6\t5\t200',b'BEGIN\t6\t5\t199'),camera.replace(b'END\t6',b'END\t7'),camera[:-9]):
        assert b != camera
        check_case(False,c=b)
    for b in (bitmap[:-1],bitmap+b'\0',b'\0'*54+bitmap[54:]):check_case(False,b=b)
    # Exercise every serialized header, color and padding byte, including
    # exact location at first/last pixel and random bit flips.
    rng=random.Random(70)
    for i in list(range(len(bitmap)))+[rng.randrange(len(bitmap)) for _ in range(256)]:
        b=bytearray(bitmap);b[i]^=1<<rng.randrange(8)
        check_case(False,b=b)
    print(f'PASS exact BMP and 2 line endings; {len(bad)+6+len(bitmap)+256} wrong joins or altered bytes refused; source-only, no HMD')
