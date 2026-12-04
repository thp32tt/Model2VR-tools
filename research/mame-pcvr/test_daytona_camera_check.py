# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()
# Synthetic structure only, never a distributed real calibration.
valid = "1 0 0 496 384 248 192 200 200 1 2 -3 1 .01 100"
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    path = root / "camera profile 한글.txt"
    def run(data, expected):
        path.write_bytes(data)
        r = subprocess.run([str(exe), str(path)], capture_output=True)
        assert r.returncode == expected, (r.returncode, r.stdout, r.stderr)
        if expected == 0:
            assert b"calibration UNTESTED" in r.stdout
    run(valid.encode(), 0)
    run((valid + "\r\n").encode(), 0)
    for bad in ("", valid + " extra", valid + "\x00", valid.replace("1 2 -3", "1 1 -3"),
                valid.replace("200 200", "0 200"), valid.replace(".01 100", "100 .01"),
                valid.replace("1 .01 100", "nan .01 100"), valid.replace("1 0 0", "256 0 0", 1),
                valid + " " * 4096):
        run(bad.encode(), 1)
    for p in (root / "missing", root):
        assert subprocess.run([str(exe), str(p)], capture_output=True).returncode == 1
    assert subprocess.run([str(exe)], capture_output=True).returncode == 2
