# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the shipped calibrator executable and its actual C++ profile parser."""
import pathlib
import subprocess
import sys
import tempfile

exe = str(pathlib.Path(sys.argv[1]).resolve())

def row(seq, axes, buttons=0, count=4, event="S", mask=7, ms=None):
    return "\t".join(map(str, (seq, seq * 50 if ms is None else ms, event, mask, count, buttons, *axes, 0, 0, 0, 0, 0))) + "\n"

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

    # Both historical (v5) and current scheduler-clock (v6) captures must
    # round-trip via the shipped CLI and actual native game profile parser.
    timeline = root / "한글 drive-timeline.tsv"
    export = root / "한글 measured-native.txt"
    endpoints = ("A\t0\t200\t0", "A\t0\t120\t0", "A\t0\t40\t0",
                 "A\t1\t220\t0", "A\t1\t40\t0", "A\t2\t35\t0", "A\t2\t210\t0")
    marker, terminal = "V\t1801\t0\t0", "L\t4\t0\t0"
    native_args = ("--create-native-from-timeline", timeline, export)
    def capture(version, events, padding=0):
        # All rows may share an emulated slice; row sequence orders them.
        with timeline.open("wb") as f:
            f.write(f"M2DRIVETIMELINE{version}\tdaytona\r\n".encode())
            for i in range(1, padding+1):
                f.write(f"{i}\t30\t100000000000000000\tR\t128\t0\t0\r\n".encode())
            for i, event in enumerate(events, padding+1):
                f.write(f"{i}\t30\t100000000000000000\t{event}\r\n".encode())
    def reject_native(*ids):
        run(*native_args, *ids, ok=False)
        assert not export.exists()
    ids = tuple(range(1,8))
    for version in (3,4,5,6):
        capture(version, (*endpoints, terminal))
        run(*native_args, *ids)
        assert export.read_text() == "40 120 200 1 220 40 35 210\n"
        run("--validate-native", export)
        assert run("--preview-native", export, 200, 220, 35) == "steering\tgas\tbrake\n32\t32\t32\n"
        assert run("--preview-native", export, 40, 40, 210) == "steering\tgas\tbrake\n224\t224\t224\n"
        export.unlink()
    live, lost = "G\t7\t0\t2", "G\t7\t0\t3"
    selected = "A\t0\t128\t2"
    for version, tail in ((4, (live,)), (3, (marker,)), (7, (marker,)),
                          (5, (selected,)), (6, (live, live)),
                          (6, (live, "G\t6\t0\t3")), (6, (lost, selected)),
                          (6, (live, endpoints[0])), (6, (marker, marker))):
        # Even a malformed suffix must not produce a plausible profile.
        capture(version, (*endpoints, *tail, terminal))
        reject_native(*ids)
    capture(6, (live, selected, lost, "A\t1\t32\t3", "L\t2\t0\t0",
                *endpoints, marker, terminal))
    run(*native_args, *range(6,13))
    export.unlink()
    for fence in (("L\t0\t0\t0", "L\t1\t0\t0"), (live, "L\t3\t0\t0"),
                  ("A\t1\t32\t1", "C\t0\t1\t0")):
        capture(6, (*endpoints[:3], *fence, *endpoints[3:], terminal))
        reject_native(1,2,3,6,7,8,9)
    # No v5 expansion. v6 must accept the last legal endpoint beyond 8 MiB
    # without accepting a 524,289th row, even when the selected rows precede it.
    capture(5, (*endpoints, terminal), 65529)
    reject_native(*range(65530,65537))
    capture(6, endpoints, 524281)
    assert timeline.stat().st_size > 8*1024*1024
    late = tuple(range(524282,524289))
    run(*native_args, *late)
    assert export.read_text() == "40 120 200 1 220 40 35 210\n"
    export.unlink()
    with timeline.open("ab") as f:
        f.write(b"524289\t31\t0\tL\t4\t0\t0\r\n")
    reject_native(*late)
    trace.write_bytes((header + "".join(samples)).replace("\n", "\r\n").encode())
    assert "Measured Device ID" in run("--inspect", trace)
    run(trace, out, *args)
    expected = ["Measured Device ID", "0 1 2", "-30000 0 30000 1 60000 -60000 -60000 60000", "-1 0 1 -1 -1 -1 -1"]
    assert [s.rstrip() for s in out.read_text().splitlines()] == expected
    run("--validate", out)
    assert run("--describe-selected", out) == "DAYTONA_SELECTED1\t" + expected[0].encode().hex() + "\t0\n"
    descriptor_profile = root / "descriptor profile.txt"
    descriptor_id = "  MOZA R3 \uac00 e\u0301  "
    descriptor_lines = [descriptor_id, "2 0 1", *expected[2:]]
    descriptor_profile.write_bytes(("\r\n".join(descriptor_lines)+"\r\n").encode())
    assert run("--describe-selected", descriptor_profile) == "DAYTONA_SELECTED1\t" + descriptor_id.encode().hex() + "\t2\n"
    descriptor_profile.write_bytes(("\n".join([descriptor_id, "2 2 1", *expected[2:]])+"\n").encode())
    assert not run("--describe-selected", descriptor_profile, ok=False)
    descriptor_profile.write_bytes(b"\xff\n" + ("\n".join(expected[1:])+"\n").encode())
    assert not run("--describe-selected", descriptor_profile, ok=False)
    preview = run("--preview", trace, out)
    assert "Mapped observations only" in preview
    assert "1\t50\t0\tMAPPED\t32\t32\t32\t0" in preview
    assert "2\t100\t0\tMAPPED\t128\t32\t32\t0" in preview
    assert "4\t200\t0\tMAPPED\t128\t224\t32\t2" in preview
    assert "5\t250\t0\tMAPPED\t128\t32\t224\t4" in preview
    rearm = root / "rearm.txt"
    run(trace, rearm, *args, "--pedals-release-rearm")
    assert rearm.read_text().splitlines()[-1] == "pedals_release_rearm"
    run("--validate", rearm)
    preview_rearm = run("--preview", trace, rearm)
    assert "not simulated by sparse preview" in preview_rearm
    assert "4\t200\t0\tMAPPED\t128\t224\t32\t2" in preview_rearm
    rearm_report = run("--check-rearm", trace, rearm)
    assert "Independent first-poll observations only" in rearm_report
    assert "rearm_pedals_released\t1\n" in rearm_report
    assert "0\t5\t3\t1\tELIGIBLE_OBSERVED\n" in rearm_report
    assert "live_segments\t1\n" in rearm_report
    assert "segment_adc_range\tmapped_rows\tsteering_min\tsteering_max\tgas_min\tgas_max\tbrake_min\tbrake_max\n" in rearm_report
    # The pedal-interlocked rows are still structurally mapped and
    # establish observed ADC travel, not live recovery or force evidence.
    assert "0\t5\t32\t224\t32\t224\t32\t224\n" in rearm_report
    gear_header = "segment_gear_observations\tdirect_seen_mask\tpaddle_seen_mask\trelease_neutral_rows\tdirect_conflict_rows\tpaddle_chord_rows\tmixed_rows\n"
    assert gear_header + "0\t6\t0\t0\t0\t0\t0\n" in rearm_report
    capabilities = "segment_capabilities\taxis_mask\tbutton_count\tmapped_paddle_released_rows\n"
    assert capabilities + "0\t7\t4\t0\n" in rearm_report
    raw_header = "segment_raw_axis_range\tmapped_rows\tsteering_min\tsteering_max\tgas_min\tgas_max\tbrake_min\tbrake_max\n"
    assert raw_header + "0\t5\t-30000\t30000\t-60000\t60000\t-60000\t60000\n" in rearm_report
    gear_conflict = root / "gear-conflict.tsv"
    gear_conflict.write_text(header + "".join(samples + [row(6,(0,60000,-60000),3),
        row(7,(0,0,0),0,0,"L",0),row(8,(0,60000,-60000),3)]))
    assert gear_header + "0\t6\t0\t0\t1\t0\t0\n1\t0\t0\t0\t1\t0\t0\n" in run("--check-rearm", gear_conflict, rearm)
    assert "segment_observation_ms\tfirst_live\tlast_live\tfirst_eligible\tlast_eligible\n0\t50\t250\t50\t150\n" in rearm_report
    assert "0\t5\t5\t1\tELIGIBLE_OBSERVED\n" in run("--check-rearm", trace, out)
    # A missing loss marker must not allow calibration across an unobserved
    # provider interval. Exact 250ms remains in the same segment.
    gap = root / "gap.tsv"
    gap_profile = root / "gap-profile.txt"
    gap.write_text(header + "".join(samples[:3] + [
        row(4,(0,-60000,-60000),1,ms=400),
        row(5,(0,60000,60000),2,ms=450)]))
    run(gap, gap_profile, *args)
    run("--validate", gap_profile)
    gap_profile.unlink()
    gap.write_text(header + "".join(samples[:3] + [
        row(4,(0,-60000,-60000),1,ms=401),
        row(5,(0,60000,60000),2,ms=451)]))
    run(gap, gap_profile, *args, ok=False)
    assert not gap_profile.exists()
    assert "4\t401\t1\tMAPPED\t128\t224\t32\t2" in run("--preview", gap, out)
    gap_report = run("--check-rearm", gap, rearm)
    assert "0\t3\t3\t1\tELIGIBLE_OBSERVED\n" in gap_report
    assert "1\t2\t0\t0\tNO_ELIGIBLE_OBSERVATION\n" in gap_report
    assert "0\t3\t32\t224\t32\t32\t32\t32\n" in gap_report
    assert "1\t2\t128\t128\t32\t224\t32\t224\n" in gap_report
    assert "0\t50\t150\t50\t150\n1\t401\t451\tNA\tNA\n" in gap_report
    assert "capture_rows\t5\ncapture_live_rows\t5\n" in run("--inspect", gap)
    reconnect = root / "reconnect.tsv"
    reconnect.write_text(header + "".join(samples + [
        row(6,(0,0,0),0,0,"L",0),
        row(7,(0,-60000,-60000),1),
        row(8,(0,60000,60000),2),
        row(9,(0,60000,-60000),0,3),
        row(10,(0,60000,-60000),0,3)]))
    reconnect_report = run("--check-rearm", reconnect, rearm)
    assert "0\t5\t3\t1\tELIGIBLE_OBSERVED\n" in reconnect_report
    assert "1\t2\t0\t0\tNO_ELIGIBLE_OBSERVATION\n" in reconnect_report
    assert "2\t2\t2\t9\tELIGIBLE_OBSERVED\n" in reconnect_report
    assert "live_segments\t3\n" in reconnect_report
    assert capabilities + "0\t7\t4\t0\n1\t7\t4\t0\n2\t7\t3\t0\n" in reconnect_report
    assert "0\t50\t250\t50\t150\n1\t350\t400\tNA\tNA\n2\t450\t500\t450\t500\n" in reconnect_report
    assert "profile_mapping_rejected_rows\t0\n" in reconnect_report
    assert "rearm_interlock_rejected_rows\t4\n" in reconnect_report
    assert "rearm_pedals_blocked_rows\t4\n" in reconnect_report
    assert reconnect_report.endswith("segment_rejections\tprofile_mapping\tinterlock\tsteering\tpedals\tshifter\tpaddles\n"
                                     "0\t0\t2\t0\t2\t0\t0\n1\t0\t2\t0\t2\t0\t0\n2\t0\t0\t0\t0\t0\t0\n")
    assert "rearm_steering_blocked_rows\t0\n" in reconnect_report
    both = root / "both rearm.txt"
    run(trace, both, *args, "--pedals-release-rearm", "--steering-center-rearm")
    overlap = root / "overlap.tsv"
    overlap.write_text(header + "".join(samples + [row(6,(30000,-60000,-60000),1)]))
    report = run("--check-rearm", overlap, both)
    assert "rearm_interlock_rejected_rows\t5\n" in report
    assert "rearm_steering_blocked_rows\t3\n" in report
    assert "rearm_pedals_blocked_rows\t3\n" in report
    assert "rearm_shifter_blocked_rows\t0\n" in report
    assert "rearm_paddles_blocked_rows\t0\n" in report
    assert report.endswith("0\t0\t5\t3\t3\t0\t0\n")
    # A capability loss cannot be repaired by releasing the pedals.
    reconnect.write_text(header + "".join(samples + [
        row(6,(0,0,0),0,0,"L",0),
        row(7,(0,0,-60000),0,4,"S",5),
        row(8,(0,60000,-60000),0,1)]))
    capability_report = run("--check-rearm", reconnect, rearm)
    assert "profile_mapping_rejected_rows\t2\n" in capability_report
    assert "2\t0\tNA\tNA\tNA\tNA\tNA\tNA\n" in capability_report
    assert "rearm_interlock_rejected_rows\t2\n" in capability_report
    assert "rearm_pedals_blocked_rows\t2\n" in capability_report
    assert capability_report.endswith("0\t0\t2\t0\t2\t0\t0\n1\t1\t0\t0\t0\t0\t0\n2\t1\t0\t0\t0\t0\t0\n")
    reconnect.write_text(header.replace("Measured Device ID","Other Device") + "".join(samples))
    assert not run("--check-rearm", reconnect, rearm, ok=False)
    reconnect.write_text(header + row(1,(0,0,0),0,0,"L",0))
    assert "live_segments\t0\n" in run("--check-rearm", reconnect, rearm)
    invalid_rearm = root / "invalid-rearm.txt"
    run(trace, invalid_rearm, *args, "--pedals-release-rearm", "--pedals-release-rearm", ok=False)
    assert not invalid_rearm.exists()
    # Separate release observations exist, but neither has BOTH pedals
    # released. The builder must reject opt-in rearm in that segment.
    no_joint = root / "no-joint.tsv"
    separate = [row(1,(30000,-60000,-60000)), row(2,(0,-60000,-60000)),
                row(3,(-30000,-60000,-60000)), row(4,(0,-60000,-60000),1),
                row(5,(0,60000,60000),2), row(6,(0,60000,60000)),
                row(7,(0,-60000,-60000))]
    no_joint.write_text(header + "".join(separate))
    run(no_joint, invalid_rearm, *args, "--pedal-release-rows", 6, 7, "--pedals-release-rearm", ok=False)
    assert not invalid_rearm.exists()
    # Same separate endpoint rows are valid without the optional interlock.
    run(no_joint, invalid_rearm, *args, "--pedal-release-rows", 6, 7)
    run("--validate", invalid_rearm)
    shifter = root / "shifter.txt"
    htrace = root / "four-gears.tsv"
    hargs = args[:8] + ["-1", "0", "1", "2", "3", "-1", "-1"]
    htrace.write_text(header + "".join(samples + [row(6,(0,60000,-60000),4), row(7,(0,60000,-60000),8)]))
    run(htrace, shifter, *hargs, "--hpattern-release-neutral", "--shifter-neutral-rearm", "--pedals-release-rearm")
    assert "shifter_neutral_rearm" in shifter.read_text()
    run("--validate", shifter)
    assert "Shifter neutral rearm enabled in game" in run("--preview", htrace, shifter)
    shifter.unlink()
    run(htrace, shifter, *hargs, "--shifter-neutral-rearm", ok=False)
    run(htrace, shifter, *hargs, "--hpattern-release-neutral", "--shifter-neutral-rearm", "--shifter-neutral-rearm", ok=False)
    assert not shifter.exists()
    # Even with no optional neutral rearm, chord-only direct gear inputs
    # are converted to neutral by the real mapper and must not form a profile.
    chord_gears = samples[:3] + [row(4,(0,-60000,-60000),3), row(5,(0,60000,60000),3),
                                row(6,(0,60000,-60000),4), row(7,(0,60000,-60000),8)]
    htrace.write_text(header + "".join(chord_gears))
    run(htrace, shifter, *hargs, ok=False)
    assert not shifter.exists()
    htrace.write_text(header + "".join(chord_gears + [row(8,(0,60000,-60000),1), row(9,(0,60000,-60000),2)]))
    run(htrace, shifter, *hargs)
    run("--validate", shifter)
    shifter.unlink()
    # Every gear and neutral is observed, but neutral always has a pedal held.
    joint_missing = [row(1,(30000,60000,-60000),1), row(2,(0,60000,-60000),2),
                     row(3,(-30000,60000,-60000),4), row(4,(0,-60000,-60000),0),
                     row(5,(0,60000,60000),8)]
    htrace.write_text(header + "".join(joint_missing))
    run(htrace, shifter, *hargs, "--hpattern-release-neutral", "--shifter-neutral-rearm", "--pedals-release-rearm", ok=False)
    assert not shifter.exists()
    run(htrace, shifter, *hargs, "--hpattern-release-neutral", "--shifter-neutral-rearm")
    run("--validate", shifter)
    explicit = root / "explicit-neutral.txt"
    eargs = args[:8] + ["4", "0", "1", "2", "3", "-1", "-1"]
    etrace = root / "five-switch.tsv"
    esamples = [row(1,(30000,60000,-60000),0,5), row(2,(0,60000,-60000),16,5),
                row(3,(-30000,60000,-60000),0,5), row(4,(0,-60000,-60000),1,5),
                row(5,(0,60000,60000),2,5), row(6,(0,60000,-60000),4,5),
                row(7,(0,60000,-60000),8,5)]
    etrace.write_text(header + "".join(esamples))
    run(etrace, explicit, *eargs, "--shifter-neutral-rearm", "--pedals-release-rearm")
    run("--validate", explicit)
    gap_preview = run("--preview", etrace, explicit)
    assert "1\t50\t0\tMAPPED\t32\t32\t32\t1" in gap_preview
    assert "4\t200\t0\tMAPPED\t128\t224\t32\t2" in gap_preview
    explicit.unlink()
    # The neutral switch is observed only in conflict; no exclusive neutral.
    esamples[1] = row(2,(0,60000,-60000),17,5)
    etrace.write_text(header + "".join(esamples))
    run(etrace, explicit, *eargs, "--shifter-neutral-rearm", ok=False)
    assert not explicit.exists()
    # An exclusive neutral exists, but no joint released-pedal observation.
    esamples[1] = row(2,(0,60000,-60000),0,5)
    etrace.write_text(header + "".join(esamples + [row(8,(0,-60000,-60000),16,5)]))
    run(etrace, explicit, *eargs, "--shifter-neutral-rearm", "--pedals-release-rearm", ok=False)
    assert not explicit.exists()
    run(etrace, explicit, *eargs, "--shifter-neutral-rearm")
    run("--validate", explicit)
    centered = root / "centered.txt"
    esamples[1] = row(2,(0,60000,-60000),16,5)
    etrace.write_text(header + "".join(esamples))
    run(etrace, centered, *eargs, "--steering-center-rearm", "--pedals-release-rearm", "--shifter-neutral-rearm")
    run("--validate", centered)
    assert "Steering center rearm enabled in game" in run("--preview", etrace, centered)
    centered.unlink()
    run(etrace, centered, *eargs, "--steering-center-rearm", "--steering-center-rearm", ok=False)
    assert not centered.exists()
    # All conditions exist individually but not simultaneously: neutral
    # and released pedals occur at a noncenter steering observation.
    esamples[1] = row(2,(0,60000,-60000),0,5)
    etrace.write_text(header + "".join(esamples + [row(8,(15000,60000,-60000),16,5)]))
    run(etrace, centered, *eargs, "--steering-center-rearm", "--pedals-release-rearm", "--shifter-neutral-rearm", ok=False)
    assert not centered.exists()
    run(etrace, centered, *eargs, "--pedals-release-rearm", "--shifter-neutral-rearm")
    run("--validate", centered)
    paddle = root / "paddle.txt"
    ptrace = root / "paddles.tsv"
    pargs = args[:8] + ["-1", "-1", "-1", "-1", "-1", "0", "1"]
    ptrace.write_text(header + "".join(samples))
    run(ptrace, paddle, *pargs, "--paddle-release-rearm", "--steering-center-rearm", "--pedals-release-rearm")
    run("--validate", paddle)
    assert "Paddle release rearm enabled in game" in run("--preview", ptrace, paddle)
    ptrace.write_text(header + "".join(samples + [row(6,(0,60000,-60000),3)]))
    paddle_report = run("--check-rearm", ptrace, paddle)
    assert gear_header + "0\t0\t3\t0\t0\t1\t0\n" in paddle_report
    assert capabilities + "0\t7\t4\t3\n" in paddle_report
    paddle.unlink()
    run(ptrace, paddle, *args, "--paddle-release-rearm", ok=False)
    run(ptrace, paddle, *pargs, "--paddle-release-rearm", "--paddle-release-rearm", ok=False)
    assert not paddle.exists()
    blocked = samples.copy()
    blocked[1] = row(2,(0,60000,-60000),3)
    ptrace.write_text(header + "".join(blocked))
    run(ptrace, paddle, *pargs, "--paddle-release-rearm", "--steering-center-rearm", "--pedals-release-rearm", ok=False)
    assert not paddle.exists()
    run(ptrace, paddle, *pargs, "--paddle-release-rearm", "--pedals-release-rearm")
    run("--validate", paddle)
    paddle.unlink()
    # Both paddle buttons are observed individually as bits, but a chord
    # alone cannot prove that either is usable by the production interlock.
    chord = samples.copy()
    chord[3] = row(4,(0,-60000,-60000),3)
    chord[4] = row(5,(0,60000,60000),3)
    ptrace.write_text(header + "".join(chord))
    run(ptrace, paddle, *pargs, "--paddle-release-rearm", ok=False)
    assert not paddle.exists()
    run(ptrace, paddle, *pargs, ok=False)
    assert not paddle.exists()
    # Exclusive assertions restore a usable legacy paddle profile.
    ptrace.write_text(header + "".join(chord + [row(6,(0,60000,-60000),1), row(7,(0,60000,-60000),2)]))
    run(ptrace, paddle, *pargs)
    run("--validate", paddle)
    paddle.unlink()
    # Alternating exclusive paddle levels are not a joint release.
    held = [row(1,(30000,60000,-60000),1), row(2,(0,60000,-60000),2),
            row(3,(-30000,60000,-60000),1), row(4,(0,-60000,-60000),1),
            row(5,(0,60000,60000),2)]
    ptrace.write_text(header + "".join(held))
    run(ptrace, paddle, *pargs, ok=False)
    assert not paddle.exists()
    run(ptrace, paddle, *pargs, "--paddle-release-rearm", ok=False)
    assert not paddle.exists()
    # A release in another device segment must not rescue the profile.
    ptrace.write_text(header + "".join(held + [row(6,(0,0,0),0,0,"L",0),
        row(7,(0,60000,-60000))]))
    run(ptrace, paddle, *pargs, ok=False)
    assert not paddle.exists()
    mixed = args[:8] + ["-1", "2", "-1", "-1", "-1", "0", "1"]
    ptrace.write_text(header + "".join(samples[:3] + [
        row(4,(0,-60000,-60000),5), row(5,(0,60000,60000),2)]))
    run(ptrace, paddle, *mixed, "--paddle-release-rearm", ok=False)
    assert not paddle.exists()
    run(ptrace, paddle, *mixed, ok=False)
    assert not paddle.exists()
    ptrace.write_text(header + "".join(samples[:3] + [
        row(4,(0,-60000,-60000),5), row(5,(0,60000,60000),2),
        row(6,(0,60000,-60000),1), row(7,(0,60000,-60000),4)]))
    run(ptrace, paddle, *mixed, "--paddle-release-rearm")
    run("--validate", paddle)
    paddle.unlink()
    # Both paddles released while a direct gear is held is legitimate.
    # Press evidence still needs a gap with only the respective paddle.
    ptrace.write_text(header + "".join([
        row(1,(30000,60000,-60000),4), row(2,(0,60000,-60000),4),
        row(3,(-30000,60000,-60000),4), row(4,(0,-60000,-60000),1),
        row(5,(0,60000,60000),2)]))
    run(ptrace, paddle, *mixed, "--paddle-release-rearm")
    run("--validate", paddle)
    wrong = root / "wrong.txt"
    wrong.write_text(out.read_text().replace("Measured Device ID", "Wrong Device ID"))
    run("--preview", trace, wrong, ok=False)
    limited = root / "limited.tsv"
    limited.write_text(header + row(1,(0,0,0),event="L",mask=0,count=0) + row(2,(0,0,0),mask=3))
    check = run("--preview", limited, out)
    assert "1\t50\t1\tLOSS\t128\t32\t32\t0" in check
    assert "2\t100\t1\tREJECTED\t128\t32\t32\t0" in check
    dz = root / "deadzone.txt"
    run(trace, dz, *args, "--deadzone", "0.125", "0.25", "0")
    assert dz.read_text().splitlines()[-1] == "deadzone 0.125 0.25 0"
    run("--validate", dz)
    intermediate = root / "intermediate.tsv"
    intermediate.write_text(header + row(1,(-3750,0,-60000)))
    assert "1\t50\t0\tMAPPED\t128\t96\t32\t0" in run("--preview", intermediate, dz)
    dz.unlink()
    for bad in ("0.26", "-0.01", "nan", "0.1 extra"):
        run(trace, dz, *args, "--deadzone", bad, "0", "0", ok=False)
        assert not dz.exists()
    curve = root / "curve.txt"
    run(trace, curve, *args, "--response-curve", "2", "2", "0.5")
    assert curve.read_text().splitlines()[-1] == "response_curve 2 2 0.5"
    intermediate.write_text(header + row(1,(-15000,0,-30000)))
    assert "1\t50\t0\tMAPPED\t152\t80\t128\t0" in run("--preview", intermediate, curve)
    curve.unlink()
    for bad in ("0.49", "2.01", "nan", "1 extra"):
        run(trace, curve, *args, "--response-curve", bad, "1", "1", ok=False)
        assert not curve.exists()
    run(trace, curve, *args, "--response-curve", "1", "1", "1", "--response-curve", "1", "1", "1", ok=False)
    assert not curve.exists()
    run("--create-native", curve, "200", "120", "40", "220", "40", "32", "224",
        "--response-curve", "2", "2", "0.5")
    assert curve.read_text().splitlines()[-1] == "response_curve 2 2 0.5"
    assert run("--preview-native", curve, "80", "130", "80") == "steering\tgas\tbrake\n152\t80\t128\n"
    curve.unlink()
    # Reuse admitted measured endpoints without repeating a capture.
    source = root / "한글 curve source.txt"
    tuned = root / "한글 curve tuned.txt"
    # Device identity may contain a literal option-like token. Body options
    # need not occupy separate lines; preserve all unrelated bytes.
    raw = (" response_curve MOZA R3  \r\n" + "\r\n".join(expected[1:]) +
           "\r\ndeadzone 0 0 0 response_curve 2 2 0.5\tsteering_center_rearm\r\n").encode()
    source.write_bytes(raw)
    run("--tune-response", source, tuned, "0.5", "1", "2")
    assert source.read_bytes() == raw
    assert tuned.read_bytes() == raw.replace(b"response_curve 2 2 0.5", b"response_curve 0.5 1 2")
    run("--validate", tuned)
    assert run("--describe-selected", source) == run("--describe-selected", tuned)
    saved = tuned.read_bytes()
    run("--tune-response", source, tuned, "1", "1", "1", ok=False)
    assert tuned.read_bytes() == saved
    run("--tune-response", source, source, "1", "1", "1", ok=False)
    assert source.read_bytes() == raw
    tuned.unlink()
    run("--tune-native-response", source, tuned, "1", "1", "1", ok=False)
    assert not tuned.exists()
    run("--tune-response", source, tuned, "0.49", "1", "1", ok=False)
    assert not tuned.exists()
    source.write_bytes(raw + b"response_curve 1 1 1\n")
    run("--tune-response", source, tuned, "1", "1", "1", ok=False)
    assert not tuned.exists()
    source.write_bytes(out.read_bytes().rstrip())
    raw = source.read_bytes()
    run("--tune-response", source, tuned, "2", "2", "0.5")
    assert tuned.read_bytes() == raw + b"\nresponse_curve 2 2 0.5\n"
    tuned.unlink()
    source.write_bytes(raw + b" " * (4096-len(raw)))
    run("--tune-response", source, tuned, "1", "1", "1", ok=False)
    assert not tuned.exists()
    # Dropping a single newline after the exponents must never silently
    # drop a rearm condition or neutral mapping when the profile is tuned.
    probe, edited, again = root / "tune.tsv", root / "edited.txt", root / "again.txt"
    gears = samples + [row(6,(0,60000,-60000),4), row(7,(0,60000,-60000),8)]
    switches = esamples.copy()
    switches[1] = row(2,(0,60000,-60000),16,5)  # Restore the explicit neutral press.
    for flag, binding, observations in (
        ("pedals_release_rearm", args, samples), ("steering_center_rearm", args, samples),
        ("paddle_release_rearm", pargs, samples), ("shifter_neutral_rearm", eargs, switches),
        ("hpattern_release_neutral", hargs, gears),
    ):
        probe.write_text(header + "".join(observations))
        run(probe, edited, *binding, "--response-curve", 1, 1, 1, "--" + flag.replace("_", "-"))
        valid = edited.read_bytes()
        run("--tune-response", edited, tuned, 2, 2, 0.5)
        run("--tune-response", tuned, again, 2, 2, 0.5)
        assert again.read_bytes() == tuned.read_bytes() == valid.replace(b"response_curve 1 1 1", b"response_curve 2 2 0.5")
        run("--compare-response", probe, edited, tuned)
        assert run("--check-rearm", probe, edited) == run("--check-rearm", probe, tuned)
        tuned.unlink()
        again.unlink()
        joined = valid.replace(b"1\n" + flag.encode(), b"1" + flag.encode())
        assert len(joined) == len(valid) - 1
        edited.write_bytes(joined)
        run("--tune-response", edited, tuned, 1, 1, 1, ok=False)
        assert edited.read_bytes() == joined and not tuned.exists()
        edited.unlink()
    native_raw = b"40 120 200 1 220 40 32 224 deadzone 0 0 0 response_curve 2 2 0.5"
    source.write_bytes(native_raw)
    run("--tune-native-response", source, tuned, "1", "1", "1")
    assert source.read_bytes() == native_raw
    assert run("--preview-native", tuned, "80", "130", "80") == "steering\tgas\tbrake\n176\t128\t80\n"
    assert tuned.read_text() == native_raw.decode().replace("response_curve 2 2 0.5", "response_curve 1 1 1")
    tuned.unlink()
    run("--tune-response", source, tuned, "1", "1", "1", ok=False)
    assert not tuned.exists()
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
    # Compare the exact production mapping and independent rearm on identical
    # raw observations. A changed endpoint/binding/interlock is not a curve comparison.
    before, after = root / "compare-before.txt", root / "compare-after.txt"
    before.write_text("\n".join(expected + ["steering_center_rearm", "pedals_release_rearm"]) + "\n")
    run("--tune-response", before, after, "2", "2", "0.5")
    trace.write_text(header + "".join([
        row(1, (0,60000,-60000)), row(2,(15000,0,0)),
        row(3,(0,0,0), count=0,event="L",mask=0), row(4,(0,60000,-60000),mask=7),
        row(5,(0,60000,0),mask=3)]))
    assert run("--describe-response", before) == "DaytonaVR loaded input response: selected 1 1 1\n"
    assert run("--describe-response", after) == "DaytonaVR loaded input response: selected 2 2 0.5\n"
    assert not run("--describe-native-response", after, ok=False)
    precision = root / "precision-response.txt"
    run("--tune-response", before, precision, "0.5000000000000001", "1.9999999999999998", "1.0000000000000002")
    assert run("--describe-response", precision) == "DaytonaVR loaded input response: selected 0.50000000000000011 1.9999999999999998 1.0000000000000002\n"
    report = run("--compare-response", trace, before, after)
    assert "1\t50\t0\tMAPPED\t128\t128\t32\t32\t32\t32\tLIVE\tLIVE\t0\t0\n" in report
    assert "2\t100\t0\tMAPPED\t80\t104\t128\t80\t128\t168\tREARM_REQUIRED\tREARM_REQUIRED\t14\t14\n" in report
    assert "3\t150\t1\tLOSS\tNA\tNA\tNA\tNA\tNA\tNA\tDEVICE_LOST\tDEVICE_LOST\t0\t0\n" in report
    assert "5\t250\t2\tREJECTED\tNA\tNA\tNA\tNA\tNA\tNA\tMAPPING_REJECTED\tMAPPING_REJECTED\t0\t0\n" in report
    assert "mapped_rows\t3\nchanged_adc_rows\t1\neligible_before\t2\neligible_after\t2\n" in report
    after.write_text(after.read_text().replace("steering_center_rearm\n",""))
    assert not run("--compare-response", trace, before, after, ok=False)
    after.write_text(before.read_text().replace("-30000 0 30000","-29000 0 30000"))
    assert not run("--compare-response", trace, before, after, ok=False)
    before.write_text("40 120 200 1 220 40 32 224\n")
    after.unlink()
    run("--tune-native-response", before, after, "2", "2", "0.5")
    assert run("--describe-native-response", before) == "DaytonaVR loaded input response: native 1 1 1\n"
    assert run("--describe-native-response", after) == "DaytonaVR loaded input response: native 2 2 0.5\n"
    assert not run("--describe-response", after, ok=False)
    sweep = run("--compare-native-response", before, after).splitlines()
    assert len(sweep) == 195
    assert sweep[2] == "32\t224\t224\t224\t224\t32\t32"
    assert "120\t128\t128\t139\t91\t120\t162" in sweep
    assert sweep[-1] == "224\t32\t32\t32\t32\t224\t224"
    after.write_text(after.read_text().replace("40 120 200","40 121 200"))
    assert not run("--compare-native-response", before, after, ok=False)
print("wheel calibration executable: selected and native profile checks PASS (synthetic only)")
