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
    run((valid + "\norigin_source .25 -2 3\n").encode(), 0)
    # Formatted extraction alone can consume a prefix of a glued token
    # (e.g. 249.999939249.999939 -> two positive but different focuses).
    # The native bridge uses this same profile parser, including origin.
    run(b"1  -1\t0 496 384 248 192 2.5e+2 2.5e+2 +1 2 -3 1 1e-2 100\r\norigin_source 0 -3 +4", 0)
    for fused in (valid.replace("200 200", "249.999939249.999939"),
                  valid.replace("2 -3", "2-3"),
                  valid.replace("1 .01", "1+.01"),
                  valid + "origin_source 1 2 3",
                  valid + "\norigin_source 0-3 0"):
        run(fused.encode(), 1)
    for suffix in ("origin_source 1 2", "origin_source 1 2 3 extra", "origin_source nan 0 0",
                   "origin_source 1e13 0 0", "origin_source 0 0 0 origin_source 0 0 0"):
        run((valid + "\n" + suffix).encode(), 1)
    run(valid.replace("0 0 496 384 248 192", "-2048 -100 2047 384 -2048 2047").encode(), 0)
    for bad_window in ("0 0 0 384 248 192", "0 0 496 -1 248 192",
                       "-2049 0 496 384 248 192", "0 0 2048 384 248 192",
                       "0 0 496 384 2048 192"):
        run(valid.replace("0 0 496 384 248 192", bad_window).encode(), 1)
    for bad in ("", valid + " extra", valid + "\x00", valid.replace("1 2 -3", "1 1 -3"),
                valid.replace("200 200", "0 200"), valid.replace(".01 100", "100 .01"),
                valid.replace("1 .01 100", "nan .01 100"), valid.replace("1 0 0", "256 0 0", 1),
                valid + " " * 4096):
        run(bad.encode(), 1)
    for p in (root / "missing", root):
        assert subprocess.run([str(exe), str(p)], capture_output=True).returncode == 1
    assert subprocess.run([str(exe)], capture_output=True).returncode == 2
    trace = root / "관측 camera.tsv"
    output = root / "측정 profile.txt"
    raw = ("M2CAMERA1\tdaytona\nBEGIN\t1\t1\t2\t2\t3\n"
           "G\t0\t0\t0\t495\t383\t248\t192\t1\t240\t250\t2\t7\t-1\t8\n"
           "G\t1\t0\t0\t495\t383\t248\t192\t2\t0\t0\t1\t3\t-1\t5\nEND\t1\n")
    trace.write_bytes(raw.encode())
    def cli(*args, expected=0):
        p = subprocess.run([str(exe), *map(str, args)], capture_output=True)
        assert p.returncode == expected, (args, p.returncode, p.stdout, p.stderr)
        # MSVC CRT writes CRLF on stdout; normalize only line endings, not fields.
        return p.stdout.replace(b"\r\n", b"\n")
    assert b"LEGACY_DEPTH_ONLY\tNA\tNA\tNA\tNA\t-1\t8" in cli("--bounds", trace)
    v2 = raw.replace("M2CAMERA1", "M2CAMERA2").replace("\t-1\t8\n", "\t-1\t8\t-480\t240\t-500\t750\n").replace("\t-1\t5\n", "\t-1\t5\t-4\t3\t-6\t7\n")
    trace.write_bytes(v2.encode())
    assert b"OBSERVED\t-2\t1\t-2\t3\t-1\t8" in cli("--bounds", trace)
    assert b"REJECTED\tNA\tNA\tNA\tNA\tNA\tNA" in cli("--bounds", trace)
    trace.write_bytes(v2.replace("\t240\t250\t2\t7", "\t-240\t250\t2\t7").encode())
    assert b"OBSERVED\t-1\t2\t-2\t3\t-1\t8" in cli("--bounds", trace)
    for bad in (v2.replace("\t-480\t240", "\t480\t240"), v2.replace("\t-480\t240", "\tnan\t240"),
                v2.replace("\t-500\t750", ""), v2[:-1], v2.replace("M2CAMERA2", "M2CAMERA1"),
                v2 + "x" * 1025 + "\n"):
        trace.write_bytes(bad.encode())
        assert not cli("--bounds", trace, expected=1)
    trace.write_bytes(v2.replace("\n", "\r\n").encode())
    assert b"OBSERVED" in cli("--bounds", trace)
    trace.write_bytes(raw.encode())
    assert b"UNKNOWN\tNA\tNA\t1" in cli("--epochs", trace)
    v3 = v2.replace("M2CAMERA2", "M2CAMERA3").replace("BEGIN\t1\t1\t2\t2\t3\n", "BEGIN\t1\t1\t2\t2\t3\t1\n")
    trace.write_bytes(v3.encode())
    observed=cli("--audit-rig", trace, "1", "1")
    assert b"principal_before_crtc\t248\t192" in observed
    assert b"optical_axes\t1\t2\t-3" in observed and b"units_per_m\tUNIDENTIFIABLE" in observed
    assert b"cockpit_identity\tUNTESTED" in observed
    assert b"game_hmd_start\tHOLD_METRIC_REFERENCES" in observed
    assert not cli("--audit-rig",trace,"1","2",expected=1)
    # A rigid ruler does not fit an arbitrary profile. References use the
    # same focused XYZ representation as the source tap. They are fixtures,
    # not real Daytona measurements. Independent physical evidence required.
    refs=root/"rig.txt"
    ruler=("M2RIG1 1 1 1\n"
           "width 2 -240 0 1 240 0 1\n"
           "height 3 0 -250 1 0 500 1\n")
    refs.write_text(ruler,encoding="ascii")
    assert b"conditional_units_per_m\t1" in cli("--audit-rig",trace,"1","1",refs)
    assert b"game_hmd_start\tHOLD_LANDMARK_IDENTITY" in cli("--audit-rig",trace,"1","1",refs)
    for bad in (ruler.replace("height","width"), ruler.replace("height 3","height 4"),
                ruler.split("height")[0],ruler.replace("M2RIG1 1","M2RIG1 2"),
                ruler.replace(" -240 "," -999 "),ruler.replace("height 3","height nan"),
                ruler.replace("height 3 0 -250 1 0 500 1","height 2 240 0 1 -240 0 1"),
                ruler.replace("width 2","width 0"),ruler.replace("height 3","height 3x"),
                ruler.replace(" 240 0 1\n"," -240 0 1\n")):
        refs.write_text(bad,encoding="ascii")
        assert not cli("--audit-rig",trace,"1","1",refs,expected=1)

    # The native V3 collector merges equal keys and enforces kind-specific
    # focus before sealing. A malformed unselected group invalidates all
    # derived evidence, including attempts to build from a valid first row.
    duplicate = v3.replace("G\t1\t", "G\t0\t").replace(
        "\t2\t0\t0\t1\t3", "\t1\t240\t250\t1\t3")
    for malformed in (duplicate,
                      v3.replace("\t2\t0\t0\t1\t3", "\t2\t1\t0\t1\t3"),
                      v3.replace("\t2\t0\t0\t1\t3", "\t0\t0\t2\t1\t3"),
                      v3.replace("\t1\t240\t250\t2\t7", "\t1\t0\t250\t2\t7"),
                      v3.replace("\t1\t240\t250\t2\t7", "\t1\t240\t-0\t2\t7")):
        assert malformed != v3
        trace.write_bytes(malformed.encode())
        assert not cli("--inspect", trace, expected=1)
        assert not cli("--build", trace, 1, 1, 1, 2, -3, 1, .01, 100, output, expected=1)
        assert not output.exists()
    # Two real keys that differ only in measured focus must remain distinct
    # mixed-view observations, never discarded as malformed duplicates.
    trace.write_bytes(duplicate.replace("\t1\t240\t250\t1\t3", "\t1\t241\t250\t1\t3").encode())
    assert cli("--inspect", trace).count(b"REJECTED") == 2
    trace.write_bytes(v3.encode())
    body = v3.split("\n", 1)[1]
    later = body.replace("BEGIN\t1\t1\t2\t", "BEGIN\t2\t1\t3\t").replace("END\t1", "END\t2")
    reset = body.replace("BEGIN\t1\t1\t2\t2\t3\t1", "BEGIN\t3\t0\t0\t2\t3\t3").replace("END\t1", "END\t3")
    trace.write_bytes((v3 + later + reset).encode())
    epochs = cli("--epochs", trace)
    assert b"1\t1\t2\t2\t1\t2\t1\t3" in epochs and b"3\t3\t3\t1\t0\t0\t0\t0" in epochs
    assert b"OBSERVED" in cli("--bounds", trace)
    scoped = cli("--bounds", trace, "--epoch", 3)
    assert b"3\t1\tOBSERVED" in scoped and b"1\t1\tOBSERVED" not in scoped
    coverage = cli("--candidates", trace, "--epoch", 1)
    assert b"240 250\t2\t0\t0\t2\t4\t6\t6\t2\n" in coverage
    coverage = cli("--candidates", trace, "--epoch", 3)
    assert b"240 250\t1\t0\t0\t1\t2\t3\t3\t1\n" in coverage
    path.write_text("0 0 0 495 383 248 192 240 250 1 2 -3 1 .01 100")
    # Depth envelope shares the production signed-axis/origin/scale math.
    envelope = cli("--depth-envelope", path, trace, "--epoch", 3)
    assert b"3\tMATCH\t-1\t8\tINTERSECTS_CLIP\t3" in envelope
    assert b"1\tMATCH" not in envelope and b"calibration UNTESTED" in envelope
    path.write_text("0 0 0 495 383 248 192 240 250 1 2 -3 2 .01 100\norigin_source 0 0 -3\n")
    assert b"1\tMATCH\t1\t5.5\tWITHIN\t1" in cli("--depth-envelope", path, trace, "--epoch", 1)
    path.write_text("0 0 0 495 383 248 192 240 250 1 2 3 1 .01 100\norigin_source 0 0 -2\n")
    assert b"1\tMATCH\t-10\t-1\tBEFORE_NEAR\t1" in cli("--depth-envelope", path, trace)
    path.write_text("0 0 0 495 383 248 192 240 250 3 2 -1 1 .01 100\norigin_source -3 0 0\n")
    assert b"1\tMATCH\t1\t4\tWITHIN\t1" in cli("--depth-envelope", path, trace)
    trace.write_bytes(raw.encode())
    assert b"1\tMATCH\tNA\tNA\tUNOBSERVED\tUNKNOWN" in cli("--depth-envelope", path, trace)
    trace.write_bytes((v3 + later + reset).encode())
    path.write_text("0 0 0 495 383 248 192 240 250 1 2 -3 1 .01 100")
    scoped_match = cli("--match", path, trace, "--epoch", 3)
    assert b"3\tMATCH\t0\t0\t3" in scoped_match and b"matched\t1" in scoped_match
    for option, value in (("--epoch", 2), ("--epoch", 0), ("--epoch", -1), ("--epoch", "1x"), ("--wrong", 1)):
        assert not cli("--candidates", trace, option, value, expected=1)
    trace.write_bytes((v3 + later + reset[:-1]).encode())
    assert not cli("--bounds", trace, "--epoch", 1, expected=1)
    trace.write_bytes(v2.encode())
    assert not cli("--candidates", trace, "--epoch", 1, expected=1)
    for bad in (v3.replace("2\t3\t1\n", "2\t3\t0\n"), v3.replace("2\t3\t1\n", "2\t3\n"),
                v3 + later.replace("2\t1\t3\t", "2\t1\t1\t"), v3 + later + reset.replace("2\t3\t3\n", "2\t3\t1\n"),
                v3 + reset + later.replace("BEGIN\t2", "BEGIN\t4").replace("END\t2", "END\t4")):
        trace.write_bytes(bad.encode())
        assert not cli("--epochs", trace, expected=1)
    trace.write_bytes(raw.encode())
    listing = cli("--inspect", trace)
    assert b"1\t1\tCANDIDATE" in listing and b"1\t2\tREJECTED" in listing
    assert b"capture_records\t1\ncapture_last_parse\t1\ncapture_native_epochs\t0\n" in listing
    assert b"capture_parse\t" not in listing
    trace.write_bytes((v3 + later + reset).encode())
    listing = cli("--inspect", trace)
    assert b"capture_records\t3\ncapture_last_parse\t3\ncapture_native_epochs\t1\n" in listing
    assert b"capture_parse\t1\t1\t2\ncapture_parse\t2\t1\t3\ncapture_parse\t3\t0\t0\n" in listing
    # Optional additive transition evidence. Do not change ordinary reports.
    assert b"capture_parse_step\t" not in listing
    steps = [line for line in cli("--inspect-linked", trace).splitlines()
             if line.startswith(b"capture_parse_step\t")]
    assert steps == [b"capture_parse_step\t1\t0", b"capture_parse_step\t2\t0", b"capture_parse_step\t3\t2"]
    trace.write_bytes(v2.encode())
    assert b"capture_parse_step\t" not in cli("--inspect-linked", trace)
    trace.write_bytes((v3 + later + reset[:-1]).encode())
    assert not cli("--inspect", trace, expected=1)
    trace.write_bytes(raw.encode())
    args = ["--build", trace, 1, 1, 1, 2, -3, 1, .01, 100, output]
    cli(*args)
    assert output.read_text().split() == "0 0 0 495 383 248 192 240 250 1 2 -3 1 0.01 100".split()
    cli(output)
    with_origin = root / "origin.txt"
    cli(*args[:-1], with_origin, "--origin", .25, -2, 3)
    assert with_origin.read_text().split()[-4:] == ["origin_source", "0.25", "-2", "3"]
    cli(with_origin)
    assert b"matched\t1" in cli("--match", with_origin, trace)
    bad_origin = root / "bad-origin.txt"
    cli(*args[:-1], bad_origin, "--origin", 1e13, 0, 0, expected=1)
    assert not bad_origin.exists()
    match = cli("--match", output, trace)
    assert b"1\tMATCH\t1\t2" in match and b"matched\t1" in match
    mixed = raw.replace("G\t1\t", "G\t0\t")
    absent = raw.replace("G\t0\t", "G\t2\t")
    second = mixed.split("\n", 1)[1].replace("BEGIN\t1\t", "BEGIN\t2\t").replace("END\t1", "END\t2")
    third = absent.split("\n", 1)[1].replace("BEGIN\t1\t", "BEGIN\t3\t").replace("END\t1", "END\t3")
    trace.write_bytes((raw + second + third).encode())
    match = cli("--match", output, trace)
    assert b"2\tMIXED_OR_FOCUS_MISMATCH" in match and b"3\tABSENT" in match
    assert b"matched\t1" in match and b"mixed\t1" in match and b"absent\t1" in match
    envelope = cli("--depth-envelope", output, trace)
    assert b"2\tMIXED_OR_FOCUS_MISMATCH\tNA\tNA\tUNOBSERVED" in envelope
    assert b"3\tABSENT\tNA\tNA\tUNOBSERVED" in envelope
    coverage = cli("--candidates", trace)
    assert b"0 0 0 495 383 248 192 240 250\t1\t1\t1\t3" in coverage
    assert b"2 0 0 495 383 248 192 240 250\t1\t0\t2\t3" in coverage
    assert coverage.index(b"2 0 0 495") < coverage.index(b"0 0 0 495")
    # Mixed keys contribute no selected polygons, even if an object
    # matched earlier in the same record; no geometry from other windows.
    assert b"240 250\t1\t1\t1\t3\t2\t3\t9\t1\n" in coverage
    dense = ("M2CAMERA1\tdaytona\nBEGIN\t1\t1\t2\t2\t100\n"
             "G\t0\t0\t0\t495\t383\t248\t192\t1\t240\t250\t3\t12\t1\t1\n"
             "G\t1\t0\t0\t495\t383\t248\t192\t1\t240\t250\t97\t300\t1\t80\nEND\t1\n"
             "BEGIN\t2\t2\t2\t1\t3\nG\t0\t0\t0\t495\t383\t248\t192\t1\t240\t250\t3\t12\t1\t1\nEND\t2\n")
    trace.write_bytes(dense.encode())
    coverage = cli("--candidates", trace).splitlines()
    assert coverage[0].endswith(b"\tselected_polygons\tscene_polygons_on_matches\tall_scene_polygons\tmajority_records")
    assert coverage[1] == b"1 0 0 495 383 248 192 240 250\t1\t0\t1\t2\t97\t100\t103\t1"
    assert coverage[2] == b"0 0 0 495 383 248 192 240 250\t2\t0\t0\t2\t6\t103\t103\t1"
    trace.write_bytes((raw + second[:-1]).encode())
    assert not cli("--candidates", trace, expected=1)
    assert not cli("--match", output, trace, expected=1)
    trace.write_bytes(raw.encode())
    prior = output.read_bytes()
    cli(*args, expected=1)
    assert output.read_bytes() == prior
    output.unlink()
    for pos, bad in ((2, -1), (3, 2), (3, -1), (4, 2), (6, 1), (7, 0), (8, 0), (9, .001)):
        invalid = args.copy()
        invalid[pos] = bad
        cli(*invalid, expected=1)
        assert not output.exists()
    for bad in (raw[:-1], raw.replace("END\t1", "END\t2"), raw.replace("2\t7\t-1", "2\t9\t-1"),
                raw.replace("2\t3\nG", "2\t4\nG", 1), raw.replace("BEGIN\t1", "BEGIN\t-1")):
        trace.write_bytes(bad.encode())
        cli("--inspect", trace, expected=1)
    # Structurally authentic zero-area windows remain visible as rejected
    # observations; impossible signed-12-bit fields reject the entire trace.
    degenerate = raw.replace("0\t0\t495\t383", "0\t0\t0\t383", 1)
    trace.write_bytes(degenerate.encode())
    assert b"1\t1\tREJECTED" in cli("--inspect", trace)
    cli(*args, expected=1)
    assert not output.exists()
    trace.write_bytes(raw.replace("0\t0\t495\t383", "-2049\t0\t495\t383", 1).encode())
    assert not cli("--inspect", trace, expected=1)
    trace.write_bytes(raw.replace("G\t1\t", "G\t0\t").encode())
    assert b"1\t1\tREJECTED" in cli("--inspect", trace)
    cli(*args, expected=1)
    assert not output.exists()
    trace.write_bytes(raw.replace("\n", "\r\n").encode())
    cli(*args)
    cli(output)
    # A visually rounded focus does not represent the exact native key.
    # Count runs of adjacent sampled majorities, never assume a frame rate.
    def obs(pid, sec, epoch=1, focus="249.999939", weight=7, flip=False, mixed=False):
        dense = f"G\t1\t-1\t128\t496\t512\t248\t290\t1\t{focus}\t{focus}\t{weight}\t{3*weight}\t-1\t8\t-2\t2\t-3\t3\n"
        sparse = f"G\t1\t-1\t128\t496\t512\t248\t{290 if mixed else 316}\t1\t280\t280\t3\t9\t1\t1\t-1\t1\t-1\t1\n"
        return (f"BEGIN\t{pid}\t{sec}\t0\t2\t{weight+3}\t{epoch}\n" +
                (sparse + dense if flip else dense + sparse) + f"END\t{pid}\n")
    # A single lost separator must not invent an asymmetric camera key.
    # Also validate the unselected epoch before printing or building.
    separated = "M2CAMERA3\tdaytona\n" + obs(1, 1) + obs(61, 0, epoch=3)
    cross = root / "not-created.txt"
    for lhs, rhs in (("249.999939\t249.999939", "249.999939249.999939"),
                     ("1\t-1\t128", "1-1\t128"), ("-2\t2", "-2+2")):
        bad_row = separated.rsplit(lhs, 1)
        assert len(bad_row) == 2
        trace.write_bytes(rhs.join(bad_row).encode())
        assert not cli("--inspect", trace, expected=1)
        assert not cli("--candidates", trace, "--epoch", 1, expected=1)
        assert not cli("--majority-runs", trace, 60, expected=1)
        assert not cli("--build", trace, 1, 1, 1, 2, -3, 1, .01, 100, cross, expected=1)
        assert not cross.exists()
    trace.write_bytes(separated.replace("\t-2\t2", "  -2e+0\t2e+0").replace("\n", "\r\n").encode())
    assert b"capture_records\t2\n" in cli("--inspect", trace)
    spans = ("M2CAMERA3\tdaytona\n" + obs(1, 1, flip=True) + obs(61, 2) +
             obs(121, 3, focus="250") + obs(181, 4, weight=3) +
             obs(241, 5) + obs(301, 6, mixed=True) + obs(361, 7) +
             obs(421, 0, epoch=3) + obs(541, 2, epoch=3) + obs(601, 3, epoch=3))
    trace.write_bytes(spans.encode())
    runs = cli("--majority-runs", trace, 60).splitlines()
    exact_key = b"1 -1 128 496 512 248 290 249.999939 249.999939"
    assert len(runs) == 8 and b"UNTESTED" in runs[-1], runs
    assert runs[1] == b"1\t1\t2\t61\t2\t1\t0\t2\t0\t14\t20\t" + exact_key
    assert runs[2] == b"1\t121\t1\t121\t1\t3\t0\t3\t0\t7\t10\t1 -1 128 496 512 248 290 250 250"
    assert [r.split(b"\t")[1] for r in runs[1:-1]] == [b"1", b"121", b"241", b"361", b"421", b"541"]
    assert runs[-2] == b"3\t541\t1\t601\t2\t2\t0\t3\t0\t14\t20\t" + exact_key
    # User-entered 250 should never silently select the measured 249.999939.
    measured = root / "measured.txt"
    cli("--build", trace, 1, 2, 1, 2, -3, 1, .01, 100, measured)
    assert b"matched\t8\nmixed\t2\nabsent\t0" in cli("--match", measured, trace)
    rounded = root / "rounded.txt"
    rounded.write_text("1 -1 128 496 512 248 290 250 250 1 2 -3 1 .01 100")
    assert b"matched\t1\nmixed\t9\nabsent\t0" in cli("--match", rounded, trace)
    for invalid_step in (0, -1, 61, "1x", "1.5"):
        assert not cli("--majority-runs", trace, invalid_step, expected=1)
    trace.write_bytes(spans[:-1].encode())
    assert not cli("--majority-runs", trace, 60, expected=1)
    trace.write_bytes(v2.encode())
    assert not cli("--majority-runs", trace, 60, expected=1)
    trace.write_bytes(("M2CAMERA3\tdaytona\n" + obs(1, 0, weight=3) + obs(2, 1, mixed=True)).encode())
    assert len(cli("--majority-runs", trace, 1).splitlines()) == 2
