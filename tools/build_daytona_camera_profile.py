#!/usr/bin/env python3
"""Build a LOCAL explicit V2 profile from independently reviewed physical captures.

No candidate is automatically a world pass. The input review is private and
must contain independently measured lengths and manually classified pass rules.
This tool neither writes game files nor uploads capture data.
"""
import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

STAGES = ("race_a", "race_b", "title", "menu", "sky", "hud", "aux")
CONTROLS = STAGES[2:]
MAX_JSON = 32 * 1024 * 1024

def read_json(path):
    def unique(pairs):
        obj = {}
        for key, value in pairs:
            if key in obj:
                raise ValueError("duplicate JSON member")
            obj[key] = value
        return obj
    with Path(path).open("rb") as handle:
        data = handle.read(MAX_JSON + 1)
    if len(data) > MAX_JSON:
        raise ValueError("private report too large")
    return json.loads(data, object_pairs_hook=unique,
                      parse_constant=lambda value: (_ for _ in ()).throw(ValueError(value)))

def finite(value):
    if isinstance(value, bool) or not isinstance(value, (float, int)):
        raise ValueError("expected numeric measurement")
    value = float(value)
    if not math.isfinite(value):
        raise ValueError("nonfinite measurement")
    return value

def positive(value):
    value = finite(value)
    if value <= 0:
        raise ValueError("expected positive measurement")
    return value

def uint(value, limit=0xffffffff):
    if type(value) is not int or not 0 < value <= limit:
        raise ValueError("invalid unsigned rule field")
    return value

def digest(value):
    if not isinstance(value, str) or len(value) != 64 or any(c not in "0123456789abcdef" for c in value):
        raise ValueError("invalid SHA-256")
    return value

def derive_scale(measurements):
    # Independent physical reference IDs avoid counting repeated measurements
    # of a single feature as multiple calibrations. Explicit units: game units
    # measured in the same source coordinate basis / physical metres.
    if not isinstance(measurements, list) or not 2 <= len(measurements) <= 128:
        raise ValueError("at least two independent reference lengths required")
    seen, ratios = set(), []
    for sample in measurements:
        ref = sample.get("reference_id")
        if not isinstance(ref, str) or not ref.strip() or ref in seen:
            raise ValueError("duplicate or missing reference measurement")
        seen.add(ref)
        metres = positive(sample["metres"])
        units = positive(sample["game_units"])
        ratio = units / metres
        if not math.isfinite(ratio) or not .0001 <= ratio <= 1e6:
            raise ValueError("unsupported units-per-metre")
        ratios.append(ratio)
    scale = statistics.median(ratios)
    if any(abs(v / scale - 1) > .03 for v in ratios):
        raise ValueError("independent metric references disagree by more than 3%")
    return scale

def candidate_key(item):
    if item.get("world_pass_authorized") is not False:
        raise ValueError("candidate report incorrectly asserts world ownership")
    axes = item["view_to_xr_diagonal_candidate"]
    if not isinstance(axes, list) or len(axes) != 3 or any(type(a) is not int or a not in (-1, 1) for a in axes):
        raise ValueError("invalid measured basis signs")
    return (uint(item.get("original_draw_family", 3), 4),
            uint(item["caller_rva"]), uint(item["projector_rva"]),
            uint(item["geometry_command"]), digest(item["vertex_shader_sha256"]), tuple(axes))

def build_profile(exe_sha, reports, review):
    exe_sha = digest(exe_sha)
    if set(reports) != set(STAGES):
        raise ValueError("all seven independent source captures required")
    if review.get("exe_sha256") != exe_sha or review.get("independent_semantic_review") is not True:
        raise ValueError("exact executable and explicit semantic review required")
    scale = derive_scale(review["reference_lengths"])
    # Near/far are measured source projection distances in game units,
    # not guessed real-world view range; convert with calibrated scale.
    manual_depth = "near_game_units" in review or "far_game_units" in review
    if manual_depth and not all(k in review for k in ("near_game_units", "far_game_units")):
        raise ValueError("near and far must be provided together")
    measured_depth = []
    all_candidates = {}
    for stage in STAGES:
        report = reports[stage]
        if (report.get("world_pass_proof") != "NOT_ESTABLISHED" or
                report.get("adapter_auto_enable") is not False):
            raise ValueError("expected unpromoted private physical source audit")
        candidates = {}
        for item in report.get("shader_profile_candidates", []):
            key = candidate_key(item)
            if key in candidates:
                raise ValueError("duplicate candidate key")
            uint(item["distinct_original_present_frames"], 10000000)
            candidates[key] = item
        all_candidates[stage] = candidates
    rules = review["rules"]
    if not isinstance(rules, list) or not 1 <= len(rules) <= 128:
        raise ValueError("invalid reviewed pass list")
    v6 = any(rule.get("pass", 0) in (8, 9, 10, 11) for rule in rules)
    contextual = any("target_kind" in rule for rule in rules)
    if v6 and not contextual:
        raise ValueError("shadow/effect passes require exact contextual rules")
    measured_optics = review.get("use_measured_optics") is True
    if measured_optics and not contextual:
        raise ValueError("measured optics require exact contextual rules")
    lines, keys, basis = [], set(), None
    selectors = {}
    world = False
    for rule in rules:
        family, caller, kind = uint(rule["family"], 4), uint(rule["caller_rva"]), uint(rule["pass"], 11)
        if not contextual:
            if (family, caller) in keys:
                raise ValueError("duplicate original Draw rule")
            keys.add((family, caller))
        else:
            target = uint(rule["target_kind"], 2)
            z_mode = uint(rule["z_mode"], 3)
            blend = rule["blend_mode"]
            if type(blend) is not int or blend not in (0, 1):
                raise ValueError("invalid alpha blend selector")
            vs, ps = rule["source_vs"], rule["source_ps"]
            for value in (vs, ps):
                if value != "-":
                    digest(value)
            if kind in (5, 6, 9, 11) and vs != rule["vertex_shader_sha256"]:
                raise ValueError("clip selector does not match source shader")
            if kind == 3 and z_mode != 1:
                raise ValueError("HUD selector must disable depth")
            if kind in (8, 9) and z_mode != 2:
                raise ValueError("shadow selector must use Z depth")
            selector = (family, caller, target, z_mode, blend, vs, ps)
            geometry = uint(rule["geometry_command"]) if kind in (5, 6, 9, 11) else 0
            prior = selectors.setdefault(selector, set())
            if geometry in prior or (prior and (not geometry or 0 in prior)):
                raise ValueError("overlapping contextual Draw rules")
            prior.add(geometry)
        if rule.get("semantic_reviewed") is not True:
            raise ValueError("unreviewed render pass")
        optical = None
        if kind in (5, 6, 9, 11):
            key = candidate_key(dict(rule, original_draw_family=family, world_pass_authorized=False))
            if basis is None:
                basis = key[-1]
            elif basis != key[-1]:
                raise ValueError("conflicting measured camera axes")
            stages = ("sky",) if kind == 6 else ("race_a", "race_b")
            if any(all_candidates[stage].get(key, {}).get("distinct_original_present_frames", 0) < 2 for stage in stages):
                raise ValueError("missing repeated original shader/CPU candidate")
            if measured_optics:
                fits = []
                for stage in stages:
                    item = all_candidates[stage][key]
                    values = item.get("optical_fit_frames", [])
                    if item.get("optical_fit_conflicts", 0) or len(values) < 2:
                        raise ValueError("missing or conflicting independent optical fits")
                    for value in values:
                        if not isinstance(value, list) or len(value) != 5:
                            raise ValueError("invalid measured optics")
                        cx, cy, sx, sy = map(finite, value[:4])
                        count = uint(value[4], 384)
                        if count < 6 or not sx or not sy or not -1 <= cx <= 2 or not -1 <= cy <= 2:
                            raise ValueError("invalid measured optics")
                        fits.append((cx, cy, sx, sy, count))
                median = [statistics.median(v[i] for v in fits) for i in range(4)]
                if not median[2] or not median[3] or any(
                    abs(v[0] - median[0]) > .001 or abs(v[1] - median[1]) > .001 or
                    abs(v[2] / median[2] - 1) > .005 or abs(v[3] / median[3] - 1) > .005
                    for v in fits):
                    raise ValueError("independent optical fits disagree")
                optical = (min(v[4] for v in fits), *median)
            if kind == 5:
                # A world caller/command/VS identity must not also appear
                # as a candidate in a user-attested negative control.
                if any(any(other[:5] == key[:5] for other in all_candidates[stage])
                       for stage in CONTROLS):
                    raise ValueError("world candidate reused in a control")
                for stage in stages:
                    item = all_candidates[stage][key]
                    pairs = item.get("clip_depth_fit_frames", [])
                    if item.get("clip_depth_fit_conflicts", 0):
                        raise ValueError("contradictory original clipping measurements")
                    if not manual_depth and len(pairs) < 2:
                        raise ValueError("need two independent depth-fit frames per race")
                    for pair in pairs:
                        if not isinstance(pair, list) or len(pair) != 2:
                            raise ValueError("invalid clipping fit")
                        n, f = map(positive, pair)
                        if not n < f:
                            raise ValueError("invalid clipping fit range")
                        measured_depth.append((n, f))
                world = True
            lines.append(f"{family} {caller} {kind} {key[2]} {key[3]} {key[4]}")
        elif kind in (2, 3, 4, 7, 8, 10):
            lines.append(f"{family} {caller} {kind}")
        else:
            raise ValueError("fixed-function world needs separate original camera evidence")
        if contextual:
            lines[-1] += f" {target} {z_mode} {blend} {vs} {ps}"
        if optical is not None:
            lines[-1] += " " + str(optical[0]) + " " + " ".join(f"{v:.9g}" for v in optical[1:])
        elif v6 and kind in (5, 6, 9, 11):
            lines[-1] += " 0"
    if not world or basis is None:
        raise ValueError("no independently reviewed clip world source")
    if manual_depth:
        near_units, far_units = positive(review["near_game_units"]), positive(review["far_game_units"])
    elif measured_depth:
        near_units = statistics.median(v[0] for v in measured_depth)
        far_units = statistics.median(v[1] for v in measured_depth)
    else:
        raise ValueError("missing clipping measurements")
    if any(abs(n / near_units - 1) > .03 or abs(f / far_units - 1) > .1 for n, f in measured_depth):
        raise ValueError("original clipping measurements disagree")
    near, far = near_units / scale, far_units / scale
    if not .001 <= near < far <= 1e6:
        raise ValueError("invalid calibrated clipping distances")
    a, b, c = basis
    matrix = f"{a} 0 0 0 {b} 0 0 0 {c}"
    version = "MODEL2VR_CAMERA_V6" if v6 else ("MODEL2VR_CAMERA_V5" if measured_optics else ("MODEL2VR_CAMERA_V4" if contextual else ("MODEL2VR_CAMERA_V3" if any(rule["pass"] == 7 for rule in rules) else "MODEL2VR_CAMERA_V2")))
    return ("\n".join([version, exe_sha, matrix,
                       f"{scale:.9g} {near:.9g} {far:.9g} {len(lines)}", *lines]) + "\n")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--captures", required=True, type=Path,
                        help="directory containing the seven original CSV files")
    parser.add_argument("--review", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    # Rerun the existing native source audit on each actual capture; never
    # trust a previously fabricated or cached JSON candidate shortlist.
    from model2_up_draw_outcomes import audit_csv
    reports = {}
    seen = set()
    for stage in STAGES:
        source = args.captures / (stage + ".csv")
        before = hashlib.sha256(source.read_bytes()).hexdigest()
        if before in seen:
            raise ValueError("duplicate original session")
        seen.add(before)
        reports[stage] = audit_csv(source)
        if hashlib.sha256(source.read_bytes()).hexdigest() != before:
            raise ValueError("capture changed during audit")
    with args.exe.open("rb") as handle:
        exe_sha = hashlib.file_digest(handle, "sha256").hexdigest()
    profile = build_profile(exe_sha, reports, read_json(args.review))
    # Never replace a previous calibrated profile or source evidence.
    with args.output.open("x", encoding="ascii", newline="\n") as handle:
        handle.write(profile)

if __name__ == "__main__":
    main()
