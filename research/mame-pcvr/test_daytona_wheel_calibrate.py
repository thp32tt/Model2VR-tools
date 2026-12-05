# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the shipped calibrator executable and its actual C++ profile parser."""
import pathlib
import subprocess
import sys
import tempfile

exe = str(pathlib.Path(sys.argv[1]).resolve())

def row(seq, axes, buttons=0, count=4, event="S", mask=7):
    return "\t".join(map(str, (seq, seq * 50, event, mask, count, buttons, *axes, 0, 0, 0, 0, 0))) + "\n"

samples = [row(1, (30000, 60000, -60000)), row(2, (0, 60000, -60000)),
           row(3, (-30000, 60000, -60000)), row(4, (0, -60000, -60000), 1),
           row(5, (0, 60000, 60000), 2)]
header = "M2WHEELPROBE1\tMeasured Device ID\n"
args = ["0", "1", "2", "1", "2", "3", "4", "5", "-1", "0", "1", "-1", "-1", "-1", "-1"]
with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp)
    trace, out = root / "한글 wheel.tsv", root / "한글 profile.txt"
    def run(*parts, ok=True):
        p = subprocess.run([exe, *map(str, parts)], capture_output=True, text=True, timeout=10)
        assert (p.returncode == 0) == ok, (p.returncode, p.stdout, p.stderr, parts)
        return p.stdout
    trace.write_bytes((header + "".join(samples)).replace("\n", "\r\n").encode())
    assert "Measured Device ID" in run("--inspect", trace)
    run(trace, out, *args)
    expected = ["Measured Device ID", "0 1 2", "-30000 0 30000 1 60000 -60000 -60000 60000", "-1 0 1 -1 -1 -1 -1"]
    assert [s.rstrip() for s in out.read_text().splitlines()] == expected
    run("--validate", out)
    original = out.read_bytes()
    run(trace, out, *args, ok=False)
    assert out.read_bytes() == original
    out.unlink()
    for bad in (args[:1]+["0"]+args[2:], args[:5]+["2"]+args[6:], args[:9]+["3"]+args[10:]):
        run(trace, out, *bad, ok=False)
        assert not out.exists()
    for bad_text in (header + "".join(samples)[:-1], header + "".join(samples[:1]+samples[2:]),
                     header + "".join(samples[:3]+[row(4,(0,0,0),event="L",mask=0,count=0),row(5,(0,-60000,-60000),1),row(6,(0,60000,60000),2)]),
                     header + "".join(samples[:4]+[row(5,(0,60000,60000),2,mask=3)]),
                     header + "".join(samples[:4]+[row(5,(0,60000,60000),2,mask=15)]),
                     header + "".join(samples[:4]+[row(5,(0,60000,60000),2,count=5)]),
                     header.replace("Device", "Device\x01") + "".join(samples)):
        trace.write_text(bad_text)
        run(trace, out, *args, ok=False)
        assert not out.exists()
    out.write_text("Invalid\n0 0 2\n")
    run("--validate", out, ok=False)
    out.write_bytes(original + b" " * 4096)
    run("--validate", out, ok=False)
    out.unlink()
    run("--validate", out, ok=False)
    run("--validate", root, ok=False)
    run("--inspect", root, ok=False)
    out.write_bytes(original + b" " * (4096 - len(original)))
    run("--validate", out)
    out.write_bytes(original + b" " * (4097 - len(original)))
    run("--validate", out, ok=False)
    native = root / "한글 native.txt"
    good = b"40 120 200 1 220 40 35 210\r\n"
    native.write_bytes(good)
    run("--validate-native", native)
    run("--validate", native, ok=False)
    for bad in (b"", b"40 40 200 1 220 40 35 210", b"40 120 200 2 220 40 35 210",
                b"40 120 200 1 220 220 35 210", b"40 120 200 1 220 40 35 225",
                good + b"extra", good + b" " * 4096, original):
        native.write_bytes(bad)
        run("--validate-native", native, ok=False)
    native.write_bytes(good + b" " * (4096 - len(good)))
    run("--validate-native", native)
    native.unlink()
    run("--validate-native", native, ok=False)
    run("--validate-native", root, ok=False)
print("wheel calibration executable: selected and native profile checks PASS (synthetic only)")
