# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import subprocess
import sys
import tempfile

exe = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "드라이브 timeline.tsv"
    def run(data, expected=0):
        path.write_bytes(data.encode())
        result = subprocess.run([str(exe), str(path)], capture_output=True)
        assert result.returncode == expected, (result.returncode, result.stdout, result.stderr)
        if expected:
            assert not result.stdout
        return result.stdout
    v1 = "M2DRIVETIMELINE1\tdaytona\n1\t1\t0\tC\t0\t42\t0\n2\t1\t0\tP\t0\t7\t0\n"
    assert b"termination\tUNKNOWN" in run(v1)
    v2 = v1.replace("TIMELINE1", "TIMELINE2") + "3\t1\t1\tO\t64\t9\t0\n4\t1\t1\tT\t66\t1\t0\n"
    assert b"O\t64\t1" in run(v2)
    v3 = v2.replace("TIMELINE2", "TIMELINE3") + "5\t0\t0\tL\t3\t0\t0\n6\t0\t0\tA\t0\t128\t2\n7\t0\t1\tL\t4\t0\t0\n"
    for data in (v3, v3.replace("\n", "\r\n")):
        output = run(data)
        assert b"segments\t2" in output and b"termination\tEXIT_RECORDED" in output
        assert b"motor protocol and FFB UNTESTED" in output
    for data in ("", "M2DRIVETIMELINE3\tdaytona\n", v3[:-1],
                 v3.replace("TIMELINE3", "TIMELINE2"), v2.replace("TIMELINE2", "TIMELINE1"),
                 v3.replace("5\t0\t0\tL\t3", "5\t0\t0\tL\t0"),
                 v3.replace("5\t0\t0\tL\t3", "5\t0\t0\tC\t0"),
                 v3.replace("6\t0", "8\t0"), v3.replace("T\t66\t1", "T\t66\t2"),
                 v3.replace("O\t64", "O\t35"), v3.replace("C\t0\t42\t0", "C\t0\t42\t1"),
                 v3.replace("C\t0\t42", "C\t0\t+42"), v3.replace("1\t1\t0", "1\t1\t1000000000000000000"),
                 v3 + "8\t0\t1\tC\t0\t1\t0\n", v3.replace("7\t0\t1\tL\t4\t0\t0", "7\t0\t1\tL\t4\t1\t0"),
                 v3.replace("C\t0\t42", "C\t0\t42\x00"), v3.replace("C\t0\t42", "C\t0\t42\t0"),
                 v3.replace("C\t0\t42", "C\t0\t" + "0"*129)):
        run(data, 1)
    assert subprocess.run([str(exe)], capture_output=True).returncode == 2
    assert subprocess.run([str(exe), str(path.parent)], capture_output=True).returncode == 1
    assert subprocess.run([str(exe), str(path.parent / "missing")], capture_output=True).returncode == 1
